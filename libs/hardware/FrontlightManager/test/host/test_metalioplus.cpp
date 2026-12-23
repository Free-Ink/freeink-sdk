#include <FrontlightManager.h>

#include <cassert>

int main() {
  FrontlightManager light;
  light.begin();
  light.setColorTemperature(50);
  light.setBrightness(1);
  assert(pwmDuty[0] == 2 && pwmDuty[1] == 2);
  uint32_t previous = 0;
  for (unsigned percent = 1; percent <= 100; ++percent) {
    light.setBrightness(percent);
    // Each percent is brighter than the one before.
    assert(pwmDuty[0] > previous && pwmDuty[0] == pwmDuty[1]);
    previous = pwmDuty[0];
  }
  assert(pwmDuty[0] == 102 && pwmDuty[1] == 102);
  light.setColorTemperature(25);
  assert(pwmDuty[0] == 102 && pwmDuty[1] == 51);
  light.setColorTemperature(100);
  assert(pwmDuty[0] == 0 && pwmDuty[1] == 102);
  light.setColorTemperature(0);
  light.setBrightnessLevel(1);
  assert(pwmDuty[0] == 1 && pwmDuty[1] == 0);
  light.off();
  assert(pwmDuty[0] == 0 && pwmDuty[1] == 0);
}
