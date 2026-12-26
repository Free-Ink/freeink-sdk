#include <array>
#include <cassert>
#include <cstdio>

#include <esp_heap_caps.h>
#include <gdeh/GxEPD2_576_GDEH0576T81.h>

#include "Gdeh0576t81Driver.h"
#include "PanelDriver.h"

using Panel = GxEPD2_576_GDEH0576T81;
using freeink::RefreshMode;

int main() {
  auto& driver = freeink::gdeh0576t81Driver();
  freeink::EpdBus bus;
  std::array<uint8_t, Panel::BYTES> frame{};
  const auto paint = [&](RefreshMode mode = RefreshMode::Fast, bool off = false) {
    driver.display(bus, frame.data(), nullptr, mode, off);
  };
  const auto check = [](unsigned full, unsigned diff, bool asleep) {
    assert(Panel::full == full && Panel::diff == diff && Panel::sleeping == asleep);
  };

  driver.begin(bus);
  driver.setReaderRefresh(true);
  paint();
  paint();
  check(2, 0, true);  // No PSRAM: never differential.

  psramAvailable = true;
  driver.begin(bus);
  driver.setReaderRefresh(false);
  paint();
  check(3, 0, true);  // UI always full and controller hibernates.

  driver.setReaderRefresh(true);
  frame.front() = 0x3c;
  frame.back() = 0xa5;
  paint();
  check(4, 0, false);  // First text page needs a full baseline.
  driver.setReaderRefresh(false);  // Page RAII scope ends, but no new paint.
  frame.fill(0x00);                // App may redraw or borrow its only framebuffer.
  driver.setReaderRefresh(true);
  paint();
  check(4, 1, false);
  assert(Panel::oldFirst == 0x3c && Panel::oldLast == 0xa5);
  frame.fill(0xff);
  paint();
  check(4, 2, false);
  assert(Panel::oldFirst == 0x00 && Panel::oldLast == 0x00);

  paint(RefreshMode::Half);  // Periodic cleanup.
  paint(RefreshMode::Full);  // Manual cleanup.
  check(6, 2, false);
  driver.requestResync(1);
  paint();
  check(7, 2, false);

  Panel::missBusy = true;  // A power-on pulse alone is not a display update.
  paint();
  check(8, 3, false);  // Failed differential immediately followed by a full refresh.
  paint(RefreshMode::Fast, true);
  check(9, 3, true);  // Explicit turn-off uses a clean full pass and hibernation.
  Panel::missBusy = true;
  paint();
  check(10, 3, true);  // Unconfirmed full refresh must not seed a baseline.
  paint();
  check(11, 3, false);
  driver.deepSleep(bus);
  check(11, 3, true);
  paint();
  check(12, 3, false);
  driver.setReaderRefresh(false);
  paint();
  check(13, 3, true);
  driver.setReaderRefresh(true);
  paint();
  check(14, 3, false);
  std::puts("GrayReader differential refresh and baseline checks passed");
}
