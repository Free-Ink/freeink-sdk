#include "Uc8279X4Driver.h"
#include "../lut/X4ProTextAaLuts.h"
#include "UcVcom.h"
#include "../lut/X4ProImageLuts.h"

#include <Arduino.h>
#include <BoardConfig.h>
#include <esp_heap_caps.h>
#include <string.h>

#include "../lut/Uc8279X3Luts.h"

// Orientation of the visible-row stream, switchable per build for field A/B.
// Defaults (0/0) = the stock convention, HARDWARE-CONFIRMED upright on a field
// UC8279 unit: rows forward, no byte/bit mirroring — orientation comes from the
// PSR SHL bit (0x37), which must be written AFTER PON to latch (PON reloads the
// MTP defaults).
#ifndef FREEINK_UC8279X4_ROWREV
#define FREEINK_UC8279X4_ROWREV 0
#endif
#ifndef FREEINK_UC8279X4_XMIRROR
#define FREEINK_UC8279X4_XMIRROR 0
#endif

namespace freeink {
namespace {
// UC8279 (800x480 X4 Pro variant) command set — UC81xx KW family, per the vendor
// X4 Pro display hardware reference.
constexpr uint8_t CMD_PANEL_SETTING = 0x00;       // PSR
constexpr uint8_t CMD_POWER_OFF = 0x02;           // POF
constexpr uint8_t CMD_PFS = 0x03;                 // PFS (power-off sequence)
constexpr uint8_t CMD_POWER_ON = 0x04;            // PON
constexpr uint8_t CMD_DEEP_SLEEP = 0x07;          // DSLP (check code 0xA5)
constexpr uint8_t CMD_DTM1 = 0x10;                // OLD plane in KW mode / AA plane0
constexpr uint8_t CMD_DISPLAY_REFRESH = 0x12;     // DRF
constexpr uint8_t CMD_DTM2 = 0x13;                // NEW plane in KW mode / AA plane1
constexpr uint8_t CMD_PLL = 0x30;                 // PLL frame rate
constexpr uint8_t CMD_VCOM_DC = 0x82;             // VDCS
constexpr uint8_t VCOM_FALLBACK = 0x14;            // stock 26120701, written at power-on
constexpr uint8_t CMD_VCOM_DATA_INTERVAL = 0x50;  // CDI — 1 data byte on this part
constexpr uint8_t CMD_RESOLUTION = 0x61;          // TRES
constexpr uint8_t CMD_GATE_SOURCE_START = 0x65;   // GSST (4 data bytes)
constexpr uint8_t CMD_PARTIAL_WINDOW = 0x90;      // PTL (window; stock re-issues per partial)
constexpr uint8_t CMD_PARTIAL_IN = 0x91;          // PTIN
constexpr uint8_t CMD_PARTIAL_OUT = 0x92;         // PTOUT
constexpr uint8_t CMD_CCSET = 0xE0;               // CCSET (cascade/output enable)
constexpr uint8_t CMD_GATE_SCAN = 0xE1;           // gate-scan selection
constexpr uint8_t CMD_TSSET = 0xE5;               // TSSET (forced temperature)

constexpr uint8_t GRAY_LUT_LEN = 49;
struct GrayLut {
  uint8_t cmd;
  uint8_t data[GRAY_LUT_LEN];
};
constexpr GrayLut kXtfAa02[5] = {
    {0x20, {0x01, 0x02, 0x02, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01}},  // VCOM
    {0x21, {0x01, 0x02, 0x02, 0x41, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01}},  // WW
    {0x22, {0x01, 0x02, 0x82, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01}},  // BW (dark gray)
    {0x23, {0x01, 0x02, 0x82, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01}},  // WB (dark gray)
    {0x24, {0x01, 0x02, 0x02, 0x81, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01}},  // BB
};
constexpr GrayLut kXtfAa68[5] = {
    {0x20, {0x01, 0x02, 0x03, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01}},  // VCOM
    {0x21, {0x01, 0x02, 0x03, 0x41, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01}},  // WW
    {0x22, {0x01, 0x02, 0x83, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01}},  // BW (dark gray)
    {0x23, {0x01, 0x02, 0x83, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01}},  // WB (dark gray)
    {0x24, {0x01, 0x02, 0x03, 0x81, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01}},  // BB
};

// UC8279_aa_prebw_mid — the stock non-flashing previous->current transition
// waveform (Factory.bin DROM 0x3c5d826f, uploaded by FUN_4214d3a0). 5 tables,
// command-prefixed, 42 data bytes each (distinct from the 49-byte display bank).
// Same layout as the UC8179 sibling's kGrayPreBwMid.
constexpr uint8_t PREBW_LUT_LEN = 42;
const uint8_t kXtfPreBwMid[5][PREBW_LUT_LEN + 1] = {
    {0x20, 0x01, 0x06, 0x01, 0x06, 0x06, 0x01, 0x01, 0x01, 0x02, 0x04, 0x00, 0x00, 0x01, 0x01},
    {0x21, 0x01, 0x06, 0x81, 0x06, 0x06, 0x01, 0x01, 0x01, 0x02, 0x04, 0x00, 0x00, 0x01, 0x01},
    {0x22, 0x01, 0x86, 0x81, 0x86, 0x86, 0x01, 0x01, 0x01, 0x82, 0x84, 0x00, 0x00, 0x01, 0x01},
    {0x23, 0x01, 0x46, 0x41, 0x46, 0x46, 0x01, 0x01, 0x01, 0x42, 0x44, 0x00, 0x00, 0x01, 0x01},
    {0x24, 0x01, 0x06, 0x01, 0x06, 0x06, 0x01, 0x01, 0x01, 0x02, 0x44, 0x00, 0x00, 0x01, 0x01},
    // remaining bytes of each 42-byte table are zero (aggregate init).
};

const uint8_t* selectImagePacket() {
  const uint8_t variant = BoardConfig::ACTIVE.displayControllerVariant;
  if (BoardConfig::ACTIVE.board != BoardConfig::Board::XteinkX4Pro) return nullptr;
  if (variant == 0x02 || variant == 0x03 || (variant >= 0x67 && variant <= 0x69)) return kX4ProImage;
  return nullptr;
}

const GrayLut* selectAaLuts() {
  // Pro 0x02/0x03 use QY; Firmware 26110201 maps 0x67..0x69 to ZHX. X4C
  // V7.1.21 points BOE 4.28 D/E (0x41/0x42) at the ZHX bank too, which the
  // X4 Pro's BOE units also get here (not yet checked on X4 Pro glass).
  // Keep the established ZHX fallback for other boards and unknown IDs.
  const uint8_t v = BoardConfig::ACTIVE.displayControllerVariant;
  return (v == 0x02 || v == 0x03) ? kXtfAa02 : kXtfAa68;
}

// Four-tone grayscale bank, built at compile time by time-scaling the X3
// XTH4 four-grey waveform (ported from the inx-pro downstream, which ships
// this for its UC8279 sleep/comic images; HARDWARE-VALIDATED on an X4C).
// Phase durations are scaled to FREEINK_UC8279X4_GRAY_SPEED percent, then
// repaired: net charge per table is restored to zero (a naive timing cut
// breaks DC balance) and all tables are padded to equal total frame count.
// The bank consumes the ordinary inverted fold planes and is uploaded with
// the 0x22/0x23 registers EXCHANGED (their empirically found plane-code
// assignment for this panel).
#ifndef FREEINK_UC8279X4_GRAY_SPEED
#define FREEINK_UC8279X4_GRAY_SPEED 60
#endif
struct GrayBank {
  uint8_t data[5][GRAY_LUT_LEN]{};
};

constexpr GrayBank makeQualityBank() {
  GrayBank out{};

  constexpr uint8_t kGroups = 7;
  constexpr uint8_t kPhases = 4;
  struct Phase {
    uint8_t rail;
    uint8_t frames;
  };
  Phase ph[5][kGroups][kPhases] = {};
  uint8_t used[5] = {};

  auto netCharge = [&](uint8_t t) {
    int n = 0;
    for (uint8_t g = 0; g < used[t]; g++)
      for (uint8_t i = 0; i < kPhases; i++) {
        if (ph[t][g][i].rail == 1)
          n += ph[t][g][i].frames;
        else if (ph[t][g][i].rail == 2)
          n -= ph[t][g][i].frames;
      }
    return n;
  };
  auto totalFrames = [&](uint8_t t) {
    int total = 0;
    for (uint8_t g = 0; g < used[t]; g++)
      for (uint8_t i = 0; i < kPhases; i++) total += ph[t][g][i].frames;
    return total;
  };

  for (uint8_t t = 0; t < 5; t++) {
    const uint8_t* src = kUc8279X3_Xth4[t];
    uint8_t g = 0;
    for (; g < kGroups; g++) {
      const uint8_t* grp = src + g * 7;
      bool empty = true;
      for (uint8_t i = 0; i < kPhases; i++)
        if (grp[1 + i] != 0) empty = false;
      if (empty) break;
      for (uint8_t i = 0; i < kPhases; i++) {
        const uint8_t b = grp[1 + i];
        const uint8_t frames = static_cast<uint8_t>(b & 0x3F);
        uint16_t scaled = (static_cast<uint16_t>(frames) * FREEINK_UC8279X4_GRAY_SPEED + 50u) / 100u;
        if (frames != 0 && scaled == 0) scaled = 1;
        if (scaled > 63) scaled = 63;
        ph[t][g][i] = {static_cast<uint8_t>(b >> 6), static_cast<uint8_t>(scaled)};
      }
    }
    used[t] = g;

    // Restore DC balance: nudge the largest opposing-rail phase until the
    // VSH/VSL frame counts cancel again.
    int n = netCharge(t);
    while (n != 0) {
      const uint8_t want = n > 0 ? 2 : 1;
      uint8_t bg = 0xFF, bi = 0, best = 0;
      for (uint8_t g2 = 0; g2 < used[t]; g2++)
        for (uint8_t i = 0; i < kPhases; i++)
          if (ph[t][g2][i].rail == want && ph[t][g2][i].frames > best && ph[t][g2][i].frames < 63) {
            best = ph[t][g2][i].frames;
            bg = g2;
            bi = i;
          }
      if (bg == 0xFF) break;
      ph[t][bg][bi].frames++;
      n = netCharge(t);
    }
  }

  // Equalize table lengths with idle (VSS) padding groups so all five LUTs
  // finish on the same frame.
  int longest = 0;
  for (uint8_t t = 0; t < 5; t++)
    if (totalFrames(t) > longest) longest = totalFrames(t);
  for (uint8_t t = 0; t < 5; t++) {
    int deficit = longest - totalFrames(t);
    while (deficit > 0 && used[t] < kGroups - 1) {
      const uint8_t chunk = static_cast<uint8_t>(deficit > 63 ? 63 : deficit);
      ph[t][used[t]][0] = {0, chunk};
      used[t]++;
      deficit -= chunk;
    }
  }

  for (uint8_t t = 0; t < 5; t++) {
    for (uint8_t g = 0; g < used[t]; g++) {
      uint8_t* dst = out.data[t] + g * 7;
      dst[0] = 0x01;
      for (uint8_t i = 0; i < kPhases; i++)
        dst[1 + i] = static_cast<uint8_t>((ph[t][g][i].rail << 6) | (ph[t][g][i].frames & 0x3F));
      dst[5] = 0x01;
      dst[6] = 0x01;
    }
  }

  return out;
}

constexpr GrayBank kQualityBank = makeQualityBank();

// Stock reader page-turn tables (firmware 20261211, 0x3c49fb33): registers
// 0x20-0x24, the first seven bytes of each, the rest zero. For 21 frames a
// pixel going black to white is driven white and one going white to black is
// driven black; held pixels and VCOM idle.
constexpr uint8_t kReaderTurn[5][7] = {{0x01, 0x0a, 0x01, 0x09, 0x01, 0x01, 0x01},
                                       {0x01, 0x0a, 0x01, 0x09, 0x01, 0x01, 0x01},
                                       {0x01, 0x8a, 0x81, 0x89, 0x01, 0x01, 0x01},
                                       {0x01, 0x4a, 0x41, 0x49, 0x01, 0x01, 0x01},
                                       {0x01, 0x0a, 0x01, 0x09, 0x01, 0x01, 0x01}};

// Register order for four-tone image tables: 0x22 and 0x23 exchanged relative to
// table order. The tables run VCOM, black, light, dark, white, and the inverted
// absolute planes send dark gray as (DTM1, DTM2) = (0, 1), which selects 0x22.
constexpr uint8_t kQualityLutReg[5] = {0x20, 0x21, 0x23, 0x22, 0x24};

constexpr uint16_t PLANE_BATCH_BYTES = 512;

void writeFillBurst(EpdBus::Transaction& txn, uint8_t value, uint32_t totalBytes) {
  if (totalBytes == 0) return;
  uint8_t batch[PLANE_BATCH_BYTES];
  memset(batch, value, totalBytes < sizeof(batch) ? totalBytes : sizeof(batch));
  while (totalBytes > 0) {
    const uint16_t n = totalBytes < sizeof(batch) ? static_cast<uint16_t>(totalBytes) : sizeof(batch);
    txn.writeBytes(batch, n);
    totalBytes -= n;
  }
}

}  // namespace

const Uc8279X4Config& uc8279X4DefaultConfig() {
  static const Uc8279X4Config cfg = {
      0x37,  // psr0: stock X4C UC8279 vtable value, SHL set (rows forward, no RAM
             // mirroring and writes PSR between PON and DRF — PON reloads MTP
             // settings, so only post-PON PSR writes latch). REG=1 (external LUT)
             // at init and for AA; built-in refreshes re-assert psr0 & 0xDF = 0x17
      0x4D,  // psr1
      0x20,  // pfs (0x03)
      0x0E,  // pll (0x30) — X4 Pro only; stock X4C omits this command
      0x02,  // gateScan (0xE1)
      0x02,  // ccset (0xE0)
      0x1E,  // tsset (0xE5) full refresh
      0x5A,  // tssetFast (0xE5) fast/partial refresh
      0x97,  // cdiAa (0x50, 1 byte): constant on EVERY AA refresh, per stock
      0x97,  // cdiBwFull (0x50): stock writes it before every GC/full refresh
      0xD7,  // cdiBwFast (0x50): stock value for the windowed partial
      600,   // tresHeight — addressed 800x600 (480 visible)
      120,   // gateOffset — visible gates start at 120 on this variant
  };
  return cfg;
}

// Visible geometry comes from the active BoardProfile (X4 Pro, 800x480).
Uc8279X4Driver::Uc8279X4Driver(const Uc8279X4Config& cfg)
    : _cfg(cfg),
      _w(BoardConfig::ACTIVE.displayWidth),
      _h(BoardConfig::ACTIVE.displayHeight),
      _wb(BoardConfig::ACTIVE.displayWidth / 8),
      _tresH(cfg.tresHeight),
      _bufferSize(static_cast<uint32_t>(BoardConfig::ACTIVE.displayWidth / 8) * BoardConfig::ACTIVE.displayHeight) {}

uint32_t Uc8279X4Driver::spiHz() const {
  // UC8279 serial write timing is rated to 20 MHz, same as the rest of the family.
  return BoardConfig::ACTIVE.displaySpiHz != 0 ? BoardConfig::ACTIVE.displaySpiHz : 16000000;
}

PanelGeometry Uc8279X4Driver::geometry() const { return {_w, _h, _wb, _bufferSize}; }

// Vendor runtime init: PSR, TRES (800x600), GSST (4x0), PFS, PLL, gate scan.
// PWR/VDCS/BTST stay panel-programmed (OTP/MTP) and are not written here.
void Uc8279X4Driver::initController(EpdBus& bus) {
  bus.cmd(CMD_PANEL_SETTING);
  bus.data(_cfg.psr0);
  bus.data(psr1());

  bus.cmd(CMD_RESOLUTION);
  bus.data(static_cast<uint8_t>((_w >> 8) & 0xFF));
  bus.data(static_cast<uint8_t>(_w & 0xFF));
  bus.data(static_cast<uint8_t>((_tresH >> 8) & 0xFF));
  bus.data(static_cast<uint8_t>(_tresH & 0xFF));

  bus.cmd(CMD_GATE_SOURCE_START);
  bus.data(0x00);
  bus.data(0x00);
  bus.data(0x00);
  bus.data(0x00);

  bus.cmd(CMD_PFS);
  bus.data(pfs());

  // The stock X4C UC8279 vtable's PLL hook is a no-op. X4 Pro programs PLL.
  if (!BoardConfig::isX4Classic()) {
    bus.cmd(CMD_PLL);
    bus.data(pll());
  }

  bus.cmd(CMD_GATE_SCAN);
  bus.data(_cfg.gateScan);

  _isScreenOn = false;
  _vcomDefault = false;
  _grayRefreshedOnce = false;
}

void Uc8279X4Driver::begin(EpdBus& bus) {
  _s3Stock = BoardConfig::ACTIVE.board == BoardConfig::Board::XteinkX4Pro || BoardConfig::isX4Classic();
  _textAa.allocate(_s3Stock, _wb, _h);
  _textPolicy.reset();
  _grayImagePass = false;
  _absoluteInput = false;
  _directGrayPass = false;
  _oldPlaneValid = false;
  _needFullClear = true;
  _redriveAfterGray = false;
  bus.reset(50);
  initController(bus);
  // Panels differ: the median of the recorded readings (refreshVcom), stock
  // 0x14 until three exist. Wake never measures: it takes about 9 s.
  _vcomDc = _s3Stock ? ucVcomFromHistory(VCOM_FALLBACK) : VCOM_FALLBACK;
  // Framebuffer-sized scratch for the grayscale absolute-plane fold (SPIRAM;
  // falls back to a plain malloc). If it can't be had, copyGrayscale* degrade to
  // the raw-plane fallback path.
  if (_grayBase == nullptr) {
    _grayBase = static_cast<uint8_t*>(heap_caps_malloc(_bufferSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (_grayBase == nullptr) _grayBase = static_cast<uint8_t*>(malloc(_bufferSize));
  }
  _grayBaseValid = false;
  _absoluteGrayPlanes = false;
}

void Uc8279X4Driver::display(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, RefreshMode mode, bool turnOff) {
  // Leaving the reader: the first fast B/W screen after a text AA page runs one
  // clean (Half) refresh, which clears the page's ghost from the new screen.
  if (mode == RefreshMode::Fast && _textAa.onPanel() && !_readerRefresh) mode = RefreshMode::Half;
  // Right after a gray overlay, a Fast paint goes through stock's non-flashing
  // prev->current transition instead of a plain DU.
  if (mode == RefreshMode::Fast && _redriveAfterGray && _grayRefreshedOnce && _oldPlaneValid && !_needFullClear) {
    transitionGrayscaleBase(bus, fb, turnOff);
    return;
  }
  displayStart(bus, fb, prev, mode, turnOff);
  displayFinish(bus, fb);
}

void Uc8279X4Driver::streamPlane(EpdBus& bus, uint8_t ramCmd, const uint8_t* fb, bool invert) {
  bus.cmd(ramCmd);
  // The OEM driver keeps CS asserted across a plane upload. Preserve our validated
  // gate offset/orientation, and batch writes in 512-byte internal-DRAM bursts
  // instead of issuing one SPI transfer per row.
  auto txn = bus.beginTxn();
  // Gates before the visible window (the 120-gate offset): white.
  writeFillBurst(txn, 0xFF, static_cast<uint32_t>(_cfg.gateOffset) * _wb);
  // Visible rows, stock convention (hardware-confirmed upright): forward order,
  // bytes as-is. The ROWREV/XMIRROR switches (row reversal / reversed byte order
  // + reversed bits) exist for future panel sub-variants whose scan differs.
  // AA planes are sent bitwise-inverted per the vendor reference.
  uint8_t batch[PLANE_BATCH_BYTES];
  if (!FREEINK_UC8279X4_ROWREV && !FREEINK_UC8279X4_XMIRROR) {
    uint32_t remaining = static_cast<uint32_t>(_h) * _wb;
    const uint8_t* src = fb;
    while (remaining > 0) {
      const uint16_t n = remaining < sizeof(batch) ? static_cast<uint16_t>(remaining) : sizeof(batch);
      if (invert) {
        for (uint16_t i = 0; i < n; ++i) batch[i] = static_cast<uint8_t>(~src[i]);
      } else {
        memcpy(batch, src, n);
      }
      txn.writeBytes(batch, n);
      src += n;
      remaining -= n;
    }
  } else {
    static const uint8_t kBitRev[16] = {0x0, 0x8, 0x4, 0xC, 0x2, 0xA, 0x6, 0xE, 0x1, 0x9, 0x5, 0xD, 0x3, 0xB, 0x7, 0xF};
    uint16_t filled = 0;
    for (uint16_t n = 0; n < _h; n++) {
      const uint16_t y = FREEINK_UC8279X4_ROWREV ? static_cast<uint16_t>(_h - 1 - n) : n;
      const uint8_t* src = fb + static_cast<uint32_t>(y) * _wb;
      for (uint16_t offset = 0; offset < _wb;) {
        if (filled == sizeof(batch)) {
          txn.writeBytes(batch, filled);
          filled = 0;
        }
        const uint16_t space = static_cast<uint16_t>(sizeof(batch) - filled);
        const uint16_t chunk =
            static_cast<uint16_t>(_wb - offset) < space ? static_cast<uint16_t>(_wb - offset) : space;
        for (uint16_t i = 0; i < chunk; i++) {
          const uint16_t col = static_cast<uint16_t>(offset + i);
          uint8_t b;
          if (FREEINK_UC8279X4_XMIRROR) {
            const uint8_t m = src[_wb - 1 - col];
            b = static_cast<uint8_t>((kBitRev[m & 0x0F] << 4) | kBitRev[m >> 4]);
          } else {
            b = src[col];
          }
          batch[filled++] = invert ? static_cast<uint8_t>(~b) : b;
        }
        offset = static_cast<uint16_t>(offset + chunk);
      }
    }
    if (filled > 0) txn.writeBytes(batch, filled);
  }
  // Gates after the visible window: white, up to the addressed gate count.
  const uint32_t visibleEnd = static_cast<uint32_t>(_cfg.gateOffset) + _h;
  if (_tresH > visibleEnd) {
    writeFillBurst(txn, 0xFF, static_cast<uint32_t>(_tresH - visibleEnd) * _wb);
  }
}

// Same geometry/mirroring as streamPlane, but each visible byte is lhs ^ rhs.
void Uc8279X4Driver::streamPlaneXor(EpdBus& bus, uint8_t ramCmd, const uint8_t* lhs, const uint8_t* rhs, bool invert) {
  bus.cmd(ramCmd);
  auto txn = bus.beginTxn();
  writeFillBurst(txn, 0xFF, static_cast<uint32_t>(_cfg.gateOffset) * _wb);
  uint8_t batch[PLANE_BATCH_BYTES];
  if (!FREEINK_UC8279X4_ROWREV && !FREEINK_UC8279X4_XMIRROR) {
    uint32_t remaining = static_cast<uint32_t>(_h) * _wb;
    const uint8_t* a = lhs;
    const uint8_t* c = rhs;
    while (remaining > 0) {
      const uint16_t n = remaining < sizeof(batch) ? static_cast<uint16_t>(remaining) : sizeof(batch);
      if (invert) {
        for (uint16_t i = 0; i < n; ++i) batch[i] = static_cast<uint8_t>(~(a[i] ^ c[i]));
      } else {
        for (uint16_t i = 0; i < n; ++i) batch[i] = static_cast<uint8_t>(a[i] ^ c[i]);
      }
      txn.writeBytes(batch, n);
      a += n;
      c += n;
      remaining -= n;
    }
  } else {
    static const uint8_t kBitRev[16] = {0x0, 0x8, 0x4, 0xC, 0x2, 0xA, 0x6, 0xE, 0x1, 0x9, 0x5, 0xD, 0x3, 0xB, 0x7, 0xF};
    uint16_t filled = 0;
    for (uint16_t n = 0; n < _h; n++) {
      const uint16_t y = FREEINK_UC8279X4_ROWREV ? static_cast<uint16_t>(_h - 1 - n) : n;
      const uint8_t* a = lhs + static_cast<uint32_t>(y) * _wb;
      const uint8_t* c = rhs + static_cast<uint32_t>(y) * _wb;
      for (uint16_t offset = 0; offset < _wb;) {
        if (filled == sizeof(batch)) {
          txn.writeBytes(batch, filled);
          filled = 0;
        }
        const uint16_t space = static_cast<uint16_t>(sizeof(batch) - filled);
        const uint16_t chunk =
            static_cast<uint16_t>(_wb - offset) < space ? static_cast<uint16_t>(_wb - offset) : space;
        for (uint16_t i = 0; i < chunk; i++) {
          const uint16_t col = static_cast<uint16_t>(offset + i);
          uint8_t b;
          if (FREEINK_UC8279X4_XMIRROR) {
            const uint8_t m = static_cast<uint8_t>(a[_wb - 1 - col] ^ c[_wb - 1 - col]);
            b = static_cast<uint8_t>((kBitRev[m & 0x0F] << 4) | kBitRev[m >> 4]);
          } else {
            b = static_cast<uint8_t>(a[col] ^ c[col]);
          }
          batch[filled++] = invert ? static_cast<uint8_t>(~b) : b;
        }
        offset = static_cast<uint16_t>(offset + chunk);
      }
    }
    if (filled > 0) txn.writeBytes(batch, filled);
  }
  const uint32_t visibleEnd = static_cast<uint32_t>(_cfg.gateOffset) + _h;
  if (_tresH > visibleEnd) {
    writeFillBurst(txn, 0xFF, static_cast<uint32_t>(_tresH - visibleEnd) * _wb);
  }
}

void Uc8279X4Driver::powerOnIfNeeded(EpdBus& bus, const char* tag, bool keepVcom) {
  if (!_isScreenOn) {  // vendor _powerOn(): no second PON while powered
    bus.cmd(CMD_POWER_ON);
    bus.waitBusy(tag);
    _isScreenOn = true;
    _vcomDefault = false;
  }
  if (_s3Stock && !_vcomDefault && !keepVcom) {
    bus.cmd(CMD_VCOM_DC);
    bus.data(_vcomDc);
    _vcomDefault = true;
  }
}

bool Uc8279X4Driver::displayStart(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, RefreshMode mode, bool turnOff) {
  // Leaving the reader: the first fast B/W screen after a text AA page runs one
  // clean (Half) refresh, which clears the page's ghost from the new screen.
  if (mode == RefreshMode::Fast && _textAa.onPanel() && !_readerRefresh) mode = RefreshMode::Half;
  _textAa.invalidate();
  _grayImagePass = false;
  _absoluteInput = false;
  _directGrayPass = false;
  (void)prev;
  // Snapshot the B/W base for a grayscale overlay that may follow (the reader
  // draws this base, then folds it into the absolute AA planes). Harmless for
  // pure B/W paints — it's just a memcpy that the next AA page consumes.
  _grayBaseValid = false;
  _absoluteGrayPlanes = false;
  if (_grayBase != nullptr && fb != nullptr) {
    memcpy(_grayBase, fb, _bufferSize);
    _grayBaseValid = true;
  }
  // As on stock firmware 20261211, the old plane (DTM1) always matches what
  // the panel shows: the previous frame for a Fast partial, white for a Half or
  // Full. Telling the controller a pixel changes when it does not drives it
  // again in the same direction. On hardware, an old plane that was the
  // inverse of the target left black pixels with extra black drive every time,
  // and they came out lighter in the grays of the next four-gray image.
  const bool fast = (mode == RefreshMode::Fast) && !_needFullClear && _oldPlaneValid;

  streamPlane(bus, CMD_DTM2, fb);
  // Seed the old plane white across the whole 600-gate scan. After a gray
  // overlay a Fast keeps DTM1 as displayGray left it: the page's B/W base.
  if (!fast) bus.fillPlane(CMD_DTM1, 0xFF, _tresH, _wb);
  _redriveAfterGray = false;

  startBwRefresh(bus, fast);
  _pendingPartial = fast;
  _pendingTurnOff = turnOff;
  _pendingRefresh = true;
  return true;
}

void Uc8279X4Driver::startBwRefresh(EpdBus& bus, bool fast) {
  // Built-in refresh setup, byte-for-byte the stock FW trigger order (RE of
  // Factory.bin FUN_4214d050 partial / FUN_4214cfe8 full): CDI first — stock
  // writes the 1-byte CDI on EVERY refresh, 0x97 full / 0xD7 partial — then
  // CCSET/TSSET (+ PFS/gate-scan on partial), PON, the partial window, and a
  // PSR rewrite between PON and DRF (same latch behavior as the AA path).
  bus.cmd(CMD_VCOM_DATA_INTERVAL);
  bus.data(fast ? _cfg.cdiBwFast : _cfg.cdiBwFull);
  bus.cmd(CMD_CCSET);
  bus.data(_cfg.ccset);  // 0x02
  bus.cmd(CMD_TSSET);
  bus.data(fast ? _cfg.tssetFast : _cfg.tsset);  // DU 0x5A / GC 0x1E
  if (fast) {
    bus.cmd(CMD_PFS);
    bus.data(pfs());
    bus.cmd(CMD_GATE_SCAN);
    bus.data(_cfg.gateScan);  // 0xE1 <- 0x02
  }
  // Stock's reader page turn drives only the pixels that change. The OTP DU
  // also tops up held pixels by a frame on every turn, which on hardware built
  // up the same one-sided charge over 30 page turns.
  // Use the built-in DU on ZHX 0x68 to test for residual ink between B/W pages.
  const bool turnTables = fast && _readerRefresh && _s3Stock && BoardConfig::ACTIVE.displayControllerVariant != 0x68;
  if (turnTables) {
    for (uint8_t t = 0; t < 5; ++t) {
      uint8_t table[GRAY_LUT_LEN] = {};
      memcpy(table, kReaderTurn[t], sizeof(kReaderTurn[t]));
      bus.cmd(static_cast<uint8_t>(0x20 + t));
      bus.data(table, GRAY_LUT_LEN);
    }
  }

  powerOnIfNeeded(bus, " 8279x4_PON");

  if (fast) {
    // Stock NEVER issues PTIN without a PTL (0x90) window — with PTL unset the
    // DU scans but develops nothing (first field unit: 443 ms DRF, no image).
    // Gate coords carry the 120-gate visible offset, so framebuffer row y is
    // panel gate line (gateOffset + y). Whole panel unless displayWindow() set
    // a region for this refresh.
    const uint16_t xStart = _winActive ? static_cast<uint16_t>(_winX) : 0;
    const uint16_t xEnd = _winActive ? static_cast<uint16_t>(_winX + _winW - 1) : static_cast<uint16_t>(_w - 1);
    const uint16_t yTop = _winActive ? _winY : 0;
    const uint16_t yBot = _winActive ? static_cast<uint16_t>(_winY + _winH - 1) : static_cast<uint16_t>(_h - 1);
    const uint16_t yStart = static_cast<uint16_t>(_cfg.gateOffset + yTop);
    const uint16_t yEnd = static_cast<uint16_t>(_cfg.gateOffset + yBot);
    bus.cmd(CMD_PARTIAL_IN);
    bus.cmd(CMD_PARTIAL_WINDOW);
    bus.data(static_cast<uint8_t>(xStart >> 8));
    bus.data(static_cast<uint8_t>(xStart & 0xF8));  // x start, byte-aligned
    bus.data(static_cast<uint8_t>(xEnd >> 8));
    bus.data(static_cast<uint8_t>(xEnd | 0x07));
    bus.data(static_cast<uint8_t>(yStart >> 8));
    bus.data(static_cast<uint8_t>(yStart & 0xFF));
    bus.data(static_cast<uint8_t>(yEnd >> 8));
    bus.data(static_cast<uint8_t>(yEnd & 0xFF));
    bus.data(0x01);
  }
  bus.cmd(CMD_PANEL_SETTING);
  // REG set runs the uploaded tables, REG cleared the OTP waveform.
  bus.data(turnTables ? _cfg.psr0 : static_cast<uint8_t>(_cfg.psr0 & 0xDF));
  bus.data(psr1());
  bus.cmd(CMD_DISPLAY_REFRESH);
  // Confirm the waveform started (BUSY dropped) before returning, so
  // displayFinish() only rides out the completion edge.
  {
    const int8_t busyPin = bus.pins().busy;
    const unsigned long t0 = millis();
    while (digitalRead(busyPin) == HIGH && millis() - t0 < 50) delay(1);
  }
}

// Refresh a single rectangle instead of the whole panel.
//
// The heavy cost on this glass is the DRF waveform, which scans gate lines; the
// two full-plane SPI uploads (DTM2 before, DTM1 after) are unchanged and remain
// the fixed floor. Narrowing the PTL window narrows the scan.
//
// Any condition that would make a differential DU invalid falls back to the
// ordinary whole-panel Fast path rather than producing a wrong image.
void Uc8279X4Driver::displayWindow(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, uint16_t x, uint16_t y,
                                   uint16_t w, uint16_t h, bool turnOff) {
  const bool alignable = (x % 8 == 0) && (w % 8 == 0);
  const bool inBounds = w > 0 && h > 0 && (uint32_t)x + w <= _w && (uint32_t)y + h <= _h;
  // The first Fast after a gray pass needs display()'s whole-panel re-drive.
  const bool diffValid = _oldPlaneValid && !_needFullClear && !_redriveAfterGray;
  if (!fb || !alignable || !inBounds || !diffValid) {
    display(bus, fb, prev, RefreshMode::Fast, turnOff);
    return;
  }

  _winActive = true;
  _winX = x;
  _winY = y;
  _winW = w;
  _winH = h;
  // displayStart() builds the PTL from the window; displayFinish() rides out the
  // waveform, issues PTOUT and re-syncs the OLD plane from the full framebuffer,
  // so the next partial still diffs against a complete baseline.
  const bool deferred = displayStart(bus, fb, prev, RefreshMode::Fast, turnOff);
  if (deferred) displayFinish(bus, fb);
  _winActive = false;
}

void Uc8279X4Driver::displayFinish(EpdBus& bus, const uint8_t* fb) {
  finishTextPage(bus);
  if (!_pendingRefresh) return;
  _pendingRefresh = false;

  bus.waitRefreshComplete(" 8279x4_DRF");
  if (_pendingPartial) bus.cmd(CMD_PARTIAL_OUT);

  // Sync the OLD plane (0x10) with the just-displayed frame so the NEXT partial
  // diffs against it (same ghosting management as the UC8179 sibling).
  streamPlane(bus, CMD_DTM1, fb);
  _oldPlaneValid = true;
  _needFullClear = false;

  if (_pendingTurnOff) {
    bus.cmd(CMD_POWER_OFF);
    bus.waitBusy(" 8279x4_POF");
    _isScreenOn = false;
  }
}

void Uc8279X4Driver::requestResync(uint8_t settlePasses) {
  _textAa.invalidate();
  _grayImagePass = false;
  _absoluteInput = false;
  _directGrayPass = false;
  (void)settlePasses;
  _needFullClear = true;
}

void Uc8279X4Driver::skipInitialResync() { _needFullClear = false; }

// Measured on an X4 Classic with a gray chart through the sleep image path:
// dark and light gray at about 0.17 and 0.49 of the way from black to white.
// UC8279 X4 Pros use the same controller and take the same levels.
void Uc8279X4Driver::imageGrayLevels(uint8_t levels[4]) const {
  levels[0] = 0;
  levels[1] = 43;
  levels[2] = 125;
  levels[3] = 255;
}

void Uc8279X4Driver::deepSleep(EpdBus& bus) {
  _textAa.invalidate();
  _grayImagePass = false;
  _absoluteInput = false;
  _directGrayPass = false;
  if (_isScreenOn) {
    bus.cmd(CMD_POWER_OFF);
    bus.waitBusy(" 8279x4 power-down");
    _isScreenOn = false;
  }
  bus.cmd(CMD_DEEP_SLEEP);
  bus.data(0xA5);
}

// --- 4-level grayscale (anti-aliasing) --------------------------------------
// Absolute-plane scheme ported from the UC8179 sibling (see the header). The
// delta masks are folded into stock's absolute selectors and sent INVERTED, so
// black=(0,0) and white=(1,1) are distinct buckets (the earlier raw-delta path
// conflated them → white-text ghosting). plane0/LSB -> DTM1 (0x10),
// plane1/MSB -> DTM2 (0x13).
GrayscaleCapabilities Uc8279X4Driver::grayscaleCapabilities(GrayscaleMode mode) const {
  if (mode == GrayscaleMode::Overlay && _readerRefresh && _textAa.ready())
    return {GrayscaleEncoding::OverlayMasks, GrayscaleBase::Combined, true, false, false};
  // Firmware 26110201 adds an explicit ZHX quality packet for Pro 0x67.
  if (BoardConfig::ACTIVE.displayControllerVariant == 0x67 && !selectImagePacket()) return {};
  if (mode == GrayscaleMode::Absolute || mode == GrayscaleMode::Direct)
    return {GrayscaleEncoding::AbsolutePlanes,
            mode == GrayscaleMode::Direct ? GrayscaleBase::Combined : GrayscaleBase::Separate, false, false, false};
  if (mode != GrayscaleMode::Overlay) return {};
  return {GrayscaleEncoding::OverlayMasks, GrayscaleBase::Separate, false, false, false};
}

void Uc8279X4Driver::beginGrayscale(EpdBus& bus, const uint8_t* fb, GrayscaleMode mode, RefreshMode fallback,
                                    bool turnOff) {
  if (mode == GrayscaleMode::Overlay && _readerRefresh && _textAa.ready()) {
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
  _textAa.invalidate();
  _grayImagePass = false;
  _absoluteInput = false;
  _directGrayPass = false;
  if (mode == GrayscaleMode::Direct) {
    _absoluteInput = true;
    _directGrayPass = true;
    _grayBaseValid = false;
    _absoluteGrayPlanes = false;
    _oldPlaneValid = false;
    _needFullClear = true;
    _redriveAfterGray = false;
    return;
  }
  displayGrayscaleBase(bus, fb, fallback, turnOff);
  _absoluteInput = mode == GrayscaleMode::Absolute;
}

void Uc8279X4Driver::copyGrayscaleLsb(EpdBus& bus, const uint8_t* lsb) {
  if (_textAa.active()) { _textAa.stage(0, lsb, 0, _h); return; }
  if (!lsb) return;
  if (_absoluteInput) {
    bus.waitBusy(" absolute plane");
    streamPlane(bus, CMD_DTM1, lsb, true);
    return;
  }
  _absoluteGrayPlanes = false;
  if (_grayBaseValid && _grayBase != nullptr) {
    // plane0 = base | maskLsb  (base bit = 1 for white, 0 for non-white).
    for (uint32_t i = 0; i < _bufferSize; i++) _grayBase[i] = static_cast<uint8_t>(_grayBase[i] | lsb[i]);
    streamPlane(bus, CMD_DTM1, _grayBase, /*invert=*/true);
    _absoluteGrayPlanes = true;
  } else {
    streamPlane(bus, CMD_DTM1, lsb, /*invert=*/true);  // fallback: no base snapshot
  }
  _grayBaseValid = false;  // _grayBase now holds absolute plane0, not the B/W base
}

// Grey-mask coverage (percent of panel pixels) above which a gray pass is
// treated as an image and refreshed with the scaled four-tone quality bank.
// Deliberately high: only image-DOMINANT surfaces (sleep screens, standalone
// image pages, full covers — typically 30%+) should cross it. Glyph AA marks
// 1-2%; book pages with modest inline images stay under it and keep stock AA.
#ifndef FREEINK_UC8279X4_QUALITY_COVERAGE_PCT
#define FREEINK_UC8279X4_QUALITY_COVERAGE_PCT 25
#endif

void Uc8279X4Driver::copyGrayscaleMsb(EpdBus& bus, const uint8_t* msb) {
  if (_textAa.active()) { _textAa.stage(1, msb, 0, _h); return; }
  if (!msb) return;
  if (_absoluteInput) {
    bus.waitBusy(" absolute plane");
    streamPlane(bus, CMD_DTM2, msb, true);
    return;
  }
  // The MSB mask marks every grey pixel (dark=(1,1), light=(0,1)); its
  // coverage separates image passes from glyph anti-aliasing without a
  // caller-side hint (see displayGray).
  {
    uint32_t grayPx = 0;
    for (uint32_t i = 0; i < _bufferSize; i++) grayPx += __builtin_popcount(msb[i]);
    _grayImagePass = grayPx * 100u > _bufferSize * 8u * FREEINK_UC8279X4_QUALITY_COVERAGE_PCT;
  }
  if (_absoluteGrayPlanes && _grayBase != nullptr) {
    // plane1 = plane0 ^ maskMsb (streamed inverted). Then recover the B/W base
    // for the post-DRF restore: base = plane0 & plane1 = plane0 & (plane0 ^ msb).
    streamPlaneXor(bus, CMD_DTM2, _grayBase, msb, /*invert=*/true);
    for (uint32_t i = 0; i < _bufferSize; i++)
      _grayBase[i] = static_cast<uint8_t>(_grayBase[i] & (_grayBase[i] ^ msb[i]));
    _grayBaseValid = true;
  } else {
    streamPlane(bus, CMD_DTM2, msb, /*invert=*/true);  // fallback
  }
}

void Uc8279X4Driver::writeGrayscalePlaneStrip(EpdBus& bus, GrayPlane plane, const uint8_t* rows,
                                                   uint16_t yStart, uint16_t numRows) {
  _textAa.stage(plane == GrayPlane::Msb, rows, yStart, numRows);
  if (!_textAa.active() && _textAa.planeComplete(plane == GrayPlane::Msb)) {
    if (plane == GrayPlane::Lsb) copyGrayscaleLsb(bus, _textAa.low());
    else copyGrayscaleMsb(bus, _textAa.high());
  }
}

// One-pass text page as stock firmware 26120701 runs it on UC8279: the shared
// profiles uploaded as they are, no PLL or voltage block, CDI 0x97 for the
// clean pass and 0xD7 otherwise, VCOM_DC per page as on the UC8179.
void Uc8279X4Driver::displayTextPage(EpdBus& bus, bool turnOff) {
  using Page = TextPagePolicy::Page;
  Page page = _textPolicy.next();
  // ZHX 0x68: balance the initial page and avoid re-driving static ink on periodic turns.
  if (BoardConfig::ACTIVE.displayControllerVariant == 0x68) {
    page = !_textAa.onPanel() || page == Page::Clean || page == Page::First ? Page::Clean : Page::Normal;
  }
  const uint8_t* profile = page == Page::Clean      ? kTextUc8279Clean
                           : page == Page::First    ? kTextUc8279First
                           : page == Page::Periodic ? kTextUc8279Periodic
                                                    : kTextUc8279Normal;
  if (!_textAa.compose(TextPagePolicy::pass(page))) { _textAa.invalidate(); _needFullClear = true; return; }
  bus.waitBusy("8279 text ready");
  bus.cmd(CMD_PANEL_SETTING);
  bus.data(_cfg.psr0);
  bus.data(psr1());
  bus.cmd(CMD_PFS);
  bus.data(pfs());
  bus.cmd(CMD_GATE_SCAN);
  bus.data(2);
  bus.cmd(0x2A);
  const uint8_t zero[3] = {};
  bus.data(zero, sizeof(zero));
  for (unsigned i = 0; i < 5; ++i) {
    bus.cmd(static_cast<uint8_t>(0x20 + i));
    bus.data(profile + i * 49, 49);
  }
  bus.cmd(CMD_VCOM_DATA_INTERVAL);
  bus.data(page == Page::Clean ? 0x97 : 0xD7);
  streamPlane(bus, CMD_DTM1, _textAa.low());
  bus.cmd(0x11);
  streamPlane(bus, CMD_DTM2, _textAa.high());
  bus.cmd(0x11);
  powerOnIfNeeded(bus, "8279 text power");
  const uint8_t vcom = TextPagePolicy::defaultVcom(page) ? _vcomDc : TextPagePolicy::textVcom(_vcomDc);
  bus.cmd(CMD_VCOM_DC);
  bus.data(vcom);
  _vcomDefault = vcom == _vcomDc;
  bus.cmd(CMD_PANEL_SETTING);
  bus.data(_cfg.psr0);
  bus.data(psr1());
  bus.cmd(CMD_DISPLAY_REFRESH);
  // Like stock, update the charge history while the waveform runs and return;
  // displayFinish() waits it out. A failed refresh discards the history.
  _grayRefreshedOnce = true;
  int doses[4];
  textProfileDoses(profile, doses);
  _textAa.finish(doses[0], doses[1], doses[2], doses[3]);
  _textPolicy.shown(page);
  _needFullClear = false;
  _oldPlaneValid = false;
  _redriveAfterGray = true;
  _pendingText = true;
  // A page that powers the panel off stays blocking.
  if (turnOff) {
    finishTextPage(bus);
    bus.cmd(CMD_POWER_OFF);
    bus.waitBusy("text AA power off");
    _isScreenOn = false;
  }
}

void Uc8279X4Driver::finishTextPage(EpdBus& bus) {
  if (!_pendingText) return;
  _pendingText = false;
  bus.waitRefreshComplete("UC8279 one-pass text AA");
  if (bus.isBusy()) {
    _textAa.invalidate();
    _needFullClear = true;
  }
}

void Uc8279X4Driver::displayGray(EpdBus& bus, const uint8_t* fb, bool turnOff, const unsigned char* lut,
                                 bool factoryMode) {
  if (_textAa.active()) {
    displayTextPage(bus, turnOff);
    return;
  }

  (void)lut;

  const bool image = _directGrayPass || _absoluteInput || factoryMode || _grayImagePass;
  const auto* imagePacket = image ? selectImagePacket() : nullptr;
  const uint8_t psr = _cfg.psr0;

  // Vendor AA sequence: PSR (REG=1) -> [planes already in RAM via
  // copyGrayscale*] -> 5x49 LUTs -> CDI (constant 0x97) -> PON -> PSR rewrite ->
  // DRF. No CCSET/TSSET writes on this path.
  bus.cmd(CMD_PANEL_SETTING);
  bus.data(psr);
  bus.data(psr1());
  // Complete image planes need four tones; sparse overlay AA keeps the short stock bank.
  if (imagePacket) {
    // The voltage header is part of the waveform calibration, not an optional tail.
    bus.cmd(CMD_PLL);
    bus.data(imagePacket[0]);
    bus.cmd(0x01);
    bus.data(0x17);
    bus.data(imagePacket + 1, 4);
    bus.cmd(0x2A);
    bus.data(imagePacket + 6, 3);
    bus.cmd(CMD_VCOM_DC);
    bus.data(imagePacket[5]);
    _vcomDefault = false;  // restored by the next refresh's power-on
    for (unsigned i = 0; i < 5; ++i) {
      bus.cmd(kQualityLutReg[i]);
      bus.data(imagePacket + 9 + i * GRAY_LUT_LEN, GRAY_LUT_LEN);
    }
  } else if (image) {
    for (int i = 0; i < 5; i++) {
      bus.cmd(kQualityLutReg[i]);
      bus.data(kQualityBank.data[i], GRAY_LUT_LEN);
    }
  } else {
    for (int i = 0; i < 5; i++) {
      const auto& lut = selectAaLuts()[i];
      bus.cmd(lut.cmd);
      bus.data(lut.data, GRAY_LUT_LEN);
    }
  }
  _grayImagePass = false;
  bus.cmd(CMD_VCOM_DATA_INTERVAL);
  bus.data(_cfg.cdiAa);  // constant 0x97 every AA refresh (stock; no first/later split)
  _grayRefreshedOnce = true;

  powerOnIfNeeded(bus, " 8279x4_gray_PON", imagePacket != nullptr);

  // The reference rewrites PSR once more between PON and DRF.
  bus.cmd(CMD_PANEL_SETTING);
  bus.data(psr);
  bus.data(psr1());

  bus.cmd(CMD_DISPLAY_REFRESH);
  bus.waitBusy((_directGrayPass ? " 8279x4_DIRECT_GRAY_DRF" : " 8279x4_gray"));
  if (imagePacket) {
    bus.cmd(CMD_PLL);
    bus.data(pll());
    bus.cmd(CMD_PFS);
    bus.data(pfs());
    bus.cmd(CMD_GATE_SCAN);
    bus.data(_cfg.gateScan);
  }
  // Vendor production behavior: the UC8279 AA path leaves analog power enabled
  // between page refreshes (the UC8179 sibling does the same — its gray_aa sends
  // no POF). Honor only an explicit turnOff.
  if (turnOff) {
    bus.cmd(CMD_POWER_OFF);
    bus.waitBusy(" 8279x4_gray_POF");
    _isScreenOn = false;
  }

  // Restore the clean B/W base to BOTH controller planes (stock gray_aa does the
  // same). `_grayBase` was rebuilt to the base = plane0 & plane1 in
  // copyGrayscaleMsb. This keeps the next Fast B/W diff's OLD plane coherent AND
  // stops a stale gray selector plane from being reused by a later refresh — the
  // core of why absolute planes de-ghost where raw delta planes did not.
  (void)fb;
  if (_grayBaseValid && _grayBase != nullptr) {
    streamPlane(bus, CMD_DTM1, _grayBase);
    streamPlane(bus, CMD_DTM2, _grayBase);
    _oldPlaneValid = true;
    _needFullClear = false;
  }
  _grayBaseValid = false;
  _absoluteGrayPlanes = false;

  // The next Fast paint after an overlay uses the stock transition (display()).
  _redriveAfterGray = !_directGrayPass;
  if (_directGrayPass) _needFullClear = true;
  _grayImagePass = false;
  _absoluteInput = false;
  _directGrayPass = false;
}

void Uc8279X4Driver::displayGrayscaleBase(EpdBus& bus, const uint8_t* fb, RefreshMode fallback, bool turnOff) {
  if (!fb) return;
  // Match the UC8179 sibling: an explicit Full/Half clean, or a
  // state that can't run the non-flashing transition (first AA page / no valid
  // previous / pending full clear), takes a real B/W activation via display().
  // Otherwise use stock's non-flashing prev->current transition.
  if (fallback != RefreshMode::Fast || !_grayRefreshedOnce || !_oldPlaneValid || _needFullClear) {
    display(bus, fb, nullptr, fallback, turnOff);
    return;
  }
  transitionGrayscaleBase(bus, fb, turnOff);
}

void Uc8279X4Driver::transitionGrayscaleBase(EpdBus& bus, const uint8_t* fb, bool turnOff) {
  if (!fb) return;
  _textAa.invalidate();
  // Snapshot the new B/W base for the AA fold that follows.
  _grayBaseValid = false;
  _absoluteGrayPlanes = false;
  if (_grayBase != nullptr) {
    memcpy(_grayBase, fb, _bufferSize);
    _grayBaseValid = true;
  }
  bus.waitBusy(" 8279x4_gray_base_ready");
  // DTM1 retains the previous page's clean B/W base; load the new base into DTM2.
  // The prebw settle waveform drives that transition without an OTP GC flash.
  streamPlane(bus, CMD_DTM2, fb);
  runGrayscalePrecondition(bus);
  // Restore the B/W baseline to DTM1 (an AA upload may overwrite these; the
  // cached snapshot above survives for the fold in copyGrayscale*).
  streamPlane(bus, CMD_DTM1, fb);
  _oldPlaneValid = true;
  _redriveAfterGray = false;
  _needFullClear = false;
  if (turnOff && _isScreenOn) {
    bus.cmd(CMD_POWER_OFF);
    bus.waitBusy(" 8279x4_gray_base_POF");
    _isScreenOn = false;
  }
}

// Stock's UC8279_aa_prebw_mid pre-conditioning pass (byte-exact order from
// Factory.bin FUN_4214d3a0): PTIN -> PTL(full window, +120 gate offset) ->
// PSR(REG=1) -> PFS -> gate scan -> CDI 0xD7 -> CCSET -> TSSET(fast) -> upload
// the 5 settle LUTs -> PON -> DRF -> PTOUT. Requires a valid previous page in
// DTM1 and the new base in DTM2.
void Uc8279X4Driver::runGrayscalePrecondition(EpdBus& bus) {
  if (!_oldPlaneValid || !_grayRefreshedOnce) return;
  bus.waitBusy(" 8279x4_gray_pre_ready");

  const uint16_t xEnd = static_cast<uint16_t>(_w - 1);
  const uint16_t yStart = _cfg.gateOffset;
  const uint16_t yEnd = static_cast<uint16_t>(_cfg.gateOffset + _h - 1);
  bus.cmd(CMD_PARTIAL_IN);
  bus.cmd(CMD_PARTIAL_WINDOW);
  bus.data(0x00);
  bus.data(0x00);
  bus.data(static_cast<uint8_t>(xEnd >> 8));
  bus.data(static_cast<uint8_t>(xEnd | 0x07));
  bus.data(static_cast<uint8_t>(yStart >> 8));
  bus.data(static_cast<uint8_t>(yStart & 0xFF));
  bus.data(static_cast<uint8_t>(yEnd >> 8));
  bus.data(static_cast<uint8_t>(yEnd & 0xFF));
  bus.data(0x01);

  bus.cmd(CMD_PANEL_SETTING);
  bus.data(_cfg.psr0);  // REG=1: run the external settle tables
  bus.data(psr1());
  bus.cmd(CMD_PFS);
  bus.data(pfs());
  bus.cmd(CMD_GATE_SCAN);
  bus.data(_cfg.gateScan);
  bus.cmd(CMD_VCOM_DATA_INTERVAL);
  bus.data(_cfg.cdiBwFast);  // 0xD7, per FUN_4214d3a0
  bus.cmd(CMD_CCSET);
  bus.data(_cfg.ccset);
  bus.cmd(CMD_TSSET);
  bus.data(_cfg.tssetFast);  // 0x5A
  for (const auto& l : kXtfPreBwMid) {
    bus.cmd(l[0]);
    bus.data(&l[1], PREBW_LUT_LEN);
  }

  powerOnIfNeeded(bus, " 8279x4_gray_pre_PON");
  bus.cmd(CMD_DISPLAY_REFRESH);
  bus.waitBusy(" 8279x4_gray_pre_DRF");
  bus.cmd(CMD_PARTIAL_OUT);
}

void Uc8279X4Driver::cleanupGrayscaleBuffers(EpdBus& bus, const uint8_t* bw) {
  finishTextPage(bus);  // every branch writes the bus
  if (_textAa.active()) {
    // A skipped AA pass still owes the caller its deferred B/W page.
    display(bus, bw ? bw : _textAa.base(), nullptr, RefreshMode::Fast, true);
    return;
  }
  if (_textAa.onPanel()) {
    // The shown page's white mask is ~ink(); high() holds codes (held black is 10).
    streamPlane(bus, CMD_DTM1, _textAa.ink(), /*invert=*/true);
    streamPlane(bus, CMD_DTM2, _textAa.ink(), /*invert=*/true);
    _oldPlaneValid = true;
    return;
  }

  _grayImagePass = false;
  _absoluteInput = false;
  _directGrayPass = false;
  _grayBaseValid = false;
  _absoluteGrayPlanes = false;
  if (!bw) {
    _needFullClear = true;
    _oldPlaneValid = false;
    return;
  }
  // Re-seed the OLD plane (0x10) with the clean B/W frame the reader restored —
  // same rationale as the UC8179 sibling. (displayGray already restored the base
  // to both planes; this covers callers that reach cleanup by another route.)
  streamPlane(bus, CMD_DTM1, bw);
  _oldPlaneValid = true;
  // RAM restoration does not cancel a requested physical clean.
}

// Per-board config injection, same idiom as the other drivers: define
// `const Uc8279X4Config& yourConfig();` in namespace freeink and build with
// -DFREEINK_UC8279_X4_CONFIG=yourConfig.
#ifdef FREEINK_UC8279_X4_CONFIG
const Uc8279X4Config& FREEINK_UC8279_X4_CONFIG();
static const Uc8279X4Config& uc8279X4ActiveConfig() { return FREEINK_UC8279_X4_CONFIG(); }
#else
static const Uc8279X4Config& uc8279X4ActiveConfig() {
  // Stock X4C screenType=2 uses the same 800x600/120-gate UC8279 configuration.
  return uc8279X4DefaultConfig();
}
#endif

PanelDriver& uc8279X4Driver() {
  static Uc8279X4Driver instance(uc8279X4ActiveConfig());
  return instance;
}

void Uc8279X4Driver::refreshVcom(EpdBus& bus) {
  if (!_s3Stock) return;
  // The measurement needs a freshly reset, powered controller; begin() leaves
  // the driver as after a reset, with a full clean owed to the next paint.
  begin(bus);
  powerOnIfNeeded(bus, " 8279x4_vcom_PON");
  ucRecordVcomReading(bus, ucvcom::X4_WINDOW);
  _vcomDc = ucVcomFromHistory(VCOM_FALLBACK);
  _vcomDefault = false;
}

}  // namespace freeink
