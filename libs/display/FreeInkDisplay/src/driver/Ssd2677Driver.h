#pragma once

// Onyx Picco SE0400NQW47 panel — the controller the stock firmware calls
// "SSD2677" (identified by CMD 0x70 -> 07 01 01). Its command set is
// UltraChip-style, not SSD1677: panel setting 0x00, window 0x83, data 0x10, one
// 535-byte LUT via 0x20, power on/off 0x04/0x02, refresh 0x12, deep sleep 0x07.
// BUSY is active-LOW.
//
// Each frame goes out as 2 bits per pixel through a single 0x10 burst: the
// previous frame in the high bit, the new frame in the low bit; the LUT picks
// the transition. Init list, LUTs and bit packing are from the stock firmware
// (build 2912). Grayscale is the stock overlay AA mode (slot-5 LUT): the LSB
// and MSB masks are packed as the low/high bit of each pixel, with dark pixels
// (both masks) sent as LSB-only. Images use the panel's dedicated
// slot-4 waveform with the two complete image planes. Reader pages on both
// boards take one combined pass with lut_picco_se0400_text instead of base +
// overlay.
//
// The newer Seeed Sticky carries the same controller with OTP waveforms: its
// stock firmware (v1.2.0) uploads no LUT but latches an OTP waveform before each
// frame (0xE0 0x12, 0xE6 code, 0xA5), sends full refreshes with old == new, and
// keeps the rails on between fast refreshes. Its images use stock's OTP gray4
// waveform (one pass); text AA uses the Picco's uploaded overlay waveform.
//
// Selected by FreeInkDisplay when piccoProbePanel() reports PiccoSe0400nqw47, or
// on a Sticky when stickyHasSsd2677().

#include <BoardConfig.h>

#include "PanelDriver.h"
#include "PanelRefreshState.h"
#include "X4ProTextAa.h"

namespace freeink {

class Ssd2677Driver : public PanelDriver {
 public:
  static constexpr PanelCapabilities kCapabilities = PanelRefreshState::validateCapabilities(
      PanelCapabilities{PanelKind::Ssd2677, 400, 600, 8, true, std::optional<uint8_t>{0x10}, 0x10, 100, true});

  const char* controllerName() const override { return "SSD2677"; }
  PanelKind panelKind() const override { return kCapabilities.panelKind; }
  uint32_t spiHz() const override;
  BusyPolarity busyPolarity() const override {
    return BoardConfig::ACTIVE.board == BoardConfig::Board::Sticky ? BusyPolarity::ActiveLowReady
                                                                   : BusyPolarity::ActiveLow;
  }
  PanelGeometry geometry() const override;

  void setReaderRefresh(bool reading) override { _readerRefresh = reading; }
  void setBackgroundHint(bool darkBackground) override { _darkBackground = darkBackground; }
  // BOOX 2959 runs the reader AA overlay after inverted pages too.
  bool grayscaleWhileInverted() const override { return BoardConfig::ACTIVE.board != BoardConfig::Board::Sticky; }
  void begin(EpdBus& bus) override;
  void deepSleep(EpdBus& bus) override;
  void imageGrayLevels(uint8_t levels[4]) const override;
  void powerOffBetweenFrames(EpdBus& bus) override;
  void display(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, RefreshMode mode, bool turnOff) override;

  // Overlay AA with the Picco's uploaded gray LUT on both boards. Sticky also
  // uses its OTP image waveform. Picco uploads its own slot-4 waveform.
  // Both take a complete image in one activation.
  GrayscaleCapabilities grayscaleCapabilities(GrayscaleMode mode = GrayscaleMode::Overlay) const override {
    // Reader pages: base and gray in one activation (lut_picco_se0400_text).
    if (mode == GrayscaleMode::Overlay && _readerRefresh && _textAa.ready())
      return {GrayscaleEncoding::OverlayMasks, GrayscaleBase::Combined, false, false, false};
    if (mode == GrayscaleMode::Overlay)
      return {GrayscaleEncoding::OverlayMasks, GrayscaleBase::Separate, false, false, false};
    if (mode == GrayscaleMode::Absolute)
      return {GrayscaleEncoding::AbsolutePlanes, GrayscaleBase::Combined, false, false, false};
    return {};
  }
  void requestResync(uint8_t) override {
    _textAa.invalidate();
    _absoluteGray = false;
    _grayHistory = GrayHistory::None;
    if (BoardConfig::ACTIVE.board != BoardConfig::Board::Sticky) _needsInitialFull = true;
  }
  void beginGrayscale(EpdBus& bus, const uint8_t* fb, GrayscaleMode mode, RefreshMode fallback, bool turnOff) override;
  void copyGrayscaleLsb(EpdBus& bus, const uint8_t* lsb) override;
  void copyGrayscaleMsb(EpdBus& bus, const uint8_t* msb) override;
  void displayGray(EpdBus& bus, const uint8_t* fb, bool turnOff, const unsigned char* lut, bool factoryMode) override;
  void cleanupGrayscaleBuffers(EpdBus& bus, const uint8_t* bw) override;
  bool canUpdateGrayscaleWindow() const override {
    return _grayHistory == GrayHistory::Text && _textAa.canUpdateWindow();
  }
  bool displayGrayscaleWindow(EpdBus& bus, const uint8_t* fb, uint16_t x, uint16_t y, uint16_t w, uint16_t h) override;
#if FREEINK_DEVICE_PICCO
  bool displayRetainedGrayscaleOverlay(EpdBus& bus, const uint8_t* fb, uint16_t x, uint16_t y, uint16_t w,
                                       uint16_t h) override;
#endif

 private:
  void initPanel(EpdBus& bus);
  void latchOtpWaveform(EpdBus& bus, uint8_t code);
  // exclusive: clear the high bit wherever the low bit is set.
  void sendPacked(EpdBus& bus, const uint8_t* hi, const uint8_t* lo, bool exclusive = false);
  bool ensureLsb();
  void powerOn(EpdBus& bus, bool wait = true);
  void powerOffLater(EpdBus& bus);
  void settlePower(EpdBus& bus);
  void startRefresh(EpdBus& bus, const unsigned char* lut);
  void refreshWith(EpdBus& bus, const unsigned char* lut, bool turnOff, const uint8_t* bw = nullptr);

  X4ProTextAa _textAa{X4ProTextAa::Layout::NormalOnly};
  bool _readerRefresh = false;
  bool _afterReader = false;  // last frame presented a book page
  bool _darkBackground = false;  // facade renders inverted frames
  bool _glassUnknown = false;    // begin() ran and nothing has been painted since
  bool _needsPowerOn = true;
  bool _powerSettling = false;  // a power command was sent without waiting for BUSY
  unsigned long _powerCommandMs = 0;
  bool _needsInitialFull = true;
  uint8_t _latchedWaveform = 0;  // Sticky: OTP waveform code currently latched (0 = none)
  enum class GrayHistory : uint8_t { None, Text, Overlay };
  GrayHistory _grayHistory = GrayHistory::None;
  bool _grayMaskReady = false;
  bool _absoluteGray = false;  // the current gray pass began as a complete image
  bool _imageRetained = false;  // Picco: _old/_lsb still hold the image planes on the glass
  uint8_t* _lsb = nullptr;  // borrowed ink plane when text AA is ready; otherwise owned PSRAM
  uint8_t* _old = nullptr;  // retained old plane (last displayed frame); host is single-buffer
                            // so `prev` is always null — mirror stock's obj+0x1020, seeded white
};

PanelDriver& ssd2677Driver();

// Net drive of pixel table 1..4 of a 535-byte LUT in frames, black positive.
int ssd2677LutDose(const unsigned char* lut, unsigned table);

}  // namespace freeink
