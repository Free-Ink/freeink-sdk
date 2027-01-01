#!/usr/bin/env python3
"""Check SquidDriver's refresh choices, pixel mapping and VCOM storage without hardware.

Compiles those parts of the production source against small stand-ins.
"""
from pathlib import Path
import os
import subprocess
import tempfile

SOURCE = (Path(__file__).resolve().parents[2] / "src/driver/SquidDriver.cpp").read_text()


def part(start, end):
    first = SOURCE.index(start)
    return SOURCE[first:SOURCE.index(end, first)]


CODE = r"""
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>

#define LOG_INF(...) ((void)0)
#define LOG_ERR(...) ((void)0)
constexpr const char* TAG = "test";

enum class RefreshMode : uint8_t { Full, Half, Fast };
struct {
  struct { uint8_t textDark = 4, textLight = 6, pictureDark = 5, pictureLight = 10; } greys;
} SQUID_PANEL;
enum squid_refresh_t { SQUID_REFRESH_FAST, SQUID_REFRESH_PARTIAL, SQUID_REFRESH_FULL, SQUID_REFRESH_CLEAR };
struct State {
  uint8_t* front = nullptr;
  uint8_t* lsb = nullptr;
  uint8_t* msb = nullptr;
  size_t imageBytes = 0;
  bool pictureTones = false;
  bool resyncPending = false;
  bool glassMatchesFront = false;
  bool glassDisturbed = false;
  bool started = false;
  int display = 0;
};
State state;
int glassFramesSet = 0;
void squid_display_set_glass(int, const uint8_t*) { ++glassFramesSet; }
void waitPass() {}
struct EpdBus {};
struct SquidDriver {
  void setGlassFrame(EpdBus& bus, const uint8_t* bw, bool inverted);
};

// NVS stand-in: integers by key.
using nvs_handle_t = int;
using esp_err_t = int;
enum { NVS_READONLY, NVS_READWRITE };
constexpr esp_err_t ESP_OK = 0;
std::map<std::string, int32_t> stored;
bool nvsWritable = true;
esp_err_t nvs_open(const char*, int mode, nvs_handle_t*) { return mode == NVS_READWRITE && !nvsWritable; }
void nvs_close(nvs_handle_t) {}
esp_err_t nvs_commit(nvs_handle_t) { return ESP_OK; }
esp_err_t nvs_set_i32(nvs_handle_t, const char* key, int32_t value) {
  assert(std::strlen(key) <= 15);  // the NVS limit
  stored[key] = value;
  return ESP_OK;
}
esp_err_t nvs_get_i32(nvs_handle_t, const char* key, int32_t* value) {
  if (!stored.count(key)) return 1;
  *value = stored[key];
  return ESP_OK;
}
""" + part("constexpr char kVcomNvsNamespace[]", "// The rails stay up") \
    + part("constexpr int kVcomMinMillivolts", "struct State") \
    + part("uint32_t g_expand[256]", "uint8_t* planeBuffer(") \
    + part("bool overlayGray()", "// ---- passes") \
    + part("bool planDraw(", "// Shows the front image") \
    + part("int loadStoredVcom()", "// No update may be running") \
    + part("void SquidDriver::setGlassFrame(", "void SquidDriver::deepSleep(") + r"""

squid_refresh_t planned(RefreshMode mode, uint32_t changed) {
  squid_refresh_t how;
  assert(planDraw(mode, changed, 1000, how));
  return how;
}

void testRefreshChoice() {
  state = {};
  squid_refresh_t how;
  assert(planned(RefreshMode::Full, 0) == SQUID_REFRESH_FULL);
  assert(planned(RefreshMode::Half, 0) == SQUID_REFRESH_FULL);
  assert(planned(RefreshMode::Fast, 250) == SQUID_REFRESH_FAST);
  assert(planned(RefreshMode::Fast, 251) == SQUID_REFRESH_PARTIAL);
  // Nothing to draw, but only once the glass is known to show the image.
  assert(planned(RefreshMode::Fast, 0) == SQUID_REFRESH_FAST);
  state.glassMatchesFront = true;
  assert(!planDraw(RefreshMode::Fast, 0, 1000, how));
  // A resync drives every pixel once.
  state.resyncPending = true;
  assert(planned(RefreshMode::Fast, 0) == SQUID_REFRESH_FULL && !state.resyncPending);
}

void testGray16Choice() {
  state = {};
  state.glassMatchesFront = true;
  squid_refresh_t how;
  assert(!planGray16(true, 0, 1000, false, how));
  assert(planGray16(true, 250, 1000, false, how) && how == SQUID_REFRESH_FAST);
  assert(planGray16(true, 250, 1000, true, how) && how == SQUID_REFRESH_PARTIAL);  // DU cannot reach a grey
  assert(planGray16(true, 251, 1000, false, how) && how == SQUID_REFRESH_PARTIAL);
  assert(planGray16(false, 0, 1000, false, how) && how == SQUID_REFRESH_FULL);
  state.resyncPending = true;
  assert(planGray16(true, 0, 1000, false, how) && how == SQUID_REFRESH_FULL && !state.resyncPending);
}

void testPixels() {
  state = {};
  buildExpandTable();
  alignas(4) uint8_t front[8] = {};
  state.front = front;
  state.imageBytes = sizeof(front);

  // 1 bit per pixel, leftmost in the top bit; the even pixel goes in the low nibble.
  const uint8_t frame[2] = {0x90, 0x00};
  assert(expandFrame(frame) == 1);
  assert(front[0] == 0x0F && front[1] == 0xF0 && front[2] == 0 && front[3] == 0 && front[4] == 0);
  assert(expandFrame(frame) == 0);
  assert(expandFrame(frame, true) == 2 && front[0] == 0xF0 && front[4] == 0xFF);

  // Both planes or the low one alone select dark grey; the high one alone light grey.
  uint8_t lsb[2] = {0x80, 0}, msb[2] = {0xC0, 0};
  assert(!overlayGray());
  state.lsb = lsb;
  state.msb = msb;
  expandFrame(frame);
  assert(overlayGray() && front[0] == ((SQUID_PANEL.greys.textLight << 4) | SQUID_PANEL.greys.textDark) && front[1] == 0xF0);
  state.pictureTones = true;
  assert(overlayGray() && front[0] == ((SQUID_PANEL.greys.pictureLight << 4) | SQUID_PANEL.greys.pictureDark));

  // 16 levels: 0 is white, 15 darkest, the left pixel in the high nibble.
  bool grayTargets = false;
  const uint8_t levels[8] = {0x0F, 0x30, 0, 0, 0, 0, 0, 0};
  std::memset(front, 0xFF, sizeof(front));
  assert(mapGray16Image(levels, grayTargets) == 2 && grayTargets);
  assert(front[0] == 0x0F && front[1] == 0xFC && front[2] == 0xFF);
  assert(mapGray16Image(levels, grayTargets) == 0 && !grayTargets);
  const uint8_t blackAndWhite[8] = {0x0F, 0x00, 0, 0, 0, 0, 0, 0};
  assert(mapGray16Image(blackAndWhite, grayTargets) == 1 && !grayTargets);
  assert(mapGray16Image(blackAndWhite, grayTargets, true) == 8 && front[0] == 0xF0 && front[7] == 0);
}

void testGlassFrame() {
  state = {};
  alignas(4) uint8_t front[4] = {};
  state.front = front;
  state.imageBytes = sizeof(front);
  state.started = true;
  EpdBus bus;
  const uint8_t frame[1] = {0xFF};
  // A calibration fades the glass, so it does not show the frame any more.
  state.glassDisturbed = true;
  SquidDriver().setGlassFrame(bus, frame, false);
  assert(glassFramesSet == 0 && !state.glassMatchesFront && front[0] == 0);
  state.glassDisturbed = false;
  SquidDriver().setGlassFrame(bus, frame, false);
  assert(glassFramesSet == 1 && state.glassMatchesFront && state.resyncPending && front[0] == 0xFF);
}

void testVcomStorage() {
  assert(loadStoredVcom() == 0);
  assert(storeNvsInt(kVcomNvsKey, 2100) && loadStoredVcom() == 2100);
  for (int32_t implausible : {0, 499, 5001}) {
    storeNvsInt(kVcomNvsKey, implausible);
    assert(loadStoredVcom() == 0);
  }
  for (int attempt = 0; attempt < kVcomAutoAttemptLimit; ++attempt) assert(claimAutoCalibration());
  assert(!claimAutoCalibration());
  // Uncounted attempts would repeat on every boot.
  stored.clear();
  nvsWritable = false;
  assert(!claimAutoCalibration());
}

int main() {
  testRefreshChoice();
  testGray16Choice();
  testPixels();
  testGlassFrame();
  testVcomStorage();
  std::puts("SQUID refresh choices, pixel mapping and VCOM storage passed");
}
"""

with tempfile.TemporaryDirectory(prefix="squid-policy-") as directory:
    program = Path(directory) / "test"
    (Path(directory) / "test.cpp").write_text(CODE)
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=address,undefined", str(program) + ".cpp", "-o", str(program)], check=True)
    subprocess.run([str(program)], check=True)
