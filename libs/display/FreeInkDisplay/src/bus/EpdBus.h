#pragma once

// FreeInk SDK — shared e-paper SPI/GPIO bus helper.
//
// Every panel driver talks to its controller through one EpdBus, configured
// once with the controller's SPI clock and BUSY polarity. This factors out the
// command/data framing, reset timing, busy-wait variants, and the vertical
// plane-mirror streamer that the UC8253 (X3) differential paths reuse.

#include <Arduino.h>
#include <SPI.h>
#include <utility>
#if defined(ARDUINO) && defined(CONFIG_PM_ENABLE) && CONFIG_PM_ENABLE
#include <esp_pm.h>
#endif

namespace freeink {

// BUSY line conventions differ by controller family.
enum class BusyPolarity : uint8_t {
  ActiveHigh,      // SSD1677 (X4 / Silkscreen): busy while HIGH
  ActiveLow,       // ED2208 (M5 PaperColor): busy while LOW
  X3TwoPhase,      // UC8253 (X3): wait for the LOW edge, then wait back to HIGH
  UcIdleHigh,      // UC8179/UC8279 X4 Pro: delay one tick, then wait until BUSY_N is HIGH
  ActiveLowReady,  // SSD2677 Sticky: settle briefly, then wait for idle HIGH (bounded)
};

struct EpdPins {
  int8_t sclk;
  int8_t mosi;
  int8_t cs;
  int8_t dc;
  int8_t rst;
  int8_t busy;
  // EPD power-rail enable (active-high). PIN_UNASSIGNED (-1) on boards whose panel
  // is always powered; driven HIGH in begin() on boards that gate it (e.g. Sticky's
  // EP_PWR_EN GPIO47). Default -1 keeps existing 6-field aggregate initializers valid.
  int8_t powerEnable = -1;
};

class EpdBus {
 private:
#if defined(ARDUINO) && defined(CONFIG_PM_ENABLE) && CONFIG_PM_ENABLE
  // Holds APB at its maximum while SPI timing is configured or bytes are on the bus.
  // Use for SPI.begin() and every SPI transaction so DFS cannot change the APB clock mid-operation.
  esp_pm_lock_handle_t _spiApbLock = nullptr;

  // Blocks automatic light sleep while panel rails, reset GPIO, or BUSY polling are active.
  // Use around non-SPI panel control sequences that must not be paused by light sleep.
  esp_pm_lock_handle_t _noLightSleepLock = nullptr;

  template <esp_pm_lock_handle_t EpdBus::*Lock>
  class PmLockGuard {
   public:
    PmLockGuard() = default;
    explicit PmLockGuard(EpdBus& bus) : _bus(&bus) { acquire(); }
    ~PmLockGuard() { release(); }

    PmLockGuard(const PmLockGuard&) = delete;
    PmLockGuard& operator=(const PmLockGuard&) = delete;
    PmLockGuard(PmLockGuard&& other) noexcept : _bus(other._bus), _acquired(other._acquired) {
      other._bus = nullptr;
      other._acquired = false;
    }
    PmLockGuard& operator=(PmLockGuard&& other) noexcept {
      if (this != &other) {
        release();
        _bus = other._bus;
        _acquired = other._acquired;
        other._bus = nullptr;
        other._acquired = false;
      }
      return *this;
    }

    void acquire() {
      if (_acquired || _bus == nullptr) {
        return;
      }
      const esp_pm_lock_handle_t lock = _bus->*Lock;
      _acquired = lock != nullptr && esp_pm_lock_acquire(lock) == ESP_OK;
    }

    void release() {
      if (!_acquired || _bus == nullptr) {
        return;
      }
      const esp_pm_lock_handle_t lock = _bus->*Lock;
      if (lock != nullptr) {
        esp_pm_lock_release(lock);
      }
      _acquired = false;
    }

   private:
    EpdBus* _bus = nullptr;
    bool _acquired = false;
  };

  using SpiApbLockGuard = PmLockGuard<&EpdBus::_spiApbLock>;
  using NoLightSleepLockGuard = PmLockGuard<&EpdBus::_noLightSleepLock>;
#else
  class SpiApbLockGuard {
   public:
    SpiApbLockGuard() = default;
    explicit SpiApbLockGuard(EpdBus&) {}
    void release() {}
  };

  class NoLightSleepLockGuard {
   public:
    explicit NoLightSleepLockGuard(EpdBus&) {}
  };
#endif

 public:
  class Transaction {
   public:
    Transaction() = default;
    explicit Transaction(EpdBus& bus);
    ~Transaction();

    Transaction(const Transaction&) = delete;
    Transaction& operator=(const Transaction&) = delete;
    Transaction(Transaction&& other) noexcept;
    Transaction& operator=(Transaction&& other) noexcept;

    void end();
    void cmd(uint8_t c);
    void data(uint8_t d);
    uint8_t transfer(uint8_t d);
    void writeBytes(const uint8_t* d, uint16_t len);

   private:
    EpdBus* _bus = nullptr;
    SpiApbLockGuard _pmLock;
    bool _active = false;
  };

  // coCs: a co-resident chip-select (e.g. the SD card sharing the SPI bus on
  // M5 PaperColor) that must be held de-asserted during panel transactions.
  ~EpdBus();
  void begin(const EpdPins& pins, uint32_t spiHz, BusyPolarity busy, int8_t spiMiso = -1, int8_t coCs = -1);

  // Hardware reset pulse; extraSettleMs adds a post-reset settle (X3 needs 50 ms).
  void reset(uint16_t extraSettleMs = 0);

  // Standalone command / data (each its own CS-framed transaction) — X4 style.
  void cmd(uint8_t c);
  void data(uint8_t d);
  void data(const uint8_t* d, uint16_t len);

  // Command followed by payload inside a single CS-low transaction — X3 style.
  void cmdData(uint8_t c, const uint8_t* d, uint16_t len);
  void cmdData2(uint8_t c, uint8_t d0, uint8_t d1);

  // Scoped SPI/APB transaction that selects the panel and de-selects it on exit.
  [[nodiscard]] Transaction beginTxn();

  // Wait for a refresh/operation to finish using the configured (or given) polarity.
  void waitBusy(const char* tag = nullptr);
  void waitBusy(BusyPolarity p, const char* tag = nullptr);

  // Active-low commands with a known runtime when the BUSY line never asserts.
  enum class WaitResult : uint8_t { Complete, Missing, Stuck };
  WaitResult waitActiveLow(const char* tag, uint16_t missingMs, uint16_t timeoutMs);

  // Like waitBusy(), but sleeps the calling task on a BUSY-edge interrupt and
  // wakes exactly on the completion edge instead of polling every 1 ms. For the
  // refresh-completion wait: it confirms the waveform is running (short bounded
  // poll) before arming, so it is safe to call right after firing the refresh.
  void waitRefreshComplete(const char* tag = nullptr);

  // Instantaneous BUSY-pin read for non-blocking refresh polling. The UC/X3
  // active-low conventions both terminate HIGH, so LOW reports busy.
  bool isBusy() const {
    const int level = digitalRead(_pins.busy);
    return _busy == BusyPolarity::ActiveHigh ? level == HIGH : level == LOW;
  }

  // Optional hooks fired around long BUSY waits. A refresh takes ~0.3-2 s during
  // which the CPU only polls the BUSY pin; these let host firmware save power in
  // that window (e.g. reduce the CPU clock) without the SDK knowing the policy.
  // The begin hook fires once a wait exceeds BUSY_WAIT_HOOK_THRESHOLD_MS (so
  // short command waits never pay for it); the matching end hook fires when the
  // wait completes. Plain function pointers; both default to disabled.
  void setBusyWaitHooks(void (*beginHook)(), void (*endHook)()) {
    _busyWaitBeginHook = beginHook;
    _busyWaitEndHook = endHook;
  }

  // Optional slice hook replacing the poll delay once a wait has proven long
  // (i.e. after the begin hook fired). Receives the BUSY pin and the level that
  // means "still busy"; returns true if it already waited (e.g. host light-slept
  // until the pin left that level or a timer slice elapsed), false to fall back
  // to the plain delay. Lets host firmware sleep through the 0.3-2 s refresh
  // instead of polling, without the SDK knowing the wake mechanics.
  void setBusyWaitSliceHook(bool (*sliceHook)(int8_t busyPin, uint8_t busyLevel)) { _busyWaitSliceHook = sliceHook; }

  // Send `ramCmd` then `plane` Y-flipped (gate order, bottom row first) as ONE
  // CS-low data burst — required by UC8253 DTM writes which must not toggle CS
  // mid-stream. (cmd uses its own CS pulse, matching the OEM sequence.)
  void sendPlaneFlipped(uint8_t ramCmd, const uint8_t* plane, uint16_t height, uint16_t widthBytes);

  // sendPlaneFlipped() with every byte complemented on the way out (chunked, no
  // host-side inverted copy). Presents an "old" plane as the target's opposite
  // so a differential waveform re-drives every pixel toward its target.
  void sendPlaneFlippedInverted(uint8_t ramCmd, const uint8_t* plane, uint16_t height, uint16_t widthBytes);

  // Send `ramCmd` then fill an entire RAM plane with `fillByte` (height rows of
  // widthBytes), as one CS-low burst. No framebuffer touched.
  void fillPlane(uint8_t ramCmd, uint8_t fillByte, uint16_t height, uint16_t widthBytes);

  void writeDataChunkedDma(const uint8_t* src, size_t len);
  void writeWindow2D(const uint8_t* fb, uint16_t strideBytes, uint16_t x0Byte, uint16_t y0, uint16_t widthBytes,
                     uint16_t rows, bool flipY = false);
  void setDmaDevice(void* dev) { _dmaDevice = dev; }
  void setDmaEnabled(bool enabled) { _dmaEnabled = enabled; }
  bool isDmaEnabled() const { return _dmaEnabled; }

  // Sends command `c`, then reads `len` bytes back on the SDA (MOSI) line,
  // bit-banged. UC81xx controllers answer read commands on SDA, so no MISO wire
  // is needed. The SPI peripheral is stopped for the read and started again
  // afterwards, so do not call this while another device is using the bus.
  void readHalfDuplex(uint8_t c, uint8_t* out, uint8_t len);

  const EpdPins& pins() const { return _pins; }
  uint32_t spiHz() const { return _spiHz; }
  BusyPolarity busyPolarity() const { return _busy; }

 private:
  // Busy-wait hooks (see setBusyWaitHooks / setBusyWaitSliceHook)
  static constexpr unsigned long BUSY_WAIT_HOOK_THRESHOLD_MS = 20;
  void (*_busyWaitBeginHook)() = nullptr;
  void (*_busyWaitEndHook)() = nullptr;
  bool (*_busyWaitSliceHook)(int8_t busyPin, uint8_t busyLevel) = nullptr;

  // One idle step of a long BUSY wait: defer to the slice hook once the wait
  // has proven long, otherwise (or if the hook declines) plain-delay.
  void busyIdle(bool longWait, uint8_t busyLevel, uint8_t fallbackDelayMs) {
    if (longWait && _busyWaitSliceHook != nullptr && _busyWaitSliceHook(_pins.busy, busyLevel)) {
      return;
    }
    delay(fallbackDelayMs);
  }

  void createPmLocks();
  [[nodiscard]] Transaction transaction();

  EpdPins _pins{-1, -1, -1, -1, -1, -1};
  SPISettings _spi;
  BusyPolarity _busy = BusyPolarity::ActiveHigh;
  uint32_t _spiHz = 20000000;
  int8_t _coCs = -1;
  int8_t _spiMiso = -1;
  void* _dmaDevice = nullptr;
  bool _dmaEnabled = true;
};

}  // namespace freeink
