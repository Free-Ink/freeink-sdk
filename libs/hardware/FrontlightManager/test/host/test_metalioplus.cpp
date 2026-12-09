#include <FrontlightManager.h>

#include <cassert>

int main() {
  FrontlightManager light;
  light.begin();
  light.setColorTemperature(50);
  light.setBrightness(1);
  assert(pwmDuty[0] == 1 && pwmDuty[1] == 1);
  light.setBrightness(100);
  assert(pwmDuty[0] == 1023 && pwmDuty[1] == 1023);
  light.setColorTemperature(25);
  assert(pwmDuty[0] == 1023 && pwmDuty[1] == 512);
  light.setColorTemperature(100);
  assert(pwmDuty[0] == 0 && pwmDuty[1] == 1023);
  light.setColorTemperature(0);
  light.setBrightnessLevel(1);
  assert(pwmDuty[0] == 1 && pwmDuty[1] == 0);
  light.off();
  assert(pwmDuty[0] == 0 && pwmDuty[1] == 0);
}
