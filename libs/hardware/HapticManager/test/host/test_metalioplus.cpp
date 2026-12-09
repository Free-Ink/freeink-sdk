#include <BoardConfig.h>
#include <HapticManager.h>
#include <cassert>
#include <esp_timer.h>

static bool motorOn() { return Wire.expander[2] & (1u << freeink::metalioplus::PIN_MOTOR); }

int main() {
  auto& motor = HapticManager::getInstance();
  assert(motor.begin() && !motorOn());

  for (auto gain : {153, 191, 224}) {
    motor.setIntensity(gain);
    const unsigned onMs = gain == 153 ? 14 : gain == 191 ? 18 : 20;
    const unsigned duration = gain == 153 ? 35 : gain == 191 ? 50 : 70;
    assert(motor.pulse(duration));
    for (unsigned ms = 0; ms < duration; ++ms) {
      assert(motor.isPlaying() && motorOn() == (ms % 20 < onMs));
      advance(1);
    }
    assert(!motorOn() && !motor.isPlaying());
  }

  motor.setIntensity(255);
  const HapticManager::Step pattern[] = {{45, 153}, {55, 0}, {45, 191}};
  assert(motor.play(pattern, 3));
  advance(36);  // Late callback lands in the second low-drive gap.
  assert(!motorOn());
  advance(4); assert(motorOn());
  advance(5); assert(!motorOn());
  advance(55); assert(motorOn());
  advance(18); assert(!motorOn());
  advance(2); assert(motorOn());
  motor.setIntensity(0); assert(!motorOn());
  advance(25); assert(!motor.isPlaying() && !motorOn());
}
