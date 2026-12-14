#include <cassert>

#include "driver/UcVcom.h"

using namespace freeink;

int main() {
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
