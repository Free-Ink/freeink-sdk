#pragma once

// UC8279C panel driver for EEGO A4. The panel controller is 768x600; the host
// framebuffer is 768x552 and every transfer appends 48 white padding rows.
// Transfers scan framebuffer rows bottom-to-top and BUSY is active-low.

#include "PanelDriver.h"
#include "PanelRefreshState.h"

namespace freeink {

class Uc8279cA4Driver : public PanelDriver {
 public:
  static constexpr PanelCapabilities kCapabilities = PanelRefreshState::validateCapabilities(
      PanelCapabilities{PanelKind::Uc8279cA4, 768, 552, 8, true, std::optional<uint8_t>{0x10}, 0x13, 100, true});

  const char* controllerName() const override { return "UC8279C"; }
  PanelKind panelKind() const override { return kCapabilities.panelKind; }
  Uc8279cA4Driver();
  void enableDirectGray() { _quickPages = true; }
  uint8_t* nextGrayPage(size_t planeBytes);

  uint32_t spiHz() const override;
  BusyPolarity busyPolarity() const override { return BusyPolarity::ActiveLow; }
  PanelGeometry geometry() const override;

  void begin(EpdBus& bus) override;
  void refreshVcom(EpdBus& bus) override;
  uint8_t calibrateVcom(EpdBus& bus);
  // Measured with the tuned four-gray waveform (see loadGrayLut): dark and
  // light gray at 0.34 and 0.66 of the way from black to white.
  void imageGrayLevels(uint8_t levels[4]) const override {
    levels[0] = 0;
    levels[1] = 87;
    levels[2] = 168;
    levels[3] = 255;
  }
  void deepSleep(EpdBus& bus) override;
  void controllerIdle(EpdBus& bus) override;
  void preparePowerOn(EpdBus& bus) override;
  bool restoreVisibleFrame(EpdBus& bus, const uint8_t* fb) override;
  void display(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, RefreshMode mode, bool turnOff) override;
  void displayWindow(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, uint16_t x, uint16_t y, uint16_t w,
                     uint16_t h, bool turnOff) override;
  // Overlay (anti-aliased text) uses stock's reader "Gray3" path: the B/W base
  // and its gray masks go out as a transition from the previous Gray3 page, so
  // a page turn drives only the pixels that change, in one refresh. A page has
  // white, one gray and black: the dark overlay level is drawn black. With
  // setOverlayFullTone(true) both overlay levels are gray, and a short second
  // refresh lightens the light one.
  // Absolute/direct planes (full images) use the stock four-gray waveform,
  // which drives every pixel from any prior state.
  GrayscaleCapabilities grayscaleCapabilities(GrayscaleMode mode = GrayscaleMode::Overlay) const override {
    if (mode == GrayscaleMode::Overlay) return {GrayscaleEncoding::OverlayMasks, GrayscaleBase::Combined, true, false, false};
    return {GrayscaleEncoding::AbsolutePlanes, GrayscaleBase::Combined, true, false, false};
  }
  void beginGrayscale(EpdBus& bus, const uint8_t* fb, GrayscaleMode mode, RefreshMode fallback, bool turnOff) override;
  void writeGrayscalePlaneStrip(EpdBus& bus, GrayPlane plane, const uint8_t* rows, uint16_t yStart,
                                uint16_t numRows) override;
  void copyGrayscaleLsb(EpdBus& bus, const uint8_t* lsb) override;
  void copyGrayscaleMsb(EpdBus& bus, const uint8_t* msb) override;
  void displayGray(EpdBus& bus, const uint8_t* fb, bool turnOff, const unsigned char* lut, bool factoryMode) override;
  void cleanupGrayscaleBuffers(EpdBus& bus, const uint8_t* bw) override;
  bool canUpdateGrayscaleWindow() const override;
  bool displayGrayscaleWindow(EpdBus& bus, const uint8_t* fb, uint16_t x, uint16_t y, uint16_t w, uint16_t h) override;
  void setReaderRefresh(bool reading) override { _readerRefresh = reading; }
  void setOverlayFullTone(bool fullTone) override { _fullTone = fullTone; }
  void setTextDarkness(uint8_t level) override { _textDarkness = level <= 2 ? level : 0; }
  void setBackgroundHint(bool darkBackground) override { _darkBackground = darkBackground; }
  // Runs during a Gray3 page-turn waveform, where the CPU otherwise only
  // polls BUSY for about 0.6 s. Cleared by every display() and displayGray().
  void setRefreshIdleHook(void (*hook)(void* ctx), void* ctx) override {
    _idleHook = hook;
    _idleHookCtx = ctx;
  }

 private:
  void discardPrediction();
  void uploadDirectGray(EpdBus& bus, const uint8_t* base, const uint8_t* edge, bool refining);
  void driveDirectGray(EpdBus& bus, bool refining);
  bool _quickPages = false;
  bool _confirmed = false;
  struct A4DirectGray* _direct = nullptr;
  void prepareVcom(EpdBus& bus);
  void waitPower(EpdBus& bus, const char* tag);
  void hardwareReset(EpdBus& bus);
  enum class Session : uint8_t { Bw, Gray3, FourGray };
  void initController(EpdBus& bus, Session session);
  void settlePower(EpdBus& bus);
  void ensurePowerOn(EpdBus& bus);
  void loadFullLut(EpdBus& bus);
  void loadHalfFullLut(EpdBus& bus);
  void loadFastLut(EpdBus& bus, bool longToBlack, bool holdBlack);
  void loadGrayLut(EpdBus& bus);
  void writeFrame(EpdBus& bus, uint8_t command, const uint8_t* fb, bool invert = false);
  struct Gray3Use {
    bool black = false;
    bool whiteClear = false;
    bool lighten = false;  // some pixel needs the second refresh
  };
  void showGray3(EpdBus& bus, bool inverted, bool twoGrays);
  // Sends the DTM1 plane, fills _gray3Code (and _gray3Lighten) and updates the Gray3 history.
  void writeGray3Page(EpdBus& bus, bool inverted, bool twoGrays, bool redrawExistingGray, Gray3Use& use);
  void loadGray3LightenLut(EpdBus& bus);
  void sendGray3Plane(EpdBus& bus, bool dtm1, const uint8_t* codes);
  void loadGray3Lut(EpdBus& bus, bool anyBlack, bool anyWhiteClear, uint8_t grayWhiteFrames);
  void fillControllerRam(EpdBus& bus, uint8_t command, uint8_t fill);
  void refresh(EpdBus& bus, const uint8_t* bwBaseline = nullptr, bool runIdleHook = false);
  // display() without ending the idle hook's lifetime, for use inside displayGray().
  void displayBw(EpdBus& bus, const uint8_t* fb, RefreshMode mode, bool holdBlack = false);
  void clearIdleHook() {
    _idleHook = nullptr;
    _idleHookCtx = nullptr;
  }
  uint8_t* allocateGrayBuffer();
  bool allocateGray3();

  uint16_t _width;
  uint16_t _height;
  uint16_t _widthBytes;
  bool _screenOn = false;
  enum class BwState : uint8_t { Unknown, AwaitingRefresh, Complete };
  BwState _bwState = BwState::Unknown;
  bool _powerSettling = false;       // CMD_POWER_ON sent without waiting for BUSY
  unsigned long _powerCommandMs = 0; // millis() when the non-blocking power-on was sent
  unsigned long _lastRefreshMs = 0;  // millis() when the last refresh() finished
  bool _grayControllerMode = false;
  bool _readerRefresh = false;  // the host is presenting book pages
  bool _fullTone = false;       // overlay pages keep both gray levels
  uint8_t _textDarkness = 0;    // 0 = Normal, 1 = Dark, 2 = Darker (single-gray Gray3)
  uint8_t _gray3LastWhiteFrames = 5;  // white frames used by the last Gray3 pass
  bool _darkBackground = false;  // the facade renders inverted frames
  bool _uiShown = false;        // a B/W paint that was not a book page is on the panel
  bool _redriveAfterGray = false;  // re-drive all target pixels after AA, using the requested waveform
  // begin() seeds DTM1 white, but after a reflash/reset the glass holds the
  // previous UI, so a white-assumed diff leaves it ghosting through the first
  // paint. The first frame is driven to its inverse, then to the target with
  // DTM1 = inverse, so every pixel swings both ways under the full LUT.
  bool _firstRefreshPending = false;
  // VCOM_DC for every session: the median of the recorded readings
  // (refreshVcom), stock 0x32 until three exist.
  static constexpr uint8_t STOCK_VCOM_DC = 0x32;
  uint8_t _vcom = STOCK_VCOM_DC;
  uint8_t* _grayLsb = nullptr;
  uint8_t* _grayMsb = nullptr;
  // The overlay base (bit 1 = white): stashed undisplayed by beginGrayscale(),
  // or the frame a plain display() just showed.
  uint8_t* _grayBase = nullptr;
  // A gray pass is an overlay unless beginGrayscale() started it as
  // absolute/direct: callers may display the base with a plain display() and
  // never announce the overlay.
  bool _overlayPass = true;
  bool _basePending = false;   // a stashed base has not reached the panel yet
  bool _cleanupPage = false;   // the stashed base asked for a cleanup (non-FAST) refresh
  // Gray3 frame currently on the panel, as white / gray masks (bit 1 = that
  // level); black is neither. Invalid after any other refresh.
  uint8_t* _gray3White = nullptr;
  uint8_t* _gray3Middle = nullptr;
  // DTM2 plane of the page being shown, in wire order.
  uint8_t* _gray3Code = nullptr;
  // Two-gray pages only, allocated on first use: the gray pixels on the panel
  // that are at the lighter level, and the second refresh's DTM2 plane.
  uint8_t* _gray3Light = nullptr;
  uint8_t* _gray3Lighten = nullptr;
  bool _gray3HistoryValid = false;
  bool _gray3Session = false;  // controller is already set up and powered for Gray3
  void (*_idleHook)(void* ctx) = nullptr;
  void* _idleHookCtx = nullptr;
};

Uc8279cA4Driver& uc8279cA4Driver();

}  // namespace freeink
