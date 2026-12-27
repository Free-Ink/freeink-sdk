// One-shot X4 Pro UC8179 bench. No application firmware links this code.
#include "motion.h"
#include <Arduino.h>
#include <BoardConfig.h>
#include <XteinkDetect.h>
#include <driver/Uc8179Driver.h>
#include <esp_random.h>

using namespace freeink;
using namespace motion;
namespace {
// Bench profiles only. Hold the shorter transition for the remaining frames.
constexpr uint8_t blackFrames = 4, whiteFrames = 5;
static_assert(blackFrames > 0 && blackFrames <= whiteFrames &&
              whiteFrames <= 5);

EpdBus bus;
Uc8179Driver panel;
Track track;
uint8_t page[motion::size], nextPage[motion::size];
bool supported, ran;

void reg(uint8_t cmd, uint8_t value) { bus.cmdData(cmd, &value, 1); }

void window() {
  // PT_SCAN=0 confines gate scanning to this window (UC8179 R90h).
  uint8_t rect[9] = {};
  const int bounds[] = {track.left, track.right, track.top, track.bottom};
  for (int i = 0; i < 4; ++i) {
    rect[2 * i] = bounds[i] >> 8;
    rect[2 * i + 1] = bounds[i] & 255;
  }
  bus.cmdData(0x90, rect, sizeof(rect));
}

void fastMode() {
  const auto &cfg = uc8179DefaultConfig();
  bus.cmdData2(0x50, cfg.cdiActive, 7);
  reg(0xe0, cfg.ccset);
  reg(0xe5, cfg.tssetFast);
  bus.cmdData2(0x00, cfg.psr0, 0x48);
  reg(0x03, 0);
  reg(0xe1, cfg.gateScan);
  reg(0x30, 0x0f); // UC8179 PLL 200 Hz for this burst only.
  // UC8179 KW selectors: 01 lightens, 10 darkens, 00 and 11 hold.
  for (uint8_t cmd = 0x20; cmd <= 0x24; ++cmd) {
    uint8_t lut[42] = {0, whiteFrames, 0, 0, 0, 1};
    if (cmd == 0x22)
      lut[0] = 0x80;
    if (cmd == 0x23) {
      lut[0] = 0x40;
      lut[1] = blackFrames;
      lut[2] = whiteFrames - blackFrames;
    }
    bus.cmdData(cmd, lut, sizeof(lut));
  }
}

bool scan(uint32_t &busyUs) {
  if (bus.isBusy())
    return false;
  bus.cmd(0x91);
  window();
  bus.cmdData(0x10, track.dark, track.bytes);
  window();
  bus.cmdData(0x13, track.light, track.bytes);
  window();
  bus.cmd(0x12);
  const auto start = micros();
  while (!bus.isBusy()) {
    if (micros() - start > 50000)
      return false;
  }
  while (bus.isBusy()) {
    if (micros() - start > 500000)
      return false;
    delayMicroseconds(50);
  }
  busyUs = micros() - start;
  bus.cmd(0x92);
  return true;
}

void run() {
  void *storage = ps_malloc(sizeof(Ink));
  auto *ink = storage ? new (storage) Ink : nullptr;
  auto *cache = static_cast<uint8_t *>(ps_malloc(steps * motion::size));
  if (!cache || !ink) {
    free(cache);
    free(ink);
    Serial.println("ABORT no frame cache");
    return;
  }
  const uint32_t seed = esp_random();
  Serial.printf("seed=%08lx\n", (unsigned long)seed);
  render(page, 0, seed);
  uint32_t paint[steps] = {};
  memcpy(nextPage, page, sizeof(page));
  for (int i = 0; i < steps; ++i) {
    auto t = micros();
    render(nextPage, i + 1, seed, true);
    paint[i] = micros() - t;
    memcpy(cache + i * motion::size, nextPage, sizeof(page));
    delay(1);
  }
  const auto &p = BoardConfig::ACTIVE.display;
  bus.begin({p.sclk, p.mosi, p.cs, p.dc, p.rst, p.busy}, panel.spiHz(),
            panel.busyPolarity());
  panel.begin(bus);
  // Give the first titles the same drive history as the scrolled ones.
  memcpy(nextPage, page, sizeof(page));
  clearRegion(nextPage, true, seed);
  panel.display(bus, nextPage, nullptr, RefreshMode::Full, false);
  fastMode();
  uint32_t setupBusy = 0;
  ink->init(nextPage);
  for (int pass = 0; pass < 4; ++pass) {
    if (track.plan(*ink, page) && scan(setupBusy))
      continue;
    free(ink);
    bus.reset(50);
    free(cache);
    Serial.println("ABORT initial list");
    return;
  }
  delay(350);
  constexpr uint32_t period = 1000000 / 30;
  uint32_t times[steps] = {}, busy[steps] = {}, starts[steps] = {};
  int count = 0;
  bool fault = false;
  const auto start = micros();
  for (; count < steps && micros() - start < 3000000; ++count) {
    const auto t = micros();
    starts[count] = t - start;
    memcpy(nextPage, cache + count * motion::size, sizeof(page));
    if (!track.plan(*ink, nextPage) || !scan(busy[count])) {
      fault = true;
      break;
    }

    times[count] = micros() - t;
    if (count + 1 < steps) {
      while (micros() - t < period)
        delay(1);
    }
  }
  const auto elapsed = micros() - start;
  int settle = 0;
  while (!fault && settle < 5 && micros() - start < 3000000 &&
         track.plan(*ink, nextPage)) {
    if (!scan(setupBusy))
      fault = true;
    ++settle;
  }
  free(ink);
  free(cache);
  if (fault) {
    // Abort instead of issuing more refreshes with an unknown BUSY state.
    bus.reset(50);
    Serial.printf("ABORT scans=%d elapsed_us=%lu\n", count,
                  (unsigned long)elapsed);
    return;
  }
  reg(0x30, 0x06); // Restore the SDK 50 Hz clock before the full refresh.
  delay(650);
  memset(page, 255, sizeof(page));
  panel.display(bus, page, nullptr, RefreshMode::Full, true);
  Serial.printf("settle=%d ", settle);
  Serial.printf("black=%u white=%u ", blackFrames, whiteFrames);
  Serial.printf("%s scans=%d elapsed_us=%lu\n",
                count == steps ? "DONE" : "LIMIT", count,
                (unsigned long)elapsed);
  Serial.println("start_us,scan_us,busy_us,paint_us");
  for (int i = 0; i < count; ++i) {
    Serial.printf("%lu,%lu,%lu,%lu\n", (unsigned long)starts[i],
                  (unsigned long)times[i], (unsigned long)busy[i],
                  (unsigned long)paint[i]);
  }
}
} // namespace

void setup() {
  BoardConfig::holdPowerRails();
  Serial.begin(115200);
  Serial.setTimeout(150);
  const bool detected = applyXteinkDisplayController();
  const auto &diag = getXteinkDisplayProbeDiag();
  supported = detected && diag.valid && diag.promoted && diag.ver[0] == 0 &&
              diag.ver[1] == 0 &&
              (diag.ver[2] == 0x01 || diag.ver[2] == 0x40) &&
              BoardConfig::ACTIVE.displayController ==
                  BoardConfig::DisplayController::UC8179;
}

void loop() {
  if (Serial.available()) {
    String command = Serial.readStringUntil('\n');
    command.trim();
    const auto &d = getXteinkDisplayProbeDiag();
    Serial.printf("X4PRO VER=%02X %02X %02X %02X %02X FLG=%02X %s\n", d.ver[0],
                  d.ver[1], d.ver[2], d.ver[3], d.ver[4], d.flg,
                  !supported ? "BLOCKED"
                  : ran      ? "FINISHED"
                             : "UC8179 READY");
    if (supported && !ran && command == "RUN") {
      ran = true;
      run();
    }
  }
  delay(10);
}
