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
  unsigned powerOns=0, powerOffs=0, refreshes=0, pollingRefreshWaits=0, interruptWaits=0;
  // Per refresh: bit 0 set when DTM2 (new) was all white, bit 1 when DTM1 (old) was.
  std::vector<uint8_t> planesAtRefresh;
  static bool white(const std::vector<uint8_t>& p) { for (uint8_t b : p) if (b != 0xFF) return false; return !p.empty(); }
  void cmd(uint8_t c) {
    command=c; if(c == 2) ++powerOffs; if(c == 4) ++powerOns;
    if(c == 0x12) { ++refreshes; planesAtRefresh.push_back(uint8_t((white(newPlane) ? 1 : 0) | (white(oldPlane) ? 2 : 0))); }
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
 // Every anti-aliased page a reader draws is an overlay base, the gray pass and the RAM cleanup.
 // The base stays one differential refresh, page after page: a scrub there would flash each turn.
 const auto grayPass = [&](bool factoryMode) {
   d.copyGrayscaleLsb(bus, fb.data());
   d.copyGrayscaleMsb(bus, fb.data());
   d.displayGray(bus, fb.data(), false, nullptr, factoryMode);
 };
 for (int page = 0; page < 3; ++page) {
   const auto before = bus.refreshes;
   d.beginGrayscale(bus, fb.data(), freeink::GrayscaleMode::Overlay, freeink::RefreshMode::Fast, false);
   assert(bus.refreshes == before + 1);
   assert(bus.planesAtRefresh[before] == 0);                                  // no scrub
   grayPass(false);
   d.cleanupGrayscaleBuffers(bus, fb.data());
 }
 // An absolute base (a full-screen image, a sleep cover) scrubs the panel to white first, then runs
 // the differential from that white: two refreshes, the first with both planes white, the second with
 // the new frame against a white DTM1. As a plain differential it left the old screen in the image's
 // light grays (X3): a page with gray on the glass that the cleanup does not remove, and a B/W screen.
 const auto absoluteBaseScrubs = [&] {
   const auto before = bus.refreshes;
   d.beginGrayscale(bus, fb.data(), freeink::GrayscaleMode::Absolute, freeink::RefreshMode::Half, false);
   assert(bus.refreshes == before + 2);
   assert(bus.planesAtRefresh[before] == 3);                                  // the scrub: both planes white
   assert(bus.planesAtRefresh[before + 1] == 2);                              // the base, from a white DTM1
   assert(bus.oldPlane == fb);                                                // DTM1 mirrors the base again
   grayPass(true);
   d.cleanupGrayscaleBuffers(bus, fb.data());
 };
 absoluteBaseScrubs();                                                        // over the AA page
 d.display(bus,fb.data(),nullptr,freeink::RefreshMode::Half,false);
 absoluteBaseScrubs();                                                        // over a B/W screen
 // An overlay pass not cleaned up yet: the base reverts it, and the revert's scrub is the one scrub.
 d.display(bus,fb.data(),nullptr,freeink::RefreshMode::Half,false);
 d.beginGrayscale(bus, fb.data(), freeink::GrayscaleMode::Overlay, freeink::RefreshMode::Half, false);
 grayPass(false);                                                             // the gray bank stays loaded
 absoluteBaseScrubs();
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
 std::cout << "PASS: UC8253 cold power-on, warm Full, power-off/wake, absolute gray base scrubs, overlay base does not\\n";
}
""")
    exe = root / "test_uc8253_power"
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-Wall", "-Wextra",
                    "-Wno-unused-parameter", "-I"+str(root), str(root / "test.cpp"),
                    str(root / "driver/Uc8253X3Driver.cpp"), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
