#include <cassert>
#include <nvs.h>

#include "driver/UcVcom.h"

using namespace freeink;

static void testHistoryRecovery() {
  constexpr uint8_t original[] = {0x3c, 0x3d, 0x3e};
  constexpr uint8_t replacement[] = {0x45, 0x43, 0x44};
  assert(ucVcomFromHistory(0x32) == 0x32);
  assert(ucvcom::saveCalibration(original));
  const auto saved = fakeNvs::history;
  assert(!fakeNvs::previous && ucVcomFromHistory(0x32) == 0x3d);

  fakeNvs::failBackup = true;
  assert(!ucvcom::saveCalibration(replacement));
  assert(fakeNvs::history == saved);
  fakeNvs::failBackup = false;
  fakeNvs::failReplacement = true;
  assert(!ucvcom::saveCalibration(replacement));
  assert(ucVcomFromHistory(0x32) == 0x3d);
  fakeNvs::reinitialize();
  assert(fakeNvs::history != saved && ucVcomFromHistory(0x32) == 0x3d);

  // A failed USB sleep update must preserve the same authoritative history.
  assert(!ucvcom::record(0x28));
  fakeNvs::reinitialize();
  assert(ucVcomFromHistory(0x32) == 0x3d);
  fakeNvs::failReplacement = false;
  assert(ucvcom::record(0x28));
  assert(!fakeNvs::previous && ucVcomFromHistory(0x32) == 0x3c);
  assert(ucvcom::saveCalibration(replacement));
  assert(ucVcomFromHistory(0x32) == 0x44);
}

int main() {
  testHistoryRecovery();
  EpdBus bus;
  uint8_t value = 0;
  bus.sample = 0x44;
  bus.result = EpdBus::WaitResult::Missing;
  assert(!ucvcom::measureA4(bus, value, false));
  assert(bus.reads == 0 && fakeMillis() >= 11000);
  fakeMillis() = 0;
  assert(ucvcom::measureA4(bus, value, true));
  assert(bus.reads == 1 && value == 0x44 && fakeMillis() >= 11000);
  for (auto invalid : {0, 1, 0x27, 0x47, 0xff}) {
    bus.sample = invalid;
    assert(!ucvcom::measureA4(bus, value, true));
  }
  bus.sample = 0x3e;
  bus.result = EpdBus::WaitResult::Stuck;
  const auto reads = bus.reads;
  assert(!ucvcom::measureA4(bus, value, true) && bus.reads == reads);
  bus.result = EpdBus::WaitResult::Complete;
  bus.duration = 100;
  assert(!ucvcom::measureA4(bus, value, true));
  bus.duration = 9300;
  assert(ucvcom::measureA4(bus, value, false) && value == 0x3e);
  bus.duration = 11500;
  assert(!ucvcom::measureA4(bus, value, true));
}
