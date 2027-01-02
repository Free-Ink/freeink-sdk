#pragma once

// FreeInk SDK — input abstraction.
//
// Reads buttons across board input styles (ADC resistor ladder, plain digital
// buttons, confirm-hold-for-back, five-key) selected from BoardConfig::ACTIVE,
// and exposes a uniform edge/level button API. Capacitive touch is abstracted
// behind the same object: hasTouch()/getTouchPoint() are inert on boards
// without a configured TouchController.

#include <Arduino.h>
#include <BoardConfig.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>

#include <cstdint>
#if FREEINK_TOUCH_CST816S && (FREEINK_DEVICE_METALIO_EINK4 || FREEINK_DEVICE_METALIO_EINK4_PLUS)
#include <atomic>
#endif

class InputManager {
 public:
  InputManager();
  ~InputManager();
  void begin();
  // Metalio only: capture touch every 10 ms while update()/queries stay on the main thread.
  // Requires PSRAM. Returns false on unsupported boards or allocation failure; synchronous polling remains usable.
  // Mutually exclusive with beginAsync(). Stop before destroying this object or changing boards.
  bool beginBufferedTouch();
  void endBufferedTouch();
  // Screen transition: discard queued input and ignore an inherited contact until release.
  void discardBufferedTouch();
  // Capture clock of the delivered touch frame; use for downstream gesture timers.
  uint32_t touchFrameTime() const;
  // A4: stop touch and release the shared I2C bus after all other bus users finish.
  bool prepareForDeepSleep();
  uint8_t getState();

  // Call regularly from the main loop to update button and touch edge state.
  void update();

  // Level state from the last update().
  bool isPressed(uint8_t buttonIndex) const;

  // Current electrical level of the configured power-button GPIO, before
  // logical click/hold classification. False when the board has no such GPIO.
  bool isPowerButtonPhysicallyPressed() const;

  // Sample the ADC ladder without polling touch or changing debounced button state.
  bool isAdcLadderPhysicallyPressed();

  // Press edge since the previous update().
  bool wasPressed(uint8_t buttonIndex) const;

  // Any button press edge since the previous update().
  bool wasAnyPressed() const;

  // Release edge since the previous update().
  bool wasReleased(uint8_t buttonIndex) const;

  // Any button release edge since the previous update().
  bool wasAnyReleased() const;

  // True while a raw state change is still inside the debounce window (the last
  // raw sample differs from the committed state). A change only commits after
  // two consecutive matching samples, so hosts that poll slowly (e.g. a
  // sleep-sliced idle loop) should re-poll quickly while this is set —
  // otherwise a press shorter than the poll period lands in a single sample and
  // is dropped.
  bool isDebouncePending() const { return lastState != currentState; }

  // Duration between the first button press and final release.
  unsigned long getHeldTime() const;

  // Duration of the current or most recent power-button hold.
  // PMIC click pulses report zero, independent of the interval between updates.
  unsigned long getPowerButtonHeldTime() const;

  static constexpr uint8_t BTN_BACK = 0;
  static constexpr uint8_t BTN_CONFIRM = 1;
  static constexpr uint8_t BTN_LEFT = 2;
  static constexpr uint8_t BTN_RIGHT = 3;
  static constexpr uint8_t BTN_UP = 4;
  static constexpr uint8_t BTN_DOWN = 5;
  static constexpr uint8_t BTN_POWER = 6;

  // Pins. POWER_BUTTON_PIN stays constexpr (consumers reference it in
  // pin-config contexts) and is bound to the build's default device; the input
  // code reads the runtime-active power pin internally so multi-device builds
  // stay correct.
  static constexpr int BUTTON_ADC_PIN_1 = 1;
  static constexpr int BUTTON_ADC_PIN_2 = 2;
  static constexpr int POWER_BUTTON_PIN = BoardConfig::DEFAULT_DEVICE.input.power;

  bool isPowerButtonPressed() const;

  static const char* getButtonName(uint8_t buttonIndex);

  // --- Capacitive touch (inert unless BoardConfig::ACTIVE.touch is configured)
  // ---
  struct TouchPoint {
    bool valid;
    uint16_t x;
    uint16_t y;
    unsigned long timestamp;
  };

  // Fixed-size contact snapshot for allocation-free multi-touch polling. `id`
  // is the controller's track ID (GT911) when `idsStable` is true.
  // Coordinate-only frames — GT911's coordsAtByte0 variant and the EEGO A4's
  // GSLX680 (hardware-validated 2026-10-29: record top nibbles are always 0)
  // — expose frame-local record slots instead, so callers must not retain
  // those IDs across frames. `count` is capped at MAX_TOUCH_CONTACTS;
  // `reportedCount` keeps the frame's actual on-glass contact count (on
  // GSLX680 the raw controller count also carries home-key, past-glass and
  // padding records, which are filtered per-contact) so callers can detect
  // truncation and opt into only the contact counts they support.
  static constexpr uint8_t MAX_TOUCH_CONTACTS = 4;
  struct MultiTouchPoint {
    uint8_t id;
    TouchPoint point;
  };
  struct TouchSnapshot {
    uint8_t count;
    uint8_t reportedCount;
    bool idsStable;
    MultiTouchPoint points[MAX_TOUCH_CONTACTS];
  };

  // True if this board has a touch controller configured.
  bool hasTouch() const;
  // True while a GT911 or GSLX680 controller is present, or when the Picco
  // TMA525C's GET_SYSINFO confirms multiple contacts. Other touch
  // controllers retain their existing single-contact contract.
  bool supportsMultiTouch() const;
  // Latest multi-touch contacts (GT911, GSLX680, multi-contact Picco),
  // capped at MAX_TOUCH_CONTACTS. Gesture consumers should check reportedCount
  // for the exact cardinality they support.
  TouchSnapshot getTouchSnapshot() const;
  // The most recent touch sampled during #update(). valid == false when idle.
  TouchPoint getTouchPoint() const;
  // True while a touch is currently down.
  bool isTouchPressed() const;
  // True if a touch began between the last two #update() calls.
  bool wasTouchPressed() const;
  // True if a touch ended between the last two #update() calls.
  bool wasTouchReleased() const;
  // One-shot tap on release. Returns touch-down (on Picco, an early settled sample)
  // normalized to 0..1 in the panel's native frame; false when no tap completed
  // this update.
  bool wasTouchTap(float& nx, float& ny) const;
  // Press edge with the touch-down position normalized in the panel's native
  // frame.
  bool wasTouchPressedAt(float& nx, float& ny) const;
  // Off-screen capacitive page keys only; excludes physical volume buttons.
  // Bit positions match the configured logical button indices.
  uint8_t capacitivePageButtonMask() const {
#if FREEINK_CAP_TOUCH
    return cstVirtualButtons;
#else
    return 0;
#endif
  }
  // True while the current touch is still a tap candidate: finger down,
  // movement remains within tap slop. Writes the current normalized tap position
  // and time since touch-down. On Picco the position can change as the finger settles.
  bool isTouchTapCandidate(float& nx, float& ny, unsigned long& heldMs) const;
  // True while a touch is down; writes the CURRENT contact position normalized
  // to 0..1 in the panel's native frame. Unlike #isTouchTapCandidate there is
  // no tap-slop gate — the position follows the moving finger, for drag
  // interactions (sliders). Callers own any threshold/hysteresis they need.
  bool isTouchHeldAt(float& nx, float& ny) const;
  // Duration (ms) of the last touch contact, latched on release.
  unsigned long lastTouchHeldMs() const;
  // Swipe gesture on release. Returns start/end positions normalized in the
  // panel's native frame; callers map orientation and check this before tap.
  bool wasSwipe(float& nxStart, float& nyStart, float& nxEnd, float& nyEnd) const;
  // One-shot 2-4 contact translation gesture. The SDK reports the number of
  // contacts plus their centroid start/end normalized in its panel-native
  // frame; applications opt into the exact counts they support, map display
  // orientation, and decide whether the result is up/down/left/right. Pinches,
  // diagonal motion, delayed gestures, ambiguous contact matching, track-ID
  // replacements, and sequences above MAX_TOUCH_CONTACTS are rejected.
  bool wasMultiTouchSwipe(uint8_t& contactCount, float& nxStart, float& nyStart, float& nxEnd, float& nyEnd,
                          unsigned long& durationMs) const;
  // One-shot two-contact rotation on release. Positive degrees are clockwise
  // and negative degrees counterclockwise in the corrected panel-native frame,
  // normalized to [-180, 180]. The center is the average of the start/end
  // contact centroids, normalized to 0..1. Pinches and sub-threshold turns are
  // rejected, and an accepted rotation cannot also become a translation.
  bool wasMultiTouchRotation(float& degrees, float& nxCenter, float& nyCenter, unsigned long& durationMs) const;
  // One-shot two-contact pinch/spread on release. `scale` is end separation
  // divided by start separation (<1.0 = pinch in / zoom out, >1.0 = spread /
  // zoom in). The center is the average of the start/end contact centroids,
  // normalized to 0..1. Rotations, tiny scale changes, and ambiguous contacts
  // are rejected, and an accepted pinch cannot also become a translation.
  bool wasMultiTouchPinch(float& scale, float& nxCenter, float& nyCenter, unsigned long& durationMs) const;
  // One-shot long-press: fires WHILE the finger is still down, once a
  // stationary contact (within tap slop) has been held TOUCH_LONG_PRESS_MS.
  // Uses the same position selection and normalization as wasTouchTap. Fires at
  // most once per contact. Detection alone has no side effects; callers that
  // act on it should call suppressTouchContact() so the eventual lift cannot
  // also tap. Cleared each #update().
  bool wasTouchLongPress(float& nx, float& ny) const;
  // Ignore the remainder of the current contact: tap, swipe, release,
  // tap-candidate and held queries report nothing until the finger lifts and
  // the release edge has passed, then a fresh contact is delivered normally.
  // Self-clears; async tap, single-swipe, multi-touch-swipe, and rotation
  // queues are gated by the same latch.
  void suppressTouchContact();
  // True if a screen-touch press/release or standalone capacitive home-key
  // event happened this frame. Coarse touch-input signal (the touch analogue
  // of wasAnyPressed/Released) for resetting idle/sleep timers and restoring
  // CPU frequency. False on non-touch boards.
  bool wasTouchActivity() const;
  // True while Metalio touch needs sampling (IRQ, held contact or Plus confirmation).
  // Idle loops should keep polling while this is set; it does not accept a tap.
  bool touchContactPending() const;
  // True on the press edge of the GT911 capacitive home key (controllers
  // without one never report it). Cleared each #update().
  bool wasHomeKeyPressed() const;
  // True once on release of a SHORT home-key press (held < the long-press
  // threshold); the primary "home" action. Suppressed when the same hold
  // already fired wasHomeKeyLongPressed(). Cleared each #update().
  bool wasHomeKeyTapped() const;
  // True once when the home key has been held past the long-press threshold
  // (~700 ms), while still down — a hold shortcut (e.g. open the reader menu).
  // Cleared each #update().
  bool wasHomeKeyLongPressed() const;
  // Home key currently held (level, not an edge). A motionless hold produces
  // no new-data frames, so its long-press threshold is timed by #update()
  // against the wall clock — a host that stops polling while this is true
  // stretches that threshold by however long it stayed away.
  bool isHomeKeyDown() const;

  // --- Slide switch (inert unless BoardConfig::ACTIVE.input.toggleSwitch is set)
  bool hasToggleSwitch() const { return BoardConfig::ACTIVE.input.toggleSwitch >= 0; }
  // Debounced switch position; begin() latches the boot position without
  // raising a change event. False on boards without a switch.
  bool isToggleSwitchOn() const { return toggleSwitchOn; }
  // True for the one update() in which the debounced position changed. Under
  // beginAsync() the task consumes this edge; poll isToggleSwitchOn() instead.
  bool wasToggleSwitchChanged() const { return toggleSwitchChangedEvent; }

  // Touch INT line usable as a light-sleep wake source, or -1. A host can only
  // wake from light sleep on a GPIO LEVEL (the edge detector is clock-gated
  // while asleep), so this reports the pin ONLY once the driver has put the
  // controller in a level-hold INT mode — the line then stays asserted from the
  // report frame until the poll clears the status register, which a level wake
  // cannot miss. -1 whenever that cannot be guaranteed (no touch, probe failed,
  // FREEINK_GT911_INT_WAKE not built, or the controller refused the mode);
  // callers must keep polling in that case. Also -1 while the poll cannot
  // read or clear the status register over I2C: a pending report would then
  // hold the line asserted indefinitely, so arming it would pin the host
  // awake. That state is transient (the pin comes back once a poll succeeds),
  // so query this before each sleep rather than caching it.
  int8_t touchWakeIrqPin() const;
  // Asserted level of #touchWakeIrqPin (true = LOW), from the board profile's
  // TouchConfig::irqActiveLow. The driver only ever programs a low-level hold,
  // and refuses to report the pin at all on a profile that claims otherwise.
  bool touchWakeIrqActiveLow() const;

  // Optional board hook for buttons that aren't direct GPIOs — e.g. a key
  // behind an I2C IO-expander (the LilyGo T5 S3 user button on its PCA9535). It
  // returns a (1<<BTN_*) bitmask that is OR'd into every update(); the board
  // reads its expander, so InputManager itself stays device-agnostic. Default:
  // none.
  using ButtonHook = uint8_t (*)();
  static void setButtonHook(ButtonHook hook) { s_buttonHook = hook; }
  // True once a board has installed such a hook. Lets a host tell that some of
  // its buttons are NOT readable as GPIO levels — e.g. a GPIO-interrupt idle
  // wait cannot see them and must keep polling instead.
  static bool hasButtonHook() { return s_buttonHook != nullptr; }

  // Boards such as Sticky wire OK/confirm and power/wake to the same GPIO. By
  // default a short click emits CONFIRM and a hold emits POWER. Apps that
  // expose a "short power click sleeps" option can flip short clicks to POWER.
  static void setSharedConfirmPowerShortPressEmitsPower(bool enabled) {
    s_sharedConfirmPowerShortPressEmitsPower = enabled;
  }

  // --- Optional background polling -------------------------------------------
  // Spawns a FreeRTOS task that samples the buttons every pollMs and latches
  // each press edge (a BTN_* index) into an internal queue. This decouples
  // input from rendering: on e-paper, a slow refresh blocks the app's main
  // loop, so a press that lands mid-refresh is otherwise lost — the task keeps
  // sampling (refresh busy-waits yield via delay()) and the app drains presses
  // with popPress() afterward. No-op if already started.
  //
  // When async polling is active the app must NOT call update()/wasPressed()
  // itself; the task owns the edge state. Drain with popPress() instead.
  void beginAsync(uint8_t taskPriority = 2, uint32_t pollMs = 15, uint8_t queueLen = 32);

  // Pop the next latched button index (BTN_*) into `button`. Returns false when
  // no press is pending (or async polling was never started).
  bool popPress(uint8_t& button);

  // Pop the next latched touch tap (normalized 0..1 panel-native coordinates,
  // same frame as wasTouchTap). The async task queues every completed tap, so
  // taps that land while the app thread renders or waits are never lost —
  // drain and route them afterwards. Returns false when no tap is pending.
  bool popTouchTap(float& nx, float& ny);

  // Pop the next latched swipe gesture (normalized 0..1 panel-native start/end
  // coordinates, same frame as wasSwipe). Like taps, async polling queues
  // swipes so gestures that complete during e-paper refreshes are not lost.
  bool popSwipe(float& nxStart, float& nyStart, float& nxEnd, float& nyEnd);

  // Pop a queued 2-4 contact translation, in the same normalized panel-native
  // coordinate frame as wasMultiTouchSwipe(). It has a dedicated queue so
  // existing popSwipe() consumers never receive multi-touch gestures. The
  // returned count is captured with the queued event and cannot be confused
  // with a later controller frame.
  bool popMultiTouchSwipe(uint8_t& contactCount, float& nxStart, float& nyStart, float& nxEnd, float& nyEnd,
                          unsigned long& durationMs);

  // Pop a queued completed two-contact rotation. Values use the same signed
  // degrees, normalized center, and duration contract as
  // wasMultiTouchRotation().
  bool popMultiTouchRotation(float& degrees, float& nxCenter, float& nyCenter, unsigned long& durationMs);

  // Pop a queued completed two-contact pinch/spread. Values use the same scale,
  // normalized center, and duration contract as wasMultiTouchPinch().
  bool popMultiTouchPinch(float& scale, float& nxCenter, float& nyCenter, unsigned long& durationMs);

  // --- Diagnostics -----------------------------------------------------------
  // A live sample of one button-group ADC pin: the raw reading plus the BTN_*
  // it currently classifies as (-1 = no band matched). On the Xteink ADC ladder
  // the six buttons are resistor dividers multiplexed onto two ADC pins
  // (Back/Confirm/Left/Right on group 1, Up/Down on group 2); X3 and X4 share
  // this pinout. A button-test or calibration screen uses this to spot a
  // drifted divider whose reading no longer lands in the band the firmware
  // expects — visible from the raw value regardless of how it classifies.
  struct ButtonAdcSample {
    int pin;     // GPIO sampled (BUTTON_ADC_PIN_1 / BUTTON_ADC_PIN_2)
    int raw;     // raw analogRead() value, or -1 if this board has no ADC ladder
    int button;  // classified BTN_* index, or -1 for no match
  };

  // Sample both button-group ADC pins now (synchronous analogRead). Safe to
  // call alongside async polling. On boards without the Xteink ADC ladder both
  // samples report raw = -1, button = -1.
  void readButtonAdc(ButtonAdcSample& group1, ButtonAdcSample& group2);

 private:
  static ButtonHook s_buttonHook;

  QueueHandle_t _asyncQueue = nullptr;
  QueueHandle_t _asyncTapQueue = nullptr;
  QueueHandle_t _asyncSwipeQueue = nullptr;
  struct QueuedMultiTouchSwipe {
    uint16_t startX;
    uint16_t startY;
    uint16_t endX;
    uint16_t endY;
    uint8_t contactCount;
    uint16_t durationMs;
  };
  QueueHandle_t _asyncMultiTouchSwipeQueue = nullptr;
  struct QueuedMultiTouchRotation {
    float degrees;
    uint16_t centerX;
    uint16_t centerY;
    uint16_t durationMs;
  };
  QueueHandle_t _asyncMultiTouchRotationQueue = nullptr;
  struct QueuedMultiTouchPinch {
    float scale;
    uint16_t centerX;
    uint16_t centerY;
    uint16_t durationMs;
  };
  QueueHandle_t _asyncMultiTouchPinchQueue = nullptr;
  TaskHandle_t _asyncTask = nullptr;
  uint32_t _asyncPollMs = 15;
  static void asyncTaskTrampoline(void* self);
  void asyncPoll();

  int getButtonFromADC(int adcValue, const int ranges[], int numButtons);
  bool isDigitalPressed(int8_t pin) const;
  uint8_t getDigitalState() const;
  void updateConfirmBackHold(unsigned long currentTime);
  void updateConfirmPowerHold(unsigned long currentTime);
  void updateDigitalTwoButton(unsigned long currentTime);
  void applyStateChange(uint8_t state, unsigned long currentTime);

  // Touch backend. Compiled only when FREEINK_CAP_TOUCH is set; dispatches on
  // BoardConfig::ACTIVE.touch.controller (CHSC6x, GT911, or FT5x06/FT6336).
  // Each driver's definitions exist only when its FREEINK_TOUCH_* flag is set.
  void beginTouch();
  uint8_t serviceTouch();  // runs the machine; returns synthesized button mask
  void updateTouchFromIrq(unsigned long now,
                          int irqRaw);  // CHSC6x I2C poll + touch-bit gate
  void pollGt911(unsigned long now);    // GT911 polled read
  void beginCst816s();
  void pollCst816s(unsigned long now);
#if FREEINK_TOUCH_CST816S && (FREEINK_DEVICE_METALIO_EINK4 || FREEINK_DEVICE_METALIO_EINK4_PLUS)
  struct BufferedTouchSample {
    uint32_t atMs;
    uint32_t generation;
    uint8_t data[11];
    bool ok;
  };
  static constexpr unsigned TOUCH_QUEUE_LENGTH = 256;  // 2.56 s at 100 Hz; overflow cancels the contact.
  QueueHandle_t touchQueue = nullptr;
  StaticQueue_t* touchQueueControl = nullptr;
  uint8_t* touchQueueStorage = nullptr;
  std::atomic<bool> touchWorkerStop{false};
  std::atomic<bool> touchWorkerRunning{false};
  std::atomic<bool> touchQueueOverflow{false};
  std::atomic<uint32_t> touchGeneration{0};
  std::atomic<uint32_t> lastCapturedContactAt{0};
  // The Plus's expander keys (pressed-bits mask, 0 = none), mirrored by the
  // touch sampler task every PLUS_KEY_POLL_MS. update()/power-key queries read
  // this instead of the I2C bus so a stalled transfer cannot block input
  // routing; the direct read remains as the fallback when no sampler runs.
  std::atomic<uint16_t> polledPlusKeys{0};
  uint32_t plusKeysPolledAt = 0;
  static constexpr uint32_t PLUS_KEY_POLL_MS = 50;
  uint32_t bufferedTouchAt = 0;
  bool bufferedTouchWaitRelease = false;
  uint32_t bufferedTouchWaitSince = 0;
  bool bufferedButtonsSettling = false;
  uint8_t bufferedPageButtons = 0;
  static void bufferedTouchTask(void* self);
  void captureTouchSample();
  void pollPlusExpanderKeys();
  uint8_t serviceBufferedTouch();
#endif
  void processCst816s(unsigned long now, const uint8_t* data, bool ok);
  void classifyTouchLongPress(unsigned long now);
  uint8_t cstVirtualButtons = 0;
  unsigned long cstLastSample = 0;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  bool plusContactConfirmed = false;
  bool plusSwipeAwaitingLift = false;
  uint8_t plusContactId = 0;
#endif
  void beginFt5x06();
  void pollFt5x06(unsigned long now);
  bool ft5x06WriteReg(uint8_t reg, uint8_t value);
  bool ft5x06ReadReg(uint8_t reg, uint8_t* buf, uint8_t len);
  bool readChsc6xPoint(TouchPoint& point);
  bool decodeChsc6xFrame(const uint8_t* data, size_t len, TouchPoint& point) const;
  uint16_t mapTouchAxis(uint16_t raw, uint16_t rawMin, uint16_t rawMax, uint16_t outMax) const;
  void beginGt911();
  bool gt911ReadReg(uint16_t reg, uint8_t* buf, uint8_t len);
  bool gt911ClearStatus();
#if FREEINK_TOUCH_GT911 && FREEINK_GT911_INT_WAKE
  bool gt911WriteReg(uint16_t reg, const uint8_t* buf, uint8_t len);
  // Put the INT line in low-level hold mode so it can serve as a light-sleep
  // wake source; sets touchWakeIrqUsable on success.
  void gt911ConfigureIntWake();
  // Status-register access for the INT-wake path: bounded retries, and a
  // latched fault (gt911StatusFault) while 0x814E cannot be read or cleared,
  // both only once the INT has been offered (touchWakeIrqUsable).
  bool gt911ReadStatusForWake(uint8_t& status);
  void gt911ClearStatusForWake();
  void gt911SetStatusFault(bool fault);
  uint8_t gt911StatusTries() const;
  // 0x814E could not be read or cleared: touchWakeIrqPin() reports -1.
  bool gt911StatusFault = false;
#endif  // FREEINK_TOUCH_GT911 && FREEINK_GT911_INT_WAKE
  void beginFt6336u();
  void pollFt6336u(unsigned long now);
  void beginGslx680();
  void gslInitBody();
  static void gslInitTask(void* arg);
  void waitForTouchInit() const;
  bool gslInitRunning = false;  // GSLX680 boot task still running (EEGO A4)
  void pollGslx680(unsigned long now);
  static void gslCalibrate(uint16_t rawX, uint16_t rawY, int16_t& screenX, int16_t& screenY);
  bool gslWrite(uint8_t reg, const uint8_t* data, uint8_t len);
  bool gslRead(uint8_t reg, uint8_t* buf, uint8_t len);
  void beginTma525c();               // Onyx Picco Parade TMA525C (I2C 0x24) init/reset
  enum Tma525cCaps : uint8_t {
    TMA525C_NONE = 0,
    TMA525C_PRESENT = 1 << 0,
    TMA525C_TAP_REFINEMENT = 1 << 1,
  };
  Tma525cCaps probeTma525c();
  bool pollTma525c(unsigned long now);  // True if reports may be left for the next poll.
#if FREEINK_DEVICE_PICCO && FREEINK_TOUCH_FT5X06
  void pollPiccoFt6336(unsigned long now);
#endif
  enum class Tma525cReport : uint8_t { None, Contacts, Lifted, NextTouch };
  // `lifted`: this poll has read a lift, at piccoLiftTick, that no contact has taken back yet.
  Tma525cReport readTma525cReport(unsigned long now, bool lifted);
  void releaseTma525c(unsigned long now);
  bool gslUploadFirmware();

  enum class MultiTouchGestureState : uint8_t { Idle, Tracking, Blocked };
  struct TrackedTouchContact {
    uint8_t id;
    TouchPoint start;
    TouchPoint last;
  };
  void updateMultiTouchGesture(const TouchSnapshot& snapshot, unsigned long now);
  void startMultiTouchGesture(const TouchSnapshot& snapshot, unsigned long now);
  void blockMultiTouchGesture();
  void finishMultiTouchGesture(unsigned long now);
  void resetMultiTouchGesture();
  void cancelMultiTouchGesture();
  bool matchMultiTouchSnapshot(const TouchSnapshot& snapshot);
  bool expandMultiTouchGesture(const TouchSnapshot& snapshot, unsigned long now);
  bool findContactAssignment(const TouchSnapshot& snapshot, uint8_t trackedCount,
                             uint8_t assignment[MAX_TOUCH_CONTACTS]) const;
  bool isTrackedContact(const MultiTouchPoint& point) const;
  bool hasStableTranslationGeometry() const;
  bool hasEligibleRotationScale() const;
  bool isMultiTouchTranslation(unsigned long now) const;
  bool classifyMultiTouchRotation(unsigned long now);
  bool classifyMultiTouchPinch(unsigned long now);
  void normalizeTouchPoint(uint16_t x, uint16_t y, float& nx, float& ny) const;
  void normalizeTapPoint(float& nx, float& ny) const;

  void updateToggleSwitch(unsigned long now);
  bool toggleSwitchOn = false;
  bool toggleSwitchRaw = false;
  bool toggleSwitchChangedEvent = false;
  unsigned long toggleSwitchRawSince = 0;

  uint8_t currentState;
  uint8_t lastState;
  uint8_t pressedEvents;
  uint8_t releasedEvents;
  unsigned long lastDebounceTime;
  unsigned long buttonPressStart;
  unsigned long buttonPressFinish;
  unsigned long powerButtonPressStart;
  unsigned long powerButtonPressFinish;
  unsigned long confirmBackPressStart;
  bool confirmBackPhysicalPressed;
  bool confirmBackLongPressActive;
  unsigned long confirmPowerPressStart;
  bool confirmPowerPhysicalPressed;
  bool confirmPowerLongPressActive;
  uint8_t twoButtonPhysicalState;
  unsigned long twoButtonPressStart;
  bool twoButtonLongPressActive;
  bool twoButtonChordSeen = false;  // both buttons were down during this press
#if FREEINK_DEVICE_PAPERMONO
  bool powerButtonClick = false;  // Retained through release; polling latency is not click duration.
#endif

  bool touchDataEnabled = false;         // I2C up, controller present
  bool touchWakeIrqUsable = false;       // INT held in a level mode (touchWakeIrqPin)
#if FREEINK_TOUCH_TMA525C
  uint8_t piccoMaxContacts = 1;  // GET_SYSINFO-confirmed panel capability
  bool piccoUseFt6336 = false;   // BOOX Picco FT6336U revision (I2C 0x2E)
  uint16_t piccoLiftTick = 0;    // controller clock at the last lift read
  // The first report of a touch that followed a lift in the same batch, for the next poll (length 0: none).
  uint8_t piccoNextTouch[7 + MAX_TOUCH_CONTACTS * 10] = {};
  uint8_t piccoNextTouchLen = 0;
#if FREEINK_DEVICE_PICCO
  bool piccoRefining = false;
  uint16_t piccoDownTick = 0;
  TouchPoint piccoTap{};
#endif
#endif
  uint8_t gt911Addr = 0;                 // resolved GT911 address (0 until probed)
  unsigned long touchIrqPulseUntil = 0;  // synthesized-confirm window after a press
  unsigned long touchReadAt = 0;         // next scheduled I2C poll
  unsigned long touchReleaseAt = 0;
  bool touchPressed = false;
  bool touchPressedEvent = false;
  bool touchReleasedEvent = false;
  bool touchHomeKeyEvent = false;  // GT911 capacitive home key, press edge
  bool touchHomeKeyDown = false;
  bool touchHomeKeyTapEvent = false;   // short-press release edge (one-shot)
  bool touchHomeKeyLongEvent = false;  // held past the long-press threshold (one-shot)
  bool touchHomeKeyLongFired = false;  // latched for the current hold so long
                                       // fires once and suppresses the tap
  unsigned long touchHomeKeyDownAt = 0;
  static constexpr unsigned long HOME_KEY_LONG_PRESS_MS = 700;
  TouchPoint touchPoint = {false, 0, 0, 0};
  TouchSnapshot touchSnapshot{};
  MultiTouchGestureState multiTouchGestureState = MultiTouchGestureState::Idle;
  TrackedTouchContact multiTouchContacts[MAX_TOUCH_CONTACTS] = {};
  uint8_t trackedTouchContactCount = 0;
  bool multiTouchRotationEligible = false;  // a confirmed scale change vetoes rotation
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  bool multiTouchRotationScaleLike = false;
  uint32_t multiTouchRotationScaleLikeAt = 0;
#endif
  bool touchMultiContactSequence = false;   // suppresses single-contact classifiers until full release
  bool multiTouchSwipeEvent = false;
  uint8_t multiTouchSwipeContactCount = 0;
  uint16_t multiTouchSwipeStartX = 0;
  uint16_t multiTouchSwipeStartY = 0;
  uint16_t multiTouchSwipeEndX = 0;
  uint16_t multiTouchSwipeEndY = 0;
  uint16_t multiTouchSwipeDurationMs = 0;
  bool multiTouchRotationEvent = false;
  float multiTouchRotationDegrees = 0.0f;
  uint16_t multiTouchRotationCenterX = 0;
  uint16_t multiTouchRotationCenterY = 0;
  uint16_t multiTouchRotationDurationMs = 0;
  bool multiTouchPinchEvent = false;
  float multiTouchPinchScale = 1.0f;
  uint16_t multiTouchPinchCenterX = 0;
  uint16_t multiTouchPinchCenterY = 0;
  uint16_t multiTouchPinchDurationMs = 0;
  TouchPoint touchDownPoint = {false, 0, 0, 0};  // first sample of the current contact (tap routing)
  TouchPoint touchUpPoint = {false, 0, 0, 0};    // last sample before release (swipe routing)
  unsigned long lastTouchHeldDurationMs = 0;     // contact duration, latched at release
  bool touchMovedBeyondTapSlop = false;          // cancels stationary hold/long-press classification
  bool touchMovedBeyondTapReleaseSlop = false;   // cancels tap-on-release once motion reaches swipe distance
  bool touchLongPressEvent = false;              // one-shot, mirrors touchHomeKeyLongEvent
  bool touchLongPressFired = false;              // latched for the current contact so long-press fires once
  bool touchSuppressed = false;                  // suppressTouchContact() latch; holds through
                                                 // the release-edge frame, cleared in
                                                 // serviceTouch() once the contact is over

  static constexpr int NUM_BUTTONS_1 = 4;
  static const int ADC_RANGES_1[];

  static constexpr int NUM_BUTTONS_2 = 2;
  static const int ADC_RANGES_2[];

  static constexpr int ADC_NO_BUTTON = 3900;
  static constexpr unsigned long DEBOUNCE_DELAY = 5;
  static constexpr unsigned long CONFIRM_BACK_HOLD_MS = 650;
  static constexpr unsigned long CONFIRM_POWER_HOLD_MS = 400;
  static constexpr unsigned long TWO_BUTTON_HOLD_MS = 650;

  // Touch timing / protocol constants (ported from the Murphy M3 CHSC6x
  // driver).
  static constexpr unsigned long TOUCH_IRQ_PULSE_MS = 120;   // release hold-over after last valid read
  static constexpr unsigned long TOUCH_SAMPLE_DELAY_MS = 8;  // I2C poll cadence
  static constexpr int TOUCH_TAP_SLOP_PX = 28;
  static constexpr int TOUCH_SWIPE_MIN_PX = 60;
  static constexpr int TOUCH_TAP_RELEASE_SLOP_PX = TOUCH_SWIPE_MIN_PX - 1;
  static constexpr unsigned long TOUCH_SWIPE_MAX_MS = 700;
  static constexpr unsigned long TOUCH_MULTI_SWIPE_MAX_MS = 2000;
  static constexpr int TOUCH_MULTI_CONTACT_SEPARATION_SLOP_PX = 45;
  static constexpr int64_t TOUCH_CONTACT_ASSIGNMENT_AMBIGUITY_PX_SQ = 64;
  static constexpr unsigned long TOUCH_LONG_PRESS_MS = 500;  // shorter than HOME_KEY_LONG_PRESS_MS: a screen hold has
                                                             // no button travel to absorb
  static constexpr uint8_t TOUCH_READ_COMMAND = 0x00;
  static constexpr uint8_t TOUCH_FRAME_SIZE = 16;

  static const char* BUTTON_NAMES[];
  static bool s_sharedConfirmPowerShortPressEmitsPower;
};
