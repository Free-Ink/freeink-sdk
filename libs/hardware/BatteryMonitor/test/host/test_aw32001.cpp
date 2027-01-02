// Picco units with an Awinic AW32001 charger at 0x49 in place of the profile's
// SGM41562 at 0x03 (crosspoint-reader#4631): status comes from the AW32001's REG08
// (CHG_STAT [4:3], PG_STAT bit 1), nothing is polled at 0x03 after the first
// check, and configureCharger() only turns the watchdog off, enables charging and
// clears EN_HIZ. Any single transfer of that may be lost: the charger is set up all
// the same.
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
unsigned attempts = 0;  // transfers asked for at any address
// Transfers with the AW32001, and the one to lose (0 = none).
unsigned transfers = 0;
unsigned lostTransfer = 0;
bool lostTwice = false;  // its repeat too
bool lost() {
  ++transfers;
  return transfers == lostTransfer || (lostTwice && transfers == lostTransfer + 1);
}

// Charging off and the watchdog on, as the charger powers up.
void powerUp() {
  regs[0x01] = 0xAC;
  regs[0x02] = 0x0F;
  regs[0x04] = 0xA3;
  regs[0x05] = 0x7A;
  regs[0x06] = 0xC0;
  regs[0x0B] = 0x00;
}
}  // namespace

bool hostI2cWrite(const uint8_t addr, const std::vector<uint8_t>& bytes) {
  ++attempts;
  if (addr == 0x03) ++sgmAttempts;
  if (addr != 0x49 || !present || bytes.size() != 2 || bytes[0] >= sizeof(regs)) return false;
  if (lost()) return false;
  ++writes;
  regs[bytes[0]] = bytes[1];
  return true;
}
bool hostI2cRead(const uint8_t addr, const uint8_t reg, uint8_t* out, const size_t length) {
  ++attempts;
  if (addr == 0x03) {
    ++sgmAttempts;
    return false;
  }
  if (addr != 0x49 || !present || length != 1 || reg >= sizeof(regs)) return false;
  if (lost()) return false;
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

  // The SGM41562 is looked for at the start only, not on every poll.
  CHECK(sgmAttempts == 2);
  awReads = 0;
  regs[0x08] = 0x1A;
  hostAdcMv = 2140;
  const auto full = bm.readStatus();
  CHECK(full.chargeCompleteKnown && full.chargeComplete && full.externalPower && !full.charging);
  CHECK(full.chargerStatus == 0x1A);
  CHECK(awReads == 1 && sgmAttempts == 2);

  // Setup: power-on defaults (datasheet reset values) leave charging disabled.
  // Only the watchdog bits, CEB and EN_HIZ change; voltage, current and the
  // SGM41562 steps are not written.
  powerUp();
  CHECK(BatteryMonitor::configureCharger());
  CHECK(regs[0x05] == 0x1A);  // watchdog off, other bits kept
  CHECK(regs[0x01] == 0xA4);  // CEB cleared: charging enabled
  CHECK(regs[0x02] == 0x0F && regs[0x04] == 0xA3 && regs[0x06] == 0xC0);
  CHECK(writes == 2);
  CHECK(BatteryMonitor::configureCharger());  // already set: no writes
  CHECK(writes == 2);
  CHECK(!BatteryMonitor::enterShipMode());
  CHECK(writes == 2 && regs[0x06] == 0xC0);

  // Registers read from a retail Picco that never charged: charging enabled and
  // the watchdog off, but EN_HIZ left set. Only that bit changes.
  const uint8_t stuck[] = {0x9F, 0x15, 0x3E, 0x91, 0xC9, 0x1A, 0xC0, 0x38, 0x60, 0x60, 0x49, 0x7F};
  for (size_t i = 0; i < sizeof(stuck); ++i) regs[i] = stuck[i];
  writes = 0;
  CHECK(BatteryMonitor::configureCharger());
  CHECK(regs[0x01] == 0x05);  // EN_HIZ cleared, other bits kept
  CHECK(writes == 1);
  for (size_t i = 0; i < sizeof(stuck); ++i) CHECK(i == 0x01 || regs[i] == stuck[i]);
  CHECK(BatteryMonitor::configureCharger());  // already set: no writes
  CHECK(writes == 1);

  // Setup is asked for once, at boot: whichever transfer is lost, the check of the chip among them, charging is on
  // after it.
  powerUp();
  activeChargerState = {};
  transfers = 0;
  CHECK(BatteryMonitor::configureCharger());
  const unsigned sound = transfers;
  CHECK(sound == 5);  // chip ID, then a read and a write for each of the two registers
  for (lostTransfer = 1; lostTransfer <= sound; ++lostTransfer) {
    powerUp();
    activeChargerState = {};
    transfers = 0;
    CHECK(BatteryMonitor::configureCharger());
    CHECK(transfers == sound + 1);
    CHECK(regs[0x05] == 0x1A && regs[0x01] == 0xA4);
    CHECK(regs[0x02] == 0x0F && regs[0x04] == 0xA3 && regs[0x06] == 0xC0);
  }
  lostTransfer = 0;

  // The bus dead at boot, for the check of the chip too: the setup is still owed, and done by the next call that gets
  // through. Before, the reader took the charger for an SGM41562 from then on.
  CHECK(!BatteryMonitor::chargerSetupOwed());
  powerUp();
  activeChargerState = {};
  present = false;
  CHECK(!BatteryMonitor::configureCharger());
  CHECK(BatteryMonitor::chargerSetupOwed());
  // Until then a status read looks for neither chip again.
  attempts = 0;
  CHECK(!bm.readStatus().chargingKnown);
  CHECK(attempts == 1);
  present = true;
  regs[0x08] = 0x0A;
  CHECK(BatteryMonitor::chargerSetupOwed());
  CHECK(BatteryMonitor::configureCharger());
  CHECK(!BatteryMonitor::chargerSetupOwed());
  CHECK(bm.isCharging());
  CHECK(regs[0x05] == 0x1A && regs[0x01] == 0xA4);

  // Both tries of any one transfer lost: owed as well.
  for (lostTransfer = 1; lostTransfer <= sound; ++lostTransfer) {
    powerUp();
    activeChargerState = {};
    transfers = 0;
    lostTwice = true;
    CHECK(!BatteryMonitor::configureCharger());
    CHECK(BatteryMonitor::chargerSetupOwed());
    lostTwice = false;
    CHECK(BatteryMonitor::configureCharger());
    CHECK(!BatteryMonitor::chargerSetupOwed());
    CHECK(regs[0x05] == 0x1A && regs[0x01] == 0xA4);
  }
  lostTransfer = 0;

  // No charger at all: a call is two tries at each address, a status read one at the profile's.
  activeChargerState = {};
  present = false;
  for (int call = 0; call < 3; ++call) {
    attempts = 0;
    CHECK(!BatteryMonitor::configureCharger());
    CHECK(BatteryMonitor::chargerSetupOwed());
    CHECK(attempts == 4);
    attempts = 0;
    CHECK(!bm.isExternalPowerPresent(&known) && !known);
    CHECK(!bm.readStatus().chargingKnown);
    CHECK(!bm.isCharging());
    CHECK(attempts == 3);
  }

  std::printf("%d checks, %d failures\n", checksRun, checksFailed);
  return checksFailed == 0 ? 0 : 1;
}
