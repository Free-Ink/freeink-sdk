#pragma once

#include "X4ProTextAa.h"

// SSD1677 panel driver — Xteink X4 and the Silkscreen ESP32-S3 board (both drive
// an 800x480 GDEQ0426T82 over the same controller). B/W with software 2-bit
// grayscale via a custom LUT, dual-RAM (BW 0x24 / RED 0x26) differential fast
// refresh. Active-HIGH BUSY.
//
// Nothing device-specific is hardcoded in the driver: geometry and SPI clock
// come from BoardConfig, and every tunable waveform value (booster soft-start,
// scan direction, grayscale LUTs, refresh temperature) is supplied through an
// Ssd1677Config. A board reuses the generic driver by passing its own config;
// the firmware just calls the generic EInkDisplay API and gets device behavior.

#include "PanelDriver.h"

namespace freeink {

// Device-tunable SSD1677 waveform/config. A board overrides only what differs.
struct Ssd1677Config {
  uint8_t booster[5];            // booster soft-start (CMD 0x0C)
  uint8_t driverOutputScan;      // CMD 0x01 base scan byte (0x02); mirrorY ORs TB
  uint8_t borderWaveformInit;    // CMD 0x3C value written during controller init
  uint8_t halfRefreshTemp;       // temperature byte written for HALF refresh
  const unsigned char* grayLut;  // 110 bytes; stock Picco gray tables contain only 105 waveform bytes
  // Absolute Display Update Control 2 (0x22) sequence values, per refresh type.
  // 0 = use the driver's built-in X4 values (incremental, keeps the panel powered
  // between fast refreshes). A panel whose OTP waveform isn't selected by the X4
  // values supplies its vendor-published values here — they pick the waveform
  // (full vs partial/DU), load temperature, and self-cycle power. Setting these
  // makes fast refreshes use the panel's real DU waveform instead of running the
  // full waveform every time. (e.g. Sticky: full 0xF7 / fast 0xFF, from Seeed's
  // SSD1677 driver.) Ignored while a custom grayscale LUT is active.
  uint8_t fullSeqOverride = 0;  // FULL refreshes
  uint8_t fastSeqOverride = 0;  // FAST (UI) refreshes
  uint8_t halfSeqOverride = 0;  // HALF refreshes; 0 falls back to fullSeqOverride
  // Border waveform (CMD 0x3C) re-written per refresh in the seqOverride path so
  // it tracks the refresh mode (vendor parity); without this a partial/DU refresh
  // leaves the border driven dark (Sticky's black ring). 0 = keep the init value.
  // Only consulted when fullSeqOverride / fastSeqOverride are set.
  uint8_t borderWaveformFull = 0;  // FULL refreshes
  uint8_t borderWaveformFast = 0;  // FAST (UI / page-turn) refreshes
  uint8_t borderWaveformHalf = 0;  // HALF refreshes; 0 falls back to borderWaveformFull
  // Border waveform while a custom (grayscale/revert) LUT is loaded. A follow-LUT
  // border value (0x0X) makes the border track a row of the loaded LUT; under the
  // grayscale LUT that drives the border black on every AA refresh. 0x80 (VCOM)
  // holds it undriven at a defined potential. 0 = leave the register untouched.
  uint8_t borderWaveformGray = 0;
  // Power the rails up in a separate activation before a custom-LUT (grayscale/
  // revert) refresh. Boards whose vendor sequences self-power-down after every
  // refresh (Sticky: fast 0xFF) otherwise fold CLOCK_ON|ANALOG_ON into the same
  // activation as the gray waveform; the LUT's 1-frame phases then run while the
  // booster is still ramping and under-drive the grays (lighter AA, mid-grays
  // collapsing toward B/W). The X4 keeps the panel powered between fast
  // refreshes, so it never needs this and keeps stock behavior.
  bool grayPowerUpFirst = false;
  // Configurations supporting the factory four-tone LUT advertise it.
  bool absoluteGrayscale = false;
  // Boards without characterized grayscale waveforms must not advertise AA.
  bool overlayGrayscale = true;
  bool writeSecondUpdateControlByte = false;  // append zero to CMD 0x21
  bool restoreInternalTemperature = false;    // CMD 0x18=0x80 after warmed HALF
  bool blackPulseClean = false;  // HALF: two partials old -> black -> new (Metalio demo)
  // Factory absolute 4-level LUT override; nullptr selects lut_factory_quality.
  // Boards with a per-module voltage tail (Metalio) point this at their copy.
  const unsigned char* factoryGrayLut = nullptr;
  // 110-byte B/W LUT for FAST refreshes, activated with 0xCC instead of the OTP
  // fastSeqOverride; nullptr keeps the OTP waveform.
  const unsigned char* fastLut = nullptr;
  // 110-byte B/W LUTs for FULL / HALF refreshes, for panels whose OTP waveforms
  // are not used. Activated with 0xE4 (FULL, loads temperature) / 0xC4 (HALF,
  // halfRefreshTemp written) instead of the OTP sequences; nullptr keeps OTP.
  const unsigned char* fullLut = nullptr;
  const unsigned char* halfLut = nullptr;
  // Clean retained panel content on first paint, including turnOff requests.
  bool initialHalfRefresh = false;
  const unsigned char* readerFastLut = nullptr;  // FAST while reading; nullptr uses fastLut (stock YRD/OPM use OTP)
  // 110-byte one-pass reader text waveform (LUT0 black, LUT1 held white, LUT2
  // gray, LUT3 white), activated with 0xCC. Supplying one enables the combined
  // text pass on an 800x480 PSRAM board; nullptr leaves it to the board default.
  const unsigned char* textAaLut = nullptr;
  bool piccoStockGrayscale = false;  // YRD/OPM: 105-byte gray tables and OTP reader waveform.
  bool piccoWaveforms = false;  // BOOX panel-specific power sequences.
  // Power the rails down after a custom-LUT gray pass (overlay or absolute)
  // even when the caller keeps power. 0xCC carries no disable bits, so
  // otherwise the gray LUT's VCOM (which overrides the panel's OTP value)
  // stays applied as a DC bias until the next page turn.
  bool grayPowerDownAfter = false;
};

// Standard config (Xteink X4 / GDEQ0426T82). Panel mounting (mirror/180°) is NOT
// a config field — it comes from BoardProfile.orientation so any board injects it
// uniformly. -DFREEINK_DISPLAY_FLIPPED is an alias for mirrorY.
const Ssd1677Config& ssd1677DefaultConfig();

class Ssd1677Driver : public PanelDriver {
 public:
  const char* controllerName() const override { return "SSD1677"; }
  explicit Ssd1677Driver(const Ssd1677Config& cfg = ssd1677DefaultConfig());

  uint32_t spiHz() const override;
  BusyPolarity busyPolarity() const override { return BusyPolarity::ActiveHigh; }
  PanelGeometry geometry() const override;

  void begin(EpdBus& bus) override;
  void deepSleep(EpdBus& bus) override;
  void imageGrayLevels(uint8_t levels[4]) const override;
  void powerOffBetweenFrames(EpdBus& bus) override;

  void display(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, RefreshMode mode, bool turnOff) override;
  // Deferred refresh: displayStart() runs the full update (RAM writes,
  // MASTER_ACTIVATION) and returns while the waveform runs; displayFinish()
  // sleeps out the remainder on the BUSY completion edge. No post-waveform
  // host-frame work on X4 (RED handling is inside displayImpl's async path).
  bool displayStart(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, RefreshMode mode, bool turnOff) override;
  void displayFinish(EpdBus& bus, const uint8_t* fb) override;
  bool supportsAsyncDisplay() const override { return true; }
  void displayWindow(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, uint16_t x, uint16_t y, uint16_t w,
                     uint16_t h, bool turnOff) override;

  void requestResync(uint8_t) override {
    _textAa.invalidate();
    _textAaRestoreOwed = false;
    if (_absoluteInput) _piccoAbsoluteRetained = false;
    _needsGrayClear = true;
    _absoluteInput = false;
  }
  void setBackgroundHint(bool dark) override { _darkBackground = dark; }
  void setReaderRefresh(bool reading) override { _readerRefresh = reading; }
  bool grayscaleWhileInverted() const override;
  void beginGrayscale(EpdBus& bus, const uint8_t* fb, GrayscaleMode mode, RefreshMode fallback, bool turnOff) override;

  void seedPreviousFrame(EpdBus& bus, const uint8_t* buf) override;

  GrayscaleCapabilities grayscaleCapabilities(GrayscaleMode mode = GrayscaleMode::Overlay) const override {
    if (mode == GrayscaleMode::Overlay && _readerRefresh && _textAa.ready())
      return {GrayscaleEncoding::OverlayMasks, GrayscaleBase::Combined, true, false, false};
    if (mode == GrayscaleMode::Absolute && _cfg.absoluteGrayscale)
      return {GrayscaleEncoding::AbsolutePlanes, GrayscaleBase::Combined, true, false, false};
    if (mode != GrayscaleMode::Overlay || !_cfg.overlayGrayscale) return {};
    return {GrayscaleEncoding::OverlayMasks, GrayscaleBase::Separate, true, true, false};
  }
  void copyGrayscaleLsb(EpdBus& bus, const uint8_t* lsb) override;
  void copyGrayscaleMsb(EpdBus& bus, const uint8_t* msb) override;
  void writeGrayscalePlaneStrip(EpdBus& bus, GrayPlane plane, const uint8_t* rows, uint16_t yStart,
                                uint16_t numRows) override;
  void displayGray(EpdBus& bus, const uint8_t* fb, bool turnOff, const unsigned char* lut, bool factoryMode) override;
  void cleanupGrayscaleBuffers(EpdBus& bus, const uint8_t* bw) override;
  bool canUpdateGrayscaleWindow() const override { return _textAa.canUpdateWindow(); }
  bool displayGrayscaleWindow(EpdBus& bus, const uint8_t* fb, uint16_t x, uint16_t y, uint16_t w, uint16_t h) override;
  bool displayRetainedGrayscaleOverlay(EpdBus& bus, const uint8_t* fb, uint16_t x, uint16_t y,
                                       uint16_t w, uint16_t h) override;

  // No grayscaleRevert override. Grayscale exits via cleanupGrayscaleBuffers
  // (RED resync) or a promoted single-pass HALF clean in displayImpl/displayWindow.
  // Stock 7.4.4 has a dedicated grey_revert waveform, but it is not yet ported.
  void setCustomLut(EpdBus& bus, bool enabled, const unsigned char* data) override;

 private:
  // Uploads a 110-byte LUT; silentRow (0..4) has its ten phase-level bytes sent
  // as zero, so that code drives nothing.
  void loadLut(EpdBus& bus, const unsigned char* data, int silentRow, bool writeVcom = true);
  // The X4's AA gray pass skips the stock table's VCOM byte and runs at the VCOM the last OTP waveform
  // loaded. Measured on one X4 with a camera: a room-temperature FAST loads 0x10 (0x2D read back), the
  // table writes 0x30, the value the 90 C waveform loads. At 0x30 the gray refresh added 1.4 camera grey
  // levels to the previous page's ghost, at 0x10 0.4, and the AA tones looked the same. The X4 Pro and
  // the X4 Classic use the same table; they are not measured and keep its VCOM.
  bool grayKeepsPanelVcom() const;
  X4ProTextAa _textAa;
  const unsigned char* _textLut = nullptr;
  uint8_t* _piccoOld = nullptr;
  uint8_t* _piccoGrayMask = nullptr;
  bool _piccoGrayPending = false;
  bool _piccoAbsoluteRetained = false;
  bool _pendingFrameSync = false;
  // X4 Pro / X4 Classic page turns (turnRefresh). The last B/W frame shown, the
  // baseline a turn is diffed against; while _ramHoldsTurn, the controller RAM
  // holds a turn's changed-pixel planes instead of that frame.
  uint8_t* _turnPrev = nullptr;
  bool _turnPrevValid = false;
  bool _ramHoldsTurn = false;
  // X4 Pro: text pages pick one of four waveforms, as stock firmware does.
  TextPagePolicy _textPolicy;
  bool _stockTextPages = false;
  const uint8_t* turnBaseline(const uint8_t* prev) const;
  void rememberFrame(const uint8_t* fb);
  void syncTurnRam(EpdBus& bus);
  void turnRefresh(EpdBus& bus, const uint8_t* fb, const uint8_t* old, bool turnOff, bool async);
  bool _darkBackground = false;
  bool _readerRefresh = false;
  bool _afterReader = false;  // last refresh presented a book page
  bool _needsGrayClear = false;
  bool _absoluteInput = false;
  // Cleanup after a text page leaves its selectors in RED; restore on demand.
  bool _textAaRestoreOwed = false;
  // True when a B/W refresh with these arguments diffs against RED as it is.
  bool refreshReadsRed(const uint8_t* prev, RefreshMode mode) const;
  // Writes the shown text page into RED if owed and needed. Call before
  // _textAa.invalidate().
  void restoreTextAaBaseline(EpdBus& bus, bool needOldPlane);
  void writeGrayRam(EpdBus& bus, uint8_t command, const uint8_t* data, uint16_t len);
  void initController(EpdBus& bus);
  void setRamArea(EpdBus& bus, uint16_t x, uint16_t y, uint16_t w, uint16_t h);
  void writeRam(EpdBus& bus, uint8_t ramCmd, const uint8_t* data, uint32_t size);
  // async: fire MASTER_ACTIVATION and return without waiting on BUSY.
  void refresh(EpdBus& bus, RefreshMode mode, bool turnOff, bool async = false, bool grayRecovery = false);
  // Blocking CLOCK_ON|ANALOG_ON activation; no-op when already powered.
  void powerOn(EpdBus& bus);
  // Documented SSD1677 analog/oscillator shutdown. Used after a 0xFC update
  // when turnOff was requested and by deepSleep().
  void powerOffController(EpdBus& bus, uint16_t settleMs = 200);
  void displayImpl(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, RefreshMode mode, bool turnOff, bool async);

  const Ssd1677Config& _cfg;

  uint16_t _w;
  uint16_t _h;
  uint16_t _wb;
  uint32_t _bufferSize;

  // Panel mount transform from BoardProfile.orientation (mirrorX via RAM column
  // addressing in setRamArea, mirrorY via the gate-scan direction). 180° = both.
  bool _mirrorX = false;
  bool _mirrorY = false;

  bool _isScreenOn = false;
  bool _inGrayscaleMode = false;
  bool _customLutActive = false;
  // Async 0xFC updates cannot issue the separate power-off activation until the
  // display waveform completes; displayFinish() consumes this flag.
  bool _pendingPowerOff = false;
  // First paint after begin() (boot or deep-sleep wake) must be a full refresh to
  // clear whatever is physically on the panel (e.g. the black boot screen) and set
  // a clean differential baseline. Also applies when an incremental board opts
  // into an initial HALF, since turnOff requests carry no cold-start signal.
  bool _needsInitialFull = false;
};

// Singleton accessor (Meyers, zero-heap). Selects the config for the active board.
PanelDriver& ssd1677Driver();

#if FREEINK_DEVICE_PICCO
// Onyx Picco panel probe (cached): reads the panel ID over the display pins
// before the SPI bus starts and records it in ACTIVE.displayControllerVariant.
enum PiccoPanel : uint8_t {
  PiccoUnknown = 0,
  PiccoYrd0426 = 1,
  PiccoDepg0397 = 2,
  PiccoOpm040b3 = 3,
  PiccoSe0400nqw47 = 4,  // the stock "SSD2677" driver path (Ssd2677Driver)
};
uint8_t piccoProbePanel();
// Part number of the probed panel; nullptr before the probe or when unidentified.
const char* piccoPanelName();
#endif

#if FREEINK_DEVICE_STICKY
// Sticky panel probe (cached): true when the unit carries an SSD2677 instead of
// the SSD1677 (CMD 0x70 answers 0x07).
bool stickyHasSsd2677();
#endif

}  // namespace freeink
