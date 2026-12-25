#pragma once

// Raw-parallel panel driver on the SQUID library (libs/display/squid submodule).
// The board is described by its SquidPanel (BoardConfig/include/SquidPanel.h).
//
// Refresh modes:
// - Full, Half: every pixel, GC16.
// - Fast: changed pixels only, DU for small changes and GC16 for larger ones.
// - The first frame after begin() clears the panel to white first.
// Grey overlays use GC16; 16-level images also use DU where it can reach their
// levels. setGray16Levels() is not supported.
//
// VCOM is stored in NVS. Boots without a stored value calibrate it, a limited
// number of times; until then the board's default is used.

#include <BoardConfig.h>

#include "PanelDriver.h"

#if FREEINK_DRIVER_SQUID

namespace freeink {

class SquidDriver : public PanelDriver {
 public:
  uint32_t spiHz() const override { return 0; }  // SQUID owns the bus
  BusyPolarity busyPolarity() const override { return BusyPolarity::ActiveLow; }
  bool usesExternalBus() const override { return true; }
  const char* controllerName() const override { return "SQUID"; }
  PanelGeometry geometry() const override;

  void begin(EpdBus& bus) override;
  void deepSleep(EpdBus& bus) override;
  void display(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, RefreshMode mode, bool turnOff) override;
  // The frame is expanded inline; the waveform runs on a worker task.
  bool supportsAsyncDisplay() const override;
  bool displayStart(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, RefreshMode mode, bool turnOff) override;
  void displayFinish(EpdBus& bus, const uint8_t* fb) override;

  GrayscaleCapabilities grayscaleCapabilities(GrayscaleMode mode = GrayscaleMode::Overlay) const override {
    if (mode != GrayscaleMode::Overlay) return {};
    return {GrayscaleEncoding::OverlayMasks, GrayscaleBase::Combined, true, false, false};
  }
  void displayGrayscaleBase(EpdBus& bus, const uint8_t* fb, RefreshMode fallback, bool turnOff) override;
  void copyGrayscaleLsb(EpdBus& bus, const uint8_t* lsb) override;
  void copyGrayscaleMsb(EpdBus& bus, const uint8_t* msb) override;
  void writeGrayscalePlaneStrip(EpdBus& bus, GrayPlane plane, const uint8_t* rows, uint16_t yStart,
                                uint16_t numRows) override;
  void displayGray(EpdBus& bus, const uint8_t* fb, bool turnOff, const unsigned char* lut, bool factoryMode) override;
  void setOverlayFullTone(bool fullTone) override;

  bool supportsGray16Image() const override { return true; }
  bool displayGray16Image(EpdBus& bus, const uint8_t* levels, bool turnOff, bool fast = false,
                          bool inverted = false) override;
  bool displayGray16ImageStart(EpdBus& bus, const uint8_t* levels, bool turnOff, bool fast, bool* consumed) override;

  void requestResync(uint8_t settlePasses) override;
  void skipInitialResync() override;
  void setGlassFrame(EpdBus& bus, const uint8_t* bw, bool inverted) override;

#if FREEINK_CAP_VCOM_CALIBRATION
  bool supportsVcomCalibration() const override { return true; }
  int vcomCalibrationSeconds() const override { return 10; }
  // Unit: mV below ground.
  int calibrateVcom(EpdBus& bus) override;
#endif
};

PanelDriver& squidDriver();

}  // namespace freeink
#endif
