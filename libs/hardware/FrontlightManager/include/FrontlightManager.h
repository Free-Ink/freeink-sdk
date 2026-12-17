#pragma once

// FreeInk SDK — frontlight manager.
//
// Drives a PWM frontlight described by BoardConfig::ACTIVE.frontlight. Inert on
// boards without one (e.g. Xteink X4/X3), so it is always safe to construct.
//
// Two topologies, selected purely by the board profile:
//   * Single channel (Silkscreen primary LED, LilyGo backlight, Murphy): one PWM pin
//     (frontlight.gpio). setColorTemperature() is a no-op.
//   * Warm/cool pair (Xteink X4 Pro: cool=GPIO8, warm=GPIO9): two independent PWM
//     channels. Overall brightness is the total light; color temperature splits that
//     total between the cool (gpio) and warm (gpioWarm) strings, so brightness stays
//     roughly constant as the color shifts. Metalio Plus drives both strings at the selected
//     brightness at neutral and fades one toward each color endpoint. setColorTemperature() drives the mix.

#include <Arduino.h>
#include <BoardConfig.h>

class FrontlightManager {
 public:
  // Bring up the PWM channel(s). No-op if the board has no frontlight.
  void begin();

  // Set brightness as a 0-100 percentage, mapped to duty through a perceptual
  // gamma-1.6554 curve (1% is the smallest non-zero duty step, not 1% linear
  // duty). 0 turns the light off. On most warm/cool boards this is the TOTAL
  // brightness; the current color-temperature split is preserved.
  void setBrightness(uint8_t percent);

  // Set brightness with 8-bit control and a perceptual curve. Level 1 maps to the
  // smallest non-zero hardware duty, making dim night reading possible.
  void setBrightnessLevel(uint8_t level);

  // Convenience: fully off / restore last brightness.
  void off();
  void on();

  // Two sleep paths, for two different questions. Both are kept: neither
  // subsumes the other.
  //
  //   prepareForDeepSleep()  every board. Parks the pad at the LED's INACTIVE
  //                          level, so it is correct on active-low lights too,
  //                          and covers the PM1 path that has no ESP pad at all.
  //   park()/releaseOnWake() LEDC boards built with FREEINK_FRONTLIGHT_LS. Also
  //                          hands back the RC_FAST KEEP_ALIVE clock that keeps
  //                          LIGHT sleep shallow, which is not a deep-sleep
  //                          concern and is not what the other one does.

  // Park the light for deep sleep: stop the PWM, then drive and LATCH the output
  // pin(s) at the LED's inactive level (gpio_hold_en, so the level survives the
  // sleep). Call it on the way into deep sleep, before the rails go down.
  //
  // Not the same as off(): off() writes a zero duty, but the pad is still owned
  // by LEDC and sleep entry hands it to esp_sleep_config_gpio_isolate(), which
  // floats it -- what the light does then is down to an external pull, a
  // board-layout detail. A frontlight left lit is the single largest load a
  // sleeping reader can carry, so it is driven off rather than assumed off.
  // begin() releases the hold on the next boot.
  void prepareForDeepSleep();

  // Cut frontlight leakage through deep sleep: drive the LED pads LOW and hold
  // them (so the level survives deep sleep via gpio_deep_sleep_hold_en), and
  // release the LEDC KEEP_ALIVE clock. Call from the consumer's sleep path just
  // before deep sleep. Only meaningful on LEDC frontlights (no-op otherwise).
  // releaseOnWake() must be called at boot before begin() re-attaches the
  // channels.
  // Implemented only under FREEINK_FRONTLIGHT_LS, so guard the declarations to
  // match (otherwise boards without it get an undefined reference at link time).
#ifdef FREEINK_FRONTLIGHT_LS
  void park();

  // Undo park() at boot so begin() can re-attach the LEDC channels. The release is
  // UNCONDITIONAL: park() latches a digital pad hold that survives deep sleep AND
  // the wake reset, while _lsParked (a DRAM flag) is lost on reset — so after a
  // wake the hold is still present even though _lsParked reads false. Releasing
  // unconditionally (gpio_hold_dis on a non-held pad is a harmless no-op) is the
  // only way to guarantee the held pad is cleared; every other driver releases
  // holds unconditionally before driving for this reason.
  void releaseOnWake();
#endif

  // Warm/cool mix, 0 = fully cool, 100 = fully warm, 50 = neutral. Only meaningful on a
  // two-channel board (hasColorTemperature()); a no-op on single-channel frontlights.
  void setColorTemperature(uint8_t warmPercent);

  bool present() const {
#if FREEINK_CAP_FRONTLIGHT
    // A PMIC-driven frontlight (Paper Mono: PM1 PWM0 -> AW9967) has no ESP
#if FREEINK_DEVICE_EEGO_A4
    // An optional EEGO A4 LM3630A is present only after begin() gets an ACK.
    if (BoardConfig::ACTIVE.board == BoardConfig::Board::EegoA4 && BoardConfig::hasI2cFrontlight()) return _begun;
#endif
#if FREEINK_DEVICE_PICCO
    // Picco's dual-channel I2C LED driver is present only after begin() gets an ACK.
    if (BoardConfig::ACTIVE.board == BoardConfig::Board::Picco && BoardConfig::hasI2cFrontlight()) return _begun;
#endif
    // GPIO, so viaPm1Pwm counts as present alongside the LEDC-pin boards.
    return BoardConfig::ACTIVE.frontlight.gpio != BoardConfig::PIN_UNASSIGNED ||
           BoardConfig::ACTIVE.frontlight.viaPm1Pwm;
#else
    return false;  // frontlight code not compiled in (FREEINK_CAP_FRONTLIGHT=0)
#endif
  }

  // True when the board wires a second (warm) channel, so setColorTemperature() does
  // something. False on single-channel frontlights and on boards with none.
  bool hasColorTemperature() const {
#if FREEINK_DEVICE_EEGO_A4 && FREEINK_CAP_FRONTLIGHT
    if (BoardConfig::ACTIVE.board == BoardConfig::Board::EegoA4) {
      return present() && BoardConfig::hasColorTemperatureFrontlight();
    }
#endif
#if FREEINK_DEVICE_PICCO && FREEINK_CAP_FRONTLIGHT
    if (BoardConfig::ACTIVE.board == BoardConfig::Board::Picco) {
      return present() && BoardConfig::hasColorTemperatureFrontlight();
    }
#endif
#if FREEINK_CAP_WARMLIGHT
    return BoardConfig::ACTIVE.frontlight.gpio != BoardConfig::PIN_UNASSIGNED &&
           BoardConfig::ACTIVE.frontlight.gpioWarm != BoardConfig::PIN_UNASSIGNED;
#else
    return false;  // no warm-channel board in this build (FREEINK_CAP_WARMLIGHT=0)
#endif
  }

  uint8_t brightness() const { return _brightness; }
  uint8_t brightnessLevel() const { return _brightnessLevel; }
  uint8_t colorTemperature() const { return _warmPercent; }

 private:
#if FREEINK_CAP_FRONTLIGHT
  // Recompute and write both channels from _brightness + _warmPercent.
  void apply();
#if FREEINK_DEVICE_EEGO_A4
  // LM3630A (I2C) frontlight helpers — see FrontlightManager.cpp.
  bool lm3630aWrite(uint8_t reg, uint8_t value);
  bool lm3630aRead(uint8_t reg, uint8_t& value);
  bool lm3630aUpdate(uint8_t reg, uint8_t mask, uint8_t value);
  bool configureLm3630a();
  void applyLm3630a();
#endif
#if FREEINK_DEVICE_PICCO
  // Picco dual-channel warm/cool I2C LED driver helpers — see FrontlightManager.cpp.
  bool piccoWrite(uint8_t reg, uint8_t value);
  bool piccoUpdate(uint8_t reg, uint8_t mask, uint8_t value);
  bool configurePicco();
  void applyPicco();
#endif
#endif
#ifdef FREEINK_FRONTLIGHT_LS
  // Keep RC_FAST powered through light sleep only while the light is actually
  // lit. The LEDC driver's KEEP_ALIVE config pins RC_FAST (and the digital
  // domain at its higher sleep bias) for every light-sleep window from boot;
  // begin() cancels that via the refcounted sleep sub-mode API and apply()
  // re-arms it on 0<->nonzero total-duty transitions, so dark idle sleeps at
  // full depth.
  void updateLsKeepAlive(bool lit);
  bool _lsAttachOk = false;        // both channel attaches succeeded (refcount is balanced)
  bool _lsKeepAliveArmed = false;  // our own +1 on the RC_FAST sleep sub-mode is active
  bool _lsParked = false;          // park() has driven + held the frontlight pads LOW
#endif

  bool _begun = false;
#if FREEINK_DEVICE_EEGO_A4 || FREEINK_DEVICE_PICCO
  bool _i2cConfigured = false;
#endif
  uint8_t _brightness = 0;
  uint8_t _brightnessLevel = 0;
  bool _useLevel = false;
  // Duty written by the previous apply(); 0 = the light was off. The off->on
  // edge is what arms the boost kick-start (see apply()).
  uint32_t _lastTotalDuty = 0;
  uint8_t _lastBrightness = 50;
  uint8_t _warmPercent = 50;  // neutral by default
};
