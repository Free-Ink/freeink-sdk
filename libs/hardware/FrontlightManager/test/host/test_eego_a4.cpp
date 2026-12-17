#include <FrontlightManager.h>
#include <Logging.h>
#include <Wire.h>

#include <cassert>
#include <cmath>
#include <cstdio>

namespace {
// LM3630A exponential mapping, as in FrontlightManager::applyLm3630a().
float light(const uint8_t code) { return code < 4 ? 0.0f : std::pow(0.85f, 44.0f - (code + 1.0f) / 5.8f); }
}  // namespace

int main() {
  Wire.deviceAddress = BoardConfig::ACTIVE.i2cFrontlight.address;
  FrontlightManager fl;
  fl.begin();
  assert(fl.present());
  for (const unsigned brightness : {30u, 50u, 100u}) {
    fl.setBrightness(brightness);
    fl.setColorTemperature(0);
    const float total = light(Wire.regs[4]);
    assert(Wire.regs[3] == 0 && total > 0.0f);  // cool only
    float previousShare = 0.0f;
    for (unsigned warmth = 0; warmth <= 100; ++warmth) {
      fl.setColorTemperature(warmth);
      const float warm = light(Wire.regs[3]), cool = light(Wire.regs[4]);
      const float share = warm / (warm + cool);
      // Total light follows the brightness setting at every warmth.
      assert(std::fabs((warm + cool) / total - 1.0f) < 0.08f);
      // Warmth never steps backward.
      assert(share + 0.02f >= previousShare);
      previousShare = share;
      if (warmth == 50) assert(std::fabs(share - 0.5f) < 0.04f);
      // The middle of the slider leans warm: about 69% at 60 and 84% at 70.
      if (warmth == 60) assert(share > 0.64f && share < 0.74f);
      if (warmth == 70) assert(share > 0.79f && share < 0.89f);
      if (warmth == 40) assert(share > 0.26f && share < 0.36f);
      if (warmth == 100) assert(Wire.regs[4] == 0 && share == 1.0f);
    }
  }
  std::puts("EEGO A4 frontlight: constant total light and warm-leaning middle across the warmth slider passed");
}
