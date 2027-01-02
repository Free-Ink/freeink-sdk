#!/usr/bin/env python3
"""Compile the real UC8253 X3 driver with a recording bus and host Arduino shims."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
SOURCE = HERE.parents[1] / "src"
with tempfile.TemporaryDirectory(prefix="uc8253_power-test-") as directory:
    root = Path(directory)
    for folder in ("driver", "bus", "lut"):
        (root / folder).mkdir()
    for name in ("Uc8253X3Driver.cpp", "Uc8253X3Driver.h", "PanelDriver.h"):
        shutil.copy2(SOURCE / "driver" / name, root / "driver" / name)
    shutil.copy2(SOURCE / "lut/Uc8253X3Luts.h", root / "lut/Uc8253X3Luts.h")
    shutil.copy2(SOURCE / "lut/UltraChipDirectGrayLuts.h", root / "lut/UltraChipDirectGrayLuts.h")
    shutil.copy2(SOURCE.parent / "include/GrayscaleCapabilities.h", root / "GrayscaleCapabilities.h")
    panel = root / "driver/PanelDriver.h"
    panel.write_text(panel.read_text().replace("../../include/GrayscaleCapabilities.h", "../GrayscaleCapabilities.h"))
    (root / "Arduino.h").write_text('''#pragma once
#include <cstdint>
#include <cstddef>
#include <cstdio>
#define HIGH 1
#define PROGMEM
#define log_e(...) std::fprintf(stderr, __VA_ARGS__)
inline unsigned long g_testMillis = 0;
inline bool advanceClock = true;
inline unsigned long millis() { return advanceClock ? ++g_testMillis : g_testMillis; }
inline void delay(unsigned long) {}
inline int digitalRead(int) { return 0; }
''')
    (root / "BoardConfig.h").write_text('''#pragma once
namespace BoardConfig {
inline struct { unsigned short displayWidth=792, displayHeight=528; unsigned displaySpiHz=0; } ACTIVE;
}
''')
    (root / "bus/EpdBus.h").write_text('''#pragma once
#include <cstdint>
#include <cstddef>
#include <vector>
#include <cstring>
namespace freeink {
enum class BusyPolarity { X3TwoPhase };
class EpdBus {
  uint8_t command=0;
public:
  std::vector<uint8_t> oldPlane, newPlane, lastBank, rawRegisters;
  std::vector<std::vector<uint8_t>> refreshBanks;
  unsigned powerOns=0, powerOffs=0, refreshes=0, pollingRefreshWaits=0, interruptWaits=0;
  void cmd(uint8_t c) {
    command=c;
    if(c == 2) ++powerOffs;
    if(c == 4) ++powerOns;
    if(c == 0x12) { ++refreshes; refreshBanks.push_back(lastBank); }
  }
  void cmdData2(uint8_t c, uint8_t a, uint8_t b) { cmd(c); data(a); data(b); }
  void data(uint8_t) {}
  void data(const uint8_t* p, size_t n) {
    if(n == 42 || n == 49) {
      if(command == 0x20) rawRegisters.clear();
      rawRegisters.push_back(command);
      if(command == 0x20) lastBank.assign(p,p+n);
    }
  }
  void cmdData(uint8_t c, const uint8_t* p, size_t n) { cmd(c); data(p,n); }
  void sendPlaneFlipped(uint8_t c, const uint8_t* p, uint16_t h, uint16_t wb) {
    (c == 0x10 ? oldPlane : newPlane).assign(p,p+size_t(h)*wb);
  }
  void fillPlane(uint8_t c, uint8_t v, uint16_t h, uint16_t wb) {
    (c == 0x10 ? oldPlane : newPlane).assign(size_t(h)*wb,v);
  }
  void reset(int) {}
  void waitBusy(const char* tag) { if (!std::strcmp(tag, " X3_DRF")) ++pollingRefreshWaits; }
  void waitRefreshComplete(const char*) { ++interruptWaits; }
  struct Pins { int8_t busy=0; };
  Pins pins() const { return {}; }
  struct Transaction { void writeBytes(const uint8_t*, size_t) {} void end() {} };
  Transaction beginTxn() { return {}; }
};
}
''')
    (root / "test.cpp").write_text("""
#include <cassert>
#include <vector>
#include <iostream>
#include "driver/Uc8253X3Driver.h"
int main() {
 freeink::EpdBus bus; freeink::Uc8253X3Driver d;
 const auto caps = d.grayscaleCapabilities();
 assert(caps.supported() && caps.stripUploads && !caps.asyncBase && !caps.stagingWhileBusy);
 assert(d.grayscaleCapabilities(freeink::GrayscaleMode::Direct).base == freeink::GrayscaleBase::Combined);
 std::vector<uint8_t> fb(792/8*528, 0xAA); d.begin(bus);
 // Rollback: both splash and first real screen clean; only the third paint is fast.
 assert(!d.supportsAsyncDisplay());
 assert(!d.displayStart(bus,fb.data(),nullptr,freeink::RefreshMode::Fast,false));
 assert(bus.refreshes == 2 && bus.pollingRefreshWaits == 2);
 assert(bus.oldPlane == fb && bus.newPlane == fb);
 d.displayFinish(bus,fb.data());
 assert(bus.refreshes == 2);
 d.display(bus,fb.data(),nullptr,freeink::RefreshMode::Fast,false);
 assert(bus.refreshes == 5 && bus.pollingRefreshWaits == 5);
 d.display(bus,fb.data(),nullptr,freeink::RefreshMode::Fast,false);
 assert(bus.refreshes == 6 && bus.pollingRefreshWaits == 6 && bus.interruptWaits == 0);
 assert(bus.powerOns == 1);
 d.display(bus,fb.data(),nullptr,freeink::RefreshMode::Full,false);
 assert(bus.powerOns == 1);
 d.display(bus,fb.data(),nullptr,freeink::RefreshMode::Half,true);
 d.display(bus,fb.data(),nullptr,freeink::RefreshMode::Fast,false);
 assert(bus.powerOns == 2);
 for (auto fallback : {freeink::RefreshMode::Half, freeink::RefreshMode::Fast}) {
   const auto before = bus.refreshes;
   d.beginGrayscale(bus, fb.data(), freeink::GrayscaleMode::Direct, fallback, false);
   d.copyGrayscaleLsb(bus, fb.data());
   d.copyGrayscaleMsb(bus, fb.data());
   assert(bus.refreshes == before);
   d.displayGray(bus, fb.data(), false, nullptr, true);
   assert(bus.refreshes == before + 1);
   const auto vcom = freeink::uc8253X3DefaultConfig().directGray->vcom;
   assert(bus.lastBank == std::vector<uint8_t>(vcom, vcom + 42));
   d.cleanupGrayscaleBuffers(bus, fb.data());
   d.display(bus,fb.data(),nullptr,freeink::RefreshMode::Full,false);
   assert(bus.newPlane == fb && bus.oldPlane == fb);
 }
 // Rollback: restored B/W RAM permits a differential gray base after an AA pass.
 d.display(bus,fb.data(),nullptr,freeink::RefreshMode::Fast,false);
 d.copyGrayscaleLsb(bus, fb.data());
 d.copyGrayscaleMsb(bus, fb.data());
 d.displayGray(bus, fb.data(), false, nullptr, false);
 d.cleanupGrayscaleBuffers(bus, fb.data());
 const auto before = bus.refreshes;
 d.beginGrayscale(bus, fb.data(), freeink::GrayscaleMode::Absolute, freeink::RefreshMode::Half, false);
 assert(bus.refreshes == before + 1 && bus.interruptWaits == 0);
 // Idle HV power-off: freeze clock for exact boundaries and unsigned millis() rollover.
 advanceClock = false;
 g_testMillis = ~0UL - 2500;
 d.display(bus, fb.data(), nullptr, freeink::RefreshMode::Fast, false);
 assert(!d.needsControllerIdle());
 const auto pofBefore = bus.powerOffs, ponBefore = bus.powerOns;
 g_testMillis += 1999;
 d.controllerIdle(bus);
 assert(bus.powerOffs == pofBefore);
 // A rapid turn restarts the 2 s timer across millis() wraparound.
 d.display(bus, fb.data(), nullptr, freeink::RefreshMode::Fast, false);
 g_testMillis += 1999;
 assert(!d.needsControllerIdle());
 d.controllerIdle(bus);
 assert(bus.powerOffs == pofBefore);
 ++g_testMillis;
 assert(d.needsControllerIdle());
 d.controllerIdle(bus);
 d.controllerIdle(bus);  // idempotent
 assert(bus.powerOffs == pofBefore + 1 && !d.needsControllerIdle());
 // Next fast turn after idle power-off keeps the fast differential bank (not Half).
 advanceClock = true;
 d.display(bus, fb.data(), nullptr, freeink::RefreshMode::Fast, false);
 assert(bus.powerOns == ponBefore + 1);
 const auto fastVcom = freeink::uc8253X3DefaultConfig().fast.vcom;
 assert(bus.lastBank == std::vector<uint8_t>(fastVcom, fastVcom + 42));
 // Must not power off mid-grayscale upload (lsbValid) or during a Direct gray pass.
 d.copyGrayscaleLsb(bus, fb.data());
 g_testMillis += 2000;
 assert(!d.needsControllerIdle());
 d.controllerIdle(bus);
 assert(bus.powerOffs == pofBefore + 1);
 d.cleanupGrayscaleBuffers(bus, fb.data());
 d.beginGrayscale(bus, fb.data(), freeink::GrayscaleMode::Direct, freeink::RefreshMode::Fast, false);
 g_testMillis += 2000;
 assert(!d.needsControllerIdle());
 d.controllerIdle(bus);
 assert(bus.powerOffs == pofBefore + 1);
 // Re-sync B/W before Turbo UI tests.
 d.display(bus, fb.data(), nullptr, freeink::RefreshMode::Full, false);
 const auto ultraVcom = freeink::uc8253X3DefaultConfig().ultra.vcom;
 const auto halfVcom = freeink::uc8253X3DefaultConfig().half.vcom;
 const auto preBwMidVcom = freeink::uc8253X3DefaultConfig().preBwMid.vcom;
 const auto bankEq = [](const std::vector<uint8_t>& actual, const uint8_t* expected) {
   return actual == std::vector<uint8_t>(expected, expected + 42);
 };
 // Default Fast UI mode stays off (_fast LUT, no pending maintenance).
 advanceClock = false;
 g_testMillis = 10000;
 d.display(bus, fb.data(), nullptr, freeink::RefreshMode::Fast, false);
 assert(bankEq(bus.lastBank, fastVcom));
 g_testMillis += 1200;
 assert(!d.hasPendingMaintenance());
 // Opt-in Fast UI mode uses _ultra only when not in reader mode, then settles via _half at 1.2 s.
 d.setFastUiMode(true);
 d.setReaderRefresh(true);
 d.display(bus, fb.data(), nullptr, freeink::RefreshMode::Fast, false);
 assert(bankEq(bus.lastBank, fastVcom));
 g_testMillis += 1200;
 assert(!d.hasPendingMaintenance());
 d.setReaderRefresh(false);
 g_testMillis = ~0UL - 500;  // test unsigned millis() wraparound for settle timer too
 d.display(bus, fb.data(), nullptr, freeink::RefreshMode::Fast, false);
 assert(bankEq(bus.lastBank, ultraVcom));
 g_testMillis += 1199;
 assert(!d.hasPendingMaintenance());
 ++g_testMillis;
 assert(d.hasPendingMaintenance());
 const auto refBeforeSettle = bus.refreshes;
 d.runMaintenance(bus);
 assert(bus.refreshes == refBeforeSettle + 1);
 assert(bankEq(bus.lastBank, halfVcom));
 assert(!d.hasPendingMaintenance());
 // Idle HV power-off timer resets on the settle refresh (needs a full 2 s after settle).
 g_testMillis += 1999;
 assert(!d.needsControllerIdle());
 ++g_testMillis;
 assert(d.needsControllerIdle());
 // Case 1a: a reader FAST after _ultra promotes to _half instead of dropping the settle.
 d.display(bus, fb.data(), nullptr, freeink::RefreshMode::Fast, false);
 assert(bankEq(bus.lastBank, ultraVcom));
 d.setReaderRefresh(true);
 const auto refBeforeReader = bus.refreshes;
 d.display(bus, fb.data(), nullptr, freeink::RefreshMode::Fast, false);
 assert(bus.refreshes == refBeforeReader + 1);
 assert(bankEq(bus.lastBank, halfVcom));
 g_testMillis += 1200;
 assert(!d.hasPendingMaintenance());
 // Subsequent reader FAST returns to _fast.
 d.display(bus, fb.data(), nullptr, freeink::RefreshMode::Fast, false);
 assert(bankEq(bus.lastBank, fastVcom));
 // Disabling Fast UI mode after _ultra also promotes the next FAST to _half.
 d.setReaderRefresh(false);
 d.display(bus, fb.data(), nullptr, freeink::RefreshMode::Fast, false);
 assert(bankEq(bus.lastBank, ultraVcom));
 d.setFastUiMode(false);
 d.display(bus, fb.data(), nullptr, freeink::RefreshMode::Fast, false);
 assert(bankEq(bus.lastBank, halfVcom));
 g_testMillis += 1200;
 assert(!d.hasPendingMaintenance());
 // Case 1b: displayGrayscaleBase after _ultra scrubs via _half before _preBwMid.
 d.setFastUiMode(true);
 d.display(bus, fb.data(), nullptr, freeink::RefreshMode::Fast, false);
 assert(bankEq(bus.lastBank, ultraVcom));
 bus.refreshBanks.clear();
 d.displayGrayscaleBase(bus, fb.data(), freeink::RefreshMode::Fast, false);
 assert(bus.refreshBanks.size() == 2);
 assert(bankEq(bus.refreshBanks[0], halfVcom));
 assert(bankEq(bus.refreshBanks[1], preBwMidVcom));
 g_testMillis += 1200;
 assert(!d.hasPendingMaintenance());
 // Case 2: gray sequence following plain _ultra (no beginGrayscale) must not be wiped by maintenance.
 d.display(bus, fb.data(), nullptr, freeink::RefreshMode::Fast, false);
 assert(bankEq(bus.lastBank, ultraVcom));
 d.copyGrayscaleLsb(bus, fb.data());
 g_testMillis += 1200;
 assert(!d.hasPendingMaintenance());  // mid-upload guard
 d.copyGrayscaleMsb(bus, fb.data());
 d.displayGray(bus, fb.data(), false, nullptr, false);
 d.cleanupGrayscaleBuffers(bus, fb.data());
 g_testMillis += 1200;
 assert(!d.hasPendingMaintenance());
 const auto refAfterGray = bus.refreshes;
 d.runMaintenance(bus);
 assert(bus.refreshes == refAfterGray);
 // Strip-upload gray sequence after _ultra also clears pending maintenance.
 d.display(bus, fb.data(), nullptr, freeink::RefreshMode::Fast, false);
 assert(bankEq(bus.lastBank, ultraVcom));
 d.writeGrayscalePlaneStrip(bus, freeink::GrayPlane::Lsb, fb.data(), 0, 16);
 d.writeGrayscalePlaneStrip(bus, freeink::GrayPlane::Msb, fb.data(), 0, 16);
 d.displayGray(bus, fb.data(), false, nullptr, false);
 d.cleanupGrayscaleBuffers(bus, fb.data());
 g_testMillis += 1200;
 assert(!d.hasPendingMaintenance());
 // deepSleep clears pending maintenance cleanly.
 d.display(bus, fb.data(), nullptr, freeink::RefreshMode::Fast, false);
 assert(bankEq(bus.lastBank, ultraVcom));
 d.deepSleep(bus);
 g_testMillis += 1200;
 assert(!d.hasPendingMaintenance());
 std::cout << "PASS: UC8253 rollback boot cleans, blocking polling, gray baseline, power, Turbo UI settle and Direct grayscale\\n";
}
""")
    exe = root / "test_uc8253_power"
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-Wall", "-Wextra",
                    "-Wno-unused-parameter", "-I"+str(root), str(root / "test.cpp"),
                    str(root / "driver/Uc8253X3Driver.cpp"), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
