#!/usr/bin/env python3
"""Exercise the real GrayReader driver's refresh selection with a recording GxEPD2 stub."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
LIB = HERE.parents[1]
DRIVER = LIB / "src/driver"

with tempfile.TemporaryDirectory(prefix="grayreader-display-") as directory:
    root = Path(directory)
    for folder in ("src/driver", "src/bus", "include", "gdeh"):
        (root / folder).mkdir(parents=True)
    for name in ("PanelDriver.h", "Gdeh0576t81Driver.h", "Gdeh0576t81Driver.cpp"):
        shutil.copyfile(DRIVER / name, root / "src/driver" / name)
    shutil.copyfile(LIB / "include/GrayscaleCapabilities.h", root / "include/GrayscaleCapabilities.h")
    (root / "src/bus/EpdBus.h").write_text('''#pragma once
namespace freeink {
enum class BusyPolarity { UcIdleHigh };
struct EpdBus {};
}
''')
    (root / "Arduino.h").write_text('''#pragma once
#include <cstddef>
#include <cstdint>
#include <initializer_list>
constexpr int LOW = 0, HIGH = 1, OUTPUT = 1, MSBFIRST = 1, SPI_MODE0 = 0;
inline unsigned long clockMs = 0;
inline int busyPin = HIGH;
inline void delay(unsigned ms) { clockMs += ms; }
inline unsigned long millis() { return clockMs; }
inline int digitalRead(int) { return busyPin; }
inline void digitalWrite(int, int) {}
inline void pinMode(int, int) {}
using gpio_num_t = int;
inline void gpio_hold_dis(gpio_num_t) {}
inline struct SerialStub {
  explicit operator bool() const { return false; }
  void println(const char*) {}
} Serial;
''')
    (root / "SPI.h").write_text('''#pragma once
struct SPISettings { SPISettings(unsigned, int, int) {} };
inline struct SPIStub { bool begin(int, int, int, int) { return true; } } SPI;
''')
    (root / "esp_heap_caps.h").write_text('''#pragma once
#include <cstdlib>
inline bool psramAvailable = false;
constexpr unsigned MALLOC_CAP_SPIRAM = 1, MALLOC_CAP_8BIT = 2;
inline void* heap_caps_malloc(size_t n, unsigned) { return psramAvailable ? malloc(n) : nullptr; }
''')
    (root / "BoardConfig.h").write_text('''#pragma once
#include <cstddef>
#include <cstdint>
#define FREEINK_DRIVER_GDEH0576T81 1
namespace BoardConfig {
struct Profile {
  int displayWidth, displayHeight;
  unsigned displaySpiHz;
  struct { int8_t sclk, mosi, cs, dc, rst, busy; } display;
  struct { int8_t cs, miso; } sd;
};
constexpr Profile GRAYREADER{920, 680, 4000000, {7, 9, 38, 39, 40, 44}, {42, 8}};
constexpr size_t panelBytes(const Profile& p) { return p.displayWidth / 8 * p.displayHeight; }
}
''')
    (root / "gdeh/GxEPD2_576_GDEH0576T81.h").write_text('''#pragma once
#include <Arduino.h>
#include <SPI.h>
#include <algorithm>
#include <cassert>

struct GxEPD2_576_GDEH0576T81 {
  static constexpr int WIDTH = 920, HEIGHT = 680, BYTES = WIDTH / 8 * HEIGHT;
  static inline unsigned full = 0, diff = 0, sleeps = 0, powerOffs = 0;
  static inline bool sleeping = false, missBusy = false;
  static inline uint8_t oldFirst = 0, oldLast = 0;
  void (*callback)(const void*) = nullptr;
  const void* context = nullptr;
  GxEPD2_576_GDEH0576T81(int, int, int, int) {}
  void selectSPI(SPIStub&, SPISettings) {}
  void init(int, bool, int, bool) { sleeping = false; }
  void setBusyCallback(void (*cb)(const void*), const void* ctx) { callback = cb; context = ctx; }
  void busy() {
    for (int i = 0; i < (missBusy ? 82 : 650); ++i) callback(context);
    missBusy = false;
  }
  void writeImageForFullRefresh(const uint8_t*, int, int, int, int) { sleeping = false; }
  void refresh(bool partial) { assert(!partial && !sleeping); ++full; busy(); }
  void drawNative(const uint8_t* old, const uint8_t* next, int x, int y, int w, int h) {
    assert(!sleeping && old != next && x == 0 && y == 0 && w == WIDTH && h == HEIGHT);
    oldFirst = old[0];
    oldLast = old[BYTES - 1];
    ++diff;
    busy();
  }
  void powerOff() { ++powerOffs; }
  void hibernate() { ++sleeps; sleeping = true; }
};
''')
    exe = root / "test_grayreader"
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-Wall", "-Wextra", "-Wno-unused-parameter",
                    "-I" + str(root), "-I" + str(root / "src/driver"), str(HERE / "test_grayreader.cpp"),
                    str(root / "src/driver/Gdeh0576t81Driver.cpp"), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
