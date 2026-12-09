// Picco units with an Awinic AW32001 charger at 0x49 in place of the profile's
// SGM41562 at 0x03 (crosspoint-reader#4631): status comes from the AW32001's REG08
// (CHG_STAT [4:3], PG_STAT bit 1), nothing is polled at 0x03 after the first
// check, and nothing is ever written to the AW32001.
#include <cstdio>
#include <vector>

#include "../../src/BatteryMonitor.cpp"

namespace {
int checksRun = 0;
int checksFailed = 0;
#define CHECK(condition)                                               \
  do {                                                                 \
    ++checksRun;                                                       \
    if (!(condition)) {                                                \
      ++checksFailed;                                                  \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #condition); \
    }                                                                  \
  } while (0)

uint8_t regs[16] = {};
bool present = true;
unsigned awReads = 0;
unsigned sgmAttempts = 0;
unsigned writes = 0;
}  // namespace

bool hostI2cWrite(const uint8_t addr, const std::vector<uint8_t>&) {
  if (addr == 0x03) ++sgmAttempts;
  ++writes;
  return false;  // the AW32001 must never be written; 0x03 never answers
}
bool hostI2cRead(const uint8_t addr, const uint8_t reg, uint8_t* out, const size_t length) {
  if (addr == 0x03) {
    ++sgmAttempts;
    return false;
  }
  if (addr != 0x49 || !present || length != 1 || reg >= sizeof(regs)) return false;
  ++awReads;
  *out = regs[reg];
  return true;
}

int main() {
  regs[0x0A] = 0x49;  // chip ID
  BatteryMonitor bm;
  bool known = false;

  struct Case {
    uint8_t reg08;
    bool charging;
    bool usb;
  } cases[] = {{0x40, false, false}, {0x0A, true, true}, {0x12, true, true}, {0x1A, false, true}, {0x18, false, false}};
  for (const Case& c : cases) {
    regs[0x08] = c.reg08;
    CHECK(bm.isCharging() == c.charging);
    CHECK(bm.isExternalPowerPresent(&known) == c.usb && known);
    const BatteryMonitor::Status s = bm.readStatus();
    CHECK(s.supported && s.chargingKnown && s.charging == c.charging);
    CHECK(s.externalPowerKnown && s.externalPower == c.usb);
  }

  // The failed SGM41562 check happens once, not on every poll.
  CHECK(sgmAttempts == 1);
  awReads = 0;
  regs[0x08] = 0x1A;
  hostAdcMv = 2140;
  const auto full = bm.readStatus();
  CHECK(full.chargeCompleteKnown && full.chargeComplete && full.externalPower && !full.charging);
  CHECK(full.chargerStatus == 0x1A);
  CHECK(awReads == 1 && sgmAttempts == 1);

  // Stock SGM41562 init and ship mode are not sent to the AW32001.
  regs[0x0B] = 0x00;
  CHECK(!BatteryMonitor::configureCharger());
  CHECK(!BatteryMonitor::enterShipMode());
  CHECK(writes == 0);

  present = false;
  CHECK(!bm.isExternalPowerPresent(&known) && !known);
  CHECK(!bm.readStatus().chargingKnown);

  std::printf("%d checks, %d failures\n", checksRun, checksFailed);
  return checksFailed == 0 ? 0 : 1;
}
