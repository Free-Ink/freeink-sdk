#!/usr/bin/env python3
"""Run A4 refresh-policy checks against the real driver with a recording bus."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
SOURCE = HERE.parents[1] / "src"
with tempfile.TemporaryDirectory(prefix="uc8279c-a4-test-") as directory:
    root = Path(directory)
    for folder in ("driver", "bus", "lut"):
        (root / folder).mkdir()
    for name in ("Uc8279cA4Driver.cpp", "Uc8279cA4Driver.h", "PanelDriver.h", "UcVcom.h", "UcVcom.cpp"):
        shutil.copy2(SOURCE / "driver" / name, root / "driver" / name)
    shutil.copy2(SOURCE / "lut/Uc8279cA4Luts.h", root / "lut/Uc8279cA4Luts.h")
    shutil.copy2(SOURCE.parent / "include/GrayscaleCapabilities.h", root / "GrayscaleCapabilities.h")
    panel = root / "driver/PanelDriver.h"
    panel.write_text(panel.read_text().replace("../../include/GrayscaleCapabilities.h", "../GrayscaleCapabilities.h"))
    (root / "Arduino.h").write_text('''#pragma once
#include <cstdint>
#include <cstddef>
#include <cstdio>
#define HIGH 1
#define LOW 0
inline void digitalWrite(int, int) {}
#define PROGMEM
#define log_e(...) std::fprintf(stderr, __VA_ARGS__)
inline unsigned long& fakeMillis() { static unsigned long t; return t; }
inline unsigned long millis() { return ++fakeMillis(); }
inline void delay(unsigned long) {}
inline int digitalRead(int) { return 0; }
''')
    (root / "BoardConfig.h").write_text('''#pragma once
namespace BoardConfig {
inline struct { unsigned short displayWidth=768, displayHeight=552; unsigned displaySpiHz=0; } ACTIVE;
}
''')
    (root / "bus/EpdBus.h").write_text('''#pragma once
#include <cstdint>
#include <cstddef>
#include <vector>
#include <Arduino.h>
#include <cassert>
namespace freeink {
enum class BusyPolarity { ActiveLow };
class EpdBus {
  uint8_t command=0;
public:
  unsigned refreshes=0, powerOffs=0, powerOns=0, deepSleeps=0, panelSettings=0;
  std::vector<uint8_t> commands, lut21, lut22, lut23, lut24;
  uint8_t interval=0, vcom=0;
  size_t lutBytes=0;
  std::vector<std::vector<uint8_t>> lut20s;
  std::vector<uint8_t> oldPlane, newPlane, oldAtRefresh, newAtRefresh, oldAtPrevRefresh, newAtPrevRefresh;
  void cmd(uint8_t c) {
    command=c;
    commands.push_back(c);
    if(c==0x00) ++panelSettings;
    if(c==0x04) ++powerOns;
    if(c==0x07) ++deepSleeps;
    if(c==0x10) oldPlane.clear();
    if(c==0x13) newPlane.clear();
    if(c==0x02) ++powerOffs;
    if(c==0x12) {
      ++refreshes;
      oldAtPrevRefresh=oldAtRefresh;
      newAtPrevRefresh=newAtRefresh;
      busyPolls=busyPollsPerRefresh;
      oldAtRefresh=oldPlane;
      newAtRefresh=newPlane;
    }
  }
  void cmdData(uint8_t c, const uint8_t* p, size_t n) {
    if(c==0x82 && n==1) vcom=*p;
    if(c==0x50 && n==1) interval=*p;
    if(c==0x21) lut21.assign(p,p+n);
    if(c==0x22) lut22.assign(p,p+n);
    if(c==0x23) lut23.assign(p,p+n);
    if(c==0x24) lut24.assign(p,p+n);
    if(c==0x20) { lutBytes=n; lut20s.emplace_back(p, p+n); }
    cmd(c);
  }
  void fillPlane(uint8_t c, uint8_t value, uint16_t height, uint16_t widthBytes) {
    cmd(c);
    (c==0x10 ? oldPlane : newPlane).assign(size_t(height)*widthBytes,value);
  }
  enum class WaitResult { Complete, Missing, Stuck };
  WaitResult result = WaitResult::Complete;
  unsigned duration=0, reads=0;
  uint8_t sample=0;
  void readHalfDuplex(uint8_t c, uint8_t* p, size_t n) {
    assert(command==0x80 && c==0x81 && n==1);
    ++reads;
    *p=sample;
  }
  void waitBusy(const char*) { fakeMillis()+=duration; }
  WaitResult waitActiveLow(const char* tag, uint16_t missing, uint16_t timeout) {
    ++busyWaits;
    busyPolls=0;
    fakeMillis()+=result==WaitResult::Missing ? missing : duration;
    return result;
  }
  // BUSY reads asserted for this many polls after each refresh command.
  unsigned busyPollsPerRefresh=0, busyWaits=0;
  mutable unsigned busyPolls=0;
  bool isBusy() const { if(busyPolls==0) return false; --busyPolls; return true; }
  struct Pins { int8_t rst=0; };
  Pins pins() const { return {}; }
  struct Txn { EpdBus* b; void writeBytes(const uint8_t* p, size_t n) { b->rawWriteBytes(p, n); } };
  Txn beginTxn() { return {this}; }
  void rawWriteBytes(const uint8_t* p, size_t n) {
    if(command==0x10 || command==0x13) {
      auto& plane=command==0x10 ? oldPlane : newPlane;
      plane.insert(plane.end(),p,p+n);
    }
  }
};
}
''')
    (root / "esp_heap_caps.h").write_text("""#pragma once
#include <cstdlib>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
inline int failOnAllocation = 0;
inline void* heap_caps_malloc(size_t n, int) {
  if (failOnAllocation > 0 && --failOnAllocation == 0) return nullptr;
  return malloc(n);
}
""")
    # Auto-measure stand-in: three recorded readings whose median is what the
    # controller read on a bench unit; each refresh records one more.
    (root / "UcVcomFake.cpp").write_text("""#include "driver/UcVcom.h"
namespace freeink {
unsigned vcomRecords = 0, sampleIndex = 0, failAt = 0, saves = 0;
bool saveOk = true;
bool ucvcom::measureA4(EpdBus&, uint8_t& value, bool manual) {
  if (!manual) { value=0x3c; return true; }
  const auto window=A4_WINDOW;
  constexpr uint8_t samples[] = {0x45, 0x43, 0x44};
  value = samples[sampleIndex++];
  return sampleIndex != failAt && validReading(value, 10260, window);
}
bool ucvcom::saveCalibration(const uint8_t (&values)[3]) {
  ++saves;
  return saveOk && values[0] == 0x44 && values[1] == 0x43 && values[2] == 0x45;
}
uint8_t ucVcomFromHistory(uint8_t) { return 0x3c; }
bool ucvcom::record(uint8_t) {
  ++vcomRecords;
  return true;
}
}
""")
    exe = root / "test_uc8279c_a4"
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-Wall", "-Wextra",
                    "-Wno-unused-parameter", "-I"+str(root), str(HERE / "test_uc8279c_a4.cpp"),
                    str(root / "driver/Uc8279cA4Driver.cpp"), str(root / "UcVcomFake.cpp"), "-o", str(exe)], check=True)
    for failed_buffer in (1, 2):
        subprocess.run([str(exe), str(failed_buffer)], check=True)
    (root / "nvs.h").write_text("""#pragma once
using nvs_handle_t = int;
constexpr int ESP_OK=0, NVS_READONLY=0, NVS_READWRITE=1;
inline int nvs_open(const char*, int, int*) { return -1; }
inline int nvs_get_blob(int, const char*, void*, size_t*) { return -1; }
inline int nvs_set_blob(int, const char*, const void*, size_t) { return -1; }
inline int nvs_commit(int) { return -1; }
inline void nvs_close(int) {}
""")
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-Wall", "-I"+str(root),
                    str(HERE / "test_a4_vcom.cpp"), str(root / "driver/UcVcom.cpp"), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
