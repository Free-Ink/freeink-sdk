#pragma once

#include "X4ProTextAa.h"

// UC8179 panel driver — Xteink X4 / X4 Pro, newer production run (800x480 B/W).
// UltraChip UC8179 driven in KW mode (PSR KW/R=1): 1-bpp, DTM1 = OLD plane,
// DTM2 = NEW plane, differential refresh — the same KW paradigm and command set
// as the UC8279d X3 driver. It is a *separate* driver because the UC8179 needs
// an explicit PLL / booster / VCOM bring-up that the UC8279d (pure-OTP) omits:
// on OTP defaults alone the UC8179 never develops an image.
//
// Recovered from the X4 Pro OEM firmware (UC8179_800x480 init FUN_4214dff8 /
// full-update FUN_4214e584, via Ghidra). It runs the factory OTP waveforms
// (PSR REG=0) — the MTP holds temperature-compensated LUT sets — so no custom
// LUT upload is needed; only the power rails are programmed here. PENDING
// HARDWARE VALIDATION on a UC8179 (screenType=1 / hw_calib=2) X4 / X4 Pro unit.
//
// BUSY_N: low while busy (PON/DRF/POF all flag). Production waits one RTOS tick
// and then polls until BUSY_N is HIGH; it does not require observing a LOW edge.

#include "PanelDriver.h"
#include "PanelRefreshState.h"

namespace freeink {

struct Uc8179Config {
  // PSR (0x00) byte 0, as written at INIT. The OEM writes 0x3B here (REG bit5=1)
  // and re-asserts (psr0 & 0xDF)=0x1B (REG=0 -> OTP LUTs) just before every PON.
  uint8_t psr0;
  // PSR (0x00) byte 1.
  uint8_t psr1;
  // PFS power-off sequence (cmd 0x03). (PLL is 0x30 and stays panel-programmed.)
  uint8_t pfs;
  // Booster soft-start (cmd 0x06), 4 bytes.
  uint8_t btst[4];
  // Gate-scan selection (cmd 0xE1).
  uint8_t gateScan;
  // CCSET cascade/output enable (cmd 0xE0).
  uint8_t ccset;
  // TSSET forced temperature (cmd 0xE5) for a full refresh — selects the OTP
  // waveform's frame count/rate.
  uint8_t tsset;
  // TSSET (cmd 0xE5) for a fast/partial refresh (the OEM uses a different value).
  uint8_t tssetFast;
  // CDI (0x50) byte0 asserted during a refresh (before DRF); byte1 is 0x07.
  uint8_t cdiActive;
  // CDI (0x50) byte0 restored after the refresh completes; byte1 is 0x07.
  uint8_t cdiIdle;
  // TRES (0x61) gate count. The X4 Pro panel is addressed as 800x600 even though
  // only 480 rows are visible — the OTP waveform is tuned for the full 600-gate
  // scan, so the DTM transfer is padded to this height. (Visible height comes
  // from the board profile.)
  uint16_t tresHeight;
  // Power Save (cmd 0xE3). 0 disables the write; 0x22 is the UC8179 value used
  // by GxEPD2 to prevent artifacts with dithered images. Appended to preserve
  // the field order of existing aggregate board configurations.
  uint8_t powerSave;
};

const Uc8179Config& uc8179DefaultConfig();

class Uc8179Driver : public PanelDriver {
 public:
  struct PartialWindowRegs {
    uint16_t hrst = 0;
    uint16_t hred = 0;
    uint16_t vrst = 0;
    uint16_t vred = 0;
    bool empty = true;
  };

  enum class WaveformMode : uint8_t { Uninitialized, OtpFull, FastPartial };

  static PartialWindowRegs computePartialWindowRegs(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t panelW,
                                                    uint16_t panelH);
  WaveformMode currentWaveformMode() const { return _waveformMode; }
  void setPartialCoalescingAndDmaEnabled(bool enabled) override { _partialCoalescingEnabled = enabled; }
  bool isPartialCoalescingAndDmaEnabled() const { return _partialCoalescingEnabled; }

  static constexpr PanelCapabilities kCapabilities = PanelRefreshState::validateCapabilities(
      PanelCapabilities{PanelKind::Uc8179, 800, 480, 8, true, std::optional<uint8_t>{0x10}, 0x13, 100, false});

  const char* controllerName() const override { return "UC8179"; }
  PanelKind panelKind() const override { return kCapabilities.panelKind; }
  explicit Uc8179Driver(const Uc8179Config& cfg = uc8179DefaultConfig());

  uint32_t spiHz() const override;
  BusyPolarity busyPolarity() const override { return BusyPolarity::UcIdleHigh; }
  PanelGeometry geometry() const override;

  void setReaderRefresh(bool reading) override { _readerRefresh = reading; }
  void begin(EpdBus& bus) override;
  void deepSleep(EpdBus& bus) override;
  void refreshVcom(EpdBus& bus) override;
  // Measured on an X4 Pro with a gray chart through the sleep image path: dark
  // and light gray at 0.24 and 0.70 of the way from black to white.
  void imageGrayLevels(uint8_t levels[4]) const override {
    levels[0] = 0;
    levels[1] = 60;
    levels[2] = 179;
    levels[3] = 255;
  }

  void display(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, RefreshMode mode, bool turnOff) override;
  void displayWindow(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, uint16_t x, uint16_t y, uint16_t w,
                     uint16_t h, bool turnOff) override;
  void displayWindow(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, int16_t x, int16_t y, int16_t w,
                     int16_t h, RefreshMode mode, bool turnOff = false);
  bool displayStart(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, RefreshMode mode, bool turnOff) override;
  void displayFinish(EpdBus& bus, const uint8_t* fb) override;
  bool supportsAsyncDisplay() const override { return true; }
  bool grayRefreshInFlight() const override { return _pendingText; }

  void requestResync(uint8_t settlePasses) override;
  void skipInitialResync() override;

  // --- 4-level grayscale (anti-aliasing) ---
  // CrossPoint supplies two full 1bpp overlay masks. The driver combines them
  // with the displayed B/W base to recover Factory.bin's absolute 2-bit planes,
  // then sends plane0 -> DTM 0x10 and plane1 -> DTM 0x13. X4 Pro reader text
  // instead stages strips for the combined one-pass waveform.
  void displayGrayscaleBase(EpdBus& bus, const uint8_t* fb, RefreshMode fallback, bool turnOff) override;
  bool supportsDeferredGrayscaleBase() const override { return !(_readerRefresh && _textAa.ready()); }
  bool displayGrayscaleBaseStart(EpdBus& bus, const uint8_t* fb, RefreshMode fallback, bool turnOff) override;
  void preconditionGrayscale(EpdBus& bus, uint16_t x, uint16_t y, uint16_t w, uint16_t h) override;
  GrayscaleCapabilities grayscaleCapabilities(GrayscaleMode mode = GrayscaleMode::Overlay) const override {
    if (mode == GrayscaleMode::Overlay && _readerRefresh && _textAa.ready())
      return {GrayscaleEncoding::OverlayMasks, GrayscaleBase::Combined, true, false, false};
    if (mode == GrayscaleMode::Absolute || mode == GrayscaleMode::Direct)
      return {GrayscaleEncoding::AbsolutePlanes,
              mode == GrayscaleMode::Direct ? GrayscaleBase::Combined : GrayscaleBase::Separate, false, false, false};
    if (mode != GrayscaleMode::Overlay) return {};
    return {GrayscaleEncoding::OverlayMasks, GrayscaleBase::Separate, false, false, false};
  }
  void beginGrayscale(EpdBus& bus, const uint8_t* fb, GrayscaleMode mode, RefreshMode fallback, bool turnOff) override;
  void copyGrayscaleLsb(EpdBus& bus, const uint8_t* lsb) override;
  void copyGrayscaleMsb(EpdBus& bus, const uint8_t* msb) override;
  void writeGrayscalePlaneStrip(EpdBus& bus, GrayPlane plane, const uint8_t* rows,
                                uint16_t yStart, uint16_t numRows) override;
  void displayGray(EpdBus& bus, const uint8_t* fb, bool turnOff, const unsigned char* lut, bool factoryMode) override;
  void cleanupGrayscaleBuffers(EpdBus& bus, const uint8_t* bw) override;

 private:
  X4ProTextAa _textAa;
  bool _readerRefresh = false;
  // X4 Pro / X4C: registers, VCOM and one-pass text policy of stock firmware
  // 26120701. The C3 X4 keeps the older stock behaviour.
  bool _s3Stock = false;
  // VCOM_DC (0x82) holds the default 0x14 written at power-on; a text page
  // that writes its own value clears this so the next refresh restores it.
  bool _vcomDefault = false;
  // The panel's VCOM_DC, measured at the first power-on (X4 Pro / X4C).
  uint8_t _vcomDc = 0x14;
  TextPagePolicy _textPolicy;
  uint8_t psr1() const { return _s3Stock ? 0x48 : _cfg.psr1; }
  uint8_t pfs() const { return _s3Stock ? 0x00 : _cfg.pfs; }
  // PON if the panel is off, then the default VCOM_DC if it was overridden.
  void powerOn(EpdBus& bus, const char* tag);
  void displayTextPage(EpdBus& bus, bool turnOff);
  void finishTextPage(EpdBus& bus);
  void initController(EpdBus& bus);
  bool startBw(EpdBus& bus, const uint8_t* fb, RefreshMode mode, bool turnOff, bool window);
  void startBwRefresh(EpdBus& bus, bool fast, bool window);
  void configureDirectGrayscale(EpdBus& bus);
  void restoreBwConfiguration(EpdBus& bus);
  // Restore the shown text-AA page into DTM1 if cleanup deferred it and the
  // next refresh reads the old plane. Call before _textAa.invalidate().
  void restoreTextAaBaseline(EpdBus& bus, bool needOldPlane);
  // Stream a framebuffer into a RAM plane (ramCmd): reverse row order, use PSR
  // SHL for horizontal panel direction, then pad to the addressed gate count.
  // Used for both NEW plane (0x13) and OLD-plane sync (0x10).
  void streamPlane(EpdBus& bus, uint8_t ramCmd, const uint8_t* fb, bool invert = false);
  // Stream lhs XOR rhs with the same orientation and white gate padding. Used
  // to translate CrossPoint's MSB transition mask into stock absolute plane1.
  void streamPlaneXor(EpdBus& bus, uint8_t ramCmd, const uint8_t* lhs, const uint8_t* rhs);
  // Run the vendor XTF_PRE_BW_MID transition with the previous B/W base in
  // DTM1 and the new base in DTM2. It replaces the ordinary B/W activation and
  // leaves analog power on for the AA pass that follows.
  void runGrayscalePrecondition(EpdBus& bus);
  bool startGrayscalePrecondition(EpdBus& bus);
  void finishGrayscalePrecondition(EpdBus& bus);
  bool transitionGrayscaleBaseStart(EpdBus& bus, const uint8_t* fb);
  void transitionGrayscaleBaseFinish(EpdBus& bus, const uint8_t* fb, bool turnOff, bool pending);
  bool _pendingGrayBase = false;
  bool _pendingGrayPre = false;
  // Blocking, non-flashing B/W transition used by a Fast page immediately
  // after AA. The generic reader path does not call displayGrayscaleBase(), so
  // display() routes its post-AA Fast base here as well.
  void transitionGrayscaleBase(EpdBus& bus, const uint8_t* fb, bool turnOff);

  const Uc8179Config& _cfg;

  uint16_t _w;      // visible width (800)
  uint16_t _h;      // visible height (480)
  uint16_t _wb;     // width in bytes (100)
  uint16_t _tresH;  // addressed gate count (600) — DTM padded to this
  uint32_t _bufferSize;

  // Stock Factory.bin uses absolute AA planes and derives its B/W base as
  // plane0 & plane1. CrossPoint supplies overlay masks after displaying the B/W
  // base separately, so preserve that base in X4 Pro PSRAM and fold it into the
  // masks. The resulting (plane0,plane1) selectors are black=(0,0), dark=(1,0),
  // light=(0,1), white=(1,1). The allocation temporarily holds absolute plane0,
  // then copyGrayscaleMsb() recovers the clean B/W base for stock's RAM restore.
  uint8_t* _grayBase = nullptr;
  bool _grayBaseValid = false;
  bool _absoluteGrayPlanes = false;
  bool _absoluteInput = false;
  bool _directGrayPass = false;
  bool _directGrayConfigured = false;
  uint8_t _directGrayPlanes = 0;

  bool _isScreenOn = false;
  // Force the first refresh after begin() to a full flash, so a partial update
  // never runs against an unknown on-screen state (e.g. a retained boot image).
  bool _needFullClear = true;
  // True once the OLD plane (0x10) holds a valid previous displayed frame, so a
  // differential partial or stock AA base transition has a real baseline.
  bool _oldPlaneValid = false;
  // True when both controller planes have been restored to the displayed B/W
  // base. False while an ordinary refresh or AA selector upload is in flight.
  bool _bwPlanesSynced = false;
  // Set when cleanup skipped restoring the shown text-AA page into RAM.
  bool _textAaRestoreOwed = false;
  // Set after every grayscale refresh. The next ordinary Fast B/W paint uses
  // stock's non-flashing XTF_PRE_BW_MID transition instead of DU.
  bool _redriveAfterGray = false;
  // Tracks whether the first AA page has completed; Factory.bin skips the
  // XTF_PRE_BW_MID pre-pass only for that first page. AA activation itself uses
  // CDI 0x29 every time; 0xA9 is restored only after B/W/preconditioning passes.
  bool _grayRefreshedOnce = false;

  // Async split state (see Uc8279Driver for the contract).
  bool _pendingRefresh = false;
  bool _pendingText = false;  // one-pass text waveform started, not yet waited out
  bool _pendingTurnOff = false;
  bool _pendingPartial = false;  // this refresh used the PTIN/PTOUT partial path
  WaveformMode _waveformMode = WaveformMode::Uninitialized;
  bool _partialCoalescingEnabled = true;
};

PanelDriver& uc8179Driver();

}  // namespace freeink
