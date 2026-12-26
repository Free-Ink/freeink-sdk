#include "Gdeh0576t81Driver.h"

#include <BoardConfig.h>

#if FREEINK_DRIVER_GDEH0576T81

#include <SPI.h>
#include <esp_heap_caps.h>
#include <gdeh/GxEPD2_576_GDEH0576T81.h>

#include <cstring>

#include "PanelDriver.h"

namespace freeink {
namespace {

using Panel = GxEPD2_576_GDEH0576T81;
constexpr auto& profile = BoardConfig::GRAYREADER;
static_assert(profile.displayWidth == Panel::WIDTH && profile.displayHeight == Panel::HEIGHT);
constexpr size_t frameBytes = BoardConfig::panelBytes(profile);

class Gdeh0576t81Driver : public PanelDriver {
 public:
  const char* controllerName() const override { return "SSD2677"; }
  uint32_t spiHz() const override { return profile.displaySpiHz; }
  BusyPolarity busyPolarity() const override { return BusyPolarity::UcIdleHigh; }
  bool usesExternalBus() const override { return true; }

  PanelGeometry geometry() const override {
    const uint16_t stride = profile.displayWidth / 8;
    return {profile.displayWidth, profile.displayHeight, stride, BoardConfig::panelBytes(profile)};
  }

  void begin(EpdBus&) override {
    const auto& sd = profile.sd;
    pinMode(sd.cs, OUTPUT);
    digitalWrite(sd.cs, HIGH);
    // SdFat normally started this same SPI instance. Also set the pins here so
    // the missing-SD error screen works if storage failed before starting SPI.
    _ready = SPI.begin(profile.display.sclk, sd.miso, profile.display.mosi, sd.cs);
    if (!_ready) {
      if (Serial) Serial.println("[EPD] GrayReader shared SPI init failed");
      return;
    }
    _panel.selectSPI(SPI, SPISettings(spiHz(), MSBFIRST, SPI_MODE0));
    // Release PowerManager's reset hold and configure the outputs before
    // GxEPD2 presets them (Arduino-ESP32 3.x rejects writes to unconfigured pins).
    gpio_hold_dis(static_cast<gpio_num_t>(profile.display.rst));
    for (const int8_t pin : {profile.display.cs, profile.display.dc, profile.display.rst}) {
      pinMode(pin, OUTPUT);
      digitalWrite(pin, HIGH);
    }
    _panel.init(0, true, 10, false);
    _panel.setBusyCallback(sampleBusy, &_busySamples);
    _hibernating = false;
    _baselineValid = false;
    // The controller needs both B/W images in one write. Keep a private copy
    // in PSRAM: the renderer can lend or overwrite its own framebuffer.
    if (!_previous) {
      _previous = static_cast<uint8_t*>(heap_caps_malloc(frameBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    }
  }

  void setReaderRefresh(bool reading) override { _reading = reading; }
  void requestResync(uint8_t) override { _baselineValid = false; }

  void display(EpdBus&, const uint8_t* fb, const uint8_t*, RefreshMode mode, bool turnOff) override {
    if (!_ready || !fb) return;
    const bool retain = _reading && !turnOff && _previous;
    if (retain && mode == RefreshMode::Fast && _baselineValid) {
      const auto start = millis();
      _busySamples = 0;
      _panel.drawNative(_previous, fb, 0, 0, profile.displayWidth, profile.displayHeight);
      if (refreshObserved(start)) {
        _panel.powerOff();  // Turn off the drive voltages without resetting the controller.
        remember(fb);
        trace("differential", start);
        return;
      }
      // Don't use an unconfirmed page as the old plane. Re-sync with a full
      // refresh, or retry on the next frame if BUSY is still asserted.
      _baselineValid = false;
      trace("differential (BUSY unconfirmed)", start);
      if (digitalRead(profile.display.busy) == LOW) return;
    }

    // FULL and HALF both use the known-clean waveform. Reset/reinitialize
    // first, matching the combined diagnostic's working full path.
    hibernate();
    const auto start = millis();
    _busySamples = 0;
    _panel.writeImageForFullRefresh(fb, 0, 0, profile.displayWidth, profile.displayHeight);
    _hibernating = false;
    _panel.refresh(false);
    const bool refreshed = refreshObserved(start);
    if (retain && refreshed) {
      _panel.powerOff();
      remember(fb);
    } else if (digitalRead(profile.display.busy) == HIGH) {
      hibernate();
    }
    trace(refreshed ? "full" : "full (BUSY unconfirmed)", start);
  }

  void deepSleep(EpdBus&) override {
    if (_ready) hibernate();
  }

 private:
  static void sampleBusy(const void* context) {
    ++*static_cast<unsigned*>(const_cast<void*>(context));
    delay(1);  // Same polling delay as GxEPD2 uses without a callback.
  }

  bool refreshObserved(unsigned long start) const {
    // GxEPD2's requests are void. Require a sustained BUSY pulse, not just
    // the ~82 ms power-on wait. The bench waveform was ~650 ms differential
    // and ~914 ms full. A missing pulse or 25 s timeout must not seed a diff.
    return _busySamples >= 200 && millis() - start < 25000 && digitalRead(profile.display.busy) == HIGH;
  }

  void remember(const uint8_t* fb) {
    memcpy(_previous, fb, frameBytes);
    _baselineValid = digitalRead(profile.display.busy) == HIGH;
  }

  void hibernate() {
    _baselineValid = false;
    if (!_hibernating) {
      _panel.hibernate();
      _hibernating = true;
    }
  }

  static void trace(const char* mode, unsigned long start) {
#ifdef FREEINK_GRAYREADER_REFRESH_TRACE
    if (Serial) Serial.printf("[EPD] GrayReader %s: %lu ms\n", mode, millis() - start);
#else
    (void)mode;
    (void)start;
#endif
  }

  Panel _panel{profile.display.cs, profile.display.dc, profile.display.rst, profile.display.busy};
  uint8_t* _previous = nullptr;
  unsigned _busySamples = 0;
  bool _ready = false;
  bool _hibernating = false;
  bool _baselineValid = false;
  bool _reading = false;
};

}  // namespace

PanelDriver& gdeh0576t81Driver() {
  static Gdeh0576t81Driver driver;
  return driver;
}

}  // namespace freeink

#endif  // FREEINK_DRIVER_GDEH0576T81
