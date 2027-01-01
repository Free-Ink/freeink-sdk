#include "Ssd2677Driver.h"

#include <BoardConfig.h>

#if FREEINK_DEVICE_PICCO || FREEINK_DEVICE_STICKY

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>

#include "../lut/Ssd2677Luts.h"
#include "esp_heap_caps.h"

namespace freeink {
namespace {

constexpr unsigned long kPowerBusyGraceMs = 10;

struct InitCmd {
  uint8_t cmd;
  uint8_t len;
  uint8_t delayMs;
  bool waitBusy;
  uint8_t data[9];
};

// SE0400NQW47 init list (stock table at DROM 0x3c8246b4, run by FUN_4200b868).
constexpr InitCmd kPiccoInit[] = {
    {0x00, 2, 10, false, {0x27, 0x09}},
    {0x83, 9, 0, false, {0x00, 0x00, 0x03, 0x1F, 0x00, 0xC8, 0x02, 0xA8, 0x01}},
    {0x01, 6, 0, false, {0x07, 0xF0, 0x22, 0x20, 0x78, 0x22}},
    {0x06, 4, 0, false, {0x0F, 0x8B, 0x93, 0xC1}},
    {0xE7, 1, 0, false, {0xC1}},
    {0x50, 1, 0, false, {0x77}},
    {0x62, 8, 0, false, {0x98, 0x98, 0x98, 0x75, 0xCA, 0xB2, 0x98, 0x7E}},
    {0xE0, 1, 0, false, {0x10}},
    {0x65, 4, 0, false, {0x00, 0x00, 0x00, 0x00}},
    {0x30, 1, 0, false, {0x04}},
    {0x82, 1, 0, false, {0x28}},
    {0xE9, 1, 0, false, {0x01}},
};

// Sticky SSD2677 init list (Seeed stock v1.2.0, ssd2677_init_otp, table at DROM
// 0x3c292494). No LUT upload: waveforms come from OTP (see latchOtpWaveform).
constexpr InitCmd kStickyInit[] = {
    {0x00, 2, 0, true, {0x2F, 0x0E}},
    {0x06, 4, 0, false, {0x0F, 0x8B, 0x93, 0xC1}},
    {0xE7, 1, 0, false, {0xC1}},
    {0x30, 1, 0, false, {0x08}},
    {0x50, 1, 0, false, {0x77}},
    {0x62, 8, 0, false, {0x76, 0x76, 0x76, 0x5A, 0x9D, 0x8A, 0x76, 0x62}},
    {0x61, 4, 0, false, {0x03, 0x20, 0x02, 0xA8}},
    {0xE0, 1, 0, false, {0x10}},
    {0x65, 4, 0, false, {0x00, 0x00, 0x00, 0x00}},
    {0xE9, 1, 0, true, {0x01}},
};

// Stock's OTP waveform codes (0xE6) for 21..30 C: full 0xEE, partial 0x19.
// Fixed room-temperature bucket. Stock reads the panel temperature
// (CMD 0x40, a half-duplex read the shared SPI bus can't do mid-run) and picks
// E8/EB/EE/F1 and 08/0F/19/23 by <11/11-20/21-30/>=31 C.
constexpr uint8_t OTP_FULL_ROOM = 0xEE;
constexpr uint8_t OTP_FAST_ROOM = 0x19;
constexpr uint8_t OTP_GRAY_ROOM = 0xFA;  // stock: 0xF1 at 15 C and below, else 0xFA
// Sticky text AA: stock has none for this panel, so the overlay pass uploads the
// Picco SE0400NQW47's stock AA waveform (slot 5) over the latched OTP one. It
// was tuned for the Picco's glass, not the Sticky's.
constexpr const unsigned char* kStickyAaLut = lut_picco_se0400_gray;
// Picco overlay AA: its own copy of that table, which lightens each gray level
// one frame less. A build without the Picco never runs the Picco pass, so it
// names the stock table again and does not link the copy.
#if FREEINK_DEVICE_PICCO
constexpr const unsigned char* kPiccoAaLut = lut_picco_se0400_gray_reader;
#else
constexpr const unsigned char* kPiccoAaLut = lut_picco_se0400_gray;
#endif
// Never a stock OTP code: makes the next latch re-run reset + init.
constexpr uint8_t LATCH_REINIT = 0xFF;

bool isSticky() {
#if FREEINK_DEVICE_STICKY
  return BoardConfig::ACTIVE.board == BoardConfig::Board::Sticky;
#else
  return false;
#endif
}

constexpr uint8_t CMD_DATA = 0x10;
constexpr uint8_t CMD_LUT = 0x20;
constexpr uint8_t CMD_POWER_ON = 0x04;
constexpr uint8_t CMD_POWER_OFF = 0x02;
constexpr uint8_t CMD_REFRESH = 0x12;
constexpr uint8_t CMD_DEEP_SLEEP = 0x07;
constexpr uint16_t LUT_LEN = 535;

// Spread four bits into the even positions.
constexpr uint8_t kSpreadNibble[] = {0x00, 0x01, 0x04, 0x05, 0x10, 0x11, 0x14, 0x15,
                                     0x40, 0x41, 0x44, 0x45, 0x50, 0x51, 0x54, 0x55};

constexpr auto kSpreadByte = [] {
  std::array<uint16_t, 256> table{};
  for (size_t i = 0; i < table.size(); ++i) {
    table[i] = (kSpreadNibble[i >> 4] << 8) | kSpreadNibble[i & 15];
  }
  return table;
}();

// 8 pixels of old + new -> two bytes of 2-bit pixels, old in the high bit,
// MSB-first (stock FUN_422869b4).
inline __attribute__((always_inline)) void packPixels(uint8_t high, uint8_t low, uint8_t* out) {
  const uint16_t pixels = (kSpreadByte[high] << 1) | kSpreadByte[low];
  out[0] = static_cast<uint8_t>(pixels >> 8);
  out[1] = static_cast<uint8_t>(pixels);
}

void packSpan(const uint8_t* hi, const uint8_t* lo, uint32_t count, uint8_t* out, bool exclusive) {
  if (hi && lo && !exclusive) {
    for (uint32_t i = 0; i < count; ++i) {
      packPixels(hi[i], lo[i], out + 2 * i);
    }
    return;
  }
  // A null plane is all white (0xFF), stock's begin-time seed.
  for (uint32_t i = 0; i < count; ++i) {
    const uint8_t low = lo ? lo[i] : 0xFF;
    const uint8_t high = hi ? hi[i] : 0xFF;
    packPixels(exclusive ? static_cast<uint8_t>(high & ~low) : high, low, out + 2 * i);
  }
}

// Arduino SPI reads the transmit buffer as 32-bit words. Use it under the bus transaction.
alignas(uint32_t) uint8_t packedChunk[1024];
constexpr uint32_t chunkPairs = sizeof(packedChunk) / 2;

void appendPacked(EpdBus::Transaction& txn, uint32_t& filled, const uint8_t* hi, const uint8_t* lo, uint32_t size,
                  bool exclusive = false) {
  for (uint32_t offset = 0; offset < size;) {
    const uint32_t count = std::min(size - offset, chunkPairs - filled);
    packSpan(hi ? hi + offset : nullptr, lo ? lo + offset : nullptr, count, packedChunk + 2 * filled, exclusive);
    offset += count;
    filled += count;
    if (filled == chunkPairs) {
      txn.writeBytes(packedChunk, sizeof(packedChunk));
      filled = 0;
    }
  }
}

void sendWhiteClear(EpdBus& bus, uint32_t planeSize) {
  bus.cmd(CMD_DATA);
  auto txn = bus.beginTxn();
  memset(packedChunk, 0x55, sizeof(packedChunk));
  for (uint32_t remaining = planeSize * 2; remaining != 0;) {
    const uint32_t count = std::min<uint32_t>(remaining, sizeof(packedChunk));
    txn.writeBytes(packedChunk, count);
    remaining -= count;
  }
}

// 6-bit LUT count: value bits 0..5 on byte bits 4,7,6,1,0,3, active-low.
inline int lutCount(uint8_t v) {
  static constexpr uint8_t bits[6] = {4, 7, 6, 1, 0, 3};
  int n = 0;
  for (int i = 0; i < 6; ++i) n |= ((~v >> bits[i]) & 1) << i;
  return n;
}

}  // namespace

int ssd2677LutDose(const unsigned char* lut, unsigned table) {
  // Level byte, active-low: white drive on bits 5/3/1, black on bits 2/0/6 (see Ssd2677Luts.h).
  static constexpr uint8_t white[3] = {5, 3, 1}, black[3] = {2, 0, 6};
  int dose = 0;
  for (unsigned group = 0; group < 8; ++group) {
    const unsigned char* g = lut + 7 + table * 88 + group * 11;
    int net = 0;
    for (unsigned phase = 0; phase < 8; ++phase) {
      if (phase % 4 == 3) continue;
      const uint8_t levels = pgm_read_byte(&g[1 + phase / 4]);
      const int frames = lutCount(pgm_read_byte(&g[3 + phase]));
      if (!((levels >> black[phase % 4]) & 1)) net += frames;
      if (!((levels >> white[phase % 4]) & 1)) net -= frames;
    }
    dose += net * lutCount(pgm_read_byte(&g[0]));
  }
  return dose;
}

uint32_t Ssd2677Driver::spiHz() const {
  return BoardConfig::ACTIVE.displaySpiHz != 0 ? BoardConfig::ACTIVE.displaySpiHz : 20000000;
}

PanelGeometry Ssd2677Driver::geometry() const {
  const uint16_t w = BoardConfig::ACTIVE.displayWidth;
  const uint16_t h = BoardConfig::ACTIVE.displayHeight;
  return {w, h, static_cast<uint16_t>(w / 8), static_cast<uint32_t>(w / 8) * h};
}

void Ssd2677Driver::initPanel(EpdBus& bus) {
  settlePower(bus);
  if (isSticky()) {
    // Stock reset: RST low 20 ms, then 10 ms before talking to the panel.
    const int8_t rst = bus.pins().rst;
    digitalWrite(rst, LOW);
    delay(20);
    digitalWrite(rst, HIGH);
    delay(10);
  } else {
    bus.reset();
  }
  bus.waitBusy(" SSD2677 reset");
  const InitCmd* list = isSticky() ? kStickyInit : kPiccoInit;
  const size_t count = isSticky() ? sizeof(kStickyInit) / sizeof(kStickyInit[0]) : sizeof(kPiccoInit) / sizeof(kPiccoInit[0]);
  for (size_t i = 0; i < count; ++i) {
    const InitCmd& c = list[i];
    bus.cmd(c.cmd);
    bus.data(c.data, c.len);
    if (c.delayMs) delay(c.delayMs);
    if (c.waitBusy) bus.waitBusy(" SSD2677 init");
  }
  // Sticky's final command already waits for completion. Keep the final
  // wait for init tables without a per-command wait on their last entry.
  if (!list[count - 1].waitBusy) bus.waitBusy(" SSD2677 init");
  _needsPowerOn = true;
  _latchedWaveform = 0;
  _imageRetained = false;
}

// Sticky: select the OTP waveform for the next frame (stock
// ssd2677_latch_*_waveform). Stock re-runs reset + init whenever the waveform
// changes, then latches it before the frame data.
void Ssd2677Driver::latchOtpWaveform(EpdBus& bus, uint8_t code) {
  // The latch precedes sendPacked(), even when no reset is needed.
  settlePower(bus);
  if (_latchedWaveform != 0 && _latchedWaveform != code) initPanel(bus);
  bus.cmd(0xE0);
  bus.data(0x12);
  bus.cmd(0xE6);
  bus.data(code);
  bus.cmd(0xA5);
  bus.waitBusy(" SSD2677 latch");
  delay(10);
  _latchedWaveform = code;
}

void Ssd2677Driver::begin(EpdBus& bus) {
  initPanel(bus);
  const PanelGeometry g = geometry();
  // End the previous loan before allocate() can replace the AA storage.
  // Release any standalone fallback so the larger allocation can retry.
  if (!_textAa.ready()) free(_lsb);
  _lsb = nullptr;
  _textAa.allocate(true, g.widthBytes, g.height);

  _needsInitialFull = true;
  _glassUnknown = true;
  _grayHistory = GrayHistory::None;
  _grayMaskReady = false;
  // Retained old-plane: this panel takes old+new as one 2bpp burst, so the old
  // plane must exactly equal what is physically on the glass. The host can't
  // supply it — CrossPoint builds single-buffer (EINK_DISPLAY_SINGLE_BUFFER_MODE),
  // so `prev` is always null — so the driver keeps its own, exactly like stock
  // (its old buffer at obj+0x1020). Seed it white (0xFF), matching stock's
  // FUN_4200b07c(obj, 0xFF) in panel begin, so the first full clears any image.
  const uint32_t size = geometry().bufferSize;
  if (!_old) _old = static_cast<uint8_t*>(heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (_old) memset(_old, 0xFF, size);
  _textAa.setShownBase(_old);
}

void Ssd2677Driver::display(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, RefreshMode mode, bool turnOff) {
  (void)prev;  // unused: single-buffer host passes null; we track our own old plane
  _imageRetained = false;
  const uint32_t size = geometry().bufferSize;
  // First paint after init clears the panel with the full waveform (stock forces
  // mode 0 on the first frame).
  if (_needsInitialFull) mode = RefreshMode::Full;
  // Gray pixels left by the last gray pass start opposite their target so the
  // differential waveform drives each of them.
  if (_grayHistory == GrayHistory::Text) {
    // Text gray is white in the baseline and set in ink. For a black
    // target it already starts white; for a white target clear that bit.
    // Solid black is already zero, and white has no ink.
    const auto* ink = _textAa.ink();
    for (uint32_t i = 0; i < size; ++i)
      _old[i] &= static_cast<uint8_t>(~(fb[i] & ink[i]));
  } else if (_grayHistory == GrayHistory::Overlay && _old && _lsb) {
    for (uint32_t i = 0; i < size; ++i)
      _old[i] = (_old[i] & ~_lsb[i]) | (~fb[i] & _lsb[i]);
  }
  _grayHistory = GrayHistory::None;
  _textAa.invalidate();
  if (isSticky()) {
    // OTP waveforms: a full refresh sends old == new (every pixel driven to its
    // level) and powers off; a fast one diffs against the retained old plane
    // and keeps the rails on (stock). There is no power-off wait to defer.
    // Differential refresh needs a real previous frame. On allocation failure,
    // send old == new with the full waveform so black pixels can still clear.
    const bool fast = mode == RefreshMode::Fast && _old != nullptr;
    latchOtpWaveform(bus, fast ? OTP_FAST_ROOM : OTP_FULL_ROOM);
    sendPacked(bus, fast ? _old : fb, fb);
    refreshWith(bus, nullptr, !fast || turnOff, fb);
    _needsInitialFull = false;
    return;
  }
  // Old plane = our retained last-displayed frame (seeded white in begin). A
  // differential refresh needs old to match the glass; without this the panel
  // would see old==new on every incremental update and move nothing (the whole
  // reason non-full frames ghosted). _old == nullptr (alloc failed) falls back to
  // an all-white old plane in sendPacked.
  if (!_old) mode = RefreshMode::Full;
  // The first frame after a book page still erases reading-depth blacks, so it
  // keeps the reading waveform (reader menu, footnotes over a page).
  const bool reading = _readerRefresh || _afterReader;
  _afterReader = _readerRefresh;
  // BOOX presents book pages and UI screen redraws with mode 2 and powers off;
  // only small interaction updates (highlight moves) use mode 3 with the rails on.
  // A redraw changes over 1/8 of the frame.
  if (_glassUnknown && _old) {
    // First paint after begin(): the glass holds whatever was shown before
    // (the sleep screen after a wake), not the white the old plane is seeded
    // with. Clean to white first, with every pixel taken as black so each one
    // gets the white drive; the paint below then starts from white.
    settlePower(bus);
    sendWhiteClear(bus, size);
    refreshWith(bus, lut_picco_se0400_full, true);
    memset(_old, 0xFF, size);
  }
  _glassUnknown = false;
  bool redraw = reading;
  if (mode == RefreshMode::Fast && !redraw && _old) {
    constexpr uint32_t scanBlockBytes = 256;
    const uint32_t redrawThreshold = size / 8;
    uint32_t changed = 0;
    // Check once per block so sparse updates keep a simple inner loop.
    for (uint32_t i = 0; i < size && changed <= redrawThreshold;) {
      const uint32_t end = i + std::min(scanBlockBytes, size - i);
      for (; i < end; ++i) changed += _old[i] != fb[i];
    }
    redraw = changed > redrawThreshold;
  }
  // Undriven blacks fade: on a dark background erased white text shows as deeper
  // black, and in UI dither old dots show through. Drive every black pixel as
  // white-to-black so old and fresh black match. In light mode only on UI redraws,
  // and only where the frame changed: re-driving static text and reader pages
  // builds up ghosts.
  if (mode == RefreshMode::Fast && (_darkBackground || (redraw && !reading)) && _old) {
    for (uint32_t i = 0; i < size; ++i)
      if (_darkBackground || _old[i] != fb[i]) _old[i] |= static_cast<uint8_t>(~fb[i]);
  }
  // Real old plane for every mode: old == new gives each pixel the no-change drive.
  sendPacked(bus, _old, fb);
  const auto* fastLut = redraw ? lut_picco_se0400_fast : lut_picco_se0400_mode3;
  const bool keepPower = mode == RefreshMode::Fast && !redraw;
  // Like text AA, a fast reader page can return while power-off settles.
  // The first UI frame also uses the reader LUT, but still waits for power-off.
  const bool deferOff = mode == RefreshMode::Fast && _readerRefresh && !turnOff;
  refreshWith(bus, mode == RefreshMode::Fast ? fastLut : lut_picco_se0400_full, !keepPower && !deferOff, fb);
  if (deferOff) powerOffLater(bus);
  _needsInitialFull = false;
}

void Ssd2677Driver::sendPacked(EpdBus& bus, const uint8_t* hi, const uint8_t* lo, bool exclusive) {
  const PanelGeometry g = geometry();
  // Picco reads one contiguous span; Sticky reads one row at a time, bottom first.
  const uint32_t spanSize = isSticky() ? g.widthBytes : g.bufferSize;
  settlePower(bus);
  bus.cmd(CMD_DATA);
  auto txn = bus.beginTxn();
  uint32_t filled = 0;
  for (uint32_t end = g.bufferSize; end != 0; end -= spanSize) {
    const uint32_t offset = end - spanSize;
    appendPacked(txn, filled, hi ? hi + offset : nullptr, lo ? lo + offset : nullptr, spanSize, exclusive);
  }
  if (filled) txn.writeBytes(packedChunk, 2 * filled);
}

// Waits out a power command that was sent without waiting. Every path that
// talks to the panel passes through here first.
void Ssd2677Driver::settlePower(EpdBus& bus) {
  if (!_powerSettling) return;
  _powerSettling = false;
  // BUSY needs a moment to assert after the command. Once it has had that, an
  // idle line means the command finished; waitBusy would spend 100 ms looking
  // for an assertion that already came and went.
  while (millis() - _powerCommandMs < kPowerBusyGraceMs) delay(1);
  if (bus.isBusy()) bus.waitBusy(" SSD2677 power settle");
}

void Ssd2677Driver::powerOffBetweenFrames(EpdBus& bus) {
  settlePower(bus);
  if (_needsPowerOn) return;
  bus.cmd(CMD_POWER_OFF);
  bus.data(0x00);
  bus.waitBusy(" SSD2677 power off");
  _needsPowerOn = true;
}

// Sends power-off and returns; the next panel access waits for it.
void Ssd2677Driver::powerOffLater(EpdBus& bus) {
  settlePower(bus);
  if (_needsPowerOn) return;
  bus.cmd(CMD_POWER_OFF);
  bus.data(0x00);
  _powerCommandMs = millis();
  _powerSettling = true;
  _needsPowerOn = true;
}

void Ssd2677Driver::preparePowerOn(EpdBus& bus) {
  if (_needsInitialFull || !_needsPowerOn) return;
  // A speculative request must not stall composition behind the last power-off.
  // Observe the same BUSY assertion grace as settlePower(). If still pending,
  // leave it for the normal display path.
  if (_powerSettling && (millis() - _powerCommandMs < kPowerBusyGraceMs || bus.isBusy())) return;
  bus.cmd(CMD_POWER_ON);
  _powerCommandMs = millis();
  _powerSettling = true;
  _needsPowerOn = false;
}

void Ssd2677Driver::powerOn(EpdBus& bus) {
  settlePower(bus);
  if (_needsPowerOn) {
    bus.cmd(CMD_POWER_ON);
    bus.waitBusy(" SSD2677 power on");
    _needsPowerOn = false;
  }
}

void Ssd2677Driver::startRefresh(EpdBus& bus, const unsigned char* lut) {
  settlePower(bus);
  if (lut) {
    bus.cmd(CMD_LUT);
    bus.data(lut, LUT_LEN);
  }
  powerOn(bus);
  bus.cmd(CMD_REFRESH);
  bus.data(0x00);
}

void Ssd2677Driver::refreshWith(EpdBus& bus, const unsigned char* lut, bool turnOff, const uint8_t* bw) {
  startRefresh(bus, lut);
  // Both planes are in controller RAM. Save the B/W frame while the panel drives.
  if (bw && _old) memcpy(_old, bw, geometry().bufferSize);
  bus.waitRefreshComplete("refresh");
  if (turnOff) powerOffBetweenFrames(bus);
}

bool Ssd2677Driver::ensureLsb() {
  // Image planes and the separate overlay's correction mask outlive the
  // renderer's buffer. Neither coexists with a displayed text page.
  if (_textAa.ready()) {
    _lsb = _textAa.borrowIdleInk();
    return _lsb != nullptr;
  }
  if (!_lsb) _lsb = static_cast<uint8_t*>(heap_caps_malloc(geometry().bufferSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  return _lsb != nullptr;
}

void Ssd2677Driver::copyGrayscaleLsb(EpdBus& bus, const uint8_t* lsb) {
  (void)bus;
  if (_textAa.active()) { _textAa.stage(0, lsb, 0, geometry().height); return; }
  if (!lsb) return;
  _imageRetained = false;
  if (!_absoluteGray) ensureLsb();
  _grayMaskReady = false;
  if (_lsb) memcpy(_lsb, lsb, geometry().bufferSize);
}

void Ssd2677Driver::beginGrayscale(EpdBus& bus, const uint8_t* fb, GrayscaleMode mode, RefreshMode fallback,
                                   bool turnOff) {
  _imageRetained = false;
  if (mode == GrayscaleMode::Overlay && _readerRefresh && _textAa.ready()) {
    // The page is presented by displayGray; only a clean needs its own refresh.
    if (fallback != RefreshMode::Fast || _needsInitialFull) display(bus, fb, nullptr, fallback, false);
    _absoluteGray = false;
    _textAa.begin(fb);
    // Sticky must clear a latched OTP waveform before using the RAM text
    // table. Reset before preparing power so it doesn't undo the power-on.
    if (isSticky() && _latchedWaveform != 0 && _latchedWaveform != LATCH_REINIT) initPanel(bus);
    // AA commits to the turn: finish any preceding power-off, but leave an
    // already prepared power-on running while the caller renders the planes.
    if (_needsPowerOn) {
      settlePower(bus);
      preparePowerOn(bus);
    }
    return;
  }
  _textAa.invalidate();
  _absoluteGray = mode == GrayscaleMode::Absolute;
  if (_absoluteGray) {
    _grayHistory = GrayHistory::None;
    // The caller still has the B/W base here. On allocation failure display it
    // before the renderer reuses its framebuffer for the two image planes.
    if ((!isSticky() && !_old) || !ensureLsb()) display(bus, fb, nullptr, RefreshMode::Full, true);
    return;
  }
  if (isSticky() && mode == GrayscaleMode::Overlay && fallback == RefreshMode::Fast && !_needsInitialFull && _old) {
    // Give every incoming ink pixel the stock white-to-black pulse, even if
    // the last B/W base called it black before AA lightened it. For incoming
    // white, keep the real prior bit so old ink clears and blank paper holds.
    // The synchronous display below replaces this transition mask with fb.
    const uint32_t size = geometry().bufferSize;
    for (uint32_t i = 0; i < size; ++i) _old[i] |= static_cast<uint8_t>(~fb[i]);
  }
  displayGrayscaleBase(bus, fb, fallback, turnOff);
}

void Ssd2677Driver::copyGrayscaleMsb(EpdBus& bus, const uint8_t* msb) {
  if (_textAa.active()) { _textAa.stage(1, msb, 0, geometry().height); return; }
  if (!msb || !_lsb) return;
  if (_absoluteGray) {
    if (isSticky()) {
      latchOtpWaveform(bus, OTP_GRAY_ROOM);
      sendPacked(bus, msb, _lsb);
    } else if (_old) {
      // Stock powers on before the image upload. Stage it until presentation
      // so cancellation during plane upload never leaves the rails on. The MSB
      // approximates the new B/W state. Force a full refresh even on cancellation
      // because the previous B/W history is no longer available.
      memcpy(_old, msb, geometry().bufferSize);
      _needsInitialFull = true;
    }
    return;
  }
  // Sticky: the B/W base latched an OTP waveform (E0 12 / E6 / A5). Re-run reset
  // + init so the gray LUT runs from the same controller state as on the Picco,
  // which never latches one. Reset leaves the glass as it is.
  if (isSticky()) initPanel(bus);
  // Stock (0x4228b030): MSB mask in the high bit, LSB mask in the low bit.
  // The Picco's stock AA powers on before the upload (0x4200bad0).
  if (!isSticky()) powerOn(bus);
  // The gray table lightens code 01 by 3 frames and code 10 by 4 (the Picco's
  // own copy: 2 and 3) and leaves code 11 undriven. Dark pixels set both masks,
  // so they go out as 01; light pixels (MSB only) stay 10.
  sendPacked(bus, msb, _lsb, true);
  if (!isSticky()) {
    // The vendor retains the MSB mask to correct the next B/W transition.
    memcpy(_lsb, msb, geometry().bufferSize);
    _grayMaskReady = true;
  }
}

bool Ssd2677Driver::displayGrayscaleWindow(EpdBus& bus, const uint8_t* fb, uint16_t x, uint16_t y, uint16_t w,
                                           uint16_t h) {
  if (!canUpdateGrayscaleWindow() || !_textAa.beginWindow(fb, x, y, w, h)) return false;
  displayGray(bus, fb, /*turnOff=*/true, nullptr, /*factoryMode=*/false);
  return _textAa.onPanel();
}

void Ssd2677Driver::displayGray(EpdBus& bus, const uint8_t* fb, bool turnOff, const unsigned char* lut,
                                bool factoryMode) {
  (void)lut;
  (void)factoryMode;
  if (_textAa.active()) {
    if (!_textAa.compose()) {
      _textAa.invalidate();
      _needsInitialFull = true;
      powerOffLater(bus);  // beginGrayscale started the power-on
      return;
    }
    // Text codes: white plane in the high bit, gray / driven-white plane in the low bit.
    // sendPacked settles a prepared power-on. Sticky window updates skip
    // beginGrayscale and still power on in startRefresh after the upload.
    if (!isSticky()) powerOn(bus);
    sendPacked(bus, _textAa.high(), _textAa.low());
    const auto* text = lut_picco_se0400_text;
    startRefresh(bus, text);
    const bool sawBusy = bus.isBusy();
    // Both planes are in controller RAM; update charge while the glass drives.
    _lsb = nullptr;  // finish() reclaims the ink plane, even if the refresh times out
    _textAa.finish(ssd2677LutDose(text, 1), ssd2677LutDose(text, 2), ssd2677LutDose(text, 3),
                   ssd2677LutDose(text, 4));
    // If BUSY already went active and cleared, there's no new edge to wait for.
    if (!sawBusy || bus.isBusy()) bus.waitRefreshComplete("refresh");
    if (bus.isBusy()) {
      _textAa.invalidate();
      _grayHistory = GrayHistory::None;
      _grayMaskReady = false;
      // Reset the timed-out controller before the next paint writes frame data.
      initPanel(bus);
      _needsInitialFull = _glassUnknown = true;
      return;
    }
    if (isSticky()) _latchedWaveform = LATCH_REINIT;
    // Preserve Sticky's blocking shutdown for explicit requests and window updates.
    if (isSticky() && (turnOff || !_readerRefresh)) powerOffBetweenFrames(bus);
    else powerOffLater(bus);
    // finish() and beginWindow() maintain _old and ink together. Staging
    // another page leaves both intact, even if the caller cancels it.
    _grayHistory = _old ? GrayHistory::Text : GrayHistory::None;
    if (!_old) _needsInitialFull = true;
    _grayMaskReady = false;
    _afterReader = true;  // the next B/W frame erases reading-depth ink
    return;
  }
  if (_absoluteGray) {
    _absoluteGray = false;
    if (!_lsb || (!isSticky() && !_old)) return;  // beginGrayscale presented the B/W fallback.
    // Stock powers off after the image. The glass now holds gray a differential
    // refresh can't clear, so the next B/W frame is a full one.
    if (isSticky()) {
      refreshWith(bus, nullptr, true);
    } else {
      powerOn(bus);
      sendPacked(bus, _old, _lsb);
      refreshWith(bus, lut_picco_se0400_image, turnOff);
      _imageRetained = true;
    }
    _needsInitialFull = true;
    return;
  }
  if (isSticky()) {
    // Overlay (AA): the base is on the glass and the masks are in controller
    // RAM; nudge them gray with the uploaded AA waveform. That replaces the
    // latched OTP waveform, so the next frame re-runs init before latching.
    if (!_lsb) return;  // nothing staged; `fb` may hold a gray plane by now
    refreshWith(bus, kStickyAaLut, turnOff);
    _latchedWaveform = LATCH_REINIT;
    return;
  }
  if (!_lsb) {  // planes never staged: plain B/W
    // An inverted base is already on the glass; `fb` holds the logical frame.
    if (!_darkBackground) display(bus, fb, nullptr, RefreshMode::Full, turnOff);
    return;
  }
  refreshWith(bus, kPiccoAaLut, true);
  _grayHistory = _grayMaskReady ? GrayHistory::Overlay : GrayHistory::None;
  _grayMaskReady = false;
  // Preserve the base outside the gray mask; masked pixels are driven on the next frame.
}

#if FREEINK_DEVICE_PICCO
bool Ssd2677Driver::displayRetainedGrayscaleOverlay(EpdBus& bus, const uint8_t* fb, uint16_t x, uint16_t y,
                                                    uint16_t w, uint16_t h) {
  const PanelGeometry g = geometry();
  if (!_imageRetained || !w || !h || x >= g.width || y >= g.height || w > g.width - x || h > g.height - y)
    return false;
  // Resend the image planes with the rectangle's pixels taken from fb (black 00, white 11).
  powerOn(bus);
  if (!fb) {
    sendPacked(bus, _old, _lsb);
  } else {
    const uint16_t lastPixel = x + w - 1;
    const uint16_t firstByte = x / 8;
    const uint16_t lastByte = lastPixel / 8;
    const uint8_t firstMask = 0xFF >> (x % 8);
    const uint8_t lastMask = 0xFF << (7 - lastPixel % 8);
    bus.cmd(CMD_DATA);
    auto txn = bus.beginTxn();
    uint32_t filled = 0;
    const auto appendEdge = [&](uint32_t i, uint8_t mask) {
      const uint8_t bw = fb[i] & mask;
      const uint8_t hi = (_old[i] & ~mask) | bw;
      const uint8_t lo = (_lsb[i] & ~mask) | bw;
      appendPacked(txn, filled, &hi, &lo, 1);
    };
    uint32_t offset = 0;
    for (uint32_t row = y; row < y + h; ++row) {
      const uint32_t first = row * g.widthBytes + firstByte;
      const uint32_t last = row * g.widthBytes + lastByte;
      appendPacked(txn, filled, _old + offset, _lsb + offset, first - offset);
      if (first == last) {
        appendEdge(first, firstMask & lastMask);
      } else {
        appendEdge(first, firstMask);
        appendPacked(txn, filled, fb + first + 1, fb + first + 1, last - first - 1);
        appendEdge(last, lastMask);
      }
      offset = last + 1;
    }
    appendPacked(txn, filled, _old + offset, _lsb + offset, g.bufferSize - offset);
    if (filled) txn.writeBytes(packedChunk, 2 * filled);
  }
  refreshWith(bus, lut_picco_se0400_image, true);
  return true;
}
#endif

void Ssd2677Driver::cleanupGrayscaleBuffers(EpdBus& bus, const uint8_t* bw) {
  // A skipped text pass still owes the caller its deferred B/W page.
  if (_textAa.active()) display(bus, bw ? bw : _textAa.base(), nullptr, RefreshMode::Fast, true);
}

// Measured on a Picco (SE0400NQW47) with a gray chart through the sleep image
// path: dark and light gray at about 0.36 and 0.78 of the way from black to
// white. The Sticky's glass is not measured and keeps even spacing.
void Ssd2677Driver::imageGrayLevels(uint8_t levels[4]) const {
  if (isSticky()) {
    PanelDriver::imageGrayLevels(levels);
    return;
  }
  levels[0] = 0;
  levels[1] = 92;
  levels[2] = 199;
  levels[3] = 255;
}

void Ssd2677Driver::deepSleep(EpdBus& bus) {
  _textAa.invalidate();
  powerOffBetweenFrames(bus);
  // Stock (FUN_4200b608): 0x07 with the 0xA5 check code.
  bus.cmd(CMD_DEEP_SLEEP);
  bus.data(0xA5);
  _needsPowerOn = true;
  _needsInitialFull = true;
}

PanelDriver& ssd2677Driver() {
  static Ssd2677Driver instance;
  return instance;
}

}  // namespace freeink

#endif  // FREEINK_DEVICE_PICCO || FREEINK_DEVICE_STICKY
