#include "Uc8179Driver.h"
#include "Uc8179PartialHelper.h"
#include "PanelRefreshState.h"
#include "../lut/X4ProTextAaLuts.h"
#include "UcVcom.h"

#include <Arduino.h>
#include <BoardConfig.h>
#include <string.h>

#include "../lut/UltraChipDirectGrayLuts.h"
#if defined(BOARD_HAS_PSRAM)
#include <esp_heap_caps.h>
#endif

namespace freeink {
namespace {
// UC8179 command set (UC8179 datasheet + OEM UC8179_800x480 stream, via Ghidra).
constexpr uint8_t CMD_PANEL_SETTING = 0x00;       // PSR
constexpr uint8_t CMD_POWER_OFF = 0x02;           // POF
constexpr uint8_t CMD_PFS = 0x03;                 // PFS (power-off sequence)
constexpr uint8_t CMD_POWER_ON = 0x04;            // PON
constexpr uint8_t CMD_BOOSTER_SOFT_START = 0x06;  // BTST
constexpr uint8_t CMD_DEEP_SLEEP = 0x07;          // DSLP (check code 0xA5)
constexpr uint8_t CMD_DTM1 = 0x10;                // OLD plane in KW mode
constexpr uint8_t CMD_DTM2 = 0x13;                // NEW plane in KW mode
constexpr uint8_t CMD_DISPLAY_REFRESH = 0x12;     // DRF
constexpr uint8_t CMD_PLL_CONTROL = 0x30;         // PLL
constexpr uint8_t CMD_PARTIAL_WINDOW = 0x90;      // PTL
constexpr uint8_t CMD_PARTIAL_IN = 0x91;          // PTIN (partial refresh in)
constexpr uint8_t CMD_PARTIAL_OUT = 0x92;         // PTOUT (partial refresh out)
constexpr uint8_t CMD_VCOM_DATA_INTERVAL = 0x50;  // CDI
constexpr uint8_t CMD_RESOLUTION = 0x61;          // TRES
constexpr uint8_t CMD_GATE_SOURCE_START = 0x65;   // GSST (4 data bytes)
constexpr uint8_t CMD_CCSET = 0xE0;               // CCSET (cascade/output enable)
constexpr uint8_t CMD_GATE_SCAN = 0xE1;           // gate-scan selection
constexpr uint8_t CMD_POWER_SAVE = 0xE3;          // PWS (VCOM/source line periods)
constexpr uint8_t CMD_TSSET = 0xE5;
constexpr uint8_t CMD_VCOM_DC = 0x82;              // VDCS
constexpr uint8_t VCOM_FALLBACK = 0x14;             // stock 26120701, written at power-on

constexpr uint8_t CDI_INTERVAL = 0x07;  // CDI byte1, constant
constexpr uint8_t PLL_40_HZ = 0x05;
constexpr uint8_t PLL_50_HZ = 0x06;

// B/W-dependent grayscale (AA) waveform LUTs — stock's REAL grayscale set (the
// short 2-frame LUTs FUN_4214ebd0 actually uploads @app1 DROM 0x3c5d8994..),
// uploaded in custom-LUT mode (PSR REG=1). Unlike the full-gray packet, here
// the register command is sent SEPARATELY — blob byte0 is DATA, not the cmd.
// Each LUT is 42 (0x2A) data bytes; only the first ~12 are non-zero. Level
// select by (old=0x10/LSB, new=0x13/MSB): (0,0)=LUTKK black, (0,1)=LUTKW,
// (1,0)=LUTWK, (1,1)=LUTWW white. This is the byte-exact stock set;
// CrossPoint's overlay-mask representation is converted to these absolute
// selectors before upload rather than modifying the waveform.
constexpr uint8_t GRAY_LUT_LEN = 42;  // 0x2A data bytes, command sent separately
struct GrayLut {
  uint8_t cmd;
  uint8_t data[GRAY_LUT_LEN];
};
const GrayLut kGrayLuts[5] = {
    {0x20, {0x00, 0x02, 0x02, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01}},  // LUTC / VCOM
    {0x21, {0x08, 0x02, 0x02, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01}},  // LUTWW (white)
    {0x22, {0x20, 0x02, 0x02, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01}},  // LUTKW
    {0x23, {0x20, 0x02, 0x02, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01}},  // LUTWK
    {0x24, {0x00, 0x02, 0x02, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01}},  // LUTKK (black)
};

// Separate dark gray from light gray for both text and image grayscale.
// UC8179 datasheet R23h: each group is [rail selectors, four frame counts,
// repeat count]. Shorten the VDL phase from two frames to one, moving that
// frame to the following GND phase so the group remains six frames long.
// Other rails, groups, and the light-gray/VCOM/black/white tables stay stock.
constexpr uint8_t kDarkGrayLut[GRAY_LUT_LEN] = {0x20, 0x02, 0x01, 0x02, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01};

// One-pass text waveforms of stock firmware 26120701 (its shared profiles,
// converted to UC8179 rows). Every row shares the VCOM row's timing: two
// groups of (level byte, 4 frame counts, repeat). Level bits per phase:
// 01 = VDH (black), 10 = VDL (white), 00 = idle. Rows, in register order
// 0x21..0x24, are the codes white (11), hold (10), gray (01), black (00).
struct TextWaveform {
  uint8_t timing[12];
  uint8_t level[4][2];
};
// Normal page, 19 frames: white W18, hold idle, gray B6 W2, black B18.
constexpr TextWaveform kTextNormal = {{0x00, 0x06, 0x02, 0x06, 0x04, 0x01, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01},
                                      {{0xAA, 0x00}, {0x00, 0x00}, {0x60, 0x00}, {0x55, 0x00}}};
// First page after a full GC, 21 frames: gray B6 W3.
constexpr TextWaveform kTextFirst = {{0x00, 0x06, 0x03, 0x06, 0x04, 0x01, 0x00, 0x02, 0x00, 0x00, 0x00, 0x01},
                                     {{0xAA, 0x00}, {0x00, 0x00}, {0x60, 0x00}, {0x55, 0x00}}};
// Every fourth page and the page after a clean pass, 20 frames: held white
// gets two white frames.
constexpr TextWaveform kTextPeriodic = {{0x00, 0x06, 0x02, 0x06, 0x04, 0x01, 0x00, 0x02, 0x00, 0x00, 0x00, 0x01},
                                        {{0xAA, 0x00}, {0x20, 0x00}, {0x60, 0x00}, {0x55, 0x00}}};
// Clean pass, 38 frames, in place of a full GC inside the reader: white goes
// B18 then W18, black W18 then B18, gray and hold B18 then a short swing.
constexpr TextWaveform kTextClean = {{0x00, 0x06, 0x02, 0x06, 0x04, 0x01, 0x00, 0x06, 0x02, 0x06, 0x02, 0x01},
                                     {{0x55, 0xAA}, {0x55, 0x12}, {0x55, 0x12}, {0xAA, 0x55}}};


#if FREEINK_DEVICE_X4PRO
// Let new strokes start one frame before erasing the previous page.
// Gray B5 W1 limits the transient dark edge. White and black still get
// 18 drive frames each, and gray's net dose remains +4 in 19 frames.
constexpr TextWaveform kProNormal = {{0x00, 0x01, 0x04, 0x01, 0x0C, 0x01, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01},
                                     {{0x2A, 0x80}, {0x00, 0x00}, {0x58, 0x00}, {0x55, 0x00}}};
// Same shift on periodic turns. Held white still gets W2 at frames 7-8.
constexpr TextWaveform kProPeriodic = {{0x00, 0x01, 0x04, 0x01, 0x02, 0x01, 0x00, 0x0A, 0x01, 0x01, 0x00, 0x01},
                                       {{0x2A, 0xA0}, {0x02, 0x00}, {0x58, 0x00}, {0x55, 0x40}}};
#endif

// OEM XTF_PRE_BW_MID conditioning waveform. Each row is command-prefixed:
// byte 0 selects LUT register 0x20..0x24 and the remaining 42 bytes are data.
// It runs over equal B/W planes immediately before the short AA waveform so
// gray and white particle states do not relax after the page stops updating.
const uint8_t kGrayPreBwMid[5][43] = {
    {0x20, 0x00, 0x06, 0x01, 0x06, 0x06, 0x01, 0x00, 0x02, 0x04, 0x00, 0x00, 0x01},
    {0x21, 0x20, 0x06, 0x01, 0x06, 0x06, 0x01, 0x00, 0x02, 0x04, 0x00, 0x00, 0x01},
    {0x22, 0xAA, 0x06, 0x01, 0x06, 0x06, 0x01, 0xA0, 0x02, 0x04, 0x00, 0x00, 0x01},
    {0x23, 0x55, 0x06, 0x01, 0x06, 0x06, 0x01, 0x50, 0x02, 0x04, 0x00, 0x00, 0x01},
    {0x24, 0x00, 0x06, 0x01, 0x06, 0x06, 0x01, 0x10, 0x02, 0x04, 0x00, 0x00, 0x01},
};
}  // namespace

const Uc8179Config& uc8179DefaultConfig() {
  static const Uc8179Config cfg = {
      0x3F,                      // psr0: 0x3B + SHL for FreeInk's framebuffer orientation;
                                 // refresh re-asserts psr0 & 0xDF = 0x1F (OTP + SHL)
      0x0A,                      // psr1
      0x20,                      // pfs (0x03 power-off sequence)
      {0x25, 0x25, 0x3C, 0x25},  // btst (0x06 booster soft-start)
      0x02,                      // gateScan (0xE1)
      0x02,                      // ccset (0xE0)
      0x1E,                      // tsset (0xE5) full refresh (forced-temperature value)
      0x5A,                      // tssetFast (0xE5) fast refresh — REQUIRED: this is the
                                 // frame-rate lever that makes the partial shorter (per RE)
      0x29,                      // cdiActive (0x50, during refresh)
      0xA9,                      // cdiIdle (0x50, restored after)
      600,                       // tresHeight — panel addressed 800x600 (480 visible)
      0x22,                      // powerSave (0xE3): VCOM 2 lines, source 2 * 660 ns
  };
  return cfg;
}

// Visible geometry comes from the active BoardProfile (X4 / X4 Pro, 800x480).
Uc8179Driver::Uc8179Driver(const Uc8179Config& cfg)
    : _cfg(cfg),
      _w(BoardConfig::ACTIVE.displayWidth),
      _h(BoardConfig::ACTIVE.displayHeight),
      _wb(BoardConfig::ACTIVE.displayWidth / 8),
      _tresH(cfg.tresHeight),
      _bufferSize(static_cast<uint32_t>(BoardConfig::ACTIVE.displayWidth / 8) * BoardConfig::ACTIVE.displayHeight) {}

uint32_t Uc8179Driver::spiHz() const {
  // UC8179 serial write timing is rated to 20 MHz, same as the rest of the family.
  return BoardConfig::ACTIVE.displaySpiHz != 0 ? BoardConfig::ACTIVE.displaySpiHz : 16000000;
}

PanelGeometry Uc8179Driver::geometry() const { return {_w, _h, _wb, _bufferSize}; }

// The OEM init (FUN_4214dff8): PSR, TRES (800x600), GSST, PFS, BTST, E1. No plane
// fill, no CDI/VCOM here — those are (re)asserted per refresh. OTP waveforms
// (PSR REG bit cleared at refresh), so no LUT upload.
void Uc8179Driver::initController(EpdBus& bus) {
  bus.cmd(CMD_PANEL_SETTING);
  bus.data(_cfg.psr0);
  bus.data(psr1());

  // TRES: HRES (16-bit BE) then VRES (16-bit BE). Width from the visible geometry
  // (800 -> 0x03,0x20), height is the addressed gate count (600 -> 0x02,0x58).
  bus.cmd(CMD_RESOLUTION);
  bus.data(static_cast<uint8_t>((_w >> 8) & 0xFF));
  bus.data(static_cast<uint8_t>(_w & 0xFF));
  bus.data(static_cast<uint8_t>((_tresH >> 8) & 0xFF));
  bus.data(static_cast<uint8_t>(_tresH & 0xFF));

  // GSST is a 4-byte register (S_START, banks, G_START x2); the vendor reference
  // writes all four zero bytes.
  bus.cmd(CMD_GATE_SOURCE_START);
  bus.data(0x00);
  bus.data(0x00);
  bus.data(0x00);
  bus.data(0x00);

  bus.cmd(CMD_PFS);
  bus.data(pfs());
  if (_s3Stock) {
    bus.cmd(CMD_PLL_CONTROL);
    bus.data(PLL_50_HZ);
  }

  bus.cmd(CMD_BOOSTER_SOFT_START);
  bus.data(_cfg.btst[0]);
  bus.data(_cfg.btst[1]);
  bus.data(_cfg.btst[2]);
  bus.data(_cfg.btst[3]);

  bus.cmd(CMD_GATE_SCAN);
  bus.data(_cfg.gateScan);

  // GxEPD2 added this UC8179 setting specifically for dithered-bitmap
  // stability. Keep it configurable because the X4 Pro uses different glass
  // and a 600-gate scan; zero lets a board preserve its OTP/default behavior.
  if (_cfg.powerSave != 0) {
    bus.cmd(CMD_POWER_SAVE);
    bus.data(_cfg.powerSave);
  }

  _isScreenOn = false;
  _directGrayConfigured = false;
  _vcomDefault = false;
  _grayRefreshedOnce = false;
  _bwPlanesSynced = false;
  _textAaRestoreOwed = false;
  _grayBaseValid = false;
  _absoluteGrayPlanes = false;
}

void Uc8179Driver::configureDirectGrayscale(EpdBus& bus) {
  if (_directGrayConfigured) return;
  if (_isScreenOn) {
    bus.cmd(CMD_POWER_OFF);
    bus.waitBusy(" 8179_direct_setup_POF");
  }
  bus.reset(50);
  initController(bus);
  // OEM gray_full packet loader (FUN_4214d79c), with the panel's PSR/SHL.
  const auto* config = kUc8179DirectGrayConfig;
  bus.cmd(0x52);
  bus.data(static_cast<uint8_t>((config[0] & 8) | (config[1] >> 6)));
  bus.cmd(0x30);
  bus.data(static_cast<uint8_t>(config[0] >> 4));
  bus.cmd(0x01);
  bus.data(0x17);
  bus.data(static_cast<uint8_t>(config[0] & 7));
  bus.data(static_cast<uint8_t>(config[1] & 0x3F));
  bus.data(static_cast<uint8_t>(config[2] & 0x3F));
  bus.data(static_cast<uint8_t>(config[3] & 0x3F));
  bus.cmd(0x2A);
  bus.data(static_cast<uint8_t>(config[2] & 0xC0));
  bus.data(config[4]);
  bus.cmd(CMD_VCOM_DC);
  bus.data(config[5]);
  _vcomDefault = false;  // the next powerOn() restores the default
  bus.cmdData2(CMD_VCOM_DATA_INTERVAL, _cfg.cdiActive, CDI_INTERVAL);
  _directGrayConfigured = true;
}

void Uc8179Driver::restoreBwConfiguration(EpdBus& bus) {
  if (!_directGrayConfigured) return;
  if (_isScreenOn) {
    bus.cmd(CMD_POWER_OFF);
    bus.waitBusy(" 8179_direct_exit_POF");
  }
  // Reset the full-gray power/PLL registers before the OTP or overlay path.
  bus.reset(50);
  initController(bus);
  _directGrayConfigured = false;
  _needFullClear = true;
  _oldPlaneValid = false;
  _redriveAfterGray = false;
}

void Uc8179Driver::powerOn(EpdBus& bus, const char* tag) {
  if (!_isScreenOn) {
    bus.cmd(CMD_POWER_ON);
    bus.waitBusy(tag);
    _isScreenOn = true;
    _vcomDefault = false;
  }
  if (_s3Stock && !_vcomDefault) {
    bus.cmd(CMD_VCOM_DC);
    bus.data(_vcomDc);
    _vcomDefault = true;
  }
}

void Uc8179Driver::begin(EpdBus& bus) {
  _s3Stock = BoardConfig::ACTIVE.board == BoardConfig::Board::XteinkX4Pro || BoardConfig::isX4Classic();
  _textAa.allocate(_s3Stock, _wb, _h);
  _textPolicy.reset();
  _directGrayConfigured = false;
  _directGrayPass = false;
  _directGrayPlanes = 0;
  _needFullClear = true;
  _oldPlaneValid = false;
  _redriveAfterGray = false;
#if defined(BOARD_HAS_PSRAM)
  if (_grayBase == nullptr) {
    _grayBase = static_cast<uint8_t*>(heap_caps_malloc(_bufferSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  }
#endif
  bus.reset(50);
  initController(bus);
  // Panels differ: the median of the recorded readings (refreshVcom), stock
  // 0x14 until three exist. Wake never measures: it takes about 9 s.
  _vcomDc = _s3Stock ? ucVcomFromHistory(VCOM_FALLBACK) : VCOM_FALLBACK;
}

void Uc8179Driver::restoreTextAaBaseline(EpdBus& bus, bool needOldPlane) {
  if (!_textAaRestoreOwed) return;
  _textAaRestoreOwed = false;
  // Full, Half, Direct and a pending full clear rewrite DTM1 themselves.
  if (!needOldPlane || _needFullClear) return;
  // Only DTM1 is read: every refresh path rewrites DTM2 before activation.
  // Ink is the complement of the shown page.
  bus.waitBusy(" 8179 text restore");
  streamPlane(bus, CMD_DTM1, _textAa.ink(), /*invert=*/true);
  _oldPlaneValid = true;
}

void Uc8179Driver::display(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, RefreshMode mode, bool turnOff) {
  // Leaving the reader: the first fast B/W screen after a text AA page runs one
  // clean (Half) refresh, which clears the page's ghost from the new screen.
  if (mode == RefreshMode::Fast && _textAaRestoreOwed && !_readerRefresh) mode = RefreshMode::Half;
  restoreTextAaBaseline(bus, mode == RefreshMode::Fast);
  // CrossPoint's whole-plane text-AA path calls ordinary displayBuffer(FAST)
  // for its B/W base. After an AA page, route that base through stock's
  // non-flashing previous->current transition; promoting it to GC fixed the
  // charge but caused a full flash on every page.
  if (mode == RefreshMode::Fast && _redriveAfterGray && _grayRefreshedOnce && _oldPlaneValid && !_needFullClear) {
    transitionGrayscaleBase(bus, fb, turnOff);
    return;
  }
  displayStart(bus, fb, prev, mode, turnOff);
  displayFinish(bus, fb);
}

void Uc8179Driver::transitionGrayscaleBase(EpdBus& bus, const uint8_t* fb, bool turnOff) {
  if (!fb) return;
  const bool pending = transitionGrayscaleBaseStart(bus, fb);
  transitionGrayscaleBaseFinish(bus, fb, turnOff, pending);
}

bool Uc8179Driver::transitionGrayscaleBaseStart(EpdBus& bus, const uint8_t* fb) {
  _textAa.invalidate();
  _grayBaseValid = false;
  _absoluteGrayPlanes = false;
  if (_grayBase != nullptr) {
    memcpy(_grayBase, fb, _bufferSize);
    _grayBaseValid = true;
  }

  bus.waitBusy(" 8179_gray_base_ready");
  // DTM1 retains the preceding page's clean B/W base; DTM2 receives the new
  // base. XTF_PRE_BW_MID drives that real transition without the OTP GC flash.
  streamPlane(bus, CMD_DTM2, fb);
  _bwPlanesSynced = false;
  return startGrayscalePrecondition(bus);
}

void Uc8179Driver::transitionGrayscaleBaseFinish(EpdBus& bus, const uint8_t* fb, bool turnOff, bool pending) {
  if (pending) finishGrayscalePrecondition(bus);

  // Keep the generic B/W baseline coherent in case no AA pass follows (Home or
  // a menu). An AA upload may immediately overwrite these planes; its cached
  // B/W snapshot above remains intact.
  streamPlane(bus, CMD_DTM1, fb);
  _oldPlaneValid = true;
  _bwPlanesSynced = true;
  _redriveAfterGray = false;
  _needFullClear = false;

  if (turnOff && _isScreenOn) {
    bus.cmd(CMD_POWER_OFF);
    bus.waitBusy(" 8179_gray_base_POF");
    _isScreenOn = false;
  }
}

void Uc8179Driver::displayGrayscaleBase(EpdBus& bus, const uint8_t* fb, RefreshMode fallback, bool turnOff) {
  if (!fb) return;
  restoreTextAaBaseline(bus, fallback == RefreshMode::Fast);

  // Factory.bin's first gray_aa call paints its B/W base normally. Later calls
  // do NOT paint the new base and then condition two equal planes: they load the
  // retained previous base into DTM1, the new base into DTM2, and use
  // XTF_PRE_BW_MID as the page transition itself. Our former extra equal-plane
  // pass caused the visible gray muddling seen in hardware testing and did not
  // discharge the AA residue left by the preceding page.
  // Explicit Full/Half requests must remain real B/W clearing activations.
  // Only Fast may be replaced by the differential stock AA transition.
  if (fallback != RefreshMode::Fast || !_grayRefreshedOnce || !_oldPlaneValid || _needFullClear) {
    display(bus, fb, nullptr, fallback, turnOff);
    return;
  }

  transitionGrayscaleBase(bus, fb, turnOff);
}

bool Uc8179Driver::displayGrayscaleBaseStart(EpdBus& bus, const uint8_t* fb, RefreshMode fallback, bool turnOff) {
  if (!fb) return false;
  restoreTextAaBaseline(bus, fallback == RefreshMode::Fast);
  _absoluteInput = false;
  _directGrayPass = false;
  _directGrayPlanes = 0;
  if (fallback != RefreshMode::Fast || !_grayRefreshedOnce || !_oldPlaneValid || _needFullClear)
    return displayStart(bus, fb, nullptr, fallback, turnOff);
  _pendingGrayPre = transitionGrayscaleBaseStart(bus, fb);
  _pendingGrayBase = true;
  _pendingTurnOff = turnOff;
  _pendingRefresh = true;
  return true;
}

// Stream a framebuffer into RAM plane `ramCmd`, mirrored vertically via row
// reversal. SHL in PSR handles the horizontal panel direction for FreeInk's
// framebuffer convention. White padding fills the non-visible gates.
void Uc8179Driver::streamPlane(EpdBus& bus, uint8_t ramCmd, const uint8_t* fb, bool invert) {
  uint8_t row[128];
  const uint16_t wb = _wb <= sizeof(row) ? _wb : sizeof(row);
  bus.cmd(ramCmd);
  auto txn = bus.beginTxn();
  for (int y = static_cast<int>(_h) - 1; y >= 0; y--) {
    const uint8_t* src = fb + static_cast<uint32_t>(y) * _wb;
    if (invert) {
      for (uint16_t offset = 0; offset < _wb;) {
        const uint16_t n = static_cast<uint16_t>(_wb - offset) < sizeof(row) ? static_cast<uint16_t>(_wb - offset)
                                                                             : static_cast<uint16_t>(sizeof(row));
        for (uint16_t x = 0; x < n; x++) row[x] = static_cast<uint8_t>(~src[offset + x]);
        txn.writeBytes(row, n);
        offset = static_cast<uint16_t>(offset + n);
      }
    } else {
      txn.writeBytes(src, _wb);
    }
  }
  // Keep padding in the same burst as the visible plane. Opening a separate
  // SPI transaction for each of the 120 padding rows adds avoidable overhead.
  memset(row, 0xFF, wb);
  for (uint16_t y = _h; y < _tresH; y++) txn.writeBytes(row, wb);
}

void Uc8179Driver::streamPlaneXor(EpdBus& bus, uint8_t ramCmd, const uint8_t* lhs, const uint8_t* rhs) {
  uint8_t row[128];
  const uint16_t wb = _wb <= sizeof(row) ? _wb : sizeof(row);
  bus.cmd(ramCmd);
  auto txn = bus.beginTxn();
  for (int y = static_cast<int>(_h) - 1; y >= 0; y--) {
    const uint32_t offset = static_cast<uint32_t>(y) * _wb;
    for (uint16_t x = 0; x < wb; x++) row[x] = static_cast<uint8_t>(lhs[offset + x] ^ rhs[offset + x]);
    txn.writeBytes(row, wb);
  }
  memset(row, 0xFF, wb);
  for (uint16_t y = _h; y < _tresH; y++) txn.writeBytes(row, wb);
}

void Uc8179Driver::displayWindow(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, uint16_t, uint16_t, uint16_t,
                                 uint16_t, bool turnOff) {
  // Keep the normal cleanup for the first B/W frame after gray or text AA.
  if (!_s3Stock || _redriveAfterGray || _textAaRestoreOwed) {
    display(bus, fb, prev, RefreshMode::Fast, turnOff);
    return;
  }
  startBw(bus, fb, RefreshMode::Fast, turnOff, true);
  displayFinish(bus, fb);
}

bool Uc8179Driver::displayStart(EpdBus& bus, const uint8_t* fb, const uint8_t*, RefreshMode mode, bool turnOff) {
  return startBw(bus, fb, mode, turnOff, false);
}

bool Uc8179Driver::startBw(EpdBus& bus, const uint8_t* fb, RefreshMode mode, bool turnOff, bool window) {
  // Leaving the reader: the first fast B/W screen after a text AA page runs one
  // clean (Half) refresh, which clears the page's ghost from the new screen.
  if (mode == RefreshMode::Fast && _textAaRestoreOwed && !_readerRefresh) mode = RefreshMode::Half;
  restoreTextAaBaseline(bus, mode == RefreshMode::Fast);
  _textAa.invalidate();
  restoreBwConfiguration(bus);
  _absoluteInput = false;
  _directGrayPass = false;
  _directGrayPlanes = 0;
  _bwPlanesSynced = false;
  _absoluteGrayPlanes = false;
  _grayBaseValid = false;
  // Stock derives its B/W base from absolute gray planes (plane0 & plane1).
  // CrossPoint instead displays that B/W base first and then reuses its single
  // framebuffer for transition masks. Preserve the base before returning from
  // this potentially asynchronous entry point so the masks can be converted to
  // stock's absolute selector encoding later.
  if (_grayBase != nullptr && fb != nullptr) {
    memcpy(_grayBase, fb, _bufferSize);
    _grayBaseValid = true;
  }
  // As on stock firmware 26120902, the old plane (DTM1) always matches what
  // the panel shows: the previous frame for a Fast partial (synced in
  // displayFinish), white for a Half or Full. In KW mode the (old, new) pair
  // selects the waveform per pixel, so an old plane that claims a transition
  // the pixel does not make drives it again in the same direction. On the
  // UC8279 sibling that left black pixels lighter in the grays of the next
  // four-gray image. Post-AA Fast paints are intercepted by display() and use
  // stock's non-flashing XTF_PRE_BW_MID transition instead.
  const bool fast = (mode == RefreshMode::Fast) && !_needFullClear && _oldPlaneValid;

  // NEW plane (0x13) = new frame.
  streamPlane(bus, CMD_DTM2, fb);
  if (!fast) bus.fillPlane(CMD_DTM1, 0xFF, _tresH, _wb);
  // A completed ordinary refresh supersedes any pending post-AA transition.
  _redriveAfterGray = false;

  startBwRefresh(bus, fast, window);
  _pendingPartial = fast;
  _pendingTurnOff = turnOff;
  _pendingRefresh = true;
  return true;
}

void Uc8179Driver::startBwRefresh(EpdBus& bus, bool fast, bool window) {
  // --- Refresh setup (exact OEM order) -----------------------------------------
  bus.cmd(CMD_VCOM_DATA_INTERVAL);
  bus.data(_cfg.cdiActive);  // 0x29
  bus.data(CDI_INTERVAL);
  bus.cmd(CMD_CCSET);
  bus.data(_cfg.ccset);  // 0x02
  bus.cmd(CMD_TSSET);
  bus.data(fast ? _cfg.tssetFast : _cfg.tsset);  // fast 0x5A (frame lever) / full 0x1E
  // Stock's reader page turn runs its transition tables with a no-drive table
  // for held black pixels (firmware 26120902, 0x3c47d3c3), not the OTP DU.
  const bool turnTables = fast && (_readerRefresh || window) && _s3Stock;
  bus.cmd(CMD_PANEL_SETTING);
  // REG set runs the uploaded tables, REG cleared the OTP waveform.
  bus.data(turnTables ? _cfg.psr0 : static_cast<uint8_t>(_cfg.psr0 & 0xDF));
  bus.data(psr1());
  if (fast) {
    // Fast-only: PFS/gate-scan re-assert. Full omits these; without them the OTP
    // waveform runs at the full frame count (same duration + garbled).
    bus.cmd(CMD_PFS);
    bus.data(pfs());
    bus.cmd(CMD_GATE_SCAN);
    bus.data(_cfg.gateScan);  // 0xE1 <- 0x02
  }
  if (turnTables) {
    // Progress scans the full panel. Hold unchanged white as well as black.
    const uint8_t held[42] = {0x00, 0x0A, 0x00, 0x00, 0x00, 0x01};
    for (uint8_t t = 0; t < 4; ++t) {
      bus.cmd(kGrayPreBwMid[t][0]);
      bus.data(window && t == 1 ? held : &kGrayPreBwMid[t][1], sizeof(held));
    }
    bus.cmd(0x24);
    bus.data(held, sizeof(held));
  }

  powerOn(bus, " 8179_PON");
  PanelRefreshState::restoreUc8279VcomIfNeeded(
      bus, _s3Stock, CMD_VCOM_DC, _vcomDc, _vcomDefault,
      PanelRefreshState::planAutoRefresh(false, PanelRefreshState::kPanelUc8279));

  if (fast) bus.cmd(CMD_PARTIAL_IN);  // PTIN — whole-panel partial (no 0x90 window)
  bus.cmd(CMD_DISPLAY_REFRESH);
  // Confirm the waveform started (BUSY dropped) before returning, so
  // displayFinish() only rides out the completion edge.
  {
    const int8_t busyPin = bus.pins().busy;
    const unsigned long t0 = millis();
    while (digitalRead(busyPin) == HIGH && millis() - t0 < 50) delay(1);
  }
}

void Uc8179Driver::displayFinish(EpdBus& bus, const uint8_t* fb) {
  finishTextPage(bus);
  if (!_pendingRefresh) return;
  _pendingRefresh = false;
  if (_pendingGrayBase) {
    _pendingGrayBase = false;
    transitionGrayscaleBaseFinish(bus, fb, _pendingTurnOff, _pendingGrayPre);
    _pendingGrayPre = false;
    return;
  }

  bus.waitRefreshComplete(" 8179_DRF");
  if (_pendingPartial) bus.cmd(CMD_PARTIAL_OUT);  // PTOUT closes the partial window
  // Restore the idle CDI (border) after the refresh, as the OEM does.
  bus.cmd(CMD_VCOM_DATA_INTERVAL);
  bus.data(_cfg.cdiIdle);  // 0xA9
  bus.data(CDI_INTERVAL);

  // Sync the OLD plane (0x10) with the just-displayed frame so the NEXT partial
  // diffs against it (KW clears erased pixels -> no ghosting). This is the piece
  // that makes fast page turns clean.
  streamPlane(bus, CMD_DTM1, fb);
  _oldPlaneValid = true;
  _bwPlanesSynced = true;
  _needFullClear = false;

  if (_pendingTurnOff) {
    bus.cmd(CMD_POWER_OFF);
    bus.waitBusy(" 8179_POF");
    _isScreenOn = false;
  }
}

void Uc8179Driver::requestResync(uint8_t settlePasses) {
  _textAa.invalidate();
  _textAaRestoreOwed = false;
  _absoluteInput = false;
  _directGrayPass = false;
  _directGrayPlanes = 0;
  (void)settlePasses;
  _needFullClear = true;  // next refresh does a full flash to clear ghosting
}

void Uc8179Driver::skipInitialResync() { _needFullClear = false; }

void Uc8179Driver::deepSleep(EpdBus& bus) {
  _textAa.invalidate();
  _textAaRestoreOwed = false;
  _absoluteInput = false;
  _directGrayPass = false;
  _directGrayPlanes = 0;
  _absoluteGrayPlanes = false;
  const bool hasBaseline = _grayBase != nullptr && _grayBaseValid;
  _grayBaseValid = false;
  PanelRefreshState::runUc8279DeepSleep(
      bus, _isScreenOn, hasBaseline,
      PanelRefreshState::planDeepSleepSequence(PanelKind::Uc8179),
      [&]() {
        streamPlane(bus, CMD_DTM1, _grayBase);
        streamPlane(bus, CMD_DTM2, _grayBase);
      },
      CMD_POWER_OFF, CMD_DEEP_SLEEP, [](uint16_t ms) { delay(ms); });
}

// --- 4-level grayscale (anti-aliasing) --------------------------------------
// Load the two bitplanes (oriented + padded like the B/W path) into controller
// RAM; displayGray() then runs the custom-LUT grayscale waveform. CrossPoint's
// masks are converted below to Factory.bin's absolute plane0/plane1 encoding;
// the resulting (DTM1,DTM2) pair selects the WW/BW/WB/BB LUT per pixel.
void Uc8179Driver::runGrayscalePrecondition(EpdBus& bus) {
  if (startGrayscalePrecondition(bus)) finishGrayscalePrecondition(bus);
}

bool Uc8179Driver::startGrayscalePrecondition(EpdBus& bus) {
  // Factory.bin skips XTF_PRE_BW_MID for its first AA page. Callers must have
  // retained the previous B/W base in DTM1 and loaded the new base into DTM2.
  if (!_oldPlaneValid || !_grayRefreshedOnce) return false;

  bus.waitBusy(" 8179_gray_pre_ready");
  bus.cmd(CMD_PARTIAL_IN);
  const uint16_t xEnd = static_cast<uint16_t>(_w - 1);
  const uint16_t yEnd = static_cast<uint16_t>(_h - 1);
  const uint8_t fullWindow[9] = {0x00, 0x00, static_cast<uint8_t>(xEnd >> 8), static_cast<uint8_t>(xEnd | 0x07),
                                 0x00, 0x00, static_cast<uint8_t>(yEnd >> 8), static_cast<uint8_t>(yEnd),
                                 0x01};
  bus.cmdData(CMD_PARTIAL_WINDOW, fullWindow, sizeof(fullWindow));
  bus.cmd(CMD_PANEL_SETTING);
  bus.data(_cfg.psr0);  // REG=1: run the external XTF_PRE_BW_MID tables
  bus.data(psr1());
  bus.cmd(CMD_PFS);
  bus.data(pfs());
  bus.cmd(CMD_GATE_SCAN);
  bus.data(_cfg.gateScan);
  bus.cmd(CMD_VCOM_DATA_INTERVAL);
  bus.data(_cfg.cdiActive);  // Factory.bin FUN_4214eab4 uses 0x29 for every pre-pass
  bus.data(CDI_INTERVAL);
  bus.cmd(CMD_CCSET);
  bus.data(_cfg.ccset);
  bus.cmd(CMD_TSSET);
  bus.data(_cfg.tssetFast);
  for (const auto& l : kGrayPreBwMid) {
    bus.cmd(l[0]);
    bus.data(&l[1], GRAY_LUT_LEN);
  }

  powerOn(bus, " 8179_gray_pre_PON");
  bus.cmd(CMD_DISPLAY_REFRESH);
  return true;
}

void Uc8179Driver::finishGrayscalePrecondition(EpdBus& bus) {
  bus.waitRefreshComplete(" 8179_gray_pre_DRF");
  bus.cmd(CMD_PARTIAL_OUT);
  bus.cmd(CMD_VCOM_DATA_INTERVAL);
  bus.data(_cfg.cdiIdle);
  bus.data(CDI_INTERVAL);
}

void Uc8179Driver::preconditionGrayscale(EpdBus& bus, uint16_t x, uint16_t y, uint16_t w, uint16_t h) {
  // Intentionally no extra pass. The correct stock transition has to run while
  // DTM1 still contains the previous page and is therefore performed by
  // displayGrayscaleBase(). After a normal B/W activation both planes are the
  // current page; conditioning that equal pair only adds visible gray muddling.
  (void)bus;
  (void)x;
  (void)y;
  (void)w;
  (void)h;
}

void Uc8179Driver::beginGrayscale(EpdBus& bus, const uint8_t* fb, GrayscaleMode mode, RefreshMode fallback,
                                  bool turnOff) {
  if (mode == GrayscaleMode::Overlay && _readerRefresh && _textAa.ready()) {
    restoreBwConfiguration(bus);
    _directGrayPass = false;
    _directGrayPlanes = 0;
    if (fallback != RefreshMode::Fast || _needFullClear) {
      // Stock runs a full refresh asked for inside the reader as the clean
      // text pass, which needs the shown page; otherwise it is an OTP GC.
      if (!_needFullClear && _textAa.onPanel()) {
        _textPolicy.requestClean();
      } else {
        display(bus, fb, nullptr, fallback, false);
        _textPolicy.gcDone();
      }
    }
    _absoluteInput = false;
    _textAa.begin(fb);
    return;
  }
  // Read ink before invalidate(); Direct writes both planes itself.
  restoreTextAaBaseline(bus, mode != GrayscaleMode::Direct && fallback == RefreshMode::Fast);
  _textAa.invalidate();
  if (mode == GrayscaleMode::Direct) {
    configureDirectGrayscale(bus);
    _absoluteInput = true;
    _directGrayPass = true;
    // Map canonical VCOM/black/light/dark/white rows to absolute selectors.
    static constexpr uint8_t rows[5] = {0, 4, 2, 3, 1};
    for (uint8_t t = 0; t < 5; ++t) {
      bus.cmd(0x20 + t);
      const auto* source = kUltraChipDirectGray[rows[t]];
      bus.data(source, GRAY_LUT_LEN);
    }
    _directGrayPlanes = 0;
    _grayBaseValid = false;
    _absoluteGrayPlanes = false;
    _oldPlaneValid = false;
    _bwPlanesSynced = false;
    _needFullClear = true;
    _redriveAfterGray = false;
    return;
  }
  _absoluteInput = false;
  _directGrayPass = false;
  _directGrayPlanes = 0;
  displayGrayscaleBase(bus, fb, fallback, turnOff);
  _absoluteInput = mode == GrayscaleMode::Absolute;
}

void Uc8179Driver::copyGrayscaleLsb(EpdBus& bus, const uint8_t* lsb) {
  if (_textAa.active()) { _textAa.stage(0, lsb, 0, _h); return; }
  if (!lsb) return;
  if (_absoluteInput) {
    bus.waitBusy(" absolute plane");
    streamPlane(bus, CMD_DTM1, lsb, false);
    if (_directGrayPass) _directGrayPlanes |= 1;
    _bwPlanesSynced = false;
    return;
  }
  bus.waitBusy(" 8179_gray_lsb");  // prior base refresh must finish before RAM writes
  _absoluteGrayPlanes = false;
  if (_grayBaseValid) {
    // Factory firmware feeds the AA LUT absolute selectors, written here as
    // (plane0/DTM1, plane1/DTM2):
    //   black=(0,0), dark=(1,0), light=(0,1), white=(1,1).
    // CrossPoint instead supplies (maskLsb, maskMsb):
    //   black/white=(0,0), dark=(1,1), light=(0,1),
    // while its B/W base is 0 for every non-white pixel and 1 for white.
    // Folding the base into its LSB mask produces stock plane0:
    //   plane0 = base | maskLsb.
    for (uint32_t i = 0; i < _bufferSize; i++) {
      _grayBase[i] = static_cast<uint8_t>(_grayBase[i] | lsb[i]);
    }
    streamPlane(bus, CMD_DTM1, _grayBase);
    _absoluteGrayPlanes = true;
  } else {
    streamPlane(bus, CMD_DTM1, lsb);  // compatibility fallback without a base snapshot
  }
  _grayBaseValid = false;  // _grayBase now holds absolute plane0, not the B/W base
  _bwPlanesSynced = false;
}

void Uc8179Driver::copyGrayscaleMsb(EpdBus& bus, const uint8_t* msb) {
  if (_textAa.active()) { _textAa.stage(1, msb, 0, _h); return; }
  if (!msb) return;
  if (_absoluteInput) {
    bus.waitBusy(" absolute plane");
    streamPlane(bus, CMD_DTM2, msb, false);
    if (_directGrayPass) _directGrayPlanes |= 2;
    _bwPlanesSynced = false;
    return;
  }
  bus.waitBusy(" 8179_gray_msb");
  if (_absoluteGrayPlanes) {
    // With plane0=(base|maskLsb), stock plane1 is plane0 XOR maskMsb:
    // black 0^0=0, dark 1^1=0, light 0^1=1, white 1^0=1.
    streamPlaneXor(bus, CMD_DTM2, _grayBase, msb);
    // The stock gray_aa routine restores BOTH controller planes to its B/W base
    // after the gray activation. Recover that base now while plane0 and the MSB
    // mask are still available: base = plane0 & plane1.
    for (uint32_t i = 0; i < _bufferSize; i++) {
      _grayBase[i] = static_cast<uint8_t>(_grayBase[i] & (_grayBase[i] ^ msb[i]));
    }
    _grayBaseValid = true;
  } else {
    streamPlane(bus, CMD_DTM2, msb);  // compatibility fallback
  }
}

void Uc8179Driver::writeGrayscalePlaneStrip(EpdBus& bus, GrayPlane plane, const uint8_t* rows,
                                                   uint16_t yStart, uint16_t numRows) {
  _textAa.stage(plane == GrayPlane::Msb, rows, yStart, numRows);
  if (!_textAa.active() && _textAa.planeComplete(plane == GrayPlane::Msb)) {
    if (plane == GrayPlane::Lsb) copyGrayscaleLsb(bus, _textAa.low());
    else copyGrayscaleMsb(bus, _textAa.high());
  }
}

// One-pass text page as stock firmware 26120701 runs it. Normal pages hold
// unchanged white and black; every fourth page gives held white two frames;
// a full refresh requested inside the reader becomes the DC-balanced clean
// pass; the page after an OTP GC uses the first-page waveform.
void Uc8179Driver::displayTextPage(EpdBus& bus, bool turnOff) {
  using Page = TextPagePolicy::Page;
  const Page page = _textPolicy.next();
  // The UC8179 rows are stock's conversions of these profiles; stock takes
  // the charge doses from the profiles themselves.
  const TextWaveform* waveform = page == Page::Clean      ? &kTextClean
                                 : page == Page::First    ? &kTextFirst
                                 : page == Page::Periodic ? &kTextPeriodic
                                                          : &kTextNormal;
#if FREEINK_DEVICE_X4PRO
  if (BoardConfig::isX4Pro()) {
    if (page == Page::Normal) waveform = &kProNormal;
    if (page == Page::Periodic) waveform = &kProPeriodic;
  }
#endif
  const uint8_t* profile = page == Page::Clean      ? kTextUc8279Clean
                           : page == Page::First    ? kTextUc8279First
                           : page == Page::Periodic ? kTextUc8279Periodic
                                                    : kTextUc8279Normal;
  const uint8_t vcom = TextPagePolicy::defaultVcom(page) ? _vcomDc : TextPagePolicy::textVcom(_vcomDc);
  if (!_textAa.compose(TextPagePolicy::pass(page))) {
    _textAaRestoreOwed = false;
    _textAa.invalidate();
    _needFullClear = true;
    return;
  }
  bus.waitBusy("8179 text ready");
  streamPlane(bus, CMD_DTM1, _textAa.low());
  streamPlane(bus, CMD_DTM2, _textAa.high());
  _textAaRestoreOwed = false;
  bus.cmd(CMD_PANEL_SETTING);
  bus.data(_cfg.psr0);
  bus.data(psr1());
  bus.cmd(CMD_PFS);
  bus.data(pfs());
  bus.cmd(CMD_GATE_SCAN);
  bus.data(2);
  uint8_t row[GRAY_LUT_LEN] = {};
  memcpy(row, waveform->timing, sizeof(waveform->timing));
  bus.cmd(0x20);
  bus.data(row, GRAY_LUT_LEN);
  for (unsigned r = 0; r < 4; ++r) {
    row[0] = waveform->level[r][0];
    row[6] = waveform->level[r][1];
    bus.cmd(static_cast<uint8_t>(0x21 + r));
    bus.data(row, GRAY_LUT_LEN);
  }
  bus.cmd(CMD_VCOM_DATA_INTERVAL);
  bus.data(0x29);
  bus.data(7);
  powerOn(bus, "8179 text power");
  bus.cmd(CMD_VCOM_DC);
  bus.data(vcom);
  _vcomDefault = vcom == _vcomDc;
  bus.cmd(CMD_DISPLAY_REFRESH);
  // Like stock, update the charge history while the waveform runs. Both
  // planes are already in controller RAM; a failed refresh discards it.
  int doses[4];
  textProfileDoses(profile, doses);
  _textAa.finish(doses[0], doses[1], doses[2], doses[3]);
  _textPolicy.shown(page);
  _grayRefreshedOnce = true;
  _needFullClear = false;
  _oldPlaneValid = false;
  _bwPlanesSynced = false;
  _redriveAfterGray = true;
  // Like stock, return while the waveform runs; displayFinish() waits it out.
  // A page that powers the panel off stays blocking.
  _pendingText = true;
  if (turnOff) {
    finishTextPage(bus);
    bus.cmd(CMD_POWER_OFF);
    bus.waitBusy("text AA power off");
    _isScreenOn = false;
  }
}

void Uc8179Driver::finishTextPage(EpdBus& bus) {
  if (!_pendingText) return;
  _pendingText = false;
  bus.waitRefreshComplete("UC8179 one-pass text AA");
  if (bus.isBusy()) {
    _textAa.invalidate();
    _needFullClear = true;
  }
}

void Uc8179Driver::displayGray(EpdBus& bus, const uint8_t* fb, bool turnOff, const unsigned char* lut,
                               bool factoryMode) {
  if (_textAa.active()) {
    displayTextPage(bus, turnOff);
    return;
  }

  // fb = the reader's current frame; used to re-seed the B/W baseline below.
  (void)lut;  // waveform comes from the built-in gray LUT set (kGrayLuts)

  // The base refresh must be fully complete before we upload LUTs / stream — the
  // controller drops LUT/DTM/DRF writes while BUSY.
  if (_directGrayPass) {
    if (_directGrayPlanes != 3) return;
    bus.waitBusy(" 8179_direct_ready");
    if (!_isScreenOn) {
      bus.cmd(CMD_POWER_ON);
      bus.waitBusy(" 8179_direct_PON");
      _isScreenOn = true;
    }
    bus.cmd(CMD_DISPLAY_REFRESH);
    bus.waitBusy(" 8179_DIRECT_GRAY_DRF");
    _directGrayPass = false;
    _directGrayPlanes = 0;
    _absoluteInput = false;
    _needFullClear = true;
    _oldPlaneValid = false;
    _redriveAfterGray = false;
    if (turnOff) {
      bus.cmd(CMD_POWER_OFF);
      bus.waitBusy(" 8179_direct_POF");
      _isScreenOn = false;
    }
    return;
  }
  bus.waitBusy(" 8179_gray_ready");
  _bwPlanesSynced = false;

  // Custom-LUT grayscale uses the stock gray_aa sequence (FUN_4214ec2c),
  // with a separate dark-gray table and FreeInk's SHL bit: PSR 0x3F (REG bit5=1
  // custom LUT; the B/W path masks to 0x1F/OTP) -> upload the 5 short LUTs
  // separately, 42 data bytes each) -> CDI 0x29/07 -> PON -> DRF. Unlike the
  // gray_full path, Factory.bin's gray_aa function sends no POF afterward. It
  // also sends no E0/E5/booster here; those belong to prebw/gray_full.
  bus.cmd(CMD_PANEL_SETTING);
  bus.data(_cfg.psr0);  // 0x3F: REG=1 (custom LUT) + KW + SHL
  bus.data(psr1());
  for (const auto& l : kGrayLuts) {
    bus.cmd(l.cmd);
    bus.data(l.cmd == 0x23 ? kDarkGrayLut : l.data, GRAY_LUT_LEN);
  }
  bus.cmd(CMD_VCOM_DATA_INTERVAL);
  // Factory.bin FUN_4214ec2c calls vtable +0x118 unconditionally; the UC8179
  // getter at 0x422988b0 returns 0x29. Unlike UC8279, it does not switch the AA
  // activation to the idle/hold CDI after the first page.
  bus.data(_cfg.cdiActive);
  bus.data(CDI_INTERVAL);
  _grayRefreshedOnce = true;

  // Absolute images start from a black/white base. Give the short gray AA LUTs
  // 25% longer to move their gray pixels toward white, then restore the stock
  // rate so ordinary black/white refresh timing is unchanged.
  const bool slowerImageWaveform = factoryMode && _absoluteInput;
  if (slowerImageWaveform) {
    bus.cmd(CMD_PLL_CONTROL);
    bus.data(PLL_40_HZ);
  }

  powerOn(bus, " 8179_gray_PON");
  bus.cmd(CMD_DISPLAY_REFRESH);
  bus.waitBusy(" 8179_gray_split_DRF");
  if (slowerImageWaveform) {
    bus.cmd(CMD_PLL_CONTROL);
    bus.data(PLL_50_HZ);
  }
  // Deliberately remain powered. FUN_4214ec2c returns after DRF and RAM/base
  // bookkeeping without issuing command 0x02; deepSleep() still powers down.
  // Its bookkeeping writes the clean B/W base to BOTH DTM1 and DTM2. Besides
  // preserving the next transition's old frame, this prevents a stale gray
  // selector plane from being reused by a later refresh (especially sleep).
  if (_grayBaseValid) {
    streamPlane(bus, CMD_DTM1, _grayBase);
    streamPlane(bus, CMD_DTM2, _grayBase);
    _oldPlaneValid = true;
    _bwPlanesSynced = true;
    _needFullClear = false;
  }
  _grayBaseValid = false;
  _absoluteGrayPlanes = false;

  // `fb` is the MSB mask here, not the B/W frame; the recovered base above was
  // used for the RAM restore. Physically, AA still leaves intermediate charge
  // that a plain DU diff does not neutralize. Route the next Fast B/W base through
  // stock's non-flashing transition; an explicit Half remains the strong purge.
  (void)fb;
  _redriveAfterGray = true;
  _absoluteInput = false;
  _directGrayPass = false;
  _directGrayPlanes = 0;
  if (factoryMode && turnOff && _isScreenOn) {
    bus.cmd(CMD_POWER_OFF);
    bus.waitBusy(" 8179_absolute_POF");
    _isScreenOn = false;
  }
}

void Uc8179Driver::cleanupGrayscaleBuffers(EpdBus& bus, const uint8_t* bw) {
  // The text-page branch below only sets a flag, so it may run while that
  // page's waveform is still in flight; every other branch writes the bus.
  if (!_textAa.onPanel()) finishTextPage(bus);
  if (_textAa.active()) {
    // A skipped AA pass still owes the caller its deferred B/W page.
    display(bus, bw ? bw : _textAa.base(), nullptr, RefreshMode::Fast, true);
    return;
  }
  if (_textAa.onPanel()) {
    // Both planes still hold text selectors. The next text page overwrites
    // them, so restore the shown page only before a B/W refresh needs it.
    _textAaRestoreOwed = true;
    return;
  }

  bus.waitBusy(" 8179_gray_cleanup");
  _absoluteInput = false;
  _directGrayPass = false;
  _directGrayPlanes = 0;
  _grayBaseValid = false;
  _absoluteGrayPlanes = false;
  if (_directGrayConfigured) {
    _needFullClear = true;
    _oldPlaneValid = false;
    _bwPlanesSynced = false;
    return;
  }
  if (!bw) {
    // No baseline provided — fall back to a full flash on the next B/W refresh.
    _needFullClear = true;
    _oldPlaneValid = false;
    return;
  }
  if (_bwPlanesSynced && _oldPlaneValid) return;
  // Compatibility fallback when no PSRAM base snapshot was available. Stock
  // restores both planes, not only DTM1.
  streamPlane(bus, CMD_DTM1, bw);
  streamPlane(bus, CMD_DTM2, bw);
  _oldPlaneValid = true;
  _bwPlanesSynced = true;
  // RAM restoration does not cancel a requested physical clean.
}

// Per-board config injection, same idiom as the other drivers: define
// `const Uc8179Config& yourConfig();` in namespace freeink and build with
// -DFREEINK_UC8179_CONFIG=yourConfig.
#ifdef FREEINK_UC8179_CONFIG
const Uc8179Config& FREEINK_UC8179_CONFIG();
static const Uc8179Config& uc8179ActiveConfig() { return FREEINK_UC8179_CONFIG(); }
#else
static const Uc8179Config& uc8179ActiveConfig() { return uc8179DefaultConfig(); }
#endif

PanelDriver& uc8179Driver() {
  static Uc8179Driver instance(uc8179ActiveConfig());
  return instance;
}

void Uc8179Driver::refreshVcom(EpdBus& bus) {
  if (!_s3Stock) return;
  // The measurement needs a freshly reset, powered controller; begin() leaves
  // the driver as after a reset, with a full clean owed to the next paint.
  begin(bus);
  powerOn(bus, " 8179_vcom_PON");
  ucRecordVcomReading(bus, ucvcom::X4_WINDOW);
  _vcomDc = ucVcomFromHistory(VCOM_FALLBACK);
  _vcomDefault = false;
}

Uc8179Driver::PartialWindowRegs Uc8179Driver::computePartialWindowRegs(int16_t x, int16_t y, int16_t w, int16_t h,
                                                                      uint16_t panelW, uint16_t panelH) {
  const auto r = computeUc8179PartialRegs(x, y, w, h, panelW, panelH);
  return {r.hrst, r.hred, r.vrst, r.vred, r.empty};
}

void Uc8179Driver::displayWindow(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, int16_t x, int16_t y,
                                 int16_t w, int16_t h, RefreshMode mode, bool turnOff) {
  const auto plan = prepareUc8179Window(bus, fb, x, y, w, h, _w, _h, mode, _partialCoalescingEnabled,
                                        _waveformMode, _isScreenOn, [this](EpdBus& b) { initController(b); });
  if (!plan.ready) return;
  if (plan.sendOld) writeUc8179WindowPlane(bus, CMD_DTM1, prev ? prev : fb, _h, _wb, _tresH, plan);
  writeUc8179WindowPlane(bus, CMD_DTM2, fb, _h, _wb, _tresH, plan);
  // initController() leaves PSR0.REG=1 (external LUTs, which reset() clears to 0)
  // and leaves power off. Select OTP waveforms (REG=0), restore CDI/CCSET, and
  // power on before CMD_DISPLAY_REFRESH or UC8179 BUSY_N deadlocks forever.
  bus.cmd(CMD_PANEL_SETTING);
  bus.data(static_cast<uint8_t>(_cfg.psr0 & 0xDF));
  bus.data(psr1());
  bus.cmdData2(CMD_VCOM_DATA_INTERVAL, _cfg.cdiActive, CDI_INTERVAL);
  bus.cmd(CMD_CCSET);
  bus.data(_cfg.ccset);
  powerOn(bus, " 8179_PON");
  finishUc8179Window(bus, plan);
  // Restore idle CDI (border) after the refresh completes, matching displayFinish().
  bus.cmdData2(CMD_VCOM_DATA_INTERVAL, _cfg.cdiIdle, CDI_INTERVAL);
  // A controller reset + partial-window write leaves DTM1 out of sync with the full
  // displayed panel (especially in single-buffer mode where prev == nullptr).
  // Invalidate the full-plane baseline so the next Fast displayBuffer() runs a clean
  // OTP refresh instead of diffing against stale DTM1.
  if (plan.sendOld || plan.legacy || (plan.usePartial && prev == nullptr)) {
    _oldPlaneValid = false;
    _bwPlanesSynced = false;
    _needFullClear = true;
    _grayBaseValid = false;
  }
  if (turnOff && _isScreenOn) {
    bus.cmd(CMD_POWER_OFF);
    bus.waitBusy(" 8179_POF");
    _isScreenOn = false;
  }
}

}  // namespace freeink
