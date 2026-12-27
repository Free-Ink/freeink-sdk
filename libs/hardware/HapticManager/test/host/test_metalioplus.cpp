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

  // The callback for the 14 ms off edge can arrive after its whole gap has
  // elapsed. Do not merge the two 14 ms bursts into one continuous pulse.
  motor.setIntensity(153);
  assert(motor.pulse(35) && motorOn());
  advance(21);
  assert(!motorOn() && !motor.isPlaying());
  advance(10);
  assert(!motorOn());

  // Medium has the same failure mode if its shorter gap is missed.
  motor.setIntensity(191);
  assert(motor.pulse(50) && motorOn());
  advance(21);
  assert(!motorOn() && !motor.isPlaying());

  motor.setIntensity(255);
  const HapticManager::Step interrupted[] = {{10, 255}, {5, 0}, {10, 255}};
  assert(motor.play(interrupted, 3) && motorOn());
  advance(17);
  assert(!motorOn() && !motor.isPlaying());
  // Likewise across a repeat boundary, including a gap ending that cycle.
  const HapticManager::Step repeated[] = {{10, 255}, {5, 0}};
  assert(motor.play(repeated, 2, 2) && motorOn());
  advance(17);
  assert(!motorOn() && !motor.isPlaying());

  // If every attempt to write the missing off edge fails, a fresh tap
  // must not treat the still-on expander latch as a successful new pulse.
  motor.setIntensity(153);
  assert(motor.pulse(35) && motorOn());
  Wire.failExpander = true;
  advance(21);
  assert(motorOn() && !motor.isPlaying());
  assert(!motor.pulse(35) && !motor.isPlaying());
  Wire.failExpander = false;
  const size_t writesBeforeRecovery = Wire.writes.size();
  assert(motor.pulse(35) && motorOn());
  assert(Wire.writes.size() == writesBeforeRecovery + 2);
  motor.stop();
  assert(!motorOn());

  // A refused off edge is retried from the timer until the expander takes it.
  assert(motor.pulse(35) && motorOn());
  Wire.failExpander = true;
  advance(21);
  advance(10);
  assert(motorOn() && !motor.isPlaying());
  Wire.failExpander = false;
  advance(10);
  assert(!motorOn() && !motor.isPlaying());
  motor.setIntensity(255);

  // Adjacent full-drive steps have no scheduled quiet gap to enforce.
  const HapticManager::Step continuous[] = {{8, 255}, {10, 224}};
  assert(motor.play(continuous, 2) && motorOn());
  advance(10);
  assert(motorOn() && motor.isPlaying());
  advance(8);
  assert(!motorOn() && !motor.isPlaying());

  // A stale callback from replaced playback must be resolved against the
  // replacement's timeline, with no inherited quiet deadline.
  motor.setIntensity(153);
  assert(motor.pulse(35) && motorOn());
  advance(10);
  assert(motor.pulse(35) && motorOn());
  advance(5);
  fakeTimer.callback(fakeTimer.arg);
  assert(motorOn() && motor.isPlaying());
  advance(9);
  assert(!motorOn() && motor.isPlaying());
  motor.stop();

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
