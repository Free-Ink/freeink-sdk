#pragma once

#include <cstdint>

// FreeInk SDK — deep-sleep / wake power management.
//
// Owns the one hardware concern the rest of the SDK leaves to the consumer: the
// per-SoC deep-sleep GPIO-wakeup difference. RISC-V parts (C3/C6/H2) wake from
// deep sleep via the "gpio" source (esp_deep_sleep_enable_gpio_wakeup); Xtensa
// parts (S3/S2, classic ESP32) wake via RTC ext1 (esp_sleep_enable_ext1_wakeup).
// Hardcoding either one blocks a multi-MCU build (see docs/consumer-mcu-portability.md).
//
// This picks the right source at compile time from SoC capability macros, and
// reads the wake pin + active level from BoardConfig::ACTIVE.input, so the same
// consumer code deep-sleeps correctly on every supported board. The wake pin must
// be RTC-capable on ext1 parts (true for the Silkscreen power button).

namespace freeink {

class PowerManager {
 public:
  // Arm wake-on-power-button using the SoC-correct wakeup source and the active
  // board's power pin + polarity (powerActiveHigh -> wake on HIGH, else LOW).
  // Returns false if the board has no power pin (PIN_UNASSIGNED); nothing armed.
  static bool armPowerButtonWakeup();

  // Arm deep-sleep wake on an arbitrary set of GPIOs (gpioMask, wakeLow = wake on
  // the low level) using the SoC-correct source (ext1 on Xtensa, gpio on RISC-V).
  // Use for extra wake lines beyond the power button — a touch INT, a second
  // button, an IO-expander INT. The pins must be RTC-capable on ext1 parts.
  static void armWakeOnPins(uint64_t gpioMask, bool wakeLow = true);

  // Poll the power-button GPIO (raw read, with the matching pull) until released,
  // so deep sleep isn't immediately cancelled by a still-held press.
  static void waitForPowerButtonRelease();

  // Drive every assigned peripheral power-rail enable in the active board
  // profile (display / SD / touch / mic) to its OFF level and latch it with
  // gpio_hold_en() so the load switches stay off through deep sleep (deepSleep()
  // enables gpio_deep_sleep_hold_en(), which makes the holds persist). Without
  // this, boards with gated rails (e.g. Sticky: GT911 on TP_PWR_EN, SD on
  // SD_PWR_EN, EPD on EP_PWR_EN) leave those peripherals powered all through
  // deep sleep — milliamps of standby drain. No-op on boards whose rails are
  // PIN_UNASSIGNED (X4/X3). Call after the display driver's deep-sleep command
  // and before deepSleep(); wake is a chip reset, so rails re-enable in the
  // normal init path. Display RESET is held LOW when its rail is cut (avoids
  // back-powering an unpowered controller) and HIGH when its rail remains on
  // (keeps deep-sleep state stable). NOTE: cutting the touch rail forfeits
  // touch-to-wake.
  //
  // Boards with NO gated rail are not left alone either, because there the
  // peripheral simply stays powered and something has to quiet it:
  //   * Touch — the controller is parked in reset (RESET held asserted) on
  //     profiles that opt in via TouchConfig::holdResetInSleep. A GT911 left
  //     scanning costs several mA, dwarfing every other sleep load.
  //   * SD — chip-select is held DEASSERTED on profiles that opt in via
  //     SdPins::holdCsInSleep, so a still-powered card idles deselected
  //     instead of floating into an undefined selection state.
  // Every one of these holds is released again by the corresponding bring-up
  // path (InputManager's touch reset, SDCardManager::begin(),
  // BoardConfig::releaseSdRail()) — gpio_hold_en survives the wake reset, and a
  // held pad silently swallows writes, so a missing release means dead hardware
  // after the first sleep and only after a sleep.
  static void powerDownRailsForSleep();

  // Isolate floating GPIOs to cut sleep current, then enter deep sleep. Does not
  // return — the chip resets on wake.
  [[noreturn]] static void deepSleep();

  // Convenience: wait for release, arm the power-button wakeup, then deep sleep.
  [[noreturn]] static void deepSleepUntilPowerButton();

  // esp_deep_sleep_start() is documented as not returning, but deepSleep()
  // calls esp_restart() if it ever does (instead of a busy-loop -- see that
  // function). This reports whether the *previous* boot took that abort
  // path, and clears the record so it only surfaces once. wakeupCause/
  // wakePinLevel are the values captured at the moment of the abort.
  struct AbortedSleepInfo {
    bool aborted = false;
    int wakeupCause = 0;
    int wakePinLevel = 0;
  };
  static AbortedSleepInfo takeAbortedSleepInfo();
};

}  // namespace freeink
