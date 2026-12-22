#include <FrontlightManager.h>
#include <Logging.h>
#include <Wire.h>

#include <cassert>
#include <cmath>
#include <cstdio>

namespace {
// LM3630A exponential mapping and full-scale current (5 mA + 0.75 mA per step),
// relative to a bank at the 17 mA the driver configures.
float light(const uint8_t code, const uint8_t currentReg) {
  if (code < 4) return 0.0f;
  const float fullScale = (5.0f + 0.75f * (Wire.regs[currentReg] & 0x1f)) / 17.0f;
  return fullScale * std::pow(0.85f, 44.0f - (code + 1.0f) / 5.8f);
}
float warmLight() { return (Wire.regs[0] & 4) ? light(Wire.regs[3], 5) : 0.0f; }
float coolLight() { return (Wire.regs[0] & 2) ? light(Wire.regs[4], 6) : 0.0f; }

void powerOnReset() {
  Wire.regs = {};
  Wire.regs[0] = 0x80;
  Wire.regs[5] = Wire.regs[6] = 0x1f;
}

// Repeat an action, losing a different transfer each time. The registers must
// end up as they do without a failure.
template <typename Prepare, typename Action>
void survivesOneFailure(const Prepare& prepare, const Action& action) {
  prepare();
  Wire.transfers = 0;
  action();
  const int transfers = Wire.transfers;
  const auto expected = Wire.regs;
  assert(transfers > 0);
  for (int lost = 0; lost < transfers; ++lost) {
    prepare();
    Wire.transfers = 0;
    Wire.failTransfer = lost;
    action();
    Wire.failTransfer = -1;
    assert(Wire.transfers > transfers && Wire.regs == expected);
  }
}

void testSingleFailures() {
  FrontlightManager fl;
  for (const int brightness : {1, 10, 25, 26, 60, 100}) {
    for (const int warmth : {0, 1, 10, 50, 90, 99, 100}) {
      const auto start = [&] {
        powerOnReset();
        fl = FrontlightManager();
        fl.begin();
        fl.setBrightness(brightness);
        fl.setColorTemperature(warmth);
      };
      survivesOneFailure([] {}, start);
      survivesOneFailure(
          [&] {
            start();
            fl.off();
            powerOnReset();  // off() pulls the chip's enable pin low
          },
          [&] { fl.on(); });
      for (const int next : {0, 1, 10, 50, 90, 99, 100}) {
        survivesOneFailure(start, [&] { fl.setColorTemperature(next); });
      }
      for (const int next : {1, 10, 25, 26, 60, 100}) {
        survivesOneFailure(start, [&] { fl.setBrightness(next); });
      }
    }
  }
}
}  // namespace

int main() {
  Wire.deviceAddress = BoardConfig::ACTIVE.i2cFrontlight.address;
  FrontlightManager fl;
  fl.begin();
  assert(fl.present());
  for (unsigned brightness = 1; brightness <= 100; ++brightness) {
    fl.setBrightness(brightness);
    fl.setColorTemperature(0);
    const float total = coolLight();
    assert(warmLight() == 0.0f && total > 0.0f);  // cool only
    float previousShare = 0.0f;
    for (unsigned warmth = 0; warmth <= 100; ++warmth) {
      fl.setColorTemperature(warmth);
      const float warm = warmLight(), cool = coolLight();
      const float share = warm / (warm + cool);
      // Total light follows the brightness setting at every warmth.
      assert(std::fabs((warm + cool) / total - 1.0f) < 0.08f);
      // Warmth never steps backward.
      assert(share >= previousShare);
      previousShare = share;
      // Both colours are lit everywhere between the ends, at any brightness.
      if (warmth > 0 && warmth < 100) assert(warm > 0.0f && cool > 0.0f);
      if (brightness >= 25) {
        if (warmth == 50) assert(std::fabs(share - 0.5f) < 0.04f);
        // The middle leans toward the nearer end: about 65% at 60, 78% at 70.
        if (warmth == 60) assert(share > 0.60f && share < 0.70f);
        if (warmth == 70) assert(share > 0.73f && share < 0.83f);
        if (warmth == 40) assert(share > 0.30f && share < 0.40f);
      }
      if (warmth == 100) assert(cool == 0.0f && share == 1.0f);
    }
  }
  // At full warmth, 26% to 25% switches from 17 mA to 5 mA with a higher code.
  // Losing the current read or the current drop, and its repeat, must leave the
  // old code in place.
  fl.setColorTemperature(100);
  fl.setBrightness(26);
  const auto high = Wire.regs;
  assert((high[5] & 0x1f) == 0x10);
  Wire.failTimes = 2;
  Wire.failReadRegister = 5;
  fl.setBrightness(25);
  assert(Wire.failReadRegister == -1 && Wire.regs == high);
  Wire.failTimes = 2;
  Wire.failReadRegister = 6;
  fl.setBrightness(25);
  assert(Wire.failReadRegister == -1 && Wire.regs == high);
  Wire.failTimes = 2;
  Wire.failRegister = 5;
  fl.setBrightness(25);
  assert(Wire.failRegister == -1 && Wire.regs == high);
  fl.setBrightness(25);
  const auto low = Wire.regs;
  assert((low[5] & 0x1f) == 0 && low[3] > high[3]);

  // In the other direction, the lower code must land before the current rises.
  Wire.failTimes = 2;
  Wire.failRegister = 3;
  fl.setBrightness(26);
  assert(Wire.failRegister == -1 && Wire.regs == low);
  fl.setBrightness(26);
  assert(Wire.regs == high);

  fl.setBrightness(5);
  fl.setColorTemperature(50);
  const auto blend = Wire.regs;
  assert(warmLight() > 0 && coolLight() > 0);
  fl.off();
  assert(!Wire.visible());
  fl.on();
  assert(Wire.visible() && Wire.regs == blend);
  testSingleFailures();
  assert(Wire.rejectedWrites == 0);
  std::puts("EEGO A4 frontlight: warmth sweep, current switching, I2C failures and off/on passed");
}
