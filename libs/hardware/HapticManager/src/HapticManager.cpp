#include "HapticManager.h"

#include <BoardConfig.h>

#if FREEINK_CAP_HAPTIC
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
#include <MetalioEInk4PlusBoard.h>
#endif
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

namespace freeink {
namespace {
struct State {
  SemaphoreHandle_t mutex = xSemaphoreCreateMutex();
  esp_timer_handle_t timer = nullptr;
  BoardConfig::HapticConfig config = BoardConfig::NO_HAPTIC;
  HapticManager::Step steps[HapticManager::kMaxPatternSteps]{};
  size_t count = 0;
  uint16_t repeats = 0;
  uint64_t patternUs = 0;
  int64_t startedAt = 0;
  bool begun = false;
  bool playing = false;
  bool enabled = true;
  uint8_t gain = 255;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // Earliest off boundary after the last successful on write, in pattern time.
  uint64_t expanderQuietDue = UINT64_MAX;
  // Off writes retried since the expander last refused one.
  uint8_t offRetries = 0;
#endif
};

// Singleton lifetime: timer callbacks never refer to a destroyed consumer object.
// Keep the timer/mutex across end()/begin(); end() releases the PWM channel.
State& state() {
  static State s;
  return s;
}

class Lock {
 public:
  explicit Lock(State& s) : mutex_(s.mutex) {
    locked_ = mutex_ && xSemaphoreTake(mutex_, portMAX_DELAY) == pdTRUE;
  }
  ~Lock() { if (locked_) xSemaphoreGive(mutex_); }
  explicit operator bool() const { return locked_; }
 private:
  SemaphoreHandle_t mutex_;
  bool locked_;
};

uint32_t duty(const State& s, uint8_t level) {
  const uint32_t scaled = (uint32_t(level) * s.gain + 127) / 255;
  return s.config.activeHigh ? scaled : 255 - scaled;
}

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
constexpr uint32_t kExpanderPeriodUs = 20000;

uint32_t expanderOnUs(uint32_t level) {
  return level == 0 ? 0 : level < 172 ? 14000 : level < 208 ? 18000 : kExpanderPeriodUs;
}

// Find the first required off interval, including an explicit pause or a
// cycle boundary. At most one full pattern follows the current position.
uint64_t nextExpanderQuiet(const State& s, size_t index, uint64_t elapsed, uint64_t stepPosition) {
  uint64_t start = elapsed - stepPosition;
  for (size_t inspected = 0; inspected <= s.count; ++inspected) {
    const auto& step = s.steps[index];
    const uint64_t duration = uint64_t(step.durationMs) * 1000;
    const uint32_t onUs = expanderOnUs(duty(s, step.intensity));
    if (onUs == 0) return start;
    if (onUs < kExpanderPeriodUs) {
      const uint64_t quiet = stepPosition - stepPosition % kExpanderPeriodUs + onUs;
      if (quiet < duration) return start + quiet;
    }
    start += duration;
    stepPosition = 0;
    if (++index == s.count) index = 0;
  }
  return UINT64_MAX;
}
#endif

bool viaExpander(const State& s) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  return s.config.viaExpander;
#else
  (void)s;
  return false;
#endif
}

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
bool expanderWrite(bool on) {
  // The shared bus can NACK; a lost "off" would leave the motor running.
  for (int attempt = 0; attempt < 3; ++attempt) {
    if (metalioplus::setOutput(metalioplus::PIN_MOTOR, on)) return true;
    delayMicroseconds(300);  // runs in the esp_timer task: keep any wait short
  }
  return false;
}
#endif

bool off(State& s) {
  if (!s.begun) return true;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (viaExpander(s)) {
    if (!expanderWrite(false)) return false;
    s.expanderQuietDue = UINT64_MAX;
    return true;
  }
#endif
  if (!ledcWrite(s.config.gpio, s.config.activeHigh ? 0 : 255)) {
    // If PWM ownership was lost, leave a plain inactive GPIO instead.
    ledcDetach(s.config.gpio);
    pinMode(s.config.gpio, OUTPUT);
    digitalWrite(s.config.gpio, s.config.activeHigh ? LOW : HIGH);
    s.begun = false;
    return false;
  }
  return true;
}

bool stopLocked(State& s) {
  s.playing = false;
  if (s.timer) esp_timer_stop(s.timer);
  const bool stopped = off(s);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // A refused off write leaves the expander driving the motor. Retry from the
  // timer every 10 ms for up to a second.
  if (!stopped && viaExpander(s) && s.timer && s.offRetries < 100 && esp_timer_start_once(s.timer, 10000) == ESP_OK) {
    ++s.offRetries;
  } else {
    s.offRetries = 0;
  }
#endif
  return stopped;
}

// Resolve against elapsed time rather than replaying expired steps if the timer
// task runs late. A queued callback from an older request sees the new timeline,
// so it cannot turn off or advance a replacement pattern prematurely.
bool serviceLocked(State& s) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (!s.playing && s.offRetries) stopLocked(s);
#endif
  if (!s.playing) return false;
  const uint64_t elapsed = static_cast<uint64_t>(esp_timer_get_time() - s.startedAt);
  if (elapsed >= s.patternUs * s.repeats) return stopLocked(s);
  const uint64_t position = elapsed % s.patternUs;
  uint64_t boundary = 0;
  for (size_t i = 0; i < s.count; ++i) {
    boundary += uint64_t(s.steps[i].durationMs) * 1000;
    if (position >= boundary) continue;
    const uint32_t level = duty(s, s.steps[i].intensity);
    esp_timer_stop(s.timer);
    uint64_t remaining = boundary - position;
    bool driven;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    if (viaExpander(s)) {
      // Midpoints between CrossPoint's gains (153, 191, 224) select CloudZao's three drives.
      const uint32_t onUs = expanderOnUs(level);  // Plus is active-high
      const uint64_t stepPosition = uint64_t(s.steps[i].durationMs) * 1000 - remaining;
      bool on = onUs != 0;
      if (on && onUs < kExpanderPeriodUs) {
        const uint32_t phase = stepPosition % kExpanderPeriodUs;
        on = phase < onUs;
        const uint32_t untilEdge = (on ? onUs : kExpanderPeriodUs) - phase;
        if (untilEdge < remaining) remaining = untilEdge;
      }
      // If this callback skipped a required off interval, the expander is
      // still driving the motor. Stop now instead of extending the on pulse.
      if (on && elapsed >= s.expanderQuietDue) return stopLocked(s);
      driven = expanderWrite(on);
      if (driven) s.expanderQuietDue = on ? nextExpanderQuiet(s, i, elapsed, stepPosition) : UINT64_MAX;
      // A contended I2C write can consume the whole phase. Keep the original deadline.
      const int64_t deadline = s.startedAt + elapsed + remaining;
      const int64_t wait = deadline - esp_timer_get_time();
      remaining = wait > 0 ? wait : 1;
    } else
#endif
    {
      driven = ledcWrite(s.config.gpio, level);
    }
    if (!driven || esp_timer_start_once(s.timer, remaining) != ESP_OK) {
      stopLocked(s);
      return false;
    }
    return true;
  }
  stopLocked(s);
  return false;
}

void timerCallback(void*) {
  auto& s = state();
  Lock lock(s);
  if (lock) serviceLocked(s);
}
}  // namespace

HapticManager& HapticManager::getInstance() {
  static HapticManager manager;
  return manager;
}

bool HapticManager::supported() const {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (BoardConfig::ACTIVE.haptic.viaExpander) return true;
#endif
  return BoardConfig::ACTIVE.haptic.gpio >= 0 && BoardConfig::ACTIVE.haptic.pwmFrequency > 0;
}

bool HapticManager::begin() {
  auto& s = state();
  Lock lock(s);
  if (!lock) return false;
  if (s.begun) return true;
  if (!supported()) return false;
#if FREEINK_DEVICE_METALIO_EINK4
  // Finish board initialization before attaching PWM: the legacy board startup
  // configures the motor pad LOW. Later managers must not reset our PWM pin.
  if (BoardConfig::isMetalioEInk4() && !metalio::ensureBooted()) return false;
#endif
  s.config = BoardConfig::ACTIVE.haptic;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (s.config.viaExpander && !metalioplus::ensureBooted()) return false;
#endif
  if (!viaExpander(s)) {
    pinMode(s.config.gpio, OUTPUT);
    digitalWrite(s.config.gpio, s.config.activeHigh ? LOW : HIGH);
  }
  if (!s.timer) {
    esp_timer_create_args_t args{};
    args.callback = timerCallback;
    args.dispatch_method = ESP_TIMER_TASK;
    args.name = "freeink_haptic";
    if (esp_timer_create(&args, &s.timer) != ESP_OK) return false;
  }
  if (viaExpander(s)) {
    s.begun = true;
    s.begun = off(s);
    return s.begun;
  }
  if (!ledcAttach(s.config.gpio, s.config.pwmFrequency, 8)) return false;
  s.begun = true;
  off(s);
  return s.begun;
}

bool HapticManager::present() const {
  auto& s = state(); Lock lock(s);
  return lock && s.begun;
}

void HapticManager::end() {
  auto& s = state(); Lock lock(s);
  if (!lock) return;
  stopLocked(s);
  if (!s.begun) return;
  if (viaExpander(s)) {
    s.begun = false;
    return;
  }
  ledcDetach(s.config.gpio);
  pinMode(s.config.gpio, OUTPUT);
  digitalWrite(s.config.gpio, s.config.activeHigh ? LOW : HIGH);
  s.begun = false;
}

bool HapticManager::pulse(uint32_t durationMs, uint8_t level) {
  const Step step{durationMs, level};
  return play(&step, 1);
}

bool HapticManager::play(const Step* steps, size_t count, uint16_t repeats) {
  if (!steps || count == 0 || count > kMaxPatternSteps || repeats == 0) return false;
  uint64_t duration = 0;
  for (size_t i = 0; i < count; ++i) {
    if (steps[i].durationMs == 0) return false;
    duration += uint64_t(steps[i].durationMs) * 1000;
  }
  auto& s = state(); Lock lock(s);
  if (!lock || !s.begun || !s.enabled) return false;
  // Do not replace playback until the motor has acknowledged its off edge.
  if (!stopLocked(s) || !s.begun) return false;
  for (size_t i = 0; i < count; ++i) s.steps[i] = steps[i];
  s.count = count;
  s.repeats = repeats;
  s.patternUs = duration;
  s.startedAt = esp_timer_get_time();
  s.playing = true;
  return serviceLocked(s);
}

void HapticManager::stop() {
  auto& s = state(); Lock lock(s);
  if (lock) stopLocked(s);
}

bool HapticManager::isPlaying() const {
  auto& s = state(); Lock lock(s);
  return lock && s.playing;
}

void HapticManager::setEnabled(bool enabled) {
  auto& s = state(); Lock lock(s);
  if (!lock) return;
  s.enabled = enabled;
  if (!enabled) stopLocked(s);
}

bool HapticManager::enabled() const {
  auto& s = state(); Lock lock(s);
  return lock && s.enabled;
}

void HapticManager::setIntensity(uint8_t gain) {
  auto& s = state(); Lock lock(s);
  if (!lock) return;
  s.gain = gain;
  if (s.playing) serviceLocked(s);
}

uint8_t HapticManager::intensity() const {
  auto& s = state(); Lock lock(s);
  return lock ? s.gain : 0;
}
}  // namespace freeink

#else
#include <atomic>
namespace freeink {
namespace { std::atomic<bool> userEnabled{true}; std::atomic<uint8_t> userGain{255}; }
HapticManager& HapticManager::getInstance() { static HapticManager manager; return manager; }
bool HapticManager::supported() const { return false; }
bool HapticManager::begin() { return false; }
bool HapticManager::present() const { return false; }
void HapticManager::end() {}
bool HapticManager::pulse(uint32_t, uint8_t) { return false; }
bool HapticManager::play(const Step*, size_t, uint16_t) { return false; }
void HapticManager::stop() {}
bool HapticManager::isPlaying() const { return false; }
void HapticManager::setEnabled(bool enabled) { userEnabled = enabled; }
bool HapticManager::enabled() const { return userEnabled; }
void HapticManager::setIntensity(uint8_t gain) { userGain = gain; }
uint8_t HapticManager::intensity() const { return userGain; }
}  // namespace freeink
#endif
