#include "InputManager.h"

#include <algorithm>
#if FREEINK_TOUCH_CST816S && (FREEINK_DEVICE_METALIO_EINK4 || FREEINK_DEVICE_METALIO_EINK4_PLUS)
#include <esp_heap_caps.h>
#endif

#include "MultiTouchGestureMath.h"

#if FREEINK_CAP_TOUCH
#include <Wire.h>
#include <I2cBusLock.h>
#include <driver/gpio.h>
#if FREEINK_TOUCH_TMA525C
#include <Logging.h>
#endif
#if FREEINK_DEVICE_PICCO
#include <driver/rtc_io.h>
#endif
#if FREEINK_DEVICE_MURPHY_M4
#include <driver/i2c_master.h>
#include <esp_rom_sys.h>
#endif
#if FREEINK_DEVICE_EEGO_A4
#include <Logging.h>

#include "gsl/EegoA4GslFirmware.h"
#endif
#if FREEINK_TOUCH_GT911 && FREEINK_GT911_INT_WAKE
#include <Logging.h>
#endif
#endif
#if FREEINK_DEVICE_READPICO
#include <BoardReadPico.h>
#endif
#if FREEINK_DEVICE_PAPERMONO
#include <PaperMonoBoard.h>
#endif
#if defined(TOUCH_PROBE_DEBUG)
#include <esp_rom_sys.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>
#endif

// Recorded ADC values from real devices
// BACK CONF LEFT RGHT   UP DOWN
// 3597 2760 1530    6 2300    6
// 3470 2666 1480    6 2222    5
// 3470 2655 1470    3 2205    3
//
// Averages
// BACK CONF LEFT RGHT   UP DOWN
// 3512 2694 1493    5 2242    5
//
// Setup ranges, if ADC value is between value `i` and `i + 1`, button `i` is
// being pressed. These ranges are based on real world values above, and are
// much more tolerant of different devices than a fixed threshold check. They
// are calculated by taking the midpoint of the pairs of averaged values above.
const int InputManager::ADC_RANGES_1[] = {ADC_NO_BUTTON, 3100, 2090, 750, INT32_MIN};
const int InputManager::ADC_RANGES_2[] = {ADC_NO_BUTTON, 1120, INT32_MIN};
const char* InputManager::BUTTON_NAMES[] = {"Back", "Confirm", "Left", "Right", "Up", "Down", "Power"};

namespace {
int absInt(const int value) { return value < 0 ? -value : value; }

#if FREEINK_TOUCH_CST816S
volatile bool cstInterrupt = false;
void IRAM_ATTR cstTouchInterrupt() { cstInterrupt = true; }
#endif

#if FREEINK_DEVICE_ONEPAGE
uint8_t readOnePageFrontButtons(const int8_t pin) {
  if (pin < 0) return 0;
  const int mv = analogReadMilliVolts(pin);
  if (mv >= 2400 && mv <= 2800) return 1 << InputManager::BTN_BACK;
  if (mv >= 1780 && mv <= 2140) return 1 << InputManager::BTN_LEFT;
  if (mv >= 1140 && mv <= 1500) return 1 << InputManager::BTN_RIGHT;
  if (mv >= 0 && mv <= 250) return 1 << InputManager::BTN_CONFIRM;
  return 0;
}
#endif

#if defined(TOUCH_PROBE_DEBUG)
void touchDebugPrintf(const char* format, ...) {
  char buf[192];
  va_list args;
  va_start(args, format);
  const int len = vsnprintf(buf, sizeof(buf), format, args);
  va_end(args);
  if (len < 0) return;
  const size_t n = strnlen(buf, sizeof(buf));
#if FREEINK_LOG_TRANSPORT == FREEINK_LOG_TRANSPORT_USB_CDC_WRITE
  Serial.write(reinterpret_cast<const uint8_t*>(buf), n);
#elif FREEINK_LOG_TRANSPORT == FREEINK_LOG_TRANSPORT_ROM_PRINTF
  esp_rom_printf("%s", buf);
#else
  if (Serial) {
    Serial.print(buf);
  }
#endif
}
#endif
}  // namespace

InputManager::InputManager()
    : currentState(0),
      lastState(0),
      pressedEvents(0),
      releasedEvents(0),
      lastDebounceTime(0),
      buttonPressStart(0),
      buttonPressFinish(0),
      powerButtonPressStart(0),
      powerButtonPressFinish(0),
      confirmBackPressStart(0),
      confirmBackPhysicalPressed(false),
      confirmBackLongPressActive(false),
      confirmPowerPressStart(0),
      confirmPowerPhysicalPressed(false),
      confirmPowerLongPressActive(false),
      twoButtonPhysicalState(0),
      twoButtonPressStart(0),
      twoButtonLongPressActive(false) {}

#if FREEINK_DEVICE_METALIO_EINK4 || FREEINK_DEVICE_METALIO_EINK4_PLUS
// The vendor firmware waits up to ~2 s for the expander on slow-starting boards.
static constexpr uint32_t METALIO_BOOT_WAIT_MS = 3000;
#endif

void InputManager::begin() {
#if FREEINK_DEVICE_PICCO
  // pinMode preserves wake interrupt types; a held polled button must not trigger a level ISR.
  if (BoardConfig::isPicco() && BoardConfig::ACTIVE.input.power >= 0) {
    detachInterrupt(BoardConfig::ACTIVE.input.power);
  }
#endif
#if FREEINK_DEVICE_METALIO_EINK4
  if (BoardConfig::isMetalioEInk4()) freeink::metalio::ensureBooted(METALIO_BOOT_WAIT_MS);
#endif
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (BoardConfig::isMetalioEInk4Plus()) freeink::metalioplus::ensureBooted(METALIO_BOOT_WAIT_MS);
#endif
  if (hasToggleSwitch()) {
    pinMode(BoardConfig::ACTIVE.input.toggleSwitch, INPUT_PULLUP);
    toggleSwitchOn = toggleSwitchRaw = digitalRead(BoardConfig::ACTIVE.input.toggleSwitch) == LOW;
  }
  if (BoardConfig::ACTIVE.inputStyle == BoardConfig::InputStyle::XteinkAdcLadder) {
    pinMode(BUTTON_ADC_PIN_1, INPUT);
    pinMode(BUTTON_ADC_PIN_2, INPUT);
    pinMode(BoardConfig::ACTIVE.input.power, BoardConfig::ACTIVE.input.powerActiveHigh ? INPUT_PULLDOWN : INPUT_PULLUP);
    analogSetAttenuation(ADC_11db);
    beginTouch();
    return;
  }

  if (BoardConfig::ACTIVE.inputStyle == BoardConfig::InputStyle::OnePageAdcLadder) {
    if (BoardConfig::ACTIVE.input.adcLadderPin >= 0) {
      pinMode(BoardConfig::ACTIVE.input.adcLadderPin, INPUT);
    }
    analogSetAttenuation(ADC_11db);
    if (BoardConfig::ACTIVE.input.up >= 0) pinMode(BoardConfig::ACTIVE.input.up, INPUT_PULLUP);
    if (BoardConfig::ACTIVE.input.down >= 0) pinMode(BoardConfig::ACTIVE.input.down, INPUT_PULLUP);
    if (BoardConfig::ACTIVE.input.power >= 0) {
      pinMode(BoardConfig::ACTIVE.input.power,
              BoardConfig::ACTIVE.input.powerActiveHigh ? INPUT_PULLDOWN : INPUT_PULLUP);
    }
    beginTouch();
    return;
  }

  const int8_t pins[] = {BoardConfig::ACTIVE.input.back, BoardConfig::ACTIVE.input.confirm,
                         BoardConfig::ACTIVE.input.left, BoardConfig::ACTIVE.input.right,
                         BoardConfig::ACTIVE.input.up,   BoardConfig::ACTIVE.input.down};
  for (const int8_t pin : pins) {
    if (pin >= 0) {
      pinMode(pin, INPUT_PULLUP);
    }
  }
  // Power follows its declared polarity, as in the ladder branch above. An
  // active-high button (EEGO A4) needs INPUT_PULLDOWN: the unconditional
  // pull-up fights its weak external pull-down into mid-rail phantom presses.
  // Configured after the loop so a pin shared with a button (all such boards
  // are active-low) resolves to the same INPUT_PULLUP either way.
  if (BoardConfig::ACTIVE.input.power >= 0) {
    pinMode(BoardConfig::ACTIVE.input.power, BoardConfig::ACTIVE.input.powerActiveHigh ? INPUT_PULLDOWN : INPUT_PULLUP);
  }
  beginTouch();
}

int InputManager::getButtonFromADC(const int adcValue, const int ranges[], const int numButtons) {
  for (int i = 0; i < numButtons; i++) {
    if (ranges[i + 1] < adcValue && adcValue <= ranges[i]) {
      return i;
    }
  }

  return -1;
}

void InputManager::readButtonAdc(ButtonAdcSample& group1, ButtonAdcSample& group2) {
  group1 = {BUTTON_ADC_PIN_1, -1, -1};
  group2 = {BUTTON_ADC_PIN_2, -1, -1};
  if (BoardConfig::ACTIVE.inputStyle != BoardConfig::InputStyle::XteinkAdcLadder) {
    return;
  }

  group1.raw = analogRead(BUTTON_ADC_PIN_1);
  group1.button = getButtonFromADC(group1.raw, ADC_RANGES_1, NUM_BUTTONS_1);

  group2.raw = analogRead(BUTTON_ADC_PIN_2);
  const int b2 = getButtonFromADC(group2.raw, ADC_RANGES_2, NUM_BUTTONS_2);
  group2.button = b2 >= 0 ? b2 + 4 : -1;  // map group-2 local 0/1 to BTN_UP / BTN_DOWN
}

bool InputManager::isAdcLadderPhysicallyPressed() {
#if FREEINK_DEVICE_ONEPAGE
  if (BoardConfig::ACTIVE.inputStyle == BoardConfig::InputStyle::OnePageAdcLadder) {
    return readOnePageFrontButtons(BoardConfig::ACTIVE.input.adcLadderPin) != 0;
  }
#endif
  ButtonAdcSample group1{}, group2{};
  readButtonAdc(group1, group2);
  // The Xteink ladder idles near 4095. Every button band sits below 3900.
  constexpr int kIdleRailMin = 4000;
  return (group1.raw >= 0 && group1.raw < kIdleRailMin) || (group2.raw >= 0 && group2.raw < kIdleRailMin);
}

uint8_t InputManager::getState() {
  uint8_t state = 0;

#if FREEINK_DEVICE_ONEPAGE
  if (BoardConfig::ACTIVE.inputStyle == BoardConfig::InputStyle::OnePageAdcLadder) {
    state = readOnePageFrontButtons(BoardConfig::ACTIVE.input.adcLadderPin);
    if (BoardConfig::ACTIVE.input.up >= 0 && digitalRead(BoardConfig::ACTIVE.input.up) == LOW) {
      state |= (1 << BTN_UP);
    }
    if (BoardConfig::ACTIVE.input.down >= 0 && digitalRead(BoardConfig::ACTIVE.input.down) == LOW) {
      state |= (1 << BTN_DOWN);
    }
    if (BoardConfig::ACTIVE.input.power >= 0) {
      const int activeLevel = BoardConfig::ACTIVE.input.powerActiveHigh ? HIGH : LOW;
      if (digitalRead(BoardConfig::ACTIVE.input.power) == activeLevel) {
        state |= (1 << BTN_POWER);
      }
    }
    state |= serviceTouch();
    if (s_buttonHook) state |= s_buttonHook();
    return state;
  }
#endif

  if (BoardConfig::ACTIVE.inputStyle != BoardConfig::InputStyle::XteinkAdcLadder) {
    state = getDigitalState();
    state |= serviceTouch();                    // run the touch machine; OR any synthesized button
    if (s_buttonHook) state |= s_buttonHook();  // board buttons (e.g. I2C expander)
    return state;
  }

  // Read GPIO1 buttons
  const int adcValue1 = analogRead(BUTTON_ADC_PIN_1);
  const int button1 = getButtonFromADC(adcValue1, ADC_RANGES_1, NUM_BUTTONS_1);
  if (button1 >= 0) {
    state |= (1 << button1);
  }

  // Read GPIO2 buttons
  const int adcValue2 = analogRead(BUTTON_ADC_PIN_2);
  const int button2 = getButtonFromADC(adcValue2, ADC_RANGES_2, NUM_BUTTONS_2);
  if (button2 >= 0) {
    state |= (1 << (button2 + 4));
  }

  // Read power button (polarity per board; X4 active-LOW, Silkscreen active-HIGH)
  const int powerActiveLevel = BoardConfig::ACTIVE.input.powerActiveHigh ? HIGH : LOW;
  if (digitalRead(BoardConfig::ACTIVE.input.power) == powerActiveLevel) {
    state |= (1 << BTN_POWER);
  }

  state |= serviceTouch();
  if (s_buttonHook) state |= s_buttonHook();  // board buttons (e.g. I2C expander)
  return state;
}

InputManager::ButtonHook InputManager::s_buttonHook = nullptr;

#if FREEINK_DEVICE_PICCO && FREEINK_TOUCH_TMA525C
namespace {
uint16_t piccoReadReport(uint8_t addr, uint8_t* buf, uint16_t cap);
bool piccoWaitInt(int8_t irq, unsigned long timeoutMs);
}  // namespace
#endif

bool InputManager::prepareForDeepSleep() {
  endBufferedTouch();
#if FREEINK_TOUCH_CST836U
  if (BoardConfig::ACTIVE.touch.controller == BoardConfig::TouchController::Cst836u) {
    touchDataEnabled = false;
    cst836uButtons = 0;
    return BoardReadPico::touchSleep();
  }
#endif
#if FREEINK_DEVICE_EEGO_A4 && FREEINK_TOUCH_GSLX680
  if (const auto& t = BoardConfig::ACTIVE.touch; t.controller == BoardConfig::TouchController::Gslx680) {
    waitForTouchInit();  // a charger-only boot can sleep while the controller still boots
    const uint8_t halt = 0x88;
    const bool ok = gslWrite(0xE0, &halt, 1);
    delay(5);
    {
      const freeink::I2cBusLock busLock;
      Wire.end();
    }
    if (t.sda >= 0) pinMode(t.sda, INPUT);
    if (t.scl >= 0) pinMode(t.scl, INPUT);
    if (t.reset >= 0) {
      const auto reset = static_cast<gpio_num_t>(t.reset);
      gpio_hold_dis(reset);
      pinMode(t.reset, OUTPUT);
      digitalWrite(t.reset, LOW);
      gpio_hold_en(reset);
    }
    touchDataEnabled = false;
    return ok;
  }
#endif
#if FREEINK_DEVICE_PICCO && FREEINK_TOUCH_TMA525C
  if (const auto& t = BoardConfig::ACTIVE.touch;
      t.controller == BoardConfig::TouchController::Tma525c && t.i2cAddress != 0) {
    bool ok = false;
#if FREEINK_TOUCH_FT5X06
    if (piccoUseFt6336) {
      // Stock FT6336U hibernate command: write 0x03 to power-mode register 0xA5.
      ok = ft5x06WriteReg(0xA5, 0x03);
    } else
#endif
    {
      // Stock FUN_4200c730: SET_POWER(SLEEP) to command register 0x0005, wait
      // for the response, then pull RST/INT/GPIO12 down. deepSleep() floats the
      // digital pad config, so the pulldowns are set in the RTC domain.
      static const uint8_t sleepCmd[] = {0x05, 0x00, 0x01, 0x08};
      Wire.beginTransmission(t.i2cAddress);
      Wire.write(sleepCmd, sizeof(sleepCmd));
      ok = Wire.endTransmission() == 0;
      uint8_t buf[16];
      if (ok && piccoWaitInt(t.irq, 500)) piccoReadReport(t.i2cAddress, buf, sizeof(buf));
    }
    if (t.irq >= 0) detachInterrupt(t.irq);
    for (const int8_t pin : {t.reset, t.irq, int8_t(12)}) {
      if (pin < 0) continue;
      const auto g = static_cast<gpio_num_t>(pin);
      rtc_gpio_init(g);
      rtc_gpio_set_direction(g, RTC_GPIO_MODE_INPUT_ONLY);
      rtc_gpio_pullup_dis(g);
      rtc_gpio_pulldown_en(g);
    }
    touchDataEnabled = false;
    return ok;
  }
#endif
  return true;
}

InputManager::~InputManager() { endBufferedTouch(); }

bool InputManager::beginBufferedTouch() {
#if FREEINK_TOUCH_CST816S && (FREEINK_DEVICE_METALIO_EINK4 || FREEINK_DEVICE_METALIO_EINK4_PLUS)
  if (touchQueue) return true;
  if (_asyncTask || !touchDataEnabled || !(BoardConfig::isMetalioEInk4() || BoardConfig::isMetalioEInk4Plus())) return false;
  // FreeRTOS borrows these buffers; this InputManager frees them after deleting the queue.
  touchQueueControl = static_cast<StaticQueue_t*>(
      heap_caps_malloc(sizeof(StaticQueue_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
  touchQueueStorage = static_cast<uint8_t*>(heap_caps_malloc(TOUCH_QUEUE_LENGTH * sizeof(BufferedTouchSample),
                                                           MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (touchQueueControl && touchQueueStorage) {
    touchQueue = xQueueCreateStatic(TOUCH_QUEUE_LENGTH, sizeof(BufferedTouchSample), touchQueueStorage, touchQueueControl);
  }
  if (!touchQueue) {
    endBufferedTouch();
    return false;
  }
  touchWorkerStop = false;
  touchQueueOverflow = false;
  bufferedTouchWaitRelease = false;
  bufferedTouchAt = millis();
  lastCapturedContactAt = bufferedTouchAt;
  touchWorkerRunning = true;
  // SDK owns the queue and task until endBufferedTouch(); no hot-path allocations.
  if (xTaskCreate(bufferedTouchTask, "fi_touch", 4096, this, 2, nullptr) != pdPASS) {
    touchWorkerRunning = false;
    endBufferedTouch();
    return false;
  }
  return true;
#else
  return false;
#endif
}

void InputManager::endBufferedTouch() {
#if FREEINK_TOUCH_CST816S && (FREEINK_DEVICE_METALIO_EINK4 || FREEINK_DEVICE_METALIO_EINK4_PLUS)
  touchWorkerStop = true;
  // Let an in-flight I2C read release the shared bus before stopping.
  while (touchWorkerRunning.load()) vTaskDelay(pdMS_TO_TICKS(1));
  if (touchQueue) {
    discardBufferedTouch();
    vQueueDelete(touchQueue);
    touchQueue = nullptr;
  }
  heap_caps_free(touchQueueStorage);
  heap_caps_free(touchQueueControl);
  touchQueueStorage = nullptr;
  touchQueueControl = nullptr;
#endif
}

void InputManager::discardBufferedTouch() {
#if FREEINK_TOUCH_CST816S && (FREEINK_DEVICE_METALIO_EINK4 || FREEINK_DEVICE_METALIO_EINK4_PLUS)
  if (!touchQueue) return;
  ++touchGeneration;  // Reject a read already in flight when the screen changed.
  xQueueReset(touchQueue);
  bufferedTouchWaitRelease = true;
  bufferedTouchWaitSince = millis();
  bufferedTouchAt = bufferedTouchWaitSince;
  touchPressed = touchPressedEvent = touchReleasedEvent = false;
  touchPoint.valid = false;
  touchHomeKeyDown = touchHomeKeyEvent = touchHomeKeyTapEvent = touchHomeKeyLongEvent = touchHomeKeyLongFired = false;
  touchSuppressed = touchLongPressEvent = touchLongPressFired = false;
  // Cancel only outstanding synthetic page-key edges, not independent physical keys.
  currentState &= ~bufferedPageButtons;
  lastState &= ~bufferedPageButtons;
  pressedEvents &= ~bufferedPageButtons;
  releasedEvents &= ~bufferedPageButtons;
  bufferedPageButtons = cstVirtualButtons = 0;
  touchSnapshot = {};
  multiTouchSwipeEvent = multiTouchRotationEvent = multiTouchPinchEvent = false;
  bufferedButtonsSettling = false;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  plusSwipeAwaitingLift = false;
#endif
  resetMultiTouchGesture();
#endif
}

#if FREEINK_TOUCH_CST816S && (FREEINK_DEVICE_METALIO_EINK4 || FREEINK_DEVICE_METALIO_EINK4_PLUS)
void InputManager::bufferedTouchTask(void* arg) {
  auto* self = static_cast<InputManager*>(arg);
  while (!self->touchWorkerStop.load()) {
    self->captureTouchSample();
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    // The Plus's expander keys ride this task so the main loop never reads the
    // bus (a stalled I2C transfer must not block input routing).
    const unsigned long now = millis();
    if (static_cast<int32_t>(now - self->plusKeysPolledAt) >= static_cast<int32_t>(InputManager::PLUS_KEY_POLL_MS)) {
      self->plusKeysPolledAt = now;
      self->pollPlusExpanderKeys();
    }
#endif
    vTaskDelay(pdMS_TO_TICKS(10));
  }
  self->touchWorkerRunning = false;
  vTaskDelete(nullptr);
}

void InputManager::captureTouchSample() {
  BufferedTouchSample sample{};
  sample.generation = touchGeneration.load();
  sample.ok = ft5x06ReadReg(0x02, sample.data, BoardConfig::isMetalioEInk4Plus() ? 11 : 5);
  sample.atMs = millis();
  if (sample.ok && (sample.data[0] & 0x0F)) lastCapturedContactAt = sample.atMs;
  if (xQueueSend(touchQueue, &sample, 0) != pdTRUE) touchQueueOverflow = true;
}


// Samples the Plus's expander keys on the poller task. readPressedKeys() keeps
// its own stale-sample hold, so a transient read failure holds the last keys
// briefly instead of dropping a held button.
void InputManager::pollPlusExpanderKeys() {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (BoardConfig::isMetalioEInk4Plus()) {
    polledPlusKeys.store(freeink::metalioplus::readPressedKeys());
  }
#endif
}

uint8_t InputManager::serviceBufferedTouch() {
  cstInterrupt = false;
  if (touchQueueOverflow.exchange(false)) discardBufferedTouch();
  if (!cstVirtualButtons && !((currentState | lastState) & bufferedPageButtons)) bufferedPageButtons = 0;
  // Give the existing button debounce a stable frame before replaying a bezel-key release.
  if (bufferedButtonsSettling) return cstVirtualButtons;
  BufferedTouchSample sample{};
  // Stop at semantic edges so one update never hides a press behind its release.
  for (unsigned i = 0; i < TOUCH_QUEUE_LENGTH && xQueueReceive(touchQueue, &sample, 0) == pdTRUE; ++i) {
    if (sample.generation != touchGeneration.load()) continue;
    bufferedTouchAt = sample.atMs;
    if (bufferedTouchWaitRelease) {
      if (sample.ok) {
        bufferedTouchWaitRelease = (sample.data[0] & 0x0F) != 0;
        bufferedTouchWaitSince = sample.atMs;
      } else if (sample.atMs - bufferedTouchWaitSince >= 100) {
        // CST816S can NACK when idle; use the normal stale-contact release timeout.
        bufferedTouchWaitRelease = false;
      }
      continue;
    }
    if (!touchPressed && !touchReleasedEvent) {
      touchSuppressed = false;
      touchLongPressFired = false;
      resetMultiTouchGesture();
    }
    const uint8_t previousButtons = cstVirtualButtons;
    processCst816s(sample.atMs, sample.data, sample.ok);
    classifyTouchLongPress(sample.atMs);
    if (cstVirtualButtons != previousButtons) {
      bufferedPageButtons |= cstVirtualButtons;
      bufferedButtonsSettling = true;
    }
    if (touchPressedEvent || touchReleasedEvent || touchLongPressEvent || touchHomeKeyEvent || touchHomeKeyTapEvent ||
        touchHomeKeyLongEvent || multiTouchSwipeEvent || multiTouchRotationEvent || multiTouchPinchEvent ||
        cstVirtualButtons != previousButtons) break;
  }
  return cstVirtualButtons;
}
#endif

void InputManager::beginAsync(const uint8_t taskPriority, const uint32_t pollMs, const uint8_t queueLen) {
#if FREEINK_TOUCH_CST816S && (FREEINK_DEVICE_METALIO_EINK4 || FREEINK_DEVICE_METALIO_EINK4_PLUS)
  if (touchQueue) return;  // buffered touch leaves update() owned by the main loop
#endif
  if (_asyncTask) return;  // already running
  _asyncPollMs = pollMs;
  _asyncQueue = xQueueCreate(queueLen, sizeof(uint8_t));
  if (!_asyncQueue) return;
  _asyncTapQueue = xQueueCreate(queueLen, sizeof(float) * 2);
  _asyncSwipeQueue = xQueueCreate(queueLen, sizeof(float) * 4);
  _asyncMultiTouchSwipeQueue = xQueueCreate(queueLen, sizeof(QueuedMultiTouchSwipe));
  _asyncMultiTouchRotationQueue = xQueueCreate(queueLen, sizeof(QueuedMultiTouchRotation));
  _asyncMultiTouchPinchQueue = xQueueCreate(queueLen, sizeof(QueuedMultiTouchPinch));
  xTaskCreate(asyncTaskTrampoline, "fi_input", 4096, this, taskPriority, &_asyncTask);
}

void InputManager::asyncTaskTrampoline(void* self) { static_cast<InputManager*>(self)->asyncPoll(); }

void InputManager::asyncPoll() {
  static const uint8_t kButtons[] = {BTN_BACK, BTN_CONFIRM, BTN_LEFT, BTN_RIGHT, BTN_UP, BTN_DOWN, BTN_POWER};
  for (;;) {
    update();
    for (const uint8_t b : kButtons) {
      if (wasPressed(b)) xQueueSend(_asyncQueue, &b, 0);
    }
    float tap[2];
    if (_asyncTapQueue && wasTouchTap(tap[0], tap[1])) {
      xQueueSend(_asyncTapQueue, tap, 0);
    }
    float swipe[4];
    if (_asyncSwipeQueue && wasSwipe(swipe[0], swipe[1], swipe[2], swipe[3])) {
      xQueueSend(_asyncSwipeQueue, swipe, 0);
    }
    if (_asyncMultiTouchSwipeQueue && multiTouchSwipeEvent && !touchSuppressed) {
      const QueuedMultiTouchSwipe multiTouchSwipe = {multiTouchSwipeStartX,       multiTouchSwipeStartY,
                                                     multiTouchSwipeEndX,         multiTouchSwipeEndY,
                                                     multiTouchSwipeContactCount, multiTouchSwipeDurationMs};
      xQueueSend(_asyncMultiTouchSwipeQueue, &multiTouchSwipe, 0);
    }
    if (_asyncMultiTouchRotationQueue && multiTouchRotationEvent && !touchSuppressed) {
      const QueuedMultiTouchRotation rotation = {multiTouchRotationDegrees, multiTouchRotationCenterX,
                                                 multiTouchRotationCenterY, multiTouchRotationDurationMs};
      xQueueSend(_asyncMultiTouchRotationQueue, &rotation, 0);
    }
    if (_asyncMultiTouchPinchQueue && multiTouchPinchEvent && !touchSuppressed) {
      const QueuedMultiTouchPinch pinch = {multiTouchPinchScale, multiTouchPinchCenterX, multiTouchPinchCenterY,
                                           multiTouchPinchDurationMs};
      xQueueSend(_asyncMultiTouchPinchQueue, &pinch, 0);
    }
    vTaskDelay(pdMS_TO_TICKS(_asyncPollMs));
  }
}

bool InputManager::popPress(uint8_t& button) {
  if (!_asyncQueue) return false;
  return xQueueReceive(_asyncQueue, &button, 0) == pdTRUE;
}

bool InputManager::popTouchTap(float& nx, float& ny) {
  if (!_asyncTapQueue) return false;
  float tap[2];
  if (xQueueReceive(_asyncTapQueue, tap, 0) != pdTRUE) return false;
  nx = tap[0];
  ny = tap[1];
  return true;
}

bool InputManager::popSwipe(float& nxStart, float& nyStart, float& nxEnd, float& nyEnd) {
  if (!_asyncSwipeQueue) return false;
  float swipe[4];
  if (xQueueReceive(_asyncSwipeQueue, swipe, 0) != pdTRUE) return false;
  nxStart = swipe[0];
  nyStart = swipe[1];
  nxEnd = swipe[2];
  nyEnd = swipe[3];
  return true;
}

bool InputManager::popMultiTouchSwipe(uint8_t& contactCount, float& nxStart, float& nyStart, float& nxEnd, float& nyEnd,
                                      unsigned long& durationMs) {
  if (!_asyncMultiTouchSwipeQueue) return false;
  QueuedMultiTouchSwipe swipe{};
  if (xQueueReceive(_asyncMultiTouchSwipeQueue, &swipe, 0) != pdTRUE) return false;
  contactCount = swipe.contactCount;
  normalizeTouchPoint(swipe.startX, swipe.startY, nxStart, nyStart);
  normalizeTouchPoint(swipe.endX, swipe.endY, nxEnd, nyEnd);
  durationMs = swipe.durationMs;
  return true;
}

bool InputManager::popMultiTouchRotation(float& degrees, float& nxCenter, float& nyCenter, unsigned long& durationMs) {
  if (!_asyncMultiTouchRotationQueue) return false;
  QueuedMultiTouchRotation rotation{};
  if (xQueueReceive(_asyncMultiTouchRotationQueue, &rotation, 0) != pdTRUE) return false;
  degrees = rotation.degrees;
  normalizeTouchPoint(rotation.centerX, rotation.centerY, nxCenter, nyCenter);
  durationMs = rotation.durationMs;
  return true;
}

bool InputManager::popMultiTouchPinch(float& scale, float& nxCenter, float& nyCenter, unsigned long& durationMs) {
  if (!_asyncMultiTouchPinchQueue) return false;
  QueuedMultiTouchPinch pinch{};
  if (xQueueReceive(_asyncMultiTouchPinchQueue, &pinch, 0) != pdTRUE) return false;
  scale = pinch.scale;
  normalizeTouchPoint(pinch.centerX, pinch.centerY, nxCenter, nyCenter);
  durationMs = pinch.durationMs;
  return true;
}

bool InputManager::isDigitalPressed(const int8_t pin) const { return pin >= 0 && digitalRead(pin) == LOW; }

uint8_t InputManager::getDigitalState() const {
  uint8_t state = 0;
#if FREEINK_DEVICE_METALIO_EINK4
  if (BoardConfig::isMetalioEInk4()) {
    const uint16_t pins = freeink::metalio::readButtons();
    if (!(pins & (1u << freeink::metalio::PIN_VOLUME_UP))) state |= (1 << BTN_UP);
    if (!(pins & (1u << freeink::metalio::PIN_VOLUME_DOWN))) state |= (1 << BTN_DOWN);
  }
#endif
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (BoardConfig::isMetalioEInk4Plus()) {
    // The poller task mirrors the keys; read the bus only without a sampler.
    const uint16_t keys = touchQueue ? polledPlusKeys.load() : freeink::metalioplus::readPressedKeys();
    if (keys & (1u << freeink::metalioplus::PIN_VOLUME_UP)) state |= (1 << BTN_UP);
    if (keys & (1u << freeink::metalioplus::PIN_VOLUME_DOWN)) state |= (1 << BTN_DOWN);
  }
#endif

  if (BoardConfig::ACTIVE.inputStyle != BoardConfig::InputStyle::DigitalConfirmBackHold &&
      BoardConfig::ACTIVE.inputStyle != BoardConfig::InputStyle::DigitalConfirmPowerHold) {
    if (isDigitalPressed(BoardConfig::ACTIVE.input.back)) state |= (1 << BTN_BACK);
    if (isDigitalPressed(BoardConfig::ACTIVE.input.confirm)) state |= (1 << BTN_CONFIRM);
  }

  if (isDigitalPressed(BoardConfig::ACTIVE.input.left)) state |= (1 << BTN_LEFT);
  if (isDigitalPressed(BoardConfig::ACTIVE.input.right)) state |= (1 << BTN_RIGHT);
  if (isDigitalPressed(BoardConfig::ACTIVE.input.up)) state |= (1 << BTN_UP);
  if (isDigitalPressed(BoardConfig::ACTIVE.input.down)) state |= (1 << BTN_DOWN);
  // Power reads at its declared polarity (isDigitalPressed assumes active-low).
  if (isPowerButtonPhysicallyPressed() &&
      BoardConfig::ACTIVE.inputStyle != BoardConfig::InputStyle::DigitalConfirmBackHold &&
      BoardConfig::ACTIVE.inputStyle != BoardConfig::InputStyle::DigitalConfirmPowerHold) {
    state |= (1 << BTN_POWER);
  }

  return state;
}

void InputManager::applyStateChange(const uint8_t state, const unsigned long currentTime) {
  pressedEvents = state & ~currentState;
  releasedEvents = currentState & ~state;

  if (pressedEvents > 0 && currentState == 0) {
    buttonPressStart = currentTime;
  }

  if (releasedEvents > 0 && state == 0) {
    buttonPressFinish = currentTime;
  }

  if (pressedEvents & (1 << BTN_POWER)) {
    powerButtonPressStart = currentTime;
  }

  if (releasedEvents & (1 << BTN_POWER)) {
    powerButtonPressFinish = currentTime;
  }

  currentState = state;
  // Keep lastState in sync with the committed state so isDebouncePending() is
  // meaningful on every input style. A no-op for the debounced ADC path (state
  // already equals lastState at commit time), but the hold-style updates call
  // applyStateChange() directly without ever sampling through the debounce.
  lastState = state;
}

void InputManager::updateConfirmBackHold(const unsigned long currentTime) {
  const bool pressed = isDigitalPressed(BoardConfig::ACTIVE.input.confirm);
  const uint8_t nonSharedState = getDigitalState();
  bool emitConfirmClick = false;

  if (pressed && !confirmBackPhysicalPressed) {
    confirmBackPhysicalPressed = true;
    confirmBackLongPressActive = false;
    confirmBackPressStart = currentTime;
  }

  uint8_t nextState = nonSharedState;
  if (pressed && currentTime - confirmBackPressStart >= CONFIRM_BACK_HOLD_MS) {
    confirmBackLongPressActive = true;
    nextState |= (1 << BTN_BACK);
  }

  if (!pressed && confirmBackPhysicalPressed) {
    confirmBackPhysicalPressed = false;
    if (!confirmBackLongPressActive) {
      emitConfirmClick = true;
      buttonPressStart = confirmBackPressStart;
      buttonPressFinish = currentTime;
    }
    confirmBackLongPressActive = false;
  }

  applyStateChange(nextState, currentTime);

  if (emitConfirmClick) {
    pressedEvents |= (1 << BTN_CONFIRM);
    releasedEvents |= (1 << BTN_CONFIRM);
  }
}

void InputManager::updateConfirmPowerHold(const unsigned long currentTime) {
  const int8_t sharedPin =
      BoardConfig::ACTIVE.input.confirm >= 0 ? BoardConfig::ACTIVE.input.confirm : BoardConfig::ACTIVE.input.power;
  const bool pressed = isDigitalPressed(sharedPin);
  uint8_t nonSharedState = getDigitalState();
  nonSharedState |= serviceTouch();
  if (s_buttonHook) nonSharedState |= s_buttonHook();
  bool emitConfirmClick = false;

  if (pressed && !confirmPowerPhysicalPressed) {
    confirmPowerPhysicalPressed = true;
    confirmPowerLongPressActive = false;
    confirmPowerPressStart = currentTime;
  }

  uint8_t nextState = nonSharedState;
  if (pressed && s_sharedConfirmPowerShortPressEmitsPower) {
    nextState |= (1 << BTN_POWER);
  } else if (pressed && currentTime - confirmPowerPressStart >= CONFIRM_POWER_HOLD_MS) {
    confirmPowerLongPressActive = true;
    nextState |= (1 << BTN_POWER);
  }

  if (!pressed && confirmPowerPhysicalPressed) {
    confirmPowerPhysicalPressed = false;
    if (!confirmPowerLongPressActive) {
      if (!s_sharedConfirmPowerShortPressEmitsPower) {
        emitConfirmClick = true;
      }
      buttonPressStart = confirmPowerPressStart;
      buttonPressFinish = currentTime;
    }
    confirmPowerLongPressActive = false;
  }

  applyStateChange(nextState, currentTime);

  if (pressedEvents & (1 << BTN_POWER)) {
    powerButtonPressStart = confirmPowerPressStart;
  }

  if (emitConfirmClick) {
    pressedEvents |= (1 << BTN_CONFIRM);
    releasedEvents |= (1 << BTN_CONFIRM);
  }
}

void InputManager::updateDigitalTwoButton(const unsigned long currentTime) {
  const bool up = isDigitalPressed(BoardConfig::ACTIVE.input.up);
  const bool down = isDigitalPressed(BoardConfig::ACTIVE.input.down);
  const uint8_t physical = static_cast<uint8_t>((up ? 1u : 0u) | (down ? 2u : 0u));
  uint8_t auxiliaryState = serviceTouch();
  if (s_buttonHook) auxiliaryState |= s_buttonHook();
#if FREEINK_DEVICE_PAPERMONO
  // The power button reaches only the PM1 PMIC; clicks surface here as a
  // one-tick BTN_POWER pulse in the STATE, so applyStateChange() emits the
  // press this update and the release on the next. Never write the event
  // masks directly — applyStateChange() assigns them from the state diff,
  // clobbering direct writes the same tick.
  const bool pmicClicked = freeink::papermono::pollPowerButtonClicked(currentTime);
  if (pmicClicked) {
    auxiliaryState |= static_cast<uint8_t>(1u << BTN_POWER);
  }
  if ((auxiliaryState & (1u << BTN_POWER)) && !isPressed(BTN_POWER)) powerButtonClick = pmicClicked;
#endif

  if (physical != twoButtonPhysicalState) {
    const uint8_t releasedPhysical = twoButtonPhysicalState;
    if (physical == 3) twoButtonChordSeen = true;
    const bool emitShort = physical == 0 && !twoButtonLongPressActive && !twoButtonChordSeen;
    if (physical == 0) twoButtonChordSeen = false;

    applyStateChange(auxiliaryState, currentTime);
    if (emitShort && (releasedPhysical == 1 || releasedPhysical == 2)) {
      const uint8_t logical = releasedPhysical == 1 ? BTN_UP : BTN_DOWN;
      pressedEvents |= static_cast<uint8_t>(1u << logical);
      releasedEvents |= static_cast<uint8_t>(1u << logical);
      buttonPressStart = twoButtonPressStart;
      buttonPressFinish = currentTime;
    }

    twoButtonPhysicalState = physical;
    twoButtonPressStart = currentTime;
    twoButtonLongPressActive = false;
    return;
  }

  if (physical == 0) {
    applyStateChange(auxiliaryState, currentTime);
    return;
  }

  uint8_t nextState = auxiliaryState;
  if (currentTime - twoButtonPressStart >= TWO_BUTTON_HOLD_MS) {
    twoButtonLongPressActive = true;
    const uint8_t logical = physical == 1 ? BTN_BACK : physical == 2 ? BTN_CONFIRM : BTN_POWER;
    nextState |= static_cast<uint8_t>(1u << logical);
  }
  applyStateChange(nextState, currentTime);
  if (physical == 3 && twoButtonLongPressActive) {
    powerButtonPressStart = twoButtonPressStart;
#if FREEINK_DEVICE_PAPERMONO
    // A chord can take over a PMIC pulse without a new logical press edge.
    powerButtonClick = false;
#endif
  }
}

void InputManager::update() {
  const unsigned long currentTime = millis();

  pressedEvents = 0;
  releasedEvents = 0;
  touchPressedEvent = false;  // one-shot touch coord events, cleared each update()
  touchReleasedEvent = false;
  touchLongPressEvent = false;
  multiTouchSwipeEvent = false;
  multiTouchRotationEvent = false;
  multiTouchPinchEvent = false;
  touchHomeKeyEvent = false;
  touchHomeKeyTapEvent = false;
  touchHomeKeyLongEvent = false;
  updateToggleSwitch(currentTime);

  if (BoardConfig::ACTIVE.inputStyle == BoardConfig::InputStyle::DigitalConfirmBackHold) {
    updateConfirmBackHold(currentTime);
    return;
  }
  if (BoardConfig::ACTIVE.inputStyle == BoardConfig::InputStyle::DigitalConfirmPowerHold) {
    updateConfirmPowerHold(currentTime);
    return;
  }
  if (BoardConfig::ACTIVE.inputStyle == BoardConfig::InputStyle::DigitalTwoButton) {
    updateDigitalTwoButton(currentTime);
    return;
  }

  const uint8_t state = getState();

  // Debounce
  if (state != lastState) {
    lastDebounceTime = currentTime;
    lastState = state;
  }

  if ((currentTime - lastDebounceTime) > DEBOUNCE_DELAY) {
    if (state != currentState) {
      applyStateChange(state, currentTime);
    }
  }
#if FREEINK_TOUCH_CST816S && (FREEINK_DEVICE_METALIO_EINK4 || FREEINK_DEVICE_METALIO_EINK4_PLUS)
  if (touchQueue && state == currentState) bufferedButtonsSettling = false;
#endif
}

void InputManager::updateToggleSwitch(const unsigned long now) {
  toggleSwitchChangedEvent = false;
  if (!hasToggleSwitch()) return;
  const bool raw = digitalRead(BoardConfig::ACTIVE.input.toggleSwitch) == LOW;
  if (raw != toggleSwitchRaw) {
    toggleSwitchRaw = raw;
    toggleSwitchRawSince = now;
  } else if (raw != toggleSwitchOn && now - toggleSwitchRawSince > DEBOUNCE_DELAY) {
    toggleSwitchOn = raw;
    toggleSwitchChangedEvent = true;
  }
}

bool InputManager::isPressed(const uint8_t buttonIndex) const { return currentState & (1 << buttonIndex); }

bool InputManager::isPowerButtonPhysicallyPressed() const {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // The Plus's power key is an expander input, not a GPIO.
  if (BoardConfig::isMetalioEInk4Plus()) {
    // The poller task mirrors the keys; read the bus only without a sampler.
    const uint16_t keys = touchQueue ? polledPlusKeys.load() : freeink::metalioplus::readPressedKeys();
    return keys & (1u << freeink::metalioplus::PIN_POWER_KEY);
  }
#endif
#if FREEINK_DEVICE_READPICO
  if (BoardConfig::isReadPico()) return BoardReadPico::powerKeyPressed();
#endif
  const int8_t pin = BoardConfig::ACTIVE.input.power;
  if (pin < 0) return false;
  const int activeLevel = BoardConfig::ACTIVE.input.powerActiveHigh ? HIGH : LOW;
  return digitalRead(pin) == activeLevel;
}

bool InputManager::wasPressed(const uint8_t buttonIndex) const { return pressedEvents & (1 << buttonIndex); }

bool InputManager::wasAnyPressed() const { return pressedEvents > 0; }

bool InputManager::wasReleased(const uint8_t buttonIndex) const { return releasedEvents & (1 << buttonIndex); }

bool InputManager::wasAnyReleased() const { return releasedEvents > 0; }

unsigned long InputManager::getHeldTime() const {
  // Still hold a button
  if (currentState > 0) {
    return millis() - buttonPressStart;
  }

  return buttonPressFinish - buttonPressStart;
}

unsigned long InputManager::getPowerButtonHeldTime() const {
#if FREEINK_DEVICE_PAPERMONO
  if (powerButtonClick) return 0;
#endif
  if (isPressed(BTN_POWER)) {
    return millis() - powerButtonPressStart;
  }

  return powerButtonPressFinish - powerButtonPressStart;
}

const char* InputManager::getButtonName(const uint8_t buttonIndex) {
  if (buttonIndex <= BTN_POWER) {
    return BUTTON_NAMES[buttonIndex];
  }
  return "Unknown";
}

bool InputManager::s_sharedConfirmPowerShortPressEmitsPower = false;

bool InputManager::isPowerButtonPressed() const { return isPressed(BTN_POWER); }

// ============================================================================
// Capacitive touch
//
// The public touch API is always available. Compiled only when
// FREEINK_CAP_TOUCH is set; the backend dispatches on
// BoardConfig::ACTIVE.touch.controller:
//   * CHSC6x (Murphy M3) — IRQ-driven, hand-rolled 16-byte frame decode.
//   * GT911  (LilyGo)    — polled status/point registers over I2C.
//   * FT5x06 (Paper Mono FT6336) — active-low IRQ + 0x02 point frame.
// Each backend is compiled only when its FREEINK_TOUCH_<CONTROLLER> flag is set;
// BoardConfig.h derives those from the selected devices' profiles.
// Coordinates are delivered raw-panel-oriented; the app owns rotation.
// ============================================================================

bool InputManager::hasTouch() const {
#if FREEINK_CAP_TOUCH
  // The EEGO A4's controller boots in a background task. The board still has
  // touch while that runs, so a screen laid out during boot must not be told
  // otherwise; points only start arriving once the boot finishes.
  return touchDataEnabled || __atomic_load_n(&gslInitRunning, __ATOMIC_ACQUIRE);
#else
  return false;  // touch code not compiled in (FREEINK_CAP_TOUCH=0)
#endif
}

int8_t InputManager::touchWakeIrqPin() const {
#if FREEINK_TOUCH_GT911 && FREEINK_GT911_INT_WAKE
  return touchWakeIrqUsable && !gt911StatusFault ? BoardConfig::ACTIVE.touch.irq : static_cast<int8_t>(-1);
#else
  return -1;
#endif
}

bool InputManager::touchWakeIrqActiveLow() const {
#if FREEINK_CAP_TOUCH
  // The board profile owns the polarity. gt911ConfigureIntWake() refuses to
  // mark the line usable unless the profile agrees with the low-level hold it
  // programs, so a caller that armed on touchWakeIrqPin() cannot read a
  // polarity the driver did not actually configure.
  return BoardConfig::ACTIVE.touch.irqActiveLow;
#else
  return true;
#endif
}

InputManager::TouchPoint InputManager::getTouchPoint() const { return touchPoint; }

bool InputManager::supportsMultiTouch() const {
#if FREEINK_CAP_TOUCH
  if (!touchDataEnabled) return false;
#if FREEINK_TOUCH_TMA525C
  if (BoardConfig::ACTIVE.touch.controller == BoardConfig::TouchController::Tma525c) {
    return !piccoUseFt6336 && piccoMaxContacts >= 2;
  }
#endif
  if (BoardConfig::isMetalioEInk4Plus()) return true;  // FT6336U, two contacts
  const auto controller = BoardConfig::ACTIVE.touch.controller;
  return controller == BoardConfig::TouchController::Gt911 || controller == BoardConfig::TouchController::Gslx680 ||
         controller == BoardConfig::TouchController::Cst836u;
#else
  return false;
#endif
}

InputManager::TouchSnapshot InputManager::getTouchSnapshot() const {
#if FREEINK_CAP_TOUCH
  return touchSnapshot;
#else
  return {};
#endif
}

uint32_t InputManager::touchFrameTime() const {
#if FREEINK_TOUCH_CST816S && (FREEINK_DEVICE_METALIO_EINK4 || FREEINK_DEVICE_METALIO_EINK4_PLUS)
  if (touchQueue) return bufferedTouchAt;
#endif
  return millis();
}

bool InputManager::touchContactPending() const {
#if FREEINK_TOUCH_CST816S && (FREEINK_DEVICE_METALIO_EINK4 || FREEINK_DEVICE_METALIO_EINK4_PLUS)
  if (touchQueue && (touchQueueOverflow.load() ||
                     static_cast<int32_t>(lastCapturedContactAt.load() - bufferedTouchAt) > 0)) return true;
#endif
#if FREEINK_TOUCH_CST816S
  if (touchDataEnabled && (BoardConfig::isMetalioEInk4() || BoardConfig::isMetalioEInk4Plus())) {
    const auto irq = BoardConfig::ACTIVE.touch.irq;
    if (cstInterrupt || (irq >= 0 && digitalRead(irq) == LOW) || touchPressed || touchHomeKeyDown || cstVirtualButtons)
      return true;
  }
#endif
  return false;
}

bool InputManager::isTouchPressed() const { return touchPressed; }
bool InputManager::wasTouchPressed() const { return touchPressedEvent && !touchMultiContactSequence; }
bool InputManager::wasTouchReleased() const {
  // A multi-touch gesture must still provide the raw release edge so UI code
  // can drop pressed-state feedback, even though its tap/drag classifiers are
  // suppressed below.
  return touchReleasedEvent && (!touchSuppressed || touchMultiContactSequence);
}

void InputManager::normalizeTouchPoint(const uint16_t x, const uint16_t y, float& nx, float& ny) const {
  const auto& t = BoardConfig::ACTIVE.touch;
  const uint16_t w = (t.rawMaxX > t.rawMinX) ? static_cast<uint16_t>(t.rawMaxX - t.rawMinX) : 1;
  const uint16_t h = (t.rawMaxY > t.rawMinY) ? static_cast<uint16_t>(t.rawMaxY - t.rawMinY) : 1;
  const auto clamp01 = [](const float value) { return value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value); };
  nx = clamp01(static_cast<float>(x) / w);
  ny = clamp01(static_cast<float>(y) / h);
}

// Tap candidates, taps and long presses share the same position. The press edge
// and drag origin always use the first sample.
void InputManager::normalizeTapPoint(float& nx, float& ny) const {
#if FREEINK_TOUCH_TMA525C && FREEINK_DEVICE_PICCO
  const auto& tap = (!piccoUseFt6336 && piccoTap.valid) ? piccoTap : touchDownPoint;
#else
  const auto& tap = touchDownPoint;
#endif
  normalizeTouchPoint(tap.x, tap.y, nx, ny);
}

bool InputManager::wasTouchTap(float& nx, float& ny) const {
#if FREEINK_CAP_TOUCH
  if (!touchReleasedEvent || touchSuppressed || touchMultiContactSequence) return false;
  // Hold/long-press detection uses the tighter 28 px stationary slop, but a
  // released tap remains valid until motion reaches the 60 px swipe threshold.
  // Using the stationary threshold here created a 29..59 px dead band where a
  // normal finger roll was neither a tap nor a swipe.
  if (touchMovedBeyondTapReleaseSlop) return false;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // The FT6336U can report an isolated phantom contact. Keep its raw release
  // (to cancel any pressed UI state), but do not emit a tap without evidence
  // of the same contact in a second report.
  if (BoardConfig::isMetalioEInk4Plus() && !plusContactConfirmed) return false;
#endif
  normalizeTapPoint(nx, ny);
  return true;
#else
  (void)nx;
  (void)ny;
  return false;
#endif
}

bool InputManager::wasTouchPressedAt(float& nx, float& ny) const {
#if FREEINK_CAP_TOUCH
  // Press-edge analogue of wasTouchTap: true on the frame a touch begins,
  // writing the touch-down position normalized 0..1 in the panel's native
  // frame. Lets the app highlight what's under the finger on touch-down (before
  // release).
  if (!touchPressedEvent || touchMultiContactSequence) return false;
  normalizeTouchPoint(touchDownPoint.x, touchDownPoint.y, nx, ny);
  return true;
#else
  (void)nx;
  (void)ny;
  return false;
#endif
}

bool InputManager::isTouchTapCandidate(float& nx, float& ny, unsigned long& heldMs) const {
#if FREEINK_CAP_TOUCH
  if (!touchPressed || touchMovedBeyondTapSlop || touchSuppressed || touchMultiContactSequence) return false;
  normalizeTapPoint(nx, ny);
#if FREEINK_TOUCH_CST816S && (FREEINK_DEVICE_METALIO_EINK4 || FREEINK_DEVICE_METALIO_EINK4_PLUS)
  heldMs = (touchQueue ? bufferedTouchAt : millis()) - touchDownPoint.timestamp;
#else
  heldMs = millis() - touchDownPoint.timestamp;
#endif
  return true;
#else
  (void)nx;
  (void)ny;
  (void)heldMs;
  return false;
#endif
}

bool InputManager::isTouchHeldAt(float& nx, float& ny) const {
#if FREEINK_CAP_TOUCH
  // Live drag tracking: the latest contact sample (touchUpPoint is refreshed on
  // every sample while pressed), with no tap-slop gate.
  if (!touchPressed || touchSuppressed || touchMultiContactSequence) return false;
  normalizeTouchPoint(touchUpPoint.x, touchUpPoint.y, nx, ny);
  return true;
#else
  (void)nx;
  (void)ny;
  return false;
#endif
}

unsigned long InputManager::lastTouchHeldMs() const {
#if FREEINK_CAP_TOUCH
  return lastTouchHeldDurationMs;
#else
  return 0;
#endif
}

bool InputManager::wasTouchActivity() const {
#if FREEINK_CAP_TOUCH
  const bool screenActivity = touchPressedEvent || touchReleasedEvent;
  const bool homeKeyActivity = touchHomeKeyEvent || touchHomeKeyTapEvent || touchHomeKeyLongEvent;
  // A held screen contact already owns this activity lifecycle. Do not let a
  // simultaneous Home-key edge retire screen-contact suppression early.
  return screenActivity || (!touchPressed && homeKeyActivity);
#else
  return false;
#endif
}

bool InputManager::wasSwipe(float& nxStart, float& nyStart, float& nxEnd, float& nyEnd) const {
#if FREEINK_CAP_TOUCH
  if (!touchReleasedEvent || touchSuppressed || touchMultiContactSequence) return false;
  // A flick: travelled past a distance threshold within a time window. Distance
  // is measured in native px; the dominant axis is left to the app (after
  // mapping to its logical frame).
  if (lastTouchHeldDurationMs > TOUCH_SWIPE_MAX_MS) return false;
  const int dx = static_cast<int>(touchUpPoint.x) - static_cast<int>(touchDownPoint.x);
  const int dy = static_cast<int>(touchUpPoint.y) - static_cast<int>(touchDownPoint.y);
  const int adx = absInt(dx);
  const int ady = absInt(dy);
  if (adx < TOUCH_SWIPE_MIN_PX && ady < TOUCH_SWIPE_MIN_PX) return false;
  normalizeTouchPoint(touchDownPoint.x, touchDownPoint.y, nxStart, nyStart);
  normalizeTouchPoint(touchUpPoint.x, touchUpPoint.y, nxEnd, nyEnd);
  return true;
#else
  (void)nxStart;
  (void)nyStart;
  (void)nxEnd;
  (void)nyEnd;
  return false;
#endif
}

bool InputManager::wasMultiTouchSwipe(uint8_t& contactCount, float& nxStart, float& nyStart, float& nxEnd, float& nyEnd,
                                      unsigned long& durationMs) const {
#if FREEINK_CAP_TOUCH
  if (!multiTouchSwipeEvent || touchSuppressed) return false;
  contactCount = multiTouchSwipeContactCount;
  normalizeTouchPoint(multiTouchSwipeStartX, multiTouchSwipeStartY, nxStart, nyStart);
  normalizeTouchPoint(multiTouchSwipeEndX, multiTouchSwipeEndY, nxEnd, nyEnd);
  durationMs = multiTouchSwipeDurationMs;
  return true;
#else
  (void)contactCount;
  (void)nxStart;
  (void)nyStart;
  (void)nxEnd;
  (void)nyEnd;
  (void)durationMs;
  return false;
#endif
}

bool InputManager::wasMultiTouchRotation(float& degrees, float& nxCenter, float& nyCenter,
                                         unsigned long& durationMs) const {
#if FREEINK_CAP_TOUCH
  if (!multiTouchRotationEvent || touchSuppressed) return false;
  degrees = multiTouchRotationDegrees;
  normalizeTouchPoint(multiTouchRotationCenterX, multiTouchRotationCenterY, nxCenter, nyCenter);
  durationMs = multiTouchRotationDurationMs;
  return true;
#else
  (void)degrees;
  (void)nxCenter;
  (void)nyCenter;
  (void)durationMs;
  return false;
#endif
}

bool InputManager::wasMultiTouchPinch(float& scale, float& nxCenter, float& nyCenter, unsigned long& durationMs) const {
#if FREEINK_CAP_TOUCH
  if (!multiTouchPinchEvent || touchSuppressed) return false;
  scale = multiTouchPinchScale;
  normalizeTouchPoint(multiTouchPinchCenterX, multiTouchPinchCenterY, nxCenter, nyCenter);
  durationMs = multiTouchPinchDurationMs;
  return true;
#else
  (void)scale;
  (void)nxCenter;
  (void)nyCenter;
  (void)durationMs;
  return false;
#endif
}

bool InputManager::wasTouchLongPress(float& nx, float& ny) const {
#if FREEINK_CAP_TOUCH
  if (!touchLongPressEvent || touchMultiContactSequence) return false;
  normalizeTapPoint(nx, ny);
  return true;
#else
  (void)nx;
  (void)ny;
  return false;
#endif
}

void InputManager::suppressTouchContact() {
#if FREEINK_CAP_TOUCH
  // Only meaningful mid-contact (or on its release-edge frame); the latch
  // self-clears in serviceTouch() once the contact is fully over.
  if (touchPressed || touchReleasedEvent) touchSuppressed = true;
  cancelMultiTouchGesture();
  if (_asyncMultiTouchSwipeQueue) xQueueReset(_asyncMultiTouchSwipeQueue);
  if (_asyncMultiTouchRotationQueue) xQueueReset(_asyncMultiTouchRotationQueue);
  if (_asyncMultiTouchPinchQueue) xQueueReset(_asyncMultiTouchPinchQueue);
#endif
}

void InputManager::startMultiTouchGesture(const TouchSnapshot& snapshot, const unsigned long now) {
  if (snapshot.count < 2 || snapshot.count > MAX_TOUCH_CONTACTS || snapshot.reportedCount != snapshot.count) {
    blockMultiTouchGesture();
    return;
  }

  if (snapshot.idsStable) {
    for (uint8_t i = 0; i < snapshot.count; ++i) {
      for (uint8_t j = i + 1; j < snapshot.count; ++j) {
        if (snapshot.points[i].id == snapshot.points[j].id) {
          blockMultiTouchGesture();
          return;
        }
      }
    }
  }

  trackedTouchContactCount = snapshot.count;
  multiTouchRotationEligible = trackedTouchContactCount == 2;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  multiTouchRotationScaleLike = false;
#endif
  for (uint8_t i = 0; i < trackedTouchContactCount; ++i) {
    multiTouchContacts[i] = {snapshot.points[i].id, snapshot.points[i].point, snapshot.points[i].point};
    multiTouchContacts[i].start.timestamp = now;
  }
  for (uint8_t i = trackedTouchContactCount; i < MAX_TOUCH_CONTACTS; ++i) multiTouchContacts[i] = {};

  multiTouchGestureState = MultiTouchGestureState::Tracking;
  touchMultiContactSequence = true;
  // Any multi-contact sequence invalidates every single-contact classifier.
  touchMovedBeyondTapSlop = true;
  touchMovedBeyondTapReleaseSlop = true;
  touchLongPressEvent = false;
  touchLongPressFired = true;
}

void InputManager::blockMultiTouchGesture() {
  multiTouchGestureState = MultiTouchGestureState::Blocked;
  touchMultiContactSequence = true;
  touchMovedBeyondTapSlop = true;
  touchMovedBeyondTapReleaseSlop = true;
  touchLongPressEvent = false;
  touchLongPressFired = true;
}

void InputManager::resetMultiTouchGesture() {
  multiTouchGestureState = MultiTouchGestureState::Idle;
  trackedTouchContactCount = 0;
  multiTouchRotationEligible = false;
  touchMultiContactSequence = false;
  for (auto& contact : multiTouchContacts) contact = {};
}

void InputManager::cancelMultiTouchGesture() {
  multiTouchSwipeEvent = false;
  multiTouchRotationEvent = false;
  multiTouchPinchEvent = false;
  multiTouchGestureState =
      (touchPressed || touchReleasedEvent) ? MultiTouchGestureState::Blocked : MultiTouchGestureState::Idle;
}

bool InputManager::findContactAssignment(const TouchSnapshot& snapshot, const uint8_t trackedCount,
                                         uint8_t assignment[MAX_TOUCH_CONTACTS]) const {
  if (trackedCount == 0 || trackedCount > snapshot.count || snapshot.count > MAX_TOUCH_CONTACTS) return false;

  if (snapshot.idsStable) {
    uint8_t used = 0;
    for (uint8_t tracked = 0; tracked < trackedCount; ++tracked) {
      bool found = false;
      for (uint8_t current = 0; current < snapshot.count; ++current) {
        if ((used & (1u << current)) || snapshot.points[current].id != multiTouchContacts[tracked].id) continue;
        assignment[tracked] = current;
        used |= 1u << current;
        found = true;
        break;
      }
      if (!found) return false;
    }
    return true;
  }

  // Coordinate-only GT911 variants have no persistent contact identity. Find
  // the unique lowest-movement injective assignment. With at most four points
  // the exhaustive search is bounded at 4^4 candidates and allocates nothing.
  const auto squaredDistance = [](const TouchPoint& a, const TouchPoint& b) {
    const int64_t dx = static_cast<int64_t>(a.x) - static_cast<int64_t>(b.x);
    const int64_t dy = static_cast<int64_t>(a.y) - static_cast<int64_t>(b.y);
    return dx * dx + dy * dy;
  };

  uint16_t candidateCount = 1;
  for (uint8_t i = 0; i < trackedCount; ++i) candidateCount *= snapshot.count;
  int64_t bestDistance = INT64_MAX;
  int64_t secondDistance = INT64_MAX;
  uint8_t bestAssignment[MAX_TOUCH_CONTACTS] = {};
  for (uint16_t code = 0; code < candidateCount; ++code) {
    uint16_t remaining = code;
    uint8_t used = 0;
    uint8_t candidate[MAX_TOUCH_CONTACTS] = {};
    int64_t distance = 0;
    bool valid = true;
    for (uint8_t tracked = 0; tracked < trackedCount; ++tracked) {
      const uint8_t current = remaining % snapshot.count;
      remaining /= snapshot.count;
      if (used & (1u << current)) {
        valid = false;
        break;
      }
      used |= 1u << current;
      candidate[tracked] = current;
      distance += squaredDistance(multiTouchContacts[tracked].last, snapshot.points[current].point);
    }
    if (!valid) continue;
    if (distance < bestDistance) {
      secondDistance = bestDistance;
      bestDistance = distance;
      std::copy(candidate, candidate + trackedCount, bestAssignment);
    } else if (distance < secondDistance) {
      secondDistance = distance;
    }
  }

  if (bestDistance == INT64_MAX) return false;
  if (secondDistance != INT64_MAX && secondDistance - bestDistance <= TOUCH_CONTACT_ASSIGNMENT_AMBIGUITY_PX_SQ) {
    return false;
  }
  std::copy(bestAssignment, bestAssignment + trackedCount, assignment);
  return true;
}

bool InputManager::matchMultiTouchSnapshot(const TouchSnapshot& snapshot) {
  if (snapshot.count != trackedTouchContactCount) return false;
  uint8_t assignment[MAX_TOUCH_CONTACTS] = {};
  if (!findContactAssignment(snapshot, trackedTouchContactCount, assignment)) return false;
  for (uint8_t i = 0; i < trackedTouchContactCount; ++i) {
    multiTouchContacts[i].last = snapshot.points[assignment[i]].point;
  }
  return true;
}

bool InputManager::expandMultiTouchGesture(const TouchSnapshot& snapshot, const unsigned long now) {
  if (snapshot.count <= trackedTouchContactCount || snapshot.count > MAX_TOUCH_CONTACTS) return false;

  uint8_t assignment[MAX_TOUCH_CONTACTS] = {};
  if (!findContactAssignment(snapshot, trackedTouchContactCount, assignment)) return false;
  for (uint8_t i = 0; i < trackedTouchContactCount; ++i) {
    const TouchPoint& current = snapshot.points[assignment[i]].point;
    if (absInt(static_cast<int>(current.x) - multiTouchContacts[i].start.x) > TOUCH_TAP_SLOP_PX ||
        absInt(static_cast<int>(current.y) - multiTouchContacts[i].start.y) > TOUCH_TAP_SLOP_PX) {
      return false;
    }
  }

  // Fingers commonly land a few frames apart. While the existing contacts are
  // still stationary, adopt the larger cardinality and start the translation
  // from this coherent frame. A contact joining after motion begins is rejected.
  startMultiTouchGesture(snapshot, now);
  return multiTouchGestureState == MultiTouchGestureState::Tracking;
}

bool InputManager::isTrackedContact(const MultiTouchPoint& point) const {
  for (uint8_t i = 0; i < trackedTouchContactCount; ++i) {
    if (point.id == multiTouchContacts[i].id) return true;
  }
  return false;
}

bool InputManager::hasStableTranslationGeometry() const {
  for (uint8_t first = 0; first < trackedTouchContactCount; ++first) {
    for (uint8_t second = first + 1; second < trackedTouchContactCount; ++second) {
      const int startSeparationX =
          static_cast<int>(multiTouchContacts[second].start.x) - multiTouchContacts[first].start.x;
      const int startSeparationY =
          static_cast<int>(multiTouchContacts[second].start.y) - multiTouchContacts[first].start.y;
      const int endSeparationX = static_cast<int>(multiTouchContacts[second].last.x) - multiTouchContacts[first].last.x;
      const int endSeparationY = static_cast<int>(multiTouchContacts[second].last.y) - multiTouchContacts[first].last.y;
      if (absInt(endSeparationX - startSeparationX) > TOUCH_MULTI_CONTACT_SEPARATION_SLOP_PX ||
          absInt(endSeparationY - startSeparationY) > TOUCH_MULTI_CONTACT_SEPARATION_SLOP_PX) {
        return false;
      }
    }
  }
  return true;
}

bool InputManager::hasEligibleRotationScale() const {
  if (trackedTouchContactCount != 2) return false;
  const auto toGesturePoint = [](const TouchPoint& point) {
    return freeink::input_detail::GesturePoint{point.x, point.y};
  };
  return freeink::input_detail::hasRotationScale(
      toGesturePoint(multiTouchContacts[0].start), toGesturePoint(multiTouchContacts[1].start),
      toGesturePoint(multiTouchContacts[0].last), toGesturePoint(multiTouchContacts[1].last));
}

bool InputManager::isMultiTouchTranslation(const unsigned long now) const {
  if (trackedTouchContactCount < 2 || now - multiTouchContacts[0].start.timestamp > TOUCH_MULTI_SWIPE_MAX_MS ||
      !hasStableTranslationGeometry()) {
    return false;
  }

  int startCenterX = 0;
  int startCenterY = 0;
  int endCenterX = 0;
  int endCenterY = 0;
  for (uint8_t i = 0; i < trackedTouchContactCount; ++i) {
    startCenterX += multiTouchContacts[i].start.x;
    startCenterY += multiTouchContacts[i].start.y;
    endCenterX += multiTouchContacts[i].last.x;
    endCenterY += multiTouchContacts[i].last.y;
  }
  startCenterX /= trackedTouchContactCount;
  startCenterY /= trackedTouchContactCount;
  endCenterX /= trackedTouchContactCount;
  endCenterY /= trackedTouchContactCount;
  const int centerDx = endCenterX - startCenterX;
  const int centerDy = endCenterY - startCenterY;
  const int centerAbsX = absInt(centerDx);
  const int centerAbsY = absInt(centerDy);

  if (centerAbsX >= TOUCH_SWIPE_MIN_PX && centerAbsX * 2 >= centerAbsY * 3) {
    for (uint8_t i = 0; i < trackedTouchContactCount; ++i) {
      const int dx = static_cast<int>(multiTouchContacts[i].last.x) - multiTouchContacts[i].start.x;
      if (absInt(dx) < TOUCH_SWIPE_MIN_PX || (dx > 0) != (centerDx > 0)) return false;
    }
    return true;
  }
  if (centerAbsY >= TOUCH_SWIPE_MIN_PX && centerAbsY * 2 >= centerAbsX * 3) {
    for (uint8_t i = 0; i < trackedTouchContactCount; ++i) {
      const int dy = static_cast<int>(multiTouchContacts[i].last.y) - multiTouchContacts[i].start.y;
      if (absInt(dy) < TOUCH_SWIPE_MIN_PX || (dy > 0) != (centerDy > 0)) return false;
    }
    return true;
  }
  return false;
}

bool InputManager::classifyMultiTouchRotation(const unsigned long now) {
  if (!multiTouchRotationEligible || trackedTouchContactCount != 2 ||
      now - multiTouchContacts[0].start.timestamp > TOUCH_MULTI_SWIPE_MAX_MS) {
    return false;
  }

  const auto toGesturePoint = [](const TouchPoint& point) {
    return freeink::input_detail::GesturePoint{point.x, point.y};
  };
  freeink::input_detail::RotationResult result;
  if (!freeink::input_detail::classifyRotation<(FREEINK_DEVICE_METALIO_EINK4_PLUS != 0)>(
          toGesturePoint(multiTouchContacts[0].start), toGesturePoint(multiTouchContacts[1].start),
          toGesturePoint(multiTouchContacts[0].last), toGesturePoint(multiTouchContacts[1].last), result)) {
    return false;
  }

  multiTouchRotationDegrees = result.degrees;
  multiTouchRotationCenterX = result.centerX;
  multiTouchRotationCenterY = result.centerY;
  multiTouchRotationDurationMs = static_cast<uint16_t>(now - multiTouchContacts[0].start.timestamp);
  multiTouchRotationEvent = true;
  return true;
}

bool InputManager::classifyMultiTouchPinch(const unsigned long now) {
  if (trackedTouchContactCount != 2 || now - multiTouchContacts[0].start.timestamp > TOUCH_MULTI_SWIPE_MAX_MS) {
    return false;
  }

  const auto toGesturePoint = [](const TouchPoint& point) {
    return freeink::input_detail::GesturePoint{point.x, point.y};
  };
  freeink::input_detail::PinchResult result;
  if (!freeink::input_detail::classifyPinch(
          toGesturePoint(multiTouchContacts[0].start), toGesturePoint(multiTouchContacts[1].start),
          toGesturePoint(multiTouchContacts[0].last), toGesturePoint(multiTouchContacts[1].last), result)) {
    return false;
  }

  multiTouchPinchScale = result.scale;
  multiTouchPinchCenterX = result.centerX;
  multiTouchPinchCenterY = result.centerY;
  multiTouchPinchDurationMs = static_cast<uint16_t>(now - multiTouchContacts[0].start.timestamp);
  multiTouchPinchEvent = true;
  return true;
}

void InputManager::finishMultiTouchGesture(const unsigned long now) {
  if (classifyMultiTouchRotation(now)) {
    multiTouchGestureState = MultiTouchGestureState::Blocked;
    return;
  }
  if (classifyMultiTouchPinch(now)) {
    multiTouchGestureState = MultiTouchGestureState::Blocked;
    return;
  }
  if (isMultiTouchTranslation(now)) {
    uint32_t startX = 0;
    uint32_t startY = 0;
    uint32_t endX = 0;
    uint32_t endY = 0;
    for (uint8_t i = 0; i < trackedTouchContactCount; ++i) {
      startX += multiTouchContacts[i].start.x;
      startY += multiTouchContacts[i].start.y;
      endX += multiTouchContacts[i].last.x;
      endY += multiTouchContacts[i].last.y;
    }
    multiTouchSwipeContactCount = trackedTouchContactCount;
    multiTouchSwipeStartX = static_cast<uint16_t>(startX / trackedTouchContactCount);
    multiTouchSwipeStartY = static_cast<uint16_t>(startY / trackedTouchContactCount);
    multiTouchSwipeEndX = static_cast<uint16_t>(endX / trackedTouchContactCount);
    multiTouchSwipeEndY = static_cast<uint16_t>(endY / trackedTouchContactCount);
    multiTouchSwipeDurationMs = static_cast<uint16_t>(now - multiTouchContacts[0].start.timestamp);
    multiTouchSwipeEvent = true;
  }
  multiTouchGestureState = MultiTouchGestureState::Blocked;
}

void InputManager::updateMultiTouchGesture(const TouchSnapshot& snapshot, const unsigned long now) {
  if (snapshot.reportedCount > MAX_TOUCH_CONTACTS || snapshot.count != snapshot.reportedCount) {
    blockMultiTouchGesture();
    return;
  }
  if (snapshot.count == 0) {
    if (multiTouchGestureState == MultiTouchGestureState::Tracking) finishMultiTouchGesture(now);
    return;
  }
  if (multiTouchGestureState == MultiTouchGestureState::Blocked) return;
  if (multiTouchGestureState == MultiTouchGestureState::Idle) {
    if (snapshot.count < 2) return;
    // A finger that has already dragged or long-pressed owns this contact;
    // joining more fingers must not retroactively convert it into a swipe.
    if (touchPressed && (touchMovedBeyondTapSlop || touchLongPressFired)) {
      blockMultiTouchGesture();
      return;
    }
    startMultiTouchGesture(snapshot, now);
    return;
  }
  if (snapshot.count < trackedTouchContactCount) {
    // Stable IDs let us reject a replacement contact arriving in the same
    // frame that one of the original contacts leaves.
    if (snapshot.idsStable) {
      for (uint8_t i = 0; i < snapshot.count; ++i) {
        if (!isTrackedContact(snapshot.points[i])) {
          blockMultiTouchGesture();
          return;
        }
        for (uint8_t j = i + 1; j < snapshot.count; ++j) {
          if (snapshot.points[i].id == snapshot.points[j].id) {
            blockMultiTouchGesture();
            return;
          }
        }
      }
    }
    finishMultiTouchGesture(now);  // first tracked contact left
    return;
  }
  if (snapshot.count > trackedTouchContactCount) {
    if (!expandMultiTouchGesture(snapshot, now)) blockMultiTouchGesture();
    return;
  }
  if (!matchMultiTouchSnapshot(snapshot)) {
    blockMultiTouchGesture();
    return;
  }
  if (!multiTouchRotationEligible) return;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // Only a sustained, nearly straight scale change vetoes rotation. A
  // visibly turning pair can drift in spacing without losing eligibility.
  // Use acquisition time so a slow redraw doesn't change the outcome.
  constexpr uint32_t scaleIntentMs = 100;
  const uint32_t sampleTime = static_cast<uint32_t>(now);
  const auto toGesturePoint = [](const TouchPoint& point) {
    return freeink::input_detail::GesturePoint{point.x, point.y};
  };
  const bool scaleLike = freeink::input_detail::looksLikeMetalioScaleChange(
      toGesturePoint(multiTouchContacts[0].start), toGesturePoint(multiTouchContacts[1].start),
      toGesturePoint(multiTouchContacts[0].last), toGesturePoint(multiTouchContacts[1].last));
  if (multiTouchRotationScaleLike && sampleTime - multiTouchRotationScaleLikeAt >= scaleIntentMs) {
    multiTouchRotationEligible = false;
  }
  if (scaleLike && !multiTouchRotationScaleLike) multiTouchRotationScaleLikeAt = sampleTime;
  multiTouchRotationScaleLike = scaleLike;
#else
  if (!hasEligibleRotationScale()) multiTouchRotationEligible = false;
#endif
}

bool InputManager::wasHomeKeyPressed() const { return touchHomeKeyEvent; }

bool InputManager::wasHomeKeyTapped() const { return touchHomeKeyTapEvent; }

bool InputManager::wasHomeKeyLongPressed() const { return touchHomeKeyLongEvent; }

bool InputManager::isHomeKeyDown() const { return touchHomeKeyDown; }

void InputManager::beginTouch() {
#if FREEINK_CAP_TOUCH
  const auto& t = BoardConfig::ACTIVE.touch;
  if (t.controller == BoardConfig::TouchController::None) {
    return;
  }
  // Each driver is compiled only when its FREEINK_TOUCH_* flag is set (BoardConfig.h).
#if FREEINK_TOUCH_CST836U
  if (t.controller == BoardConfig::TouchController::Cst836u) {
    beginCst836u();
    return;
  }
#endif
#if FREEINK_TOUCH_CST816S
  if (t.controller == BoardConfig::TouchController::Cst816s) {
    beginCst816s();
    return;
  }
#endif
#if FREEINK_TOUCH_GT911
  if (t.controller == BoardConfig::TouchController::Gt911) {
    beginGt911();
    return;
  }
#endif
#if FREEINK_TOUCH_FT5X06
  if (t.controller == BoardConfig::TouchController::Ft5x06) {
    beginFt5x06();
    return;
  }
#endif
#if FREEINK_TOUCH_FT6336U
  if (t.controller == BoardConfig::TouchController::Ft6336u) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    // Same 0x02 point frame as the CST816S; that path handles the bezel keys.
    if (BoardConfig::isMetalioEInk4Plus()) {
      beginCst816s();
      return;
    }
#endif
    beginFt6336u();
    return;
  }
#endif
#if FREEINK_TOUCH_GSLX680
  if (t.controller == BoardConfig::TouchController::Gslx680) {
    beginGslx680();
    return;
  }
#endif
#if FREEINK_TOUCH_TMA525C
  if (t.controller == BoardConfig::TouchController::Tma525c) {
    beginTma525c();
    return;
  }
#endif
#if FREEINK_TOUCH_CHSC6X
  if (t.controller == BoardConfig::TouchController::Chsc6x) {
    // CHSC6x: I2C bus only. The IRQ is left unconfigured — it's a brief pulse on
    // this controller, so detection polls I2C and gates on the frame's touch bit
    // instead (see decodeChsc6xFrame / updateTouchFromIrq).
    if (t.sda >= 0 && t.scl >= 0 && t.i2cAddress != 0) {
      Wire.begin(t.sda, t.scl, 100000);
      Wire.setTimeOut(4);
      touchDataEnabled = true;
    }
    return;
  }
#endif
  // The controller's driver is compiled out. BoardConfig's static_asserts rule
  // that out for every profile in the build, so only a runtime change to
  // ACTIVE.touch lands here: touch stays disabled, and says so once.
  static bool reportedMissingDriver = false;
  if (!reportedMissingDriver) {
    reportedMissingDriver = true;
    esp_rom_printf("[touch] no driver for touch controller %u in this build (FREEINK_TOUCH_*); touch disabled\n",
                   static_cast<unsigned>(t.controller));
  }
#endif
}

uint8_t InputManager::serviceTouch() {
#if FREEINK_CAP_TOUCH
  if (!touchDataEnabled) {
    return 0;
  }
#if FREEINK_TOUCH_CST816S && (FREEINK_DEVICE_METALIO_EINK4 || FREEINK_DEVICE_METALIO_EINK4_PLUS)
  if (touchQueue) return serviceBufferedTouch();
#endif
  const unsigned long now = millis();
  const auto& t = BoardConfig::ACTIVE.touch;

  // Contact bookkeeping shared by all backends. Runs BEFORE the poll so the
  // suppression latch releases on the first fully-idle frame (contact over,
  // release edge consumed) and a new contact beginning in this same call is
  // delivered normally.
  if (!touchPressed && !touchReleasedEvent) {
    touchSuppressed = false;
    touchLongPressFired = false;
    resetMultiTouchGesture();
  }

  bool reportsPending = false;
  switch (t.controller) {
#if FREEINK_TOUCH_CST836U
    case BoardConfig::TouchController::Cst836u:
      pollCst836u(now);
      break;
#endif
#if FREEINK_TOUCH_CST816S
    case BoardConfig::TouchController::Cst816s:
      pollCst816s(now);
      break;
#endif
#if FREEINK_TOUCH_GT911
    case BoardConfig::TouchController::Gt911:
      pollGt911(now);
      break;
#endif
#if FREEINK_TOUCH_FT5X06
    case BoardConfig::TouchController::Ft5x06:
      pollFt5x06(now);
      break;
#endif
#if FREEINK_TOUCH_FT6336U
    case BoardConfig::TouchController::Ft6336u:
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
      if (BoardConfig::isMetalioEInk4Plus()) {
        pollCst816s(now);
        break;
      }
#endif
      pollFt6336u(now);
      break;
#endif
#if FREEINK_TOUCH_GSLX680
    case BoardConfig::TouchController::Gslx680:
      pollGslx680(now);
      break;
#endif
#if FREEINK_TOUCH_TMA525C
    case BoardConfig::TouchController::Tma525c:
      reportsPending = pollTma525c(now);
      break;
#endif
#if FREEINK_TOUCH_CHSC6X
    case BoardConfig::TouchController::Chsc6x:
      updateTouchFromIrq(now, 0);  // detection polls I2C; the IRQ is unused now
      // Synthesized confirm tracks an actually-detected press, not the IRQ line.
      if (touchPressedEvent) touchIrqPulseUntil = now + TOUCH_IRQ_PULSE_MS;
      break;
#endif
    default:
      break;  // driver compiled out: beginTouch() reported it and left touch disabled
  }

  if (!reportsPending) classifyTouchLongPress(now);

#if FREEINK_TOUCH_CST816S
  if (t.controller == BoardConfig::TouchController::Cst816s) return cstVirtualButtons;
#endif
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // The Plus FT6336U runs the CST816S poll path, bezel page keys included.
  if (BoardConfig::isMetalioEInk4Plus()) return cstVirtualButtons;
#endif
#if FREEINK_TOUCH_CST836U
  if (t.controller == BoardConfig::TouchController::Cst836u) return cst836uButtons;
#endif
  return (t.synthesizeConfirm && now < touchIrqPulseUntil) ? (1 << BTN_CONFIRM) : 0;
#else
  return 0;
#endif
}

void InputManager::classifyTouchLongPress(const unsigned long now) {
  if (touchPressed && !touchMultiContactSequence && !touchMovedBeyondTapSlop && !touchLongPressFired &&
      !touchSuppressed && now - touchDownPoint.timestamp >= TOUCH_LONG_PRESS_MS) {
    touchLongPressFired = true;
    touchLongPressEvent = true;
  }
}

#if FREEINK_CAP_TOUCH

#if FREEINK_TOUCH_CST836U
namespace {
constexpr uint8_t CST836U_REG_TOUCH_DATA = 0x00;
constexpr uint8_t CST836U_REG_INFO = 0xA6;
constexpr uint8_t CST836U_RAW_LEN = 15;
constexpr uint8_t CST836U_MAX_POINTS = 2;
constexpr uint8_t CST836U_FRAME_ATTEMPTS = 3;
constexpr unsigned long CST836U_RETRY_MS = 2000;
}  // namespace

void InputManager::beginCst836u() {
  const auto &t = BoardConfig::ACTIVE.touch;
  if (t.sda < 0 || t.scl < 0 || t.i2cAddress == 0)
    return;

  // Reset through the board callback. This is also the ONLY way back from the
  // chip's own deep sleep, where it stops ACKing I2C entirely (cst836u.h), so
  // it runs on every bring-up rather than only after a scheduled sleep.
  if (!BoardReadPico::touchReset()) {
    esp_rom_printf("[touch] CST836U reset pulse failed; touch disabled\r\n");
    touchDataEnabled = false;
    return;
  }
  delay(50); // RST_BOOT_MS: the chip needs ~50 ms to boot before it answers I2C

  if (t.irq >= 0)
    pinMode(t.irq, INPUT_PULLUP); // open-drain INT#, 10k pull-up on the FPC

  // Bring-up probe: read the info register (0xA6, 6 bytes — cst836u_get_info).
  // Gate on the transaction, not the payload: those bytes are firmware / module
  // / project identifiers, not a fixed part ID, so a content check would be an
  // invention.
  uint8_t info[6] = {};
  touchDataEnabled = cst836uReadReg(CST836U_REG_INFO, info, sizeof(info));
  if (!touchDataEnabled)
    esp_rom_printf("[touch] CST836U not answering at 0x%02X\r\n", t.i2cAddress);
}

bool InputManager::cst836uReadReg(const uint8_t reg, uint8_t *out,
                                  const uint8_t len) {
  // cst836u.c read_regs(): transmit the register byte, a ~5 µs gap, then
  // receive. That is a STOP followed by a fresh START, not the repeated START
  // the other backends use here — it is the only transaction shape verified for
  // this part.
  const uint8_t addr = BoardConfig::ACTIVE.touch.i2cAddress;
  const freeink::I2cBusLock busLock;
  Wire.beginTransmission(addr);
  Wire.write(reg);
  if (Wire.endTransmission(true) != 0)
    return false;
  delayMicroseconds(5);
  if (Wire.requestFrom(addr, len, static_cast<uint8_t>(true)) != len) {
    while (Wire.available())
      Wire.read();
    return false;
  }
  for (uint8_t i = 0; i < len; ++i)
    out[i] = static_cast<uint8_t>(Wire.read());
  return true;
}

bool InputManager::cst836uReadFrame(uint8_t* out) {
  for (uint8_t attempt = 0; attempt < CST836U_FRAME_ATTEMPTS; ++attempt) {
    if (!cst836uReadReg(CST836U_REG_TOUCH_DATA, out, CST836U_RAW_LEN)) return false;
    if (out[2] < 3) return true;
  }
  return false;
}

void InputManager::pollCst836u(const unsigned long now) {
  if (static_cast<int32_t>(now - cst836uReadAt) < 0) return;

  uint8_t raw[CST836U_RAW_LEN] = {};
  if (!cst836uReadFrame(raw)) {
    cst836uButtons = 0;
    // Drop a contact without emitting a tap after a transport failure.
    touchPressed = false;
    touchSnapshot = {};
    resetMultiTouchGesture();
    cst836uReadAt = now + CST836U_RETRY_MS;
    return;
  }
  cst836uReadAt = now + TOUCH_SAMPLE_DELAY_MS;
  cst836uDecodeFrame(raw, now);
}

void InputManager::cst836uDecodeFrame(const uint8_t* data, const unsigned long now) {
  // The two six-byte records begin at byte 3. The controller may report an
  // up/invalid record in either slot, so inspect both as the OEM driver does.
  touchSnapshot = {};
  cst836uButtons = 0;
  const auto& t = BoardConfig::ACTIVE.touch;
  const uint16_t width = t.rawMaxX - t.rawMinX;
  const uint16_t height = t.rawMaxY - t.rawMinY;
  for (uint8_t i = 0; i < CST836U_MAX_POINTS; ++i) {
    const uint8_t* src = data + 3 + i * 6;
    const uint8_t event = src[0] >> 6;
    const uint8_t id = src[2] >> 4;
    if (id > 1 || event == 1 || event == 3) continue;

    const uint16_t rawX = static_cast<uint16_t>((src[0] & 0x0F) << 8) | src[1];
    const uint16_t rawY = static_cast<uint16_t>((src[2] & 0x0F) << 8) | src[3];
    if (rawY > READPICO_KEY_AREA_TOP) {
      // Keep contacts in the capacitive key strip out of screen gestures.
      if (!cst836uButtons) cst836uButtons = BoardReadPico::stripButtonMask(rawX);
      continue;
    }
    const uint16_t sx = t.swapXY ? rawY : rawX;
    const uint16_t sy = t.swapXY ? rawX : rawY;
    if (sx > t.rawMaxX || sy > t.rawMaxY) continue;
    const uint16_t x = mapTouchAxis(sx, t.rawMinX, t.rawMaxX, width);
    const uint16_t y = mapTouchAxis(sy, t.rawMinY, t.rawMaxY, height);
    auto& contact = touchSnapshot.points[touchSnapshot.count++];
    contact.id = id;
    contact.point = {true, t.flipX ? static_cast<uint16_t>(width - x) : x,
                     t.flipY ? static_cast<uint16_t>(height - y) : y, now};
  }
  touchSnapshot.reportedCount = touchSnapshot.count;
  updateMultiTouchGesture(touchSnapshot, now);

  if (touchSnapshot.count == 0) {
    if (touchPressed) {
      touchPressed = false;
      touchReleasedEvent = true;
      touchPoint.valid = false;
      lastTouchHeldDurationMs = now - touchDownPoint.timestamp;
    }
    return;
  }

  touchPoint = touchSnapshot.points[0].point;
  if (!touchPressed) {
    touchPressedEvent = true;
    touchDownPoint = touchPoint;
    touchMovedBeyondTapSlop = false;
    touchMovedBeyondTapReleaseSlop = false;
  }
  touchUpPoint = touchPoint;
  const int dx = absInt(static_cast<int>(touchPoint.x) - touchDownPoint.x);
  const int dy = absInt(static_cast<int>(touchPoint.y) - touchDownPoint.y);
  const int movement = std::max(dx, dy);
  const bool multiple = touchSnapshot.count > 1;
  touchMovedBeyondTapSlop |= multiple || movement > TOUCH_TAP_SLOP_PX;
  touchMovedBeyondTapReleaseSlop |= multiple || movement > TOUCH_TAP_RELEASE_SLOP_PX;
  touchPressed = true;
}
#endif

#if FREEINK_TOUCH_CHSC6X
void InputManager::updateTouchFromIrq(const unsigned long now, const int irqRaw) {
  // Poll the controller over I2C on a fixed cadence, independent of the IRQ.
  // The CHSC6x IRQ is a brief (~24ms) pulse at touch-down, not a level held for
  // the contact, so edge/level-gated reads missed quick taps. readChsc6xPoint
  // only returns true for a real touch (data[3] touch bit), so polling can't
  // latch the idle phantom frame. A valid read sets the press and refreshes the
  // release deadline; once reads stop coming, the touch releases after a short
  // hold-over.
  (void)irqRaw;
  if (static_cast<int32_t>(now - touchReadAt) >= 0) {
    touchReadAt = now + TOUCH_SAMPLE_DELAY_MS;
    TouchPoint point = {false, 0, 0, 0};
    if (readChsc6xPoint(point)) {
      point.timestamp = now;  // the sample the long-press check subtracts from
      touchPoint = point;
      if (!touchPressed) {
        touchPressed = true;
        touchPressedEvent = true;
        touchDownPoint = point;  // first contact sample, used for tap routing
        touchUpPoint = point;
        touchMovedBeyondTapSlop = false;
        touchMovedBeyondTapReleaseSlop = false;
      } else {
        touchUpPoint = point;
        const int dx = static_cast<int>(touchUpPoint.x) - static_cast<int>(touchDownPoint.x);
        const int dy = static_cast<int>(touchUpPoint.y) - static_cast<int>(touchDownPoint.y);
        if (absInt(dx) > TOUCH_TAP_SLOP_PX || absInt(dy) > TOUCH_TAP_SLOP_PX) {
          touchMovedBeyondTapSlop = true;
        }
        if (absInt(dx) > TOUCH_TAP_RELEASE_SLOP_PX || absInt(dy) > TOUCH_TAP_RELEASE_SLOP_PX) {
          touchMovedBeyondTapReleaseSlop = true;
        }
      }
      touchReleaseAt = now + TOUCH_IRQ_PULSE_MS;
    }
  }

  if (touchPressed && static_cast<int32_t>(now - touchReleaseAt) >= 0) {
    touchPressed = false;
    touchReleasedEvent = true;
    lastTouchHeldDurationMs = now - touchDownPoint.timestamp;
  }
}

bool InputManager::readChsc6xPoint(TouchPoint& point) {
  const uint8_t addr = BoardConfig::ACTIVE.touch.i2cAddress;
  Wire.beginTransmission(addr);
  Wire.write(TOUCH_READ_COMMAND);
  if (Wire.endTransmission(false) != 0) {
    return false;
  }

  uint8_t data[TOUCH_FRAME_SIZE] = {};
  const uint8_t received = Wire.requestFrom(addr, TOUCH_FRAME_SIZE, static_cast<uint8_t>(true));
  if (received != TOUCH_FRAME_SIZE) {
    while (Wire.available()) Wire.read();
    return false;
  }
  for (uint8_t i = 0; i < TOUCH_FRAME_SIZE; ++i) {
    data[i] = Wire.read();
  }
  return decodeChsc6xFrame(data, TOUCH_FRAME_SIZE, point);
}

bool InputManager::decodeChsc6xFrame(const uint8_t* data, const size_t len, TouchPoint& point) const {
  if (len < 7) {
    return false;
  }
  // data[3] bit 7 is the touch-present flag: 0x80 while a finger is down, 0x00
  // when idle. The controller keeps returning a stale coordinate frame between
  // touches, so without this gate every read looks like a phantom touch (which
  // is why polling reported a fixed point and IRQ-gated reads were needed to
  // dodge it). Release transitions briefly show 0x40/0xff — both fail this test
  // or the coordinate sanity check below.
  if ((data[3] & 0x80) == 0) {
    return false;
  }
  const uint16_t rawX = data[4];                                          // X: one byte
  const uint16_t rawY = (static_cast<uint16_t>(data[5]) << 8) | data[6];  // Y: 16-bit big-endian
  if ((rawX == 0 && rawY == 0) || (rawX == 0xff && rawY == 0xffff)) {
    return false;
  }
  const auto& t = BoardConfig::ACTIVE.touch;
  point.valid = true;
  // Panel-native coordinates (the calibrated raw range, in the touch panel's
  // own orientation); the app maps to its display/logical frame. See the touch
  // note in the README.
  point.x = mapTouchAxis(rawX, t.rawMinX, t.rawMaxX, t.rawMaxX - t.rawMinX);
  point.y = mapTouchAxis(rawY, t.rawMinY, t.rawMaxY, t.rawMaxY - t.rawMinY);
  point.timestamp = millis();
  return true;
}
#endif  // FREEINK_TOUCH_CHSC6X

uint16_t InputManager::mapTouchAxis(uint16_t raw, const uint16_t rawMin, const uint16_t rawMax,
                                    const uint16_t outMax) const {
  if (raw <= rawMin) return 0;
  if (raw >= rawMax) return outMax;
  return static_cast<uint32_t>(raw - rawMin) * outMax / (rawMax - rawMin);
}

// --- FT5x06 / FT6336 (M5Stack Paper Mono) ----------------------------------

#if FREEINK_TOUCH_FT5X06 || FREEINK_TOUCH_CST816S  // the register helpers serve both
bool InputManager::ft5x06WriteReg(const uint8_t reg, const uint8_t value) {
  const freeink::I2cBusLock busLock;
  uint8_t addr = BoardConfig::ACTIVE.touch.i2cAddress;
#if FREEINK_DEVICE_PICCO && FREEINK_TOUCH_TMA525C
  if (BoardConfig::ACTIVE.board == BoardConfig::Board::Picco && piccoUseFt6336) addr = 0x2E;
#endif
  Wire.beginTransmission(addr);
  Wire.write(reg);
  Wire.write(value);
  return Wire.endTransmission() == 0;
}

bool InputManager::ft5x06ReadReg(const uint8_t reg, uint8_t* buf, const uint8_t len) {
  const freeink::I2cBusLock busLock;
  uint8_t addr = BoardConfig::ACTIVE.touch.i2cAddress;
#if FREEINK_DEVICE_PICCO && FREEINK_TOUCH_TMA525C
  if (BoardConfig::ACTIVE.board == BoardConfig::Board::Picco && piccoUseFt6336) addr = 0x2E;
#endif
  Wire.beginTransmission(addr);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  const uint8_t got = Wire.requestFrom(addr, len, static_cast<uint8_t>(true));
  if (got != len) {
    while (Wire.available()) Wire.read();
    return false;
  }
  for (uint8_t i = 0; i < len; ++i) buf[i] = Wire.read();
  return true;
}
#endif

#if FREEINK_TOUCH_FT5X06
void InputManager::beginFt5x06() {
  const auto& t = BoardConfig::ACTIVE.touch;
  if (t.sda < 0 || t.scl < 0 || t.i2cAddress == 0) return;

#if FREEINK_DEVICE_PAPERMONO
  // The FT6336's power rail and reset line live on the M5IOE1 expander, not
  // ESP GPIOs — raise/release them before the probe below.
  [[maybe_unused]] const bool railUp = freeink::papermono::enableTouch();
#ifdef TOUCH_PROBE_DEBUG
  touchDebugPrintf("[touch] Paper Mono rail and reset: %s\n", railUp ? "up" : "FAILED");
#endif
#endif

  // The bus is shared with M5PM1/M5IOE1/RX8130, whose standing profile is
  // 100 kHz. FT6336 accepts that rate even though M5GFX uses 400 kHz for its
  // controller-specific transactions.
  Wire.begin(t.sda, t.scl, 100000);
  Wire.setTimeOut(10);
  if (t.irq >= 0) pinMode(t.irq, INPUT_PULLUP);

  // Match M5GFX Touch_FT5x06::_check_init(): enter working mode, read the
  // chip/firmware/vendor window, then select polling/level interrupt mode.
  // Retried over ~600 ms: the FT6336 needs up to ~300 ms after a hardware
  // reset before its I2C interface answers, and on boards where the rail/reset
  // bring-up happens right here (Paper Mono: enableTouch() above) a one-shot
  // probe races the controller's boot and leaves touch dead for the session.
  // Gate on the transactions succeeding, NOT on the ID contents: Paper Mono
  // units ACK and serve the whole 0xA3..0xA8 window as zeros, so a vendor-byte
  // check reads as "absent" on a perfectly working controller.
  uint8_t id[6] = {};
  bool wrMode = false, rdId = false, wrIrq = false;
  for (int attempt = 0; attempt < 12 && !rdId; ++attempt) {
    if (attempt) delay(50);
    wrMode = ft5x06WriteReg(0x00, 0x00);
    rdId = wrMode && ft5x06ReadReg(0xA3, id, sizeof(id));
    wrIrq = rdId && ft5x06WriteReg(0xA4, 0x00);
  }
  touchDataEnabled = wrMode && rdId && wrIrq;
#ifdef TOUCH_PROBE_DEBUG
#if FREEINK_DEVICE_PAPERMONO
  // Expander state alongside the probe result: OUT should show TP_EN (bit 12)
  // and TP_RST (bit 5) high, MODE should show the configured output mask
  // (0x39B4). All-zero probe ids + correct expander state = the FT6336 itself
  // isn't answering; wrong expander state = the rail/reset never asserted.
  uint16_t ioeMode = 0xFFFF, ioeOut = 0xFFFF;
  freeink::m5ioe1::readReg16(freeink::m5ioe1::REG_GPIO_MODE_L, &ioeMode);
  freeink::m5ioe1::readReg16(freeink::m5ioe1::REG_GPIO_OUT_L, &ioeOut);
  touchDebugPrintf("[touch] IOE1 addr=0x%02X mode=0x%04X out=0x%04X\n", freeink::m5ioe1::g_addr, ioeMode, ioeOut);
  // Full bus scan with the touch rail up: expected residents are 0x32 (RX8130
  // RTC), 0x4F/0x6F (IOE1), 0x68 (BMI270), 0x6E (PM1), 0x50 (NFC on Pro) —
  // whatever ELSE ACKs is the touch controller (FT6336 = 0x38; some unit
  // revisions may carry a CST820 = 0x15 instead).
  touchDebugPrintf("[touch] i2c scan:");
  for (uint8_t a = 0x08; a <= 0x77; ++a) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) touchDebugPrintf(" 0x%02X", a);
    delayMicroseconds(200);
  }
  touchDebugPrintf("\n");
#endif
  touchDebugPrintf(
      "[touch] FT5x06 probe: enabled=%d wrMode=%d rdId=%d wrIrq=%d "
      "cipher=0x%02X fw=0x%02X vendor=0x%02X irq=%d\n",
      touchDataEnabled, wrMode, rdId, wrIrq, id[0], id[3], id[5], t.irq);
#endif
}
#endif  // FREEINK_TOUCH_FT5X06

#if FREEINK_TOUCH_CST816S
// CST816S can NACK until the first touch: never gate availability on an ID
// probe. Its 0x02..0x06 point frame uses the same packing as FT5x06, but its
// interrupt/sleep behavior and off-screen cover keys need their own poll path.
void InputManager::beginCst816s() {
  const auto& t = BoardConfig::ACTIVE.touch;
#if FREEINK_DEVICE_METALIO_EINK4
  if (BoardConfig::isMetalioEInk4() && !freeink::metalio::ensureBooted()) return;
#endif
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (BoardConfig::isMetalioEInk4Plus() && !freeink::metalioplus::ensureBooted()) return;
#endif
  if (t.sda < 0 || t.scl < 0 || !t.i2cAddress) return;
  if (!Wire.begin(t.sda, t.scl, 400000)) return;
  Wire.setTimeOut(10);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // FT6336U polling mode (as the vendor firmware): INT stays low while touched.
  if (BoardConfig::isMetalioEInk4Plus()) ft5x06WriteReg(0xA4, 0x00);
#endif
  cstVirtualButtons = 0;
  cstInterrupt = false;
  if (t.irq >= 0) {
    pinMode(t.irq, INPUT_PULLUP);
    attachInterrupt(digitalPinToInterrupt(t.irq), cstTouchInterrupt, FALLING);
  }
  touchDataEnabled = true;
}

void InputManager::pollCst816s(const unsigned long now) {
  if (static_cast<int32_t>(now - touchReadAt) < 0) return;
  touchReadAt = now + TOUCH_SAMPLE_DELAY_MS;
  cstInterrupt = false;
  uint8_t data[11] = {};
  const uint8_t readLen = BoardConfig::isMetalioEInk4Plus() ? 11 : 5;
  const bool ok = ft5x06ReadReg(0x02, data, readLen);
  processCst816s(now, data, ok);
}

void InputManager::processCst816s(const unsigned long now, const uint8_t* data, const bool ok) {
  const auto& t = BoardConfig::ACTIVE.touch;
  const bool active = touchPressed || touchHomeKeyDown || cstVirtualButtons;
  const auto release = [&]() {
    if (touchPressed) {
      touchPressed = false;
      touchPoint.valid = false;
      touchReleasedEvent = true;
      lastTouchHeldDurationMs = now - touchDownPoint.timestamp;
    }
    if (touchHomeKeyDown) {
      if (!touchHomeKeyLongFired) touchHomeKeyTapEvent = true;
      touchHomeKeyDown = false;
      touchHomeKeyLongFired = false;
    }
    cstVirtualButtons = 0;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    if (BoardConfig::isMetalioEInk4Plus() && touchSnapshot.count) {
      touchSnapshot.count = touchSnapshot.reportedCount = 0;
      updateMultiTouchGesture(touchSnapshot, now);
    }
#endif
  };
  if (!ok) {
    // The device goes silent again after release; don't latch a key/contact.
    if (active && now - cstLastSample >= 100) {
      release();
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
      if (BoardConfig::isMetalioEInk4Plus()) {
        float sx, sy, ex, ey;
        plusSwipeAwaitingLift = wasSwipe(sx, sy, ex, ey);
      }
#endif
    }
    return;
  }
  cstLastSample = now;
  if (!(data[0] & 0x0F)) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    plusSwipeAwaitingLift = false;
#endif
    release();
    return;
  }
  const uint16_t rawX = ((data[1] & 0x0F) << 8) | data[2];
  const uint16_t rawY = ((data[3] & 0x0F) << 8) | data[4];
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (plusSwipeAwaitingLift) {
    const uint8_t event = data[1] >> 6;
    if ((data[0] & 0x0F) == 1 && rawY < 1216 &&
        (data[3] >> 4) == plusContactId && event >= 2) {
      // A timeout already emitted this swipe. A resumed CONTACT report is not
      // a new press, so its eventual lift must not also produce a tap.
      return;
    }
    // A lift, fresh DOWN, or different contact starts normal routing again.
    plusSwipeAwaitingLift = false;
  }
#endif
  const auto screenPoint = [&]() -> TouchPoint {
    const uint16_t x = t.swapXY ? rawY : rawX;
    const uint16_t y = t.swapXY ? rawX : rawY;
    if (x < t.rawMinX || x > t.rawMaxX || y < t.rawMinY || y > t.rawMaxY) return {false, 0, 0, now};
    TouchPoint point = {true, mapTouchAxis(x, t.rawMinX, t.rawMaxX, t.rawMaxX - t.rawMinX),
                        mapTouchAxis(y, t.rawMinY, t.rawMaxY, t.rawMaxY - t.rawMinY), now};
    if (t.flipX) point.x = t.rawMaxX - t.rawMinX - point.x;
    if (t.flipY) point.y = t.rawMaxY - t.rawMinY - point.y;
    return point;
  };
  const auto updateTouchEnd = [&](const TouchPoint& point) {
    touchUpPoint = point;
    const int dx = absInt(int(point.x) - int(touchDownPoint.x));
    const int dy = absInt(int(point.y) - int(touchDownPoint.y));
    if (dx > TOUCH_TAP_SLOP_PX || dy > TOUCH_TAP_SLOP_PX) touchMovedBeyondTapSlop = true;
    if (dx > TOUCH_TAP_RELEASE_SLOP_PX || dy > TOUCH_TAP_RELEASE_SLOP_PX) touchMovedBeyondTapReleaseSlop = true;
  };
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (BoardConfig::isMetalioEInk4Plus() && touchPressed && touchMultiContactSequence && (data[1] >> 6) == 1) {
    // The first FT6336U record may be a lift while the second finger
    // is still down. Finish the gesture using the last coherent pair,
    // but keep ownership until the controller reports all fingers up.
    // Otherwise the remaining finger starts a new tap or page swipe.
    touchSnapshot.count = touchSnapshot.reportedCount = 0;
    updateMultiTouchGesture(touchSnapshot, now);
    touchPoint.valid = false;
    return;
  }
  if (BoardConfig::isMetalioEInk4Plus() && touchPressed && rawY >= 1216) {
    // An in-flight screen contact owns the gesture until lift. Off-screen
    // key reports cannot replace it or provide coordinates for the swipe.
    // Also rule out a tap/hold if the last on-screen samples were stationary.
    touchMovedBeyondTapSlop = touchMovedBeyondTapReleaseSlop = true;
    if ((data[1] >> 6) == 1) release();
    return;
  }
#endif
  if ((data[1] >> 6) == 1) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    if (BoardConfig::isMetalioEInk4Plus() && touchPressed && !touchMultiContactSequence &&
        (data[0] & 0x0F) == 1 && (data[3] >> 4) == plusContactId) {
      const auto point = screenPoint();
      if (point.valid) {
        // A short swipe can travel most of its distance between press and lift.
        plusContactConfirmed = true;
        updateTouchEnd(point);
      }
    }
#endif
    release();
    return;
  }
  if (BoardConfig::isMetalioEInk4() && rawY >= 800) {
    // Vendor cover key centers: HOME=(80,900), NEXT=(240,900), PREV=(400,900).
    // Ignore invalid off-panel samples rather than clamping them into screen taps.
    if (rawY < 860 || rawY > 940 || rawX > 479) { release(); return; }
    if (touchPressed) { suppressTouchContact(); release(); }
    if (rawX < 160) {
      cstVirtualButtons = 0;
      if (!touchHomeKeyDown) {
        touchHomeKeyDown = true;
        touchHomeKeyEvent = true;
        touchHomeKeyDownAt = now;
        touchHomeKeyLongFired = false;
      } else if (!touchHomeKeyLongFired && now - touchHomeKeyDownAt >= HOME_KEY_LONG_PRESS_MS) {
        touchHomeKeyLongEvent = true;
        touchHomeKeyLongFired = true;
      }
    } else {
      if (touchHomeKeyDown) release();
      cstVirtualButtons = (1 << (rawX < 320 ? BTN_DOWN : BTN_UP));
    }
    return;
  }
  if (BoardConfig::isMetalioEInk4Plus() && rawY >= 1216) {
    // Plus bezel keys report at raw y~1600: HOME x~100, PREV x~200, NEXT x~300
    // (vendor TOUCH_VK_*, +/-30 tolerance; widened to the gaps between keys).
    if (rawY < 1540 || rawY > 1660 || rawX > 360) { release(); return; }
    if (rawX < 150) {
      cstVirtualButtons = 0;
      if (!touchHomeKeyDown) {
        touchHomeKeyDown = true;
        touchHomeKeyEvent = true;
        touchHomeKeyDownAt = now;
        touchHomeKeyLongFired = false;
      } else if (!touchHomeKeyLongFired && now - touchHomeKeyDownAt >= HOME_KEY_LONG_PRESS_MS) {
        touchHomeKeyLongEvent = true;
        touchHomeKeyLongFired = true;
      }
    } else {
      if (touchHomeKeyDown)
        release();
#if defined(FREEINK_METALIO_PLUS_FRONT_PAGE_KEYS) &&                           \
    FREEINK_METALIO_PLUS_FRONT_PAGE_KEYS
      // Let the application remap the bezel pair independently of the volume
      // keys.
      cstVirtualButtons = (1 << (rawX < 250 ? BTN_LEFT : BTN_RIGHT));
#else
      cstVirtualButtons = (1 << (rawX < 250 ? BTN_UP : BTN_DOWN));
#endif
    }
    return;
  }
  if (touchHomeKeyDown || cstVirtualButtons) release();
  touchPoint = screenPoint();
  if (!touchPoint.valid) {
    release();
    return;
  }
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (BoardConfig::isMetalioEInk4Plus()) {
    // Two-contact snapshot for the shared gesture tracker; IDs are in YH[7:4].
    touchSnapshot.idsStable = true;
    touchSnapshot.count = 1;
    touchSnapshot.points[0] = {static_cast<uint8_t>(data[3] >> 4), touchPoint};
    const uint16_t raw2X = ((data[7] & 0x0F) << 8) | data[8];
    const uint16_t raw2Y = ((data[9] & 0x0F) << 8) | data[10];
    const uint16_t x2 = t.swapXY ? raw2Y : raw2X;
    const uint16_t y2 = t.swapXY ? raw2X : raw2Y;
    if ((data[0] & 0x0F) >= 2 && (data[7] >> 6) != 1 && x2 >= t.rawMinX && x2 <= t.rawMaxX && y2 >= t.rawMinY &&
        y2 <= t.rawMaxY) {
      TouchPoint second = {true, mapTouchAxis(x2, t.rawMinX, t.rawMaxX, t.rawMaxX - t.rawMinX),
                           mapTouchAxis(y2, t.rawMinY, t.rawMaxY, t.rawMaxY - t.rawMinY), now};
      if (t.flipX) second.x = t.rawMaxX - t.rawMinX - second.x;
      if (t.flipY) second.y = t.rawMaxY - t.rawMinY - second.y;
      touchSnapshot.points[1] = {static_cast<uint8_t>(data[9] >> 4), second};
      touchSnapshot.count = 2;
    }
    touchSnapshot.reportedCount = touchSnapshot.count;
    updateMultiTouchGesture(touchSnapshot, now);
    const uint8_t id = touchSnapshot.points[0].id;
    if (!touchPressed) {
      plusContactId = id;
      plusContactConfirmed = false;
    } else if (id == plusContactId) {
      plusContactConfirmed = true;
    } else if (!touchMultiContactSequence) {
      // Do not connect two unrelated single-contact points into a swipe.
      touchSuppressed = true;
    }
  }
#endif
  if (!touchPressed) {
    touchPressed = true;
    touchPressedEvent = true;
    touchDownPoint = touchUpPoint = touchPoint;
    touchMovedBeyondTapSlop = touchMovedBeyondTapReleaseSlop = false;
  } else {
    updateTouchEnd(touchPoint);
  }
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // A multi-contact gesture must not become a primary-contact tap.
  if (touchSnapshot.reportedCount > 1) touchMovedBeyondTapSlop = touchMovedBeyondTapReleaseSlop = true;
#endif
}
#endif  // FREEINK_TOUCH_CST816S

#if FREEINK_TOUCH_FT5X06
void InputManager::pollFt5x06(const unsigned long now) {
  const auto& t = BoardConfig::ACTIVE.touch;
  if (static_cast<int32_t>(now - touchReadAt) < 0) return;
  touchReadAt = now + TOUCH_SAMPLE_DELAY_MS;

  // The controller runs in interrupt-polling mode (G_MODE=0, set in begin),
  // where INT emits low PULSES at the report rate while a contact is held —
  // the line reads HIGH between pulses even with the finger down, so its
  // level must not be treated as a release (that splits one swipe into a
  // phantom tap plus a swipe). Idle fast-path gate only; while a contact is
  // live, the TD_STATUS zero-contact frame below is the release authority.
  const bool irqDown = t.irq < 0 || digitalRead(t.irq) == LOW;
  if (!irqDown && !touchPressed) {
    return;
  }

  // Register 0x02 is TD_STATUS followed by the first point's XH/XL/YH/YL.
  // One contact is enough for the app's tap/swipe/drag gesture model.
  uint8_t data[5] = {};
  if (!ft5x06ReadReg(0x02, data, sizeof(data))) {
    // Transient read failures happen on the shared PY32 bus; survive them.
    // But a controller that has stopped answering (rail glitch) must not
    // leave the contact latched — release once samples go stale.
    constexpr unsigned long STALE_RELEASE_MS = 100;
    if (touchPressed && now - touchPoint.timestamp > STALE_RELEASE_MS) {
      touchPressed = false;
      touchPoint.valid = false;
      touchReleasedEvent = true;
      lastTouchHeldDurationMs = now - touchDownPoint.timestamp;
    }
    return;
  }
  if ((data[0] & 0x0F) == 0) {
    // FT6336 may keep INT low until TD_STATUS has been drained. Treat the
    // controller's zero-contact frame as authoritative; waiting only for the
    // GPIO to rise leaves touchPressed latched and drops every later tap.
    if (touchPressed) {
      touchPressed = false;
      touchPoint.valid = false;
      touchReleasedEvent = true;
      lastTouchHeldDurationMs = now - touchDownPoint.timestamp;
#ifdef TOUCH_PROBE_DEBUG
      touchDebugPrintf("[touch] FT release via TD_STATUS=0 held=%lums\n", lastTouchHeldDurationMs);
#endif
    }
    return;
  }
  const uint16_t rawX = static_cast<uint16_t>((data[1] & 0x0F) << 8) | data[2];
  const uint16_t rawY = static_cast<uint16_t>((data[3] & 0x0F) << 8) | data[4];
  const uint16_t sx = t.swapXY ? rawY : rawX;
  const uint16_t sy = t.swapXY ? rawX : rawY;

  touchPoint.valid = true;
  touchPoint.x = mapTouchAxis(sx, t.rawMinX, t.rawMaxX, t.rawMaxX - t.rawMinX);
  touchPoint.y = mapTouchAxis(sy, t.rawMinY, t.rawMaxY, t.rawMaxY - t.rawMinY);
  if (t.flipX) {
    touchPoint.x = static_cast<uint16_t>((t.rawMaxX - t.rawMinX) - touchPoint.x);
  }
  if (t.flipY) {
    touchPoint.y = static_cast<uint16_t>((t.rawMaxY - t.rawMinY) - touchPoint.y);
  }
  touchPoint.timestamp = now;

  if (!touchPressed) {
    touchPressed = true;
    touchPressedEvent = true;
    touchDownPoint = touchPoint;
    touchUpPoint = touchPoint;
    touchMovedBeyondTapSlop = false;
    touchMovedBeyondTapReleaseSlop = false;
#ifdef TOUCH_PROBE_DEBUG
    touchDebugPrintf("[touch] FT press raw=(%u,%u) panel=(%u,%u)\n", rawX, rawY, touchPoint.x, touchPoint.y);
#endif
  } else {
    touchUpPoint = touchPoint;
    const int dx = static_cast<int>(touchUpPoint.x) - static_cast<int>(touchDownPoint.x);
    const int dy = static_cast<int>(touchUpPoint.y) - static_cast<int>(touchDownPoint.y);
    if (absInt(dx) > TOUCH_TAP_SLOP_PX || absInt(dy) > TOUCH_TAP_SLOP_PX) {
      touchMovedBeyondTapSlop = true;
    }
    if (absInt(dx) > TOUCH_TAP_RELEASE_SLOP_PX || absInt(dy) > TOUCH_TAP_RELEASE_SLOP_PX) {
      touchMovedBeyondTapReleaseSlop = true;
    }
  }
}
#endif  // FREEINK_TOUCH_FT5X06

// --- GSLX680 (EEGO A4) ------------------------------------------------------
// Silead GSLX680: needs its firmware uploaded over I2C at boot before it reports
// anything. Sequence, register values, and coordinate packing were recovered from
// the stock firmware; the firmware blob (gsl/EegoA4GslFirmware.h) is byte-verified.

#if FREEINK_TOUCH_GSLX680
bool InputManager::gslWrite(const uint8_t reg, const uint8_t* data, const uint8_t len) {
  const freeink::I2cBusLock busLock;
  const uint8_t addr = BoardConfig::ACTIVE.touch.i2cAddress;
  Wire.beginTransmission(addr);
  Wire.write(reg);
  if (len) Wire.write(data, len);
  return Wire.endTransmission() == 0;
}

bool InputManager::gslRead(const uint8_t reg, uint8_t* buf, const uint8_t len) {
  const freeink::I2cBusLock busLock;
  const uint8_t addr = BoardConfig::ACTIVE.touch.i2cAddress;
  Wire.beginTransmission(addr);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  const uint8_t got = Wire.requestFrom(addr, len, static_cast<uint8_t>(true));
  if (got != len) {
    while (Wire.available()) Wire.read();
    return false;
  }
  for (uint8_t i = 0; i < len; ++i) buf[i] = Wire.read();
  return true;
}

bool InputManager::gslUploadFirmware() {
#if FREEINK_DEVICE_EEGO_A4
  size_t i = 0;
  while (i < freeink::EEGO_A4_GSL_FIRMWARE_LEN) {
    const freeink::Gslx680FwEntry& e = freeink::EEGO_A4_GSL_FIRMWARE[i];
    if (e.reg == 0xF0) {
      const uint8_t page = static_cast<uint8_t>(e.value & 0xFF);  // page select: one byte
      if (!gslWrite(0xF0, &page, 1)) return false;
      ++i;
      continue;
    }

    uint8_t payload[64];
    const uint8_t firstReg = e.reg;
    uint8_t bytes = 0;
    while (i < freeink::EEGO_A4_GSL_FIRMWARE_LEN && bytes < sizeof(payload)) {
      const auto& word = freeink::EEGO_A4_GSL_FIRMWARE[i];
      if (word.reg == 0xF0 || word.reg != firstReg + bytes) break;
      for (uint8_t shift = 0; shift < 32; shift += 8) payload[bytes++] = static_cast<uint8_t>(word.value >> shift);
      ++i;
    }
    if (!gslWrite(firstReg, payload, bytes)) return false;
  }
  return true;
#else
  return false;
#endif
}

// The upload and the stock settle delays take ~0.85 s, which used to hold up
// every boot and wake before anything reached the panel. The bus and its lock
// come up here; the controller boots in a background task while setup carries
// on, and touch reports nothing until it finishes. Every Wire user on this
// shared bus takes freeink::I2cBusLock per transfer.
void InputManager::beginGslx680() {
#if FREEINK_DEVICE_EEGO_A4
  touchDataEnabled = false;
  const auto& t = BoardConfig::ACTIVE.touch;
  if (t.sda < 0 || t.scl < 0 || t.i2cAddress == 0) return;
  freeink::enableI2cBusLock();
  {
    const freeink::I2cBusLock busLock;
    Wire.begin(t.sda, t.scl, 400000);
    Wire.setTimeOut(10);
  }
  gslInitRunning = true;
  if (xTaskCreatePinnedToCore(&InputManager::gslInitTask, "gsl_init", 4096, this, 1, nullptr, 0) != pdPASS) {
    gslInitBody();  // no task: boot it inline as before
    gslInitRunning = false;
  }
#endif
}

void InputManager::gslInitTask(void* arg) {
  auto* self = static_cast<InputManager*>(arg);
  self->gslInitBody();
  __atomic_store_n(&self->gslInitRunning, false, __ATOMIC_RELEASE);
  vTaskDelete(nullptr);
}

void InputManager::waitForTouchInit() const {
  // Bounded: the full sequence takes under a second.
  for (int waited = 0; waited < 3000 && __atomic_load_n(&gslInitRunning, __ATOMIC_ACQUIRE); waited += 5) delay(5);
}

void InputManager::gslInitBody() {
#if FREEINK_DEVICE_EEGO_A4
  const auto& t = BoardConfig::ACTIVE.touch;

  // The GSLX680 has no reset self-timing: pulse RST low then high before I2C.
  if (t.reset >= 0) {
    gpio_hold_dis(static_cast<gpio_num_t>(t.reset));
    pinMode(t.reset, OUTPUT);
    digitalWrite(t.reset, LOW);
    delay(20);
    digitalWrite(t.reset, HIGH);
    delay(50);
  }


  const uint8_t z4[4] = {0, 0, 0, 0};
  auto wr1 = [&](uint8_t reg, uint8_t v) { gslWrite(reg, &v, 1); };
  auto resetBlock = [&]() {  // FUN_42046c08
    wr1(0xE0, 0x88);
    delay(20);
    wr1(0x80, 0x03);
    delay(5);
    wr1(0xE4, 0x04);
    delay(5);
    wr1(0xE0, 0x00);
    delay(20);
  };
  auto clearRegs = [&]() {  // FUN_42046c74
    wr1(0xE0, 0x88);
    delay(20);
    wr1(0xE4, 0x04);
    delay(10);
    gslWrite(0xBC, z4, 4);
    delay(10);
  };
  auto startup = [&]() {  // FUN_42046c58
    wr1(0xE0, 0x00);
    delay(10);
  };

  // Presence probe (FUN_42046e18): the chip must ACK before we spend time uploading.
  uint8_t probe = 0;
  gslRead(0xF0, &probe, 1);
  delay(2);
  wr1(0xF0, 0x12);
  delay(2);
  const bool present = gslRead(0xF0, &probe, 1);
  if (!present) {
    LOG_ERR("INPUT", "GSLX680 presence probe failed");
    return;
  }

  resetBlock();
  clearRegs();
  clearRegs();
  resetBlock();
  clearRegs();
  if (!gslUploadFirmware()) {
    LOG_ERR("INPUT", "GSLX680 firmware upload failed");
    return;
  }
  startup();
  clearRegs();
  startup();

  // Verify the firmware took: reg 0xB0 reads back 0x5A5A5A5A ("ZZZZ").
  delay(30);
  uint8_t chk[4] = {0, 0, 0, 0};
  bool loaded = gslRead(0xB0, chk, 4) && chk[0] == 0x5A && chk[1] == 0x5A && chk[2] == 0x5A && chk[3] == 0x5A;
  if (!loaded) {  // one recovery pass, as the stock init does
    clearRegs();
    startup();
    loaded = gslRead(0xB0, chk, 4) && chk[0] == 0x5A && chk[1] == 0x5A && chk[2] == 0x5A && chk[3] == 0x5A;
  }
  __atomic_store_n(&touchDataEnabled, loaded, __ATOMIC_RELEASE);
  if (!loaded) LOG_ERR("INPUT", "GSLX680 firmware status check failed");
#ifdef TOUCH_PROBE_DEBUG
  touchDebugPrintf("[touch] GSLX680 probe present=%d loaded=%d chk=%02X%02X%02X%02X\n", present, loaded, chk[0], chk[1],
                   chk[2], chk[3]);
#endif
#endif
}

// EEGO A4 touch mapping: the digitizer is portrait (raw ~0..920 x 0..680) and
// maps linearly onto the 552x768 portrait screen. The profile's raw range then
// trims and rescales the result (fitted from hardware taps on known targets).
void InputManager::gslCalibrate(const uint16_t rawX, const uint16_t rawY, int16_t& screenX, int16_t& screenY) {
  const uint32_t limitedX = rawX > 920 ? 920 : rawX;
  const uint32_t limitedY = rawY > 680 ? 680 : rawY;
  screenX = static_cast<int16_t>(limitedY * 551 / 680);
  screenY = static_cast<int16_t>((920 - limitedX) * 767 / 920);
}

void InputManager::pollGslx680(const unsigned long now) {
  if (static_cast<int32_t>(now - touchReadAt) < 0) return;
  touchReadAt = now + TOUCH_SAMPLE_DELAY_MS;

  // Data register 0x80: byte 0 = finger count, then 4 bytes per finger.
  uint8_t frame[24] = {};
  if (!gslRead(0x80, frame, sizeof(frame))) return;  // survive transient bus errors

  auto finishHomeKey = [&]() {
    if (!touchHomeKeyDown) return;
    lastTouchHeldDurationMs = now - touchHomeKeyDownAt;
    if (!touchHomeKeyLongFired) touchHomeKeyTapEvent = true;
    touchHomeKeyDown = false;
    touchHomeKeyLongFired = false;
  };

  const uint8_t count = frame[0] > 5 ? 5 : frame[0];
  if (count == 0) {
    finishHomeKey();
    if (touchPressed) {
      touchPressed = false;
      touchPoint.valid = false;
      touchReleasedEvent = true;
      lastTouchHeldDurationMs = now - touchDownPoint.timestamp;
    }
    // Multi-touch release mirrors the GT911 contract: the authoritative
    // zero-contact frame clears the snapshot and ends any gesture; a failed
    // read above keeps the last complete frame instead.
    touchSnapshot.count = 0;
    touchSnapshot.reportedCount = 0;
    touchSnapshot.idsStable = false;  // coordinate-only records (see below)
    updateMultiTouchGesture(touchSnapshot, now);
    return;
  }

  // Classify every contact the way the stock firmware classifies its single
  // contact (the words' top nibble is the contact's track id, so only the
  // 12-bit coordinates count):
  //  - (0x3a0, 0x20) is the capacitive home key, ignored while a screen touch
  //    is in progress;
  //  - any other sample at X >= 920 is past the glass and dropped;
  //  - an all-zero record is an absent contact: the fixed 24-byte read pads a
  //    controller reporting fewer contacts;
  //  - an on-glass touch cancels a pending key press without firing it.
  const auto& t = BoardConfig::ACTIVE.touch;
  bool anyKey = false;
  bool anyOnGlass = false;
  for (uint8_t i = 0; i < count; ++i) {
    const uint16_t x = (static_cast<uint16_t>(frame[7 + 4 * i]) << 8 | frame[6 + 4 * i]) & 0x0fff;
    const uint16_t y = (static_cast<uint16_t>(frame[5 + 4 * i]) << 8 | frame[4 + 4 * i]) & 0x0fff;
    if (x == 0x03a0 && y == 0x0020) anyKey = true;
  }
  uint8_t stored = 0;
  uint8_t survived = 0;  // on-glass contacts past the storage cap still count
  for (uint8_t i = 0; i < count; ++i) {
    const uint16_t rawYWord = static_cast<uint16_t>(frame[5 + 4 * i]) << 8 | frame[4 + 4 * i];
    const uint16_t rawXWord = static_cast<uint16_t>(frame[7 + 4 * i]) << 8 | frame[6 + 4 * i];
    const uint16_t sampleX = rawXWord & 0x0fff;
    const uint16_t sampleY = rawYWord & 0x0fff;
    if (sampleX == 0x03a0 && sampleY == 0x0020) {
      anyKey = true;
      continue;
    }
    if (sampleX >= 920) continue;
    if (sampleX == 0 && sampleY == 0) continue;
    // A Home-pad report can carry a low-X phantom contact. Filter it only
    // alongside the key sentinel: ordinary bottom-edge glass samples also
    // have X < 64 (for example X=51 near the bottom of the screen).
    if (anyKey && sampleX < 64) continue;
    ++survived;
    if (stored < MAX_TOUCH_CONTACTS) {
      // Portrait screen pixels, then into the panel-native frame (x =
      // portrait y, y = 551 - portrait x). The profile's raw range trims
      // and rescales the result onto the drawn image.
      int16_t screenX = 0;
      int16_t screenY = 0;
      gslCalibrate(sampleX, sampleY, screenX, screenY);
      TouchPoint& point = touchSnapshot.points[stored].point;
      point.valid = true;
      point.x = mapTouchAxis(static_cast<uint16_t>(screenY), t.rawMinX, t.rawMaxX, t.rawMaxX - t.rawMinX);
      point.y = mapTouchAxis(static_cast<uint16_t>(551 - screenX), t.rawMinY, t.rawMaxY, t.rawMaxY - t.rawMinY);
      point.timestamp = now;
      // Hardware-validated on the A4 LITE (2026-10-29): the record top nibble
      // is always 0 on real glass — records are coordinate-only (no track
      // ids). Ids are frame-local record slots; consumers must not retain
      // them across frames (idsStable = false), mirroring GT911's
      // coordinate-only contract.
      touchSnapshot.points[stored].id = stored;
      ++stored;
    }
    anyOnGlass = true;
  }

  if (anyOnGlass) {
    touchHomeKeyDown = false;
    touchHomeKeyLongFired = false;
  } else if (anyKey && !touchPressed) {
    if (!touchHomeKeyDown) {
      touchHomeKeyEvent = true;
      touchHomeKeyDown = true;
      touchHomeKeyLongFired = false;
      touchHomeKeyDownAt = now;
    } else if (!touchHomeKeyLongFired && now - touchHomeKeyDownAt >= HOME_KEY_LONG_PRESS_MS) {
      touchHomeKeyLongEvent = true;
      touchHomeKeyLongFired = true;
    }
    return;  // key-only frame: touch and snapshot state stay as they are
  } else {
    return;  // only dropped contacts: keep the last complete frame
  }

  // On-glass contacts: publish the snapshot, run the gesture state machine,
  // and keep the single-touch API on the first contact — mirroring the GT911
  // path, including that a multi-contact gesture must not become a
  // primary-contact tap. reportedCount is the frame's surviving on-glass
  // contact count (the raw controller count also carries key, past-glass and
  // padding records), so dropped records neither block the gesture state
  // machine nor suppress the single-touch tap; contacts past the storage cap
  // still count, keeping truncation detectable.
  touchSnapshot.reportedCount = survived;
  touchSnapshot.idsStable = false;  // A4 records are coordinate-only (no track ids)
  touchSnapshot.count = stored;
  updateMultiTouchGesture(touchSnapshot, now);

  touchPoint = touchSnapshot.points[0].point;
  if (!touchPressed) {
    touchPressed = true;
    touchPressedEvent = true;
    touchDownPoint = touchPoint;
    touchUpPoint = touchPoint;
    touchMovedBeyondTapSlop = false;
    touchMovedBeyondTapReleaseSlop = false;
  } else {
    touchUpPoint = touchPoint;
    const int dx = static_cast<int>(touchUpPoint.x) - static_cast<int>(touchDownPoint.x);
    const int dy = static_cast<int>(touchUpPoint.y) - static_cast<int>(touchDownPoint.y);
    if (absInt(dx) > TOUCH_TAP_SLOP_PX || absInt(dy) > TOUCH_TAP_SLOP_PX) touchMovedBeyondTapSlop = true;
    if (absInt(dx) > TOUCH_TAP_RELEASE_SLOP_PX || absInt(dy) > TOUCH_TAP_RELEASE_SLOP_PX)
      touchMovedBeyondTapReleaseSlop = true;
  }
  if (touchSnapshot.reportedCount > 1) {
    touchMovedBeyondTapSlop = true;
    touchMovedBeyondTapReleaseSlop = true;
  }
}
#endif  // FREEINK_TOUCH_GSLX680

// --- Onyx Picco: Parade/Cypress TMA525C (PIP protocol) -----------------------
// Recovered from the stock firmware (build 2912, "TMA525C" driver). Every read is
// a 2-byte little-endian length followed by a re-read of the whole report from its
// start; a zero length means nothing pending. Touch reports (report ID 0x01)
// carry the record count in byte 5 bits 0-4 and 10-byte records from byte 7:
// rec[1] bits 0-4 = touch ID, bits 5-6 = event (3 = lift-off), rec[2..3] = X,
// rec[4..5] = Y (LE). Stock inverts both against the native 480x800 portrait
// digitizer (x = 480 - X, y = 800 - Y).
#if FREEINK_TOUCH_TMA525C
namespace {
constexpr uint16_t PICCO_TOUCH_W = 480;
constexpr uint16_t PICCO_TOUCH_H = 800;
constexpr uint8_t PICCO_REPORT_TOUCH = 0x01;
constexpr uint8_t PICCO_MODE_APP = 0xF7;
constexpr uint8_t PICCO_MODE_BOOTLOADER = 0xFF;
constexpr unsigned long PICCO_TOUCH_STALE_MS = 3000;
// Stock (build 3882, FUN_42014398) drains up to 16 queued reports per INT and
// confirms a lift with two more reads 1 ms apart.
constexpr uint8_t PICCO_DRAIN_REPORTS = 16;
constexpr uint8_t PICCO_LIFT_CONFIRM_READS = 2;
#if FREEINK_DEVICE_PICCO
// The TMA525C's default initial movement threshold (PIP parameter 0x0A)
// suppresses position updates until the finger moves 30 px from touch-down.
// Lower it to 1 px to capture settling samples, while retaining the original
// 30 px threshold in software for gesture tracking and refinement cancellation.
constexpr int PICCO_INITIAL_DISTANCE = 30;
constexpr int PICCO_REFINED_DISTANCE = 1;

// Recorded Picco taps showed early settling and later drift during lift-off.
// Use the latest live sample within 200 controller ticks without delaying release.
constexpr uint16_t PICCO_TAP_TICKS = 200;
#endif
// Stock's two-contact ghost filter: a pair on one row (|dy| < 30, |dx| > 150)
// with one contact within 32 px of an edge is a single touch at the inner one.
constexpr int PICCO_GHOST_ROW_PX = 30;
constexpr int PICCO_GHOST_SPAN_PX = 150;
constexpr int PICCO_GHOST_EDGE_PX = 32;

// One PIP report into buf (at most cap bytes); returns its length, 0 if none.
uint16_t piccoReadReport(uint8_t addr, uint8_t* buf, uint16_t cap) {
  if (Wire.requestFrom(addr, static_cast<uint8_t>(2), static_cast<uint8_t>(true)) != 2) return 0;
  const uint8_t low = Wire.read();
  const uint16_t len = low | (static_cast<uint16_t>(Wire.read()) << 8);
  if (len < 2) return 0;
  if (len > cap) {
    // Read (and drop) what fits: a report left unread keeps INT asserted and
    // every later poll would stall on it. Stock reads up to 0x108 bytes.
    const uint8_t got = Wire.requestFrom(addr, static_cast<uint8_t>(cap), static_cast<uint8_t>(true));
    for (uint8_t i = 0; i < got; ++i) Wire.read();
    return 0;
  }
  const uint8_t got = Wire.requestFrom(addr, static_cast<uint8_t>(len), static_cast<uint8_t>(true));
  for (uint8_t i = 0; i < got; ++i) buf[i] = Wire.read();
  return got == len ? len : 0;
}

bool piccoWaitInt(int8_t irq, unsigned long timeoutMs) {
  const unsigned long start = millis();
  while (irq >= 0 && digitalRead(irq) != LOW) {
    if (millis() - start > timeoutMs) return false;
    delay(1);
  }
  return true;
}

// CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF): the PIP bootloader packet CRC.
uint16_t piccoCrc(const uint8_t* p, size_t n) {
  uint16_t crc = 0xFFFF;
  while (n--) {
    crc ^= static_cast<uint16_t>(*p++) << 8;
    for (uint8_t b = 0; b < 8; ++b) crc = (crc & 0x8000) ? (crc << 1) ^ 0x1021 : crc << 1;
  }
  return crc;
}
#if FREEINK_DEVICE_PICCO
// Startup only: PIP GET_PARAM or SET_PARAM for the volatile initial movement distance (0x0A).
int piccoInitialDistance(bool write) {
  const auto& t = BoardConfig::ACTIVE.touch;
  const uint8_t cmd = write ? 0x06 : 0x05;
  const uint8_t packet[] = {4, 0, static_cast<uint8_t>(write ? 8 : 6), 0, 0x2F, 0, cmd, 0x0A, 1, PICCO_REFINED_DISTANCE};
  Wire.beginTransmission(t.i2cAddress);
  Wire.write(packet, write ? sizeof(packet) : sizeof(packet) - 2);
  if (Wire.endTransmission() != 0) return -1;
  uint8_t reply[128];
  const auto start = millis();
  for (int i = 0; i < PICCO_DRAIN_REPORTS; ++i) {
    const auto elapsed = millis() - start;
    if (elapsed >= 100 || !piccoWaitInt(t.irq, 100 - elapsed)) break;
    const auto len = piccoReadReport(t.i2cAddress, reply, sizeof(reply));
    if (len < 5 || reply[2] != 0x1F || (reply[4] & 0x7F) != cmd) continue;
    if (len != (write ? 7 : 8) || reply[0] != len || reply[1] || reply[5] != 0x0A || reply[6] != 1) break;
    return write ? PICCO_REFINED_DISTANCE : reply[7];
  }
  return -1;
}
#endif
}  // namespace

void InputManager::beginTma525c() {
  piccoUseFt6336 = false;
  const auto caps = probeTma525c();
  touchDataEnabled = (caps & TMA525C_PRESENT) != 0;
#if FREEINK_DEVICE_PICCO
  piccoTap = {};
  piccoRefining = false;
  if (!touchDataEnabled) {
#if FREEINK_TOUCH_FT5X06
    // Newer retail BOOX Picco units ship a FocalTech FT6336U at I2C 0x2E on the
    // same shared bus/RST/INT pins. By the time probeTma525c() finishes its 3
    // attempts, >300 ms have elapsed since the GPIO10 reset so FT6336U is ready.
    piccoUseFt6336 = true;
    uint8_t ftId[6] = {};
    bool ftOk = false;
    for (int attempt = 0; attempt < 6 && !ftOk; ++attempt) {
      if (attempt) delay(50);
      const bool wrMode = ft5x06WriteReg(0x00, 0x00);
      const bool rdId = wrMode && ft5x06ReadReg(0xA3, ftId, sizeof(ftId));
      const bool wrIrq = rdId && ft5x06WriteReg(0xA4, 0x00);
      ftOk = wrMode && rdId && wrIrq;
    }
    if (ftOk) {
      touchDataEnabled = true;
      LOG_INF("INPUT", "Picco FT6336U touch initialized at 0x2E (id=0x%02X fw=0x%02X)", ftId[0], ftId[3]);
      return;
    }
    piccoUseFt6336 = false;
#endif
  }
  if (!(caps & TMA525C_TAP_REFINEMENT) || piccoInitialDistance(false /*READ*/) != PICCO_INITIAL_DISTANCE) return;
  piccoRefining = piccoInitialDistance(true /*WRITE*/) == PICCO_REFINED_DISTANCE &&
                  piccoInitialDistance(false /*READ*/) == PICCO_REFINED_DISTANCE;
  if (!piccoRefining) {
    // A lost acknowledgment can still mean the write took effect.
    LOG_ERR("INPUT", "Picco movement threshold unconfirmed; resetting to defaults");
    touchDataEnabled = (probeTma525c() & TMA525C_PRESENT) != 0;
  }
#endif
}

InputManager::Tma525cCaps InputManager::probeTma525c() {
  piccoMaxContacts = 1;
  const auto& t = BoardConfig::ACTIVE.touch;
  if (t.sda < 0 || t.scl < 0 || t.i2cAddress == 0) return TMA525C_NONE;

#if FREEINK_DEVICE_PICCO
  // Release any RTC-domain pulldowns set by sleepTouch() before driving RST/INT.
  for (const int8_t pin : {t.reset, t.irq, int8_t(12)}) {
    if (pin >= 0) rtc_gpio_deinit(static_cast<gpio_num_t>(pin));
  }
#endif
  if (t.irq >= 0) pinMode(t.irq, INPUT_PULLUP);  // active-low data-ready

  Wire.begin(t.sda, t.scl, 400000);
  Wire.setTimeOut(10);

  // Stock reset: HIGH, 1 ms, LOW 10 ms, HIGH, then 50 ms.
  if (t.reset >= 0) {
    pinMode(t.reset, OUTPUT);
    digitalWrite(t.reset, HIGH);
    delay(1);
    digitalWrite(t.reset, LOW);
    delay(10);
    digitalWrite(t.reset, HIGH);
    delay(50);
  }

  uint8_t buf[128];
  // Drain the reset sentinel / anything queued (stock: up to 4 reads while INT is low).
  for (int i = 0; i < 4 && t.irq >= 0 && digitalRead(t.irq) == LOW; ++i) {
    delay(100);
    piccoReadReport(t.i2cAddress, buf, sizeof(buf));
  }

  // HID descriptor read (register 0x0001): byte 2 of the reply is the mode.
  uint8_t mode = 0;
  for (int attempt = 0; attempt < 3 && mode == 0; ++attempt) {
    Wire.beginTransmission(t.i2cAddress);
    Wire.write(0x01);
    Wire.write(0x00);
    if (Wire.endTransmission() != 0) {
      delay(120);
      continue;
    }
    if (piccoWaitInt(t.irq, 500) && piccoReadReport(t.i2cAddress, buf, sizeof(buf)) >= 3) mode = buf[2];
  }

  if (mode == PICCO_MODE_BOOTLOADER) {
    // Launch the application: output register 0x0004, report 0x40, then the
    // bootloader packet SOP(01) cmd(3B) len(0000) crc(LE) EOP(17).
    uint8_t pkt[] = {0x04, 0x00, 0x0B, 0x00, 0x40, 0x00, 0x01, 0x3B, 0x00, 0x00, 0x00, 0x00, 0x17};
    const uint16_t crc = piccoCrc(&pkt[6], 4);
    pkt[10] = crc & 0xFF;
    pkt[11] = crc >> 8;
    Wire.beginTransmission(t.i2cAddress);
    Wire.write(pkt, sizeof(pkt));
    Wire.endTransmission();
    if (piccoWaitInt(t.irq, 500)) piccoReadReport(t.i2cAddress, buf, sizeof(buf));
    mode = PICCO_MODE_APP;  // stock proceeds once the launch is acknowledged
  }
  auto caps = TMA525C_NONE;
  if (mode == PICCO_MODE_APP) {
    caps = TMA525C_PRESENT;
    // Explicitly leave HID sleep mode even when the controller already runs its app.
    // Reuse the report buffer: touch/command reports may precede the power reply.
    static constexpr uint8_t wakeCommand[] = {0x05, 0x00, 0x00, 0x08};
    Wire.beginTransmission(t.i2cAddress);
    Wire.write(wakeCommand, sizeof(wakeCommand));
    const auto wakeStatus = Wire.endTransmission();
    bool wakeAcknowledged = false;
    const unsigned long wakeStartedAt = millis();
    while (wakeStatus == 0 && millis() - wakeStartedAt < 500) {
      const unsigned long elapsed = millis() - wakeStartedAt;
      if (elapsed >= 500 || !piccoWaitInt(t.irq, 500 - elapsed)) break;
      const uint16_t len = piccoReadReport(t.i2cAddress, buf, sizeof(buf));
      if (len >= 5 && buf[2] == 0xF0 && (buf[3] & 0x03) == 0 && (buf[4] & 0x0F) == 0x08) {
        wakeAcknowledged = true;
        break;
      }
      delay(1);  // A stuck-low IRQ must not spin while waiting for the reply.
    }
    if (wakeStatus != 0)
      LOG_ERR("INPUT", "Picco touch power-on write failed: %u", wakeStatus);
    else if (!wakeAcknowledged)
      LOG_ERR("INPUT", "Picco touch power-on acknowledgment missing; continuing touch probe");
    else
      LOG_INF("INPUT", "Picco touch power-on acknowledged");

    // PIP GET_SYSINFO (as documented by Linux cyttsp5): sensing data starts at
    // byte 33; byte 50 is max_num_of_tch_per_refresh_cycle. Query the panel's
    // configuration rather than assuming the controller family's finger limit.
    static constexpr uint8_t sysinfo[] = {0x04, 0x00, 0x05, 0x00, 0x2F, 0x00, 0x02};
    bool capabilityConfirmed = false;
    Wire.beginTransmission(t.i2cAddress);
    Wire.write(sysinfo, sizeof(sysinfo));
    if (Wire.endTransmission() == 0) {
      const unsigned long startedAt = millis();
      for (uint8_t attempt = 0; attempt < 8; ++attempt) {
        const unsigned long elapsed = millis() - startedAt;
        if (elapsed >= 500 || !piccoWaitInt(t.irq, 500 - elapsed)) break;
        const uint16_t len = piccoReadReport(t.i2cAddress, buf, sizeof(buf));
        if (len >= 51 && buf[2] == 0x1F && (buf[4] & 0x7F) == 0x02 && buf[50] > 0 && buf[50] <= 31) {
          piccoMaxContacts = buf[50];
          // Firmware 1.10, silicon 0B21, 9x15 electrodes, 480x800, two contacts.
          if (wakeAcknowledged && (buf[0] | (buf[1] << 8)) == len && buf[9] == 1 && buf[10] == 10 &&
              buf[21] == 0x21 && buf[22] == 0x0B && buf[33] == 9 && buf[34] == 15 &&
              (buf[39] | (buf[40] << 8)) == PICCO_TOUCH_W && (buf[41] | (buf[42] << 8)) == PICCO_TOUCH_H &&
              piccoMaxContacts == 2) {
            caps = static_cast<Tma525cCaps>(caps | TMA525C_TAP_REFINEMENT);
          }
          capabilityConfirmed = true;
          break;
        }
      }
    }
    if (!capabilityConfirmed)
      LOG_ERR("INPUT", "Picco multi-touch capability query failed; keeping single touch");
    else
      LOG_INF("INPUT", "Picco touch reports up to %u contacts", piccoMaxContacts);
  }
#ifdef TOUCH_PROBE_DEBUG
  touchDebugPrintf("[touch] Picco TMA525C mode=0x%02X caps=0x%02X\r\n", mode, caps);
#endif
  return caps;
}

bool InputManager::pollTma525c(const unsigned long now) {
  if (!touchDataEnabled) return false;
#if FREEINK_DEVICE_PICCO && FREEINK_TOUCH_FT5X06
  if (piccoUseFt6336) {
    pollFt5x06(now);
    return false;
  }
#endif
  const auto& t = BoardConfig::ACTIVE.touch;

  // INT low = report pending. Release comes from the lift-off record; the
  // controller can go quiet while a finger rests still, so the hold-over is only
  // a long safety net for a missed lift-off (it must outlast a long press).
  if (t.irq >= 0 && digitalRead(t.irq) != LOW) {
    if (touchPressed && static_cast<int32_t>(now - touchReleaseAt) >= 0) {
#if FREEINK_DEVICE_PICCO
      piccoTap.valid = false;
#endif
      cancelMultiTouchGesture();
      touchSnapshot = {};
      touchSnapshot.idsStable = true;
      touchReleasedEvent = true;
      lastTouchHeldDurationMs = now - touchDownPoint.timestamp;
      touchUpPoint = touchPoint;
      touchPressed = false;
      touchPoint.valid = false;
    }
    return false;
  }

  // Only a pending lift may extend the drain budget. Even in the last slot,
  // allow two 1 ms waits and a final IRQ check for a returning contact.
  constexpr uint8_t maxPolls = PICCO_DRAIN_REPORTS + PICCO_LIFT_CONFIRM_READS + 1;
  bool lifted = false;
  bool sawContact = false;
  uint8_t confirmReads = 0;
  uint8_t n = 0;
  for (; n < maxPolls; ++n) {
    if (n >= PICCO_DRAIN_REPORTS && !lifted) break;
    if (n > 0 && (t.irq < 0 || digitalRead(t.irq) != LOW)) {
      if (!lifted || confirmReads >= PICCO_LIFT_CONFIRM_READS) break;
      delay(1);
      ++confirmReads;
      continue;
    }
    const auto report = readTma525cReport(now);
    if (report == Tma525cReport::None) continue;  // not a touch report; the cap bounds a stuck INT
    if (report == Tma525cReport::Contacts) {
      sawContact = true;
      lifted = false;
    } else if (!lifted) {
      lifted = true;
      confirmReads = 0;
    }
  }
  if (lifted) releaseTma525c(now);
  // A queued lift can turn a short tap into a long press after a slow poll.
  // Require actual contact data so a stuck-low INT alone cannot defer it.
  return n >= PICCO_DRAIN_REPORTS && sawContact && t.irq >= 0 && digitalRead(t.irq) == LOW;
}

InputManager::Tma525cReport InputManager::readTma525cReport(const unsigned long now) {
  const auto& t = BoardConfig::ACTIVE.touch;
  uint8_t buf[128];
  const uint16_t len = piccoReadReport(t.i2cAddress, buf, sizeof(buf));
  if (len < 7 || buf[2] != PICCO_REPORT_TOUCH) return Tma525cReport::None;
  const uint8_t count = buf[5] & 0x1F;
  constexpr uint8_t headerBytes = 7;
  constexpr uint8_t recordBytes = 10;
  if (count > MAX_TOUCH_CONTACTS || len < headerBytes + count * recordBytes) {
    // Never reinterpret a truncated/malformed multi-contact frame as one finger
    // or a release: either could turn an incomplete gesture into a UI action.
    blockMultiTouchGesture();
    touchSnapshot = {};
    touchSnapshot.idsStable = true;
    touchSnapshot.reportedCount = count;
    LOG_ERR("INPUT", "Invalid Picco touch report: contacts=%u bytes=%u", count, len);
    return Tma525cReport::None;
  }

  // Bounded alongside the existing 128-byte report buffer; no heap allocation.
  TouchSnapshot next{};
  next.idsStable = true;
  uint16_t stockX[MAX_TOUCH_CONTACTS] = {};
  uint16_t stockY[MAX_TOUCH_CONTACTS] = {};
  for (uint8_t i = 0; i < count; ++i) {
    const uint8_t* rec = &buf[headerBytes + i * recordBytes];
    if (((rec[1] >> 5) & 0x03) == 3) continue;  // explicit lift-off record
    const uint8_t id = rec[1] & 0x1F;
    const uint16_t x = static_cast<uint16_t>(rec[2]) | (static_cast<uint16_t>(rec[3]) << 8);
    const uint16_t y = static_cast<uint16_t>(rec[4]) | (static_cast<uint16_t>(rec[5]) << 8);
    bool duplicate = false;
    for (uint8_t j = 0; j < next.count; ++j) duplicate |= next.points[j].id == id;
    if (x > PICCO_TOUCH_W || y > PICCO_TOUCH_H || duplicate) {
      blockMultiTouchGesture();
      touchSnapshot = {};
      touchSnapshot.idsStable = true;
      touchSnapshot.reportedCount = count;
      LOG_ERR("INPUT", "Invalid Picco contact: id=%u x=%u y=%u", id, x, y);
      return Tma525cReport::None;
    }
    const uint16_t px = PICCO_TOUCH_W - x;  // stock orientation
    const uint16_t py = PICCO_TOUCH_H - y;
    stockX[next.count] = px;
    stockY[next.count] = py;
    const uint16_t sx = t.swapXY ? py : px;
    const uint16_t sy = t.swapXY ? px : py;
    auto& contact = next.points[next.count++];
    contact.id = id;
    contact.point.valid = true;
    contact.point.x = mapTouchAxis(sx, t.rawMinX, t.rawMaxX, t.rawMaxX - t.rawMinX);
    contact.point.y = mapTouchAxis(sy, t.rawMinY, t.rawMaxY, t.rawMaxY - t.rawMinY);
    if (t.flipX) contact.point.x = static_cast<uint16_t>((t.rawMaxX - t.rawMinX) - contact.point.x);
    if (t.flipY) contact.point.y = static_cast<uint16_t>((t.rawMaxY - t.rawMinY) - contact.point.y);
    contact.point.timestamp = now;
  }
  const uint8_t liveCount = next.count;
  if (liveCount == 2) {
    const auto atEdge = [](uint16_t x) { return x < PICCO_GHOST_EDGE_PX || x > PICCO_TOUCH_W - PICCO_GHOST_EDGE_PX; };
    const int dx = absInt(static_cast<int>(stockX[0]) - static_cast<int>(stockX[1]));
    const int dy = absInt(static_cast<int>(stockY[0]) - static_cast<int>(stockY[1]));
    if (dy < PICCO_GHOST_ROW_PX && dx > PICCO_GHOST_SPAN_PX && atEdge(stockX[0]) != atEdge(stockX[1])) {
      if (atEdge(stockX[0])) next.points[0] = next.points[1];
      next.count = 1;
    }
  }
  next.reportedCount = next.count;
  // No live contact: the caller confirms the lift before releasing.
  if (next.count == 0 && touchPressed) return Tma525cReport::Lifted;
#if FREEINK_DEVICE_PICCO
  if (piccoRefining && next.count) {
    // Trust the ghost filter, but exclude frames that also contained a lift.
    const bool singleContact = next.count == 1 && liveCount == count;
    const auto& point = next.points[0].point;
    const uint16_t tick = buf[3] | (buf[4] << 8);
    if (!touchPressed) {
      piccoDownTick = tick;
      piccoTap = point;
      piccoTap.valid = singleContact;
    } else if (piccoTap.valid) {
      const int dx = int(point.x) - touchDownPoint.x;
      const int dy = int(point.y) - touchDownPoint.y;
      // Once outside the stock dead zone, route this and all later samples normally.
      piccoTap.valid = singleContact && touchSnapshot.count == 1 && next.points[0].id == touchSnapshot.points[0].id &&
                       dx * dx + dy * dy < PICCO_INITIAL_DISTANCE * PICCO_INITIAL_DISTANCE;
      if (piccoTap.valid) {
        // Reports can arrive in batches. Use controller time for the tap window,
        // and keep these extra samples out of hold, drag and swipe recognition.
        // The uint16_t cast handles a tap across zero. Use host time to
        // prevent a full 16-bit clock cycle from reopening the window on a hold.
        const uint16_t elapsedTicks = static_cast<uint16_t>(tick - piccoDownTick);
        if (now - touchDownPoint.timestamp <= UINT16_MAX && elapsedTicks <= PICCO_TAP_TICKS) {
          piccoTap = point;
        }
        touchReleaseAt = now + PICCO_TOUCH_STALE_MS;
        return Tma525cReport::Contacts;
      }
    }
  }
#endif
  // A lift and another finger's down can share a report with only one live
  // contact. Do not let that new ID inherit the old finger's tap/swipe origin.
  if (touchPressed && touchSnapshot.count == 1 && next.count == 1 && touchSnapshot.points[0].id != next.points[0].id) {
    blockMultiTouchGesture();
  }
  touchSnapshot = next;
  if (piccoMaxContacts >= 2)
    updateMultiTouchGesture(touchSnapshot, now);
  else if (next.count > 1)
    blockMultiTouchGesture();

  if (next.count == 0) {
    touchPressed = false;
    touchPoint.valid = false;
    return Tma525cReport::Contacts;
  }

  touchPoint = next.points[0].point;
  if (!touchPressed) {
    touchPressedEvent = true;
    touchDownPoint = touchPoint;
    touchMovedBeyondTapSlop = false;
    touchMovedBeyondTapReleaseSlop = false;
  }
  touchUpPoint = touchPoint;
  const int dx = static_cast<int>(touchUpPoint.x) - static_cast<int>(touchDownPoint.x);
  const int dy = static_cast<int>(touchUpPoint.y) - static_cast<int>(touchDownPoint.y);
  if (absInt(dx) > TOUCH_TAP_SLOP_PX || absInt(dy) > TOUCH_TAP_SLOP_PX) touchMovedBeyondTapSlop = true;
  if (absInt(dx) > TOUCH_TAP_RELEASE_SLOP_PX || absInt(dy) > TOUCH_TAP_RELEASE_SLOP_PX)
    touchMovedBeyondTapReleaseSlop = true;
  if (next.count > 1) {
    touchMovedBeyondTapSlop = true;
    touchMovedBeyondTapReleaseSlop = true;
  }
  touchPressed = true;
  touchReleaseAt = now + PICCO_TOUCH_STALE_MS;
  return Tma525cReport::Contacts;
}

// Confirmed lift: the all-up snapshot reaches the gesture recognizer and the
// single-touch release fires.
void InputManager::releaseTma525c(const unsigned long now) {
  touchSnapshot = {};
  touchSnapshot.idsStable = true;
  if (piccoMaxContacts >= 2) updateMultiTouchGesture(touchSnapshot, now);
  if (touchPressed) {
    touchReleasedEvent = true;
    lastTouchHeldDurationMs = now - touchDownPoint.timestamp;
    touchUpPoint = touchPoint;
  }
  touchPressed = false;
  touchPoint.valid = false;
}
#endif  // FREEINK_TOUCH_TMA525C

// --- GT911 (LilyGo) ---------------------------------------------------------

#if FREEINK_TOUCH_GT911
void InputManager::beginGt911() {
  const auto& t = BoardConfig::ACTIVE.touch;

  // Power the touch rail first (boards that gate it, e.g. Sticky's TOUCH_EN on
  // GPIO42). Active-high + settle, before the reset dance and I2C probe;
  // without this the GT911 never ACKs and touch is reported absent. No-op when
  // unassigned. gpio_hold_dis first: the sleep path holds this pin LOW and the
  // hold survives the deep-sleep wake reset; the HIGH write is a no-op until it
  // is released.
  if (t.powerEnable >= 0) {
    gpio_hold_dis(static_cast<gpio_num_t>(t.powerEnable));
    pinMode(t.powerEnable, OUTPUT);
    // ON level: HIGH for active-high enables (Sticky), LOW for active-low (X4
    // Pro GPIO2).
    digitalWrite(t.powerEnable, t.powerEnableActiveHigh ? HIGH : LOW);
    delay(50);
  }

  if (t.sda >= 0 && t.scl >= 0) {
    const freeink::I2cBusLock busLock;
    Wire.begin(t.sda, t.scl, 400000);
    Wire.setTimeOut(10);
  }

  // Release any pad hold left on RESET by the sleep path (TouchConfig::
  // holdResetInSleep parks the controller in reset on boards with no touch
  // rail). gpio_hold_en survives the deep-sleep wake reset, and a held pad
  // silently swallows the reset dance below — touch would come back dead after
  // the first wake, and only after a wake.
  if (t.reset >= 0) gpio_hold_dis(static_cast<gpio_num_t>(t.reset));

  auto resetWithIntLevel = [&](const uint8_t level) {
    if (t.reset < 0 || t.irq < 0) return;
    pinMode(t.irq, OUTPUT);
    pinMode(t.reset, OUTPUT);
    digitalWrite(t.reset, LOW);
    digitalWrite(t.irq, level);
    delay(10);
    digitalWrite(t.reset, HIGH);
    delay(10);
    digitalWrite(t.irq, level);
    delay(50);
    pinMode(t.irq, INPUT);
    delay(50);
  };

  auto probeCandidates = [&]() {
    const uint8_t candidates[2] = {t.i2cAddress, t.i2cAddressAlt};
    for (uint8_t a : candidates) {
      if (a == 0) continue;
      const freeink::I2cBusLock busLock;
      Wire.beginTransmission(a);
      if (Wire.endTransmission() == 0) {
        gt911Addr = a;
        return true;
      }
    }
    return false;
  };

  // Reset + address-select dance: INT level as RST rises selects the address.
  // Boards differ in which strapped address survives their module wiring, so
  // try the primary-select level first, then the alternate level before
  // declaring the touch controller absent.
  gt911Addr = 0;
  resetWithIntLevel(LOW);
  if (!probeCandidates()) {
    resetWithIntLevel(HIGH);
    probeCandidates();
  }

  touchDataEnabled = (gt911Addr != 0);
#if FREEINK_GT911_INT_WAKE
  // Earned again on every begin: the reset dance above reloads the
  // controller's own table, so a result from an earlier begin() says nothing
  // about the mode the controller is in now.
  touchWakeIrqUsable = false;
  gt911StatusFault = false;
  if (touchDataEnabled) {
    gt911ConfigureIntWake();
  }
#endif
#ifdef TOUCH_PROBE_DEBUG
  touchDebugPrintf(
      "[touch] GT911 probe: addr=0x%02X enabled=%d (sda=%d scl=%d "
      "cand=0x%02X/0x%02X)\n",
      gt911Addr, touchDataEnabled, t.sda, t.scl, t.i2cAddress, t.i2cAddressAlt);
#endif
}

bool InputManager::gt911ReadReg(const uint16_t reg, uint8_t* buf, const uint8_t len) {
  const freeink::I2cBusLock busLock;
  Wire.beginTransmission(gt911Addr);
  Wire.write(static_cast<uint8_t>(reg >> 8));
  Wire.write(static_cast<uint8_t>(reg & 0xFF));
  if (Wire.endTransmission(false) != 0) {
    return false;
  }
  const uint8_t got = Wire.requestFrom(gt911Addr, len, static_cast<uint8_t>(true));
  if (got != len) {
    while (Wire.available()) Wire.read();
    return false;
  }
  for (uint8_t i = 0; i < len; ++i) {
    buf[i] = Wire.read();
  }
  return true;
}

bool InputManager::gt911ClearStatus() {
  const freeink::I2cBusLock busLock;
  Wire.beginTransmission(gt911Addr);
  Wire.write(0x81);
  Wire.write(0x4E);
  Wire.write(static_cast<uint8_t>(0x00));
  return Wire.endTransmission() == 0;
}

#if FREEINK_GT911_INT_WAKE

// GT911 configuration block: 0x8047..0x80FE, its 8-bit two's-complement
// checksum at 0x80FF, the apply flag at 0x8100. Module_Switch1 (0x804D)
// bits[1:0] pick the INT trigger — 0 rising edge, 1 falling edge, 2 low level,
// 3 high level. Only the level modes hold the line from the report frame until
// the host clears 0x814E; the edge modes emit one pulse per frame, and light
// sleep clock-gates the edge detector, so a pulse can be missed entirely.
namespace {
constexpr uint16_t GT911_CONFIG_START = 0x8047;
constexpr uint16_t GT911_CONFIG_LEN = 184;  // 0x8047..0x80FE, checksum excluded
constexpr uint8_t GT911_CONFIG_CHUNK = 64;  // Wire's buffer is 128 bytes
constexpr uint16_t GT911_MODULE_SWITCH1_OFF = 0x804D - GT911_CONFIG_START;
constexpr uint8_t GT911_INT_MODE_MASK = 0x03;
constexpr uint8_t GT911_INT_LOW_LEVEL = 0x02;
constexpr uint16_t GT911_CONFIG_FRESH = 0x8100;
// The controller clears Config_Fresh when it has actually re-read the table.
// Datasheet flows allow it a few ms; give it 100 ms before calling it refused.
constexpr uint8_t GT911_FRESH_POLL_MS = 10;
constexpr uint8_t GT911_FRESH_POLL_TRIES = 10;
// Status register (0x814E) access on the INT-wake path. In low-level mode a
// pending report holds INT asserted until 0x814E is cleared, so a read or
// clear that fails on I2C is retried a few times, briefly, before the line is
// withdrawn as a wake source.
constexpr uint8_t GT911_STATUS_TRIES = 3;
constexpr uint8_t GT911_STATUS_RETRY_MS = 2;
}  // namespace

bool InputManager::gt911WriteReg(const uint16_t reg, const uint8_t* buf, const uint8_t len) {
  const freeink::I2cBusLock busLock;
  Wire.beginTransmission(gt911Addr);
  Wire.write(static_cast<uint8_t>(reg >> 8));
  Wire.write(static_cast<uint8_t>(reg & 0xFF));
  for (uint8_t i = 0; i < len; ++i) {
    Wire.write(buf[i]);
  }
  return Wire.endTransmission() == 0;
}

void InputManager::gt911ConfigureIntWake() {
  const auto& t = BoardConfig::ACTIVE.touch;
  if (gt911Addr == 0 || t.irq < 0) {
    return;
  }
  if (!t.irqActiveLow) {
    // Only the low-level hold is programmed below, i.e. an INT that asserts
    // LOW. A profile that does not declare an active-low INT (false is also
    // the value on profiles that never needed to set it) gives no basis for
    // that, so fail closed rather than let a caller arm a high-level wake on a
    // line that idles high (a permanent wake trigger).
    LOG_ERR("INPUT", "GT911 INT wake: profile does not declare an active-low INT; touch stays polled");
    return;
  }

  uint8_t cfg[GT911_CONFIG_LEN + 1] = {};  // config block + its stored checksum
  for (uint16_t off = 0; off < sizeof(cfg); off += GT911_CONFIG_CHUNK) {
    const uint16_t remaining = static_cast<uint16_t>(sizeof(cfg) - off);
    const uint8_t len = static_cast<uint8_t>(remaining < GT911_CONFIG_CHUNK ? remaining : GT911_CONFIG_CHUNK);
    if (!gt911ReadReg(static_cast<uint16_t>(GT911_CONFIG_START + off), cfg + off, len)) {
      LOG_ERR("INPUT", "GT911 INT wake: config read failed; not configured, touch stays polled");
      return;
    }
  }

  uint8_t sum = 0;
  for (uint16_t i = 0; i < GT911_CONFIG_LEN; ++i) {
    sum = static_cast<uint8_t>(sum + cfg[i]);
  }
  if (static_cast<uint8_t>(sum + cfg[GT911_CONFIG_LEN]) != 0) {
    // Checksum mismatch: the table is not what this driver thinks it is, so
    // rewriting any of it would be a guess. Leave the controller alone.
    LOG_ERR("INPUT", "GT911 INT wake: config checksum mismatch; not configured, touch stays polled");
    return;
  }

  // Read-compare-skip: the table is written ONLY when the INT-trigger bits
  // differ from the low-level hold wanted here. A unit that already reports
  // low level is never written at all, so the write happens at most once per
  // begin and only on a controller that needs it.
  const uint8_t switch1 = cfg[GT911_MODULE_SWITCH1_OFF];
  const bool needsPatch = (switch1 & GT911_INT_MODE_MASK) != GT911_INT_LOW_LEVEL;
  if (needsPatch) {
    const uint8_t patched = static_cast<uint8_t>((switch1 & ~GT911_INT_MODE_MASK) | GT911_INT_LOW_LEVEL);
    // The patch is intended as a RAM-side, per-boot change: only the INT bits
    // of Module_Switch1 change, plus Config_Version 0x00 and the recomputed
    // checksum, applied with Config_Fresh. Goodix's documentation is
    // ambiguous about whether a table applied this way is also kept across a
    // reset, so nothing here relies on either outcome: beginGt911() re-reads
    // and, only if needed, re-applies the patch on every boot, and the mode is
    // trusted only after the controller has consumed the table and reports
    // it back.
    sum = static_cast<uint8_t>(sum - cfg[0] - switch1 + patched);
    const uint8_t version = 0x00;
    const uint8_t tail[2] = {static_cast<uint8_t>(-sum), 0x01};  // Config_Chksum, Config_Fresh
    if (!gt911WriteReg(GT911_CONFIG_START, &version, 1) || !gt911WriteReg(0x804D, &patched, 1) ||
        !gt911WriteReg(0x80FF, tail, sizeof(tail))) {
      LOG_ERR("INPUT", "GT911 INT wake: config write failed; touch stays polled");
      return;
    }

    // Wait for the controller to CONSUME the table, not just to acknowledge
    // the write: it clears Config_Fresh itself once it has re-read the block.
    // The 0x804D read-back below cannot stand in for this — that register
    // holds whatever was written to it whether or not the config was applied,
    // so it only proves the I2C transfer landed. A fresh flag still set after
    // the timeout means the controller did not take the table.
    bool consumed = false;
    for (uint8_t tries = 0; !consumed && tries < GT911_FRESH_POLL_TRIES; ++tries) {
      delay(GT911_FRESH_POLL_MS);
      uint8_t fresh = 1;
      consumed = gt911ReadReg(GT911_CONFIG_FRESH, &fresh, 1) && fresh == 0;
    }
    if (!consumed) {
      LOG_ERR("INPUT", "GT911 INT wake: Config_Fresh not cleared (table not consumed); touch stays polled");
      return;
    }
  }

  // Second guard, on top of the Config_Fresh clear above: the mode the
  // controller now reports has to be the one asked for.
  uint8_t readback = 0;
  if (!gt911ReadReg(0x804D, &readback, 1)) {
    LOG_ERR("INPUT", "GT911 INT wake: mode readback failed; touch stays polled");
    return;
  }
  if ((readback & GT911_INT_MODE_MASK) != GT911_INT_LOW_LEVEL) {
    LOG_ERR("INPUT", "GT911 INT wake: mode readback 0x%02X is not low level; touch stays polled", readback);
    return;
  }

  // The reset dance leaves INT floating as a plain INPUT. A low-level INT is
  // released between frames, so pull it up: an open-drain module then still
  // reads HIGH at idle and the level wake cannot false-trigger.
  pinMode(t.irq, INPUT_PULLUP);
  // In low-level mode a pending report holds INT down until the status
  // register is cleared, and re-reading the config table makes the controller
  // latch one. Clear it so the line idles released and the app's first level
  // wake is armed on a quiet pin instead of an already-asserted one. If the
  // clear fails, the line is still usable in principle but withheld
  // (gt911StatusFault) until a poll gets the register cleared.
  touchWakeIrqUsable = true;
  gt911ClearStatusForWake();
  LOG_INF("INPUT", "GT911 INT wake: INT=%d low-level hold (%s)", t.irq,
          needsPatch ? "patched this boot" : "already set");
}

// Retries only while the INT is actually offered as a wake source. Already
// faulted, or never offered (config refused): one attempt per poll, so a dead
// controller costs each poll a single transfer, as without the flag.
uint8_t InputManager::gt911StatusTries() const {
  return touchWakeIrqUsable && !gt911StatusFault ? GT911_STATUS_TRIES : 1;
}

bool InputManager::gt911ReadStatusForWake(uint8_t& status) {
  const uint8_t tries = gt911StatusTries();
  for (uint8_t i = 0; i < tries; ++i) {
    if (i > 0) delay(GT911_STATUS_RETRY_MS);
    if (gt911ReadReg(0x814E, &status, 1)) return true;
  }
  gt911SetStatusFault(true);
  return false;
}

void InputManager::gt911ClearStatusForWake() {
  const uint8_t tries = gt911StatusTries();
  for (uint8_t i = 0; i < tries; ++i) {
    if (i > 0) delay(GT911_STATUS_RETRY_MS);
    if (gt911ClearStatus()) {
      gt911SetStatusFault(false);
      return;
    }
  }
  gt911SetStatusFault(true);
}

// While set, touchWakeIrqPin() reports -1: an INT that may be held asserted by
// an uncleared report must not be armed as a level wake, or a controller that
// stops answering on I2C would keep the host awake. Logged once per episode.
void InputManager::gt911SetStatusFault(const bool fault) {
  // Nothing to withdraw on a controller that never offered the pin.
  if (fault == gt911StatusFault || (fault && !touchWakeIrqUsable)) return;
  gt911StatusFault = fault;
  if (fault) {
    LOG_ERR("INPUT", "GT911 INT wake: status register 0x814E unreachable on I2C; INT withdrawn as a wake source");
  } else {
    LOG_INF("INPUT", "GT911 INT wake: status register reachable again; INT usable as a wake source");
  }
}

#endif  // FREEINK_GT911_INT_WAKE

#endif  // FREEINK_TOUCH_GT911 (pollGt911 is further down)

#if FREEINK_TOUCH_FT6336U
#if FREEINK_DEVICE_MURPHY_M4
// The M4 uses the ESP-IDF I2C master driver on controller 1. Keeping this bus
// separate from Arduino Wire mirrors the factory firmware and avoids conflicts
// with other SDK-managed buses.
namespace {
i2c_master_bus_handle_t gM4TouchBus = nullptr;
i2c_master_dev_handle_t gM4TouchDevice = nullptr;

static bool m4NativeWriteReg(const uint8_t reg, const uint8_t value) {
  if (gM4TouchDevice == nullptr) return false;
  const uint8_t payload[] = {reg, value};
  const esp_err_t err = i2c_master_transmit(gM4TouchDevice, payload, sizeof(payload), 20);
  if (err != ESP_OK) {
    esp_rom_printf("[touch] M4 write reg=%02X value=%02X failed: %s (%d)\r\n", reg, value, esp_err_to_name(err),
                   static_cast<int>(err));
  }
  return err == ESP_OK;
}

static bool m4NativeRead(const uint8_t reg, uint8_t* buf, const size_t len) {
  if (gM4TouchDevice == nullptr) return false;
  const esp_err_t err = i2c_master_transmit_receive(gM4TouchDevice, &reg, 1, buf, len, 20);
  if (err != ESP_OK) {
    esp_rom_printf("[touch] M4 read reg=%02X len=%u failed: %s (%d)\r\n", reg, static_cast<unsigned>(len),
                   esp_err_to_name(err), static_cast<int>(err));
  }
  return err == ESP_OK;
}

static bool m4NativeBegin(const int sda, const int scl, const uint8_t address) {
  if (gM4TouchDevice != nullptr) return true;
  i2c_master_bus_config_t busConfig = {};
  busConfig.i2c_port = I2C_NUM_1;
  busConfig.sda_io_num = static_cast<gpio_num_t>(sda);
  busConfig.scl_io_num = static_cast<gpio_num_t>(scl);
  busConfig.clk_source = I2C_CLK_SRC_DEFAULT;
  busConfig.glitch_ignore_cnt = 7;
  busConfig.flags.enable_internal_pullup = 1;
  esp_err_t err = i2c_new_master_bus(&busConfig, &gM4TouchBus);
  if (err != ESP_OK) {
    esp_rom_printf("[touch] M4 i2c_new_master_bus failed: %s\r\n", esp_err_to_name(err));
    return false;
  }
  i2c_device_config_t deviceConfig = {};
  deviceConfig.dev_addr_length = I2C_ADDR_BIT_LEN_7;
  deviceConfig.device_address = address;
  deviceConfig.scl_speed_hz = 100000;
  err = i2c_master_bus_add_device(gM4TouchBus, &deviceConfig, &gM4TouchDevice);
  if (err != ESP_OK) {
    esp_rom_printf("[touch] M4 i2c_master_bus_add_device failed: %s\r\n", esp_err_to_name(err));
    i2c_del_master_bus(gM4TouchBus);
    gM4TouchBus = nullptr;
    return false;
  }
  return true;
}

}  // namespace
#endif  // FREEINK_DEVICE_MURPHY_M4

void InputManager::beginFt6336u() {
  const auto& t = BoardConfig::ACTIVE.touch;

  if (t.powerEnable >= 0) {
    gpio_hold_dis(static_cast<gpio_num_t>(t.powerEnable));
    pinMode(t.powerEnable, OUTPUT);
#if FREEINK_DEVICE_MURPHY_M4
    // Murphy Reader v1.2.16 powers the rail and allows 500 ms to settle.
    // This is runtime-only; no touch firmware/update commands are issued.
    digitalWrite(t.powerEnable, t.powerEnableActiveHigh ? HIGH : LOW);
    delay(500);
#else
    digitalWrite(t.powerEnable, t.powerEnableActiveHigh ? HIGH : LOW);
    delay(300);
#endif
  }

  if (t.sda >= 0 && t.scl >= 0) {
#if !FREEINK_DEVICE_MURPHY_M4
    Wire.begin(t.sda, t.scl, 400000);
    Wire.setTimeOut(10);
#endif
  }

#if FREEINK_DEVICE_MURPHY_M4
  if (t.sda >= 0 && t.scl >= 0) {
    // Exact Murphy Reader reset timing: RESET low 50 ms, high 100 ms.
    // GPIO7 is shared with the display reset line on this board.
    if (t.reset >= 0) {
      // Release a sleep-path hold first (TouchConfig::holdResetInSleep); it
      // survives the wake reset and would make the pulse below a no-op.
      gpio_hold_dis(static_cast<gpio_num_t>(t.reset));
      pinMode(t.reset, OUTPUT);
      digitalWrite(t.reset, LOW);
      delay(50);
      digitalWrite(t.reset, HIGH);
      delay(100);
    }
    if (t.irq >= 0) {
      pinMode(t.irq, INPUT_PULLUP);
    }
    const bool busOk = m4NativeBegin(t.sda, t.scl, t.i2cAddress);
    const bool initModeOk = busOk && m4NativeWriteReg(0x00, 0x00);
    const bool initThresholdOk = busOk && m4NativeWriteReg(0x80, 0x16);
    const bool initRateOk = busOk && m4NativeWriteReg(0x88, 0x04);
    esp_rom_printf("[touch] M4 OEM volatile init: mode=%d threshold=%d rate=%d\r\n", static_cast<int>(initModeOk),
                   static_cast<int>(initThresholdOk), static_cast<int>(initRateOk));
    // Murphy Reader reads the FT6336 status/point block at register 0x02.
    uint8_t probeFrame[11] = {};
    touchDataEnabled = busOk && m4NativeRead(0x02, probeFrame, sizeof(probeFrame));
    esp_rom_printf("[touch] M4 FT6336U ready=%d (SDA=%d SCL=%d address=0x%02X)\r\n", static_cast<int>(touchDataEnabled),
                   t.sda, t.scl, t.i2cAddress);
  }
#else
  // Probe with retries in case the controller is still stabilising.
  for (int attempt = 0; attempt < 3 && !touchDataEnabled; ++attempt) {
    if (attempt > 0) delay(100);
    Wire.beginTransmission(t.i2cAddress);
    touchDataEnabled = (Wire.endTransmission() == 0);
  }
#endif
}

// FT6336U register layout (read from reg 0x00, 7 bytes):
//   [0] device mode, [1] gesture ID, [2] touch point count
//   [3] P1 xH: event_flag[7:6], reserved[5:4], x[11:8]
//   [4] P1 xL: x[7:0]
//   [5] P1 yH: touch_id[7:4], y[11:8]
//   [6] P1 yL: y[7:0]
// event_flag: 0=press, 1=lift, 2=contact, 3=reserved. A count>0 with flag!=1 = touching.
void InputManager::pollFt6336u(const unsigned long now) {
  if (!touchDataEnabled) return;

#if FREEINK_DEVICE_MURPHY_M4
  // The FT6336U asserts INT low when a fresh sample is ready. Continue polling
  // while pressed so the release frame is consumed even if INT rises first.
  const int irq = BoardConfig::ACTIVE.touch.irq;
  if (irq >= 0 && digitalRead(irq) != LOW && !touchPressed) return;
#endif

  if (static_cast<int32_t>(now - touchReadAt) < 0) return;
  touchReadAt = now + TOUCH_SAMPLE_DELAY_MS;

  uint8_t data[16] = {};
  bool gotData = false;
#if FREEINK_DEVICE_MURPHY_M4
  uint8_t nativeFrame[11] = {};
  gotData = m4NativeRead(0x02, nativeFrame, sizeof(nativeFrame));
  if (gotData) {
    // Convert register-0x02 layout to the canonical FT6336 layout consumed below.
    data[2] = nativeFrame[0];
    data[3] = nativeFrame[1];
    data[4] = nativeFrame[2];
    data[5] = nativeFrame[3];
    data[6] = nativeFrame[4];
  }
#else
  const uint8_t addr = BoardConfig::ACTIVE.touch.i2cAddress;
  Wire.beginTransmission(addr);
  Wire.write(static_cast<uint8_t>(0x00));
  if (Wire.endTransmission(false) == 0) {
    const uint8_t got = Wire.requestFrom(addr, static_cast<uint8_t>(7), static_cast<uint8_t>(true));
    if (got == 7) {
      for (uint8_t i = 0; i < 7; ++i) data[i] = Wire.read();
      gotData = true;
    } else {
      while (Wire.available()) Wire.read();
    }
  }
#endif

#ifdef TOUCH_PROBE_DEBUG
  if (gotData) {
    const int intPin = BoardConfig::ACTIVE.touch.irq;
    const int intState = (intPin >= 0) ? digitalRead(intPin) : -1;
    touchDebugPrintf("[touch] FT6336U poll ok int=%d mode=%02X gest=%02X cnt=%d ev=%d raw=[%02X %02X %02X %02X]\r\n",
                     intState, data[0], data[1], data[2] & 0x0F, (data[3] >> 6) & 0x03, data[3], data[4], data[5],
                     data[6]);
  } else {
    static uint32_t failCount = 0;
    if (++failCount % 200 == 1) {
      touchDebugPrintf("[touch] FT6336U poll fail (total=%lu)\r\n", static_cast<unsigned long>(failCount));
    }
  }
#endif
  if (!gotData) return;
  // Reject garbage frames. Pattern A: all four bytes identical (0xE6/E7/E2/01/03).
  // Pattern B: last three bytes identical but first differs (e.g. 07 03 03 03) —
  // produces rawX=1795 or rawY=771 which are impossibly out of range and generate
  // phantom touches at the corner of the screen.
  const bool uniformGarbage =
      (data[3] == data[4] && data[3] == data[5] && data[3] == data[6]) || (data[4] == data[5] && data[4] == data[6]);
  const int oneCount = (data[3] == 0x01) + (data[4] == 0x01) + (data[5] == 0x01) + (data[6] == 0x01);
  const bool stuckOneGarbage = data[0] == 0x01 && data[1] == 0x01 && (data[2] & 0x0F) == 0x01 && oneCount >= 3;
  if (uniformGarbage || stuckOneGarbage) {
    // Do not let a one-byte glitch latch the input loop into continuous reads.
    if (touchPressed && BoardConfig::ACTIVE.touch.irq >= 0 && digitalRead(BoardConfig::ACTIVE.touch.irq) != 0) {
      touchPressed = false;
      touchPoint.valid = false;
    }
    return;
  }

  const uint8_t numPoints = data[2] & 0x0F;
  const uint8_t eventFlag = (data[3] >> 6) & 0x03;  // 0=down, 1=up, 2=contact
  const bool isTouching = (numPoints > 0) && (eventFlag != 1);

  if (isTouching) {
    const uint16_t rawX = (static_cast<uint16_t>(data[3] & 0x0F) << 8) | data[4];
    const uint16_t rawY = (static_cast<uint16_t>(data[5] & 0x0F) << 8) | data[6];
    const auto& t = BoardConfig::ACTIVE.touch;
    const uint16_t sx = t.swapXY ? rawY : rawX;
    const uint16_t sy = t.swapXY ? rawX : rawY;
    // BoardConfig ranges describe the post-swap panel axes. Validate after the
    // mounting transform; validating rawY against rawMaxY rejected the lower
    // 320 rows of the portrait sensor.
    if (sx > static_cast<uint16_t>(t.rawMaxX) || sy > static_cast<uint16_t>(t.rawMaxY)) return;
    touchPoint.valid = true;
    touchPoint.x = mapTouchAxis(sx, t.rawMinX, t.rawMaxX, t.rawMaxX - t.rawMinX);
    touchPoint.y = mapTouchAxis(sy, t.rawMinY, t.rawMaxY, t.rawMaxY - t.rawMinY);
    if (t.flipX) touchPoint.x = static_cast<uint16_t>((t.rawMaxX - t.rawMinX) - touchPoint.x);
    if (t.flipY) touchPoint.y = static_cast<uint16_t>((t.rawMaxY - t.rawMinY) - touchPoint.y);
    touchPoint.timestamp = now;
    if (!touchPressed) {
      touchPressedEvent = true;
      touchDownPoint = touchPoint;
      touchMovedBeyondTapSlop = false;
      touchMovedBeyondTapReleaseSlop = false;
    }
    touchUpPoint = touchPoint;
    const int dx = static_cast<int>(touchUpPoint.x) - static_cast<int>(touchDownPoint.x);
    const int dy = static_cast<int>(touchUpPoint.y) - static_cast<int>(touchDownPoint.y);
    if (absInt(dx) > TOUCH_TAP_SLOP_PX || absInt(dy) > TOUCH_TAP_SLOP_PX) {
      touchMovedBeyondTapSlop = true;
    }
    if (absInt(dx) > TOUCH_TAP_RELEASE_SLOP_PX || absInt(dy) > TOUCH_TAP_RELEASE_SLOP_PX) {
      touchMovedBeyondTapReleaseSlop = true;
    }
    touchPressed = true;
  } else {
    if (touchPressed) {
      touchReleasedEvent = true;
      lastTouchHeldDurationMs = now - touchDownPoint.timestamp;
      touchUpPoint = touchPoint;
    }
    touchPressed = false;
    touchPoint.valid = false;
  }
}
#endif  // FREEINK_TOUCH_FT6336U

#if FREEINK_TOUCH_GT911
void InputManager::pollGt911(const unsigned long now) {
  if (gt911Addr == 0) {
    return;
  }
  uint8_t status = 0;
#if FREEINK_GT911_INT_WAKE
  const bool statusRead = gt911ReadStatusForWake(status);
#else
  const bool statusRead = gt911ReadReg(0x814E, &status, 1);
#endif
  if (!statusRead) {
    // Keep the last complete frame while the single-touch state remains
    // latched. Clearing only this snapshot makes a transient I2C failure look
    // like a multi-contact release to multi-touch consumers, which can split one
    // physical gesture into two. A confirmed zero-contact frame below clears
    // the snapshot together with the rest of the touch state.
    return;
  }

  // Capacitive home key long-press (status bit 0x10). Fire from the LATCHED
  // down-state + wall clock, BEFORE the buffer-ready gate below: a motionless
  // hold stops producing new-data frames (0x80 stays clear), so gating the hold
  // timer on fresh frames would never let it cross the threshold. The
  // press/release EDGES still come from fresh frames (handled after the gate).
  if (touchHomeKeyDown && !touchHomeKeyLongFired && now - touchHomeKeyDownAt >= HOME_KEY_LONG_PRESS_MS) {
    touchHomeKeyLongEvent = true;  // crossed the threshold (a hold shortcut)
    touchHomeKeyLongFired = true;  // once per hold; also suppresses the release tap
  }

  if (!(status & 0x80)) {  // buffer not ready
#if FREEINK_GT911_INT_WAKE
    // A nonzero status with the buffer-ready bit clear is latched controller
    // state (e.g. the HaveKey bit or a stale contact count) that 0x814E holds
    // until the host clears it, and in low-level INT mode the line stays
    // asserted along with it. Clear it here too so an armed level wake is not
    // left firing on it. The all-zero idle pass stays a single read.
    if (status != 0) {
      gt911ClearStatusForWake();
    } else {
      gt911SetStatusFault(false);  // nothing latched: INT is released
    }
#endif
    return;
  }

  // Home-key press/release edges (need a fresh frame). Short tap = primary
  // "home" action, fires on release; the long hold above suppresses it.
  const bool homeKeyDown = (status & 0x10) != 0;
  if (homeKeyDown && !touchHomeKeyDown) {  // press edge
    touchHomeKeyEvent = true;
    touchHomeKeyDownAt = now;
    touchHomeKeyLongFired = false;
  } else if (!homeKeyDown && touchHomeKeyDown && !touchHomeKeyLongFired) {
    touchHomeKeyTapEvent = true;  // release edge of a short press
  }
  touchHomeKeyDown = homeKeyDown;

  const uint8_t count = status & 0x0F;
  if (count > 0) {
    // GT911 stores each contact in a contiguous 8-byte record at 0x8150. Read
    // the bounded records in one transaction so every stored contact comes
    // from one coherent controller frame.
    const uint8_t storedCount = std::min<uint8_t>(count, MAX_TOUCH_CONTACTS);
    uint8_t points[MAX_TOUCH_CONTACTS * 8] = {};
    if (gt911ReadReg(0x8150, points, storedCount * 8)) {
      const auto& t = BoardConfig::ACTIVE.touch;
      touchSnapshot.reportedCount = count;
      touchSnapshot.idsStable = !t.gt911CoordsAtByte0;
      touchSnapshot.count = storedCount;
      for (uint8_t i = 0; i < touchSnapshot.count; ++i) {
        const uint8_t* record = points + i * 8;
        touchSnapshot.points[i].id = t.gt911CoordsAtByte0 ? i : (record[0] & 0x0F);
        const uint8_t offset = t.gt911CoordsAtByte0 ? 0 : 1;
        const uint16_t rawX = static_cast<uint16_t>(record[offset]) | (static_cast<uint16_t>(record[offset + 1]) << 8);
        const uint16_t rawY =
            static_cast<uint16_t>(record[offset + 2]) | (static_cast<uint16_t>(record[offset + 3]) << 8);
        TouchPoint& point = touchSnapshot.points[i].point;
        point.valid = true;
        // Panel-native coordinates (calibrated raw range, touch panel's
        // orientation); the app maps to its display/logical frame. Correct
        // digitizer mounting so the touch frame matches the display NATIVE
        // (panel) frame before any orientation mapping: swap axes first, then
        // map with the panel-axis ranges, then per-axis flip.
        const uint16_t sx = t.swapXY ? rawY : rawX;
        const uint16_t sy = t.swapXY ? rawX : rawY;
        point.x = mapTouchAxis(sx, t.rawMinX, t.rawMaxX, t.rawMaxX - t.rawMinX);
        point.y = mapTouchAxis(sy, t.rawMinY, t.rawMaxY, t.rawMaxY - t.rawMinY);
        if (t.flipX) point.x = static_cast<uint16_t>((t.rawMaxX - t.rawMinX) - point.x);
        if (t.flipY) point.y = static_cast<uint16_t>((t.rawMaxY - t.rawMinY) - point.y);
        point.timestamp = now;
      }

      // Gesture state consumes only completed controller frames. A failed
      // status/point read above deliberately does not arrive here, preserving
      // the active sequence through transient I2C failures.
      updateMultiTouchGesture(touchSnapshot, now);

      // Preserve the existing single-touch API from the first contact.
      touchPoint = touchSnapshot.points[0].point;
      if (!touchPressed) {
        touchPressedEvent = true;
        touchDownPoint = touchPoint;  // first contact sample, used for tap
                                      // routing (wasTouchTap)
        touchMovedBeyondTapSlop = false;
        touchMovedBeyondTapReleaseSlop = false;
      }
      touchUpPoint = touchPoint;
      const int dx = static_cast<int>(touchUpPoint.x) - static_cast<int>(touchDownPoint.x);
      const int dy = static_cast<int>(touchUpPoint.y) - static_cast<int>(touchDownPoint.y);
      if (absInt(dx) > TOUCH_TAP_SLOP_PX || absInt(dy) > TOUCH_TAP_SLOP_PX) {
        touchMovedBeyondTapSlop = true;
      }
      if (absInt(dx) > TOUCH_TAP_RELEASE_SLOP_PX || absInt(dy) > TOUCH_TAP_RELEASE_SLOP_PX) {
        touchMovedBeyondTapReleaseSlop = true;
      }
      // A multi-contact gesture must not become a primary-contact tap in
      // existing single-touch consumers.
      if (touchSnapshot.reportedCount > 1) {
        touchMovedBeyondTapSlop = true;
        touchMovedBeyondTapReleaseSlop = true;
      }
#ifdef TOUCH_PROBE_DEBUG
      if (!touchPressed)
        touchDebugPrintf("[touch] press contacts=%u primary=(%u,%u)\n", touchSnapshot.count, touchPoint.x,
                         touchPoint.y);
#endif
      touchPressed = true;
    } else {
      // Retain the last complete snapshot until the controller provides an
      // authoritative contact count. The existing single-touch state is also
      // retained on this transient point-read failure.
    }
  } else {
    touchSnapshot.count = 0;
    touchSnapshot.reportedCount = 0;
    touchSnapshot.idsStable = !BoardConfig::ACTIVE.touch.gt911CoordsAtByte0;
    updateMultiTouchGesture(touchSnapshot, now);
    if (touchPressed) {
      touchReleasedEvent = true;
      lastTouchHeldDurationMs = now - touchDownPoint.timestamp;
      touchUpPoint = touchPoint;  // last contact sample, used for swipe routing
    }
    touchPressed = false;
    touchPoint.valid = false;
  }

#if FREEINK_GT911_INT_WAKE
  gt911ClearStatusForWake();  // GT911 requires clearing 0x814E after each read
#else
  gt911ClearStatus();  // GT911 requires clearing 0x814E after each read
#endif
}
#endif  // FREEINK_TOUCH_GT911

#endif  // FREEINK_CAP_TOUCH
