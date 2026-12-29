// Seeed Sticky with the SSD2677 panel: CMD 0x70 probe, stock init table, OTP
// waveform latch per mode, full refresh old == new, rows bottom-to-top, fast
// refresh keeping the rails on.
#include <SPI.h>  // stub: counts shared-bus restarts
#include <esp_heap_caps.h>

#include <cassert>
#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>
#define private public
#include "FreeInkDisplay.h"
#include "src/driver/Ssd1677Driver.h"
#include "src/driver/Ssd2677Driver.h"
#include "src/lut/Ssd1677Luts.h"
#include "src/lut/Ssd2677Luts.h"
#undef private

using namespace freeink;
using Bytes = std::vector<uint8_t>;

static const Bytes* lastData(const EpdBus& bus, uint8_t command) {
  for (auto i = bus.writes.rbegin(); i != bus.writes.rend(); ++i)
    if (i->command == command) return &i->bytes;
  return nullptr;
}

static int count(const EpdBus& bus, uint8_t command) {
  int n = 0;
  for (const auto& w : bus.writes) n += w.command == command;
  return n;
}

static void expectPackedRows(Ssd2677Driver& driver) {
  const PanelGeometry g = driver.geometry();
  Bytes high(g.bufferSize), low(g.bufferSize);
  for (uint32_t i = 0; i < g.bufferSize; ++i) {
    high[i] = static_cast<uint8_t>(i >> 8);
    low[i] = static_cast<uint8_t>(i);
  }
  EpdBus bus;
  driver.sendPacked(bus, high.data(), low.data());
  assert(bus.writes.size() == 1 && bus.writes[0].command == 0x10 && bus.writes[0].transactions == 1);
  const auto& packed = bus.writes[0].bytes;
  assert(!bus.transaction && packed.size() == g.bufferSize * 2);
  size_t dest = 0;
  for (int row = g.height - 1; row >= 0; --row) {
    for (uint16_t x = 0; x < g.widthBytes; ++x) {
      const size_t source = row * g.widthBytes + x;
      uint16_t expected = 0;
      for (int bit = 7; bit >= 0; --bit) {
        expected = (expected << 2) | (((high[source] >> bit) & 1) << 1) | ((low[source] >> bit) & 1);
      }
      assert(packed[dest] == expected >> 8 && packed[dest + 1] == (expected & 0xFF));
      dest += 2;
    }
  }
}

int main(int argc, char** argv) {
  const bool originalPanel = argc > 1 && !strcmp(argv[1], "ssd1677");
  // An SSD2677 answers CMD 0x70 with 0x07 first; the probe restarts the shared
  // SPI bus on its existing pins (incl. the SD card's MISO) afterwards.
  static const uint8_t rev[3] = {0x07, 0x01, 0x01};
  if (!originalPanel) memcpy(fakePanelRev, rev, 3);
  FreeInkDisplay display(1, 2, 3, 4, 5, 6);
  assert(display.getControllerName() == nullptr && fakePanelCommand == -1 && fakeSpiRestarts == 0);
  display.selectDriver();
  const char* expected = originalPanel ? "SSD1677" : "SSD2677";
  assert(!strcmp(display.getControllerName(), expected));
  assert(fakePanelCommand == 0x70 && fakeSpiRestarts == 1);
  // The board profile still says SSD1677; diagnostics must follow the selected driver.
  assert(BoardConfig::ACTIVE.displayController == BoardConfig::DisplayController::SSD1677);
  assert(!strcmp(display.getControllerName(), expected) && fakeSpiRestarts == 1);
  if (originalPanel && argc > 2) {
    // Reader pages take one combined activation with the Sticky text table.
    auto& d = static_cast<Ssd1677Driver&>(ssd1677Driver());
    EpdBus bus;
    d.begin(bus);
    assert(fakeLargestHeapCapsRequest == 15 * 48000);
    Bytes base(48000, 0xFF), lsb(48000, 0), msb(48000, 0);
    base[0] = 0x1F;
    lsb[0] = 0x18;
    msb[0] = 0x08;
    d.display(bus, base.data(), nullptr, RefreshMode::Full, false);
    d.setReaderRefresh(true);
    assert(d.grayscaleCapabilities(GrayscaleMode::Overlay).base == GrayscaleBase::Combined);
    bus.clear();
    d.beginGrayscale(bus, base.data(), GrayscaleMode::Overlay, RefreshMode::Fast, false);
    d.copyGrayscaleLsb(bus, lsb.data());
    d.copyGrayscaleMsb(bus, msb.data());
    assert(bus.writes.empty());
    d.displayGray(bus, base.data(), true, nullptr, false);
    assert(*lastData(bus, 0x32) == Bytes(lut_sticky_text, lut_sticky_text + 105));
    assert(*lastData(bus, 0x2C) == Bytes({lut_sticky_text[109]}) && d._textAa.onPanel() && !d._isScreenOn);
    d.cleanupGrayscaleBuffers(bus, base.data());
    d.setReaderRefresh(false);
    bus.clear();
    d.display(bus, base.data(), nullptr, RefreshMode::Fast, false);
    assert(*lastData(bus, 0x22) == Bytes({0xFF}) && "back to the vendor partial sequence");
    std::puts("Sticky SSD1677: one-pass text AA passed");
    return 0;
  }
  if (originalPanel) {
    std::puts("Sticky SSD1677: detected controller identity passed");
    return 0;
  }
  assert(stickyHasSsd2677());

  auto& s = ssd2677Driver();
  assert(s.busyPolarity() == BusyPolarity::ActiveLowReady);

  EpdBus bus;
  fakeHeapCapsFail = argc > 1 && !strcmp(argv[1], "no-old-plane");
  s.begin(bus);
  if (argc > 1 && !strcmp(argv[1], "textaa")) {
    assert(fakeLargestHeapCapsRequest == 13 * 48000);
    auto& t = static_cast<Ssd2677Driver&>(s);
    Bytes base(48000, 0xFF), lsb(48000, 0), msb(48000, 0), next(48000, 0xFF);
    const size_t row0 = 479 * 200;  // rows go out bottom-to-top
    base[0] = 0x1F;  // 3 px black
    lsb[0] = 0x18;   // then 2 px gray
    msb[0] = 0x08;
    t.display(bus, base.data(), nullptr, RefreshMode::Full, false);
    t.display(bus, base.data(), nullptr, RefreshMode::Fast, false);  // leaves an OTP waveform latched
    t.setReaderRefresh(true);
    assert(t.grayscaleCapabilities(GrayscaleMode::Overlay).base == GrayscaleBase::Combined);
    for (int page = 0; page < 2; ++page) {
      bus.clear();
      if (page) bus.readBusy = [] { return true; };  // previous power-off still active
      t.beginGrayscale(bus, base.data(), GrayscaleMode::Overlay, RefreshMode::Fast, false);
      assert(bus.writes.back().command == 0x04 && t._powerSettling);
      if (page) assert(bus.busyWaitWriteCounts == std::vector<size_t>{0});
      const auto prepared = bus.writes.size();
      t.copyGrayscaleLsb(bus, lsb.data());
      t.copyGrayscaleMsb(bus, msb.data());
      assert(bus.writes.size() == prepared && !count(bus, 0x12) && "no separate B/W base");
      bus.readBusy = [first = true]() mutable { return std::exchange(first, false); };
      t.displayGray(bus, base.data(), false, nullptr, false);
      bus.readBusy = {};
      assert(bus.busyWaitWriteCounts.back() == prepared && bus.writes[prepared].command == 0x10);
      assert(count(bus, 0x04) == 1 && t._powerSettling && t._needsPowerOn);
      assert(!t._lsb && t._old[0] == 0x1f && t.canUpdateGrayscaleWindow());
      // Reset + init only when an OTP waveform was latched; never an OTP latch here.
      assert(count(bus, 0x00) == (page == 0) && count(bus, 0xE6) == 0 && count(bus, 0x12) == 1);
      assert(*lastData(bus, 0x20) == Bytes(lut_picco_se0400_text, lut_picco_se0400_text + 535));
      assert(bus.writes.back().command == 0x02 && "text page powers off");
      // 3 px black (00), 2 px gray (01), 3 px white: driven (11) on the first
      // page, held (10) once the previous page left them white.
      const Bytes* data = lastData(bus, 0x10);
      const uint8_t white = page == 0 ? 0xFF : 0xAA;
      assert(data && (*data)[row0] == 0x01 && (*data)[row0 + 1] == (0x40 | (white & 0x3F)) && (*data)[0] == white);
    }
    t.cleanupGrayscaleBuffers(bus, base.data());
    t.setReaderRefresh(false);
    bus.clear();
    bus.readBusy = [] { return true; };
    t.display(bus, next.data(), nullptr, RefreshMode::Fast, false);
    bus.readBusy = {};
    assert(bus.busyWaitWriteCounts.at(0) == 0 && bus.busyWaitWriteCounts.at(1) == 0);  // settle, then reset
    assert(count(bus, 0x00) == 1 && *lastData(bus, 0xE6) == Bytes({0x19}) && "re-init, then the OTP partial");
    const Bytes* data = lastData(bus, 0x10);
    assert(data && (*data)[row0] == 0x55 && (*data)[row0 + 1] == 0x7F && "black and gray both driven white");

    // An explicit shutdown still waits, even on a reader page.
    t.setReaderRefresh(true);
    bus.clear();
    t.beginGrayscale(bus, base.data(), GrayscaleMode::Overlay, RefreshMode::Fast, false);
    t.copyGrayscaleLsb(bus, lsb.data());
    t.copyGrayscaleMsb(bus, msb.data());
    t.displayGray(bus, base.data(), true, nullptr, false);
    assert(bus.writes.back().command == 0x02 && bus.busyWaitWriteCounts.back() == bus.writes.size());
    assert(!t._powerSettling && t._needsPowerOn);

    bus.clear();
    assert(t.displayGrayscaleWindow(bus, next.data(), 0, 0, 8, 1));
    Bytes commands;
    for (const auto& w : bus.writes) commands.push_back(w.command);
    assert((commands == Bytes{0x10, 0x20, 0x04, 0x12, 0x02}));
    assert(bus.busyWaitWriteCounts.back() == bus.writes.size());

    // Missing planes: shut down the prepared panel without starting a refresh.
    bus.clear();
    t.preparePowerOn(bus);
    t.beginGrayscale(bus, base.data(), GrayscaleMode::Overlay, RefreshMode::Fast, false);
    t.displayGray(bus, base.data(), false, nullptr, false);
    assert(bus.writes.size() == 2 && bus.writes[0].command == 0x04 && bus.writes[1].command == 0x02);
    bus.clear();
    bus.readBusy = [] { return true; };
    t.deepSleep(bus);
    assert(bus.busyWaitWriteCounts == std::vector<size_t>{0});
    assert(bus.writes.size() == 1 && bus.writes.front().command == 0x07);
    std::puts("Sticky SSD2677: one-pass text AA passed");
    return 0;
  }
  // Wait after reset, panel setting and the final E9 command, exactly once
  // each. A second wait after E9 looks for a new BUSY pulse for 100 ms even
  // though no command was sent. AA reinitializes twice per steady-state turn.
  assert(bus.busyWaitWriteCounts == std::vector<size_t>({0, 1, 10}));
  if (fakeHeapCapsFail) {
    assert(static_cast<Ssd2677Driver&>(s)._old == nullptr);
    // Both black and the following white frame must use the full waveform
    // when there is no previous plane for a differential update.
    for (uint8_t color : {uint8_t{0x00}, uint8_t{0xFF}}) {
      Bytes page(48000, color);
      bus.clear();
      s.display(bus, page.data(), nullptr, RefreshMode::Fast, false);
      assert(*lastData(bus, 0xE6) == Bytes({0xEE}));
      assert(*lastData(bus, 0x10) == Bytes(96000, color));
      assert(count(bus, 0x02) == 1 && "fallback powers off after full refresh");
    }
    std::puts("Sticky SSD2677: previous-plane allocation failure uses full refresh");
    return 0;
  }
  assert(*lastData(bus, 0x00) == Bytes({0x2F, 0x0E}));
  assert(*lastData(bus, 0x61) == Bytes({0x03, 0x20, 0x02, 0xA8}));
  assert(*lastData(bus, 0x30) == Bytes({0x08}) && *lastData(bus, 0xE9) == Bytes({0x01}));
  assert(count(bus, 0x83) == 0 && count(bus, 0x20) == 0 && "no window, no LUT upload");
  expectPackedRows(static_cast<Ssd2677Driver&>(s));

  // First paint is forced FULL: OTP full waveform latched, old == new, power off.
  Bytes page(48000, 0xFF);
  page[0] = 0x0F;  // row 0: left 4 px black, right 4 px white
  bus.clear();
  s.display(bus, page.data(), nullptr, RefreshMode::Fast, false);
  assert(*lastData(bus, 0xE0) == Bytes({0x12}) && *lastData(bus, 0xE6) == Bytes({0xEE}) && count(bus, 0xA5) == 1);
  assert(count(bus, 0x20) == 0);
  const Bytes* data = lastData(bus, 0x10);
  assert(data && data->size() == 96000);
  const size_t row0 = static_cast<size_t>(479) * 100 * 2;  // rows go bottom-to-top
  assert((*data)[row0] == 0x00 && (*data)[row0 + 1] == 0xFF && "full: (0,0)x4 then (1,1)x4");
  assert((*data)[0] == 0xFF && "the bottom row (white) is sent first");
  assert(*lastData(bus, 0x12) == Bytes({0x00}) && count(bus, 0x02) == 1 && "full powers off");

  // Fast: the waveform changes, so stock re-runs init before latching it; data
  // diffs against the retained old plane; the rails stay on.
  Bytes white(48000, 0xFF);
  bus.clear();
  bool waited = false;
  bus.onRefreshWait = [&] {
    assert(bus.writes.back().command == 0x12);
    assert(!memcmp(static_cast<Ssd2677Driver&>(s)._old, white.data(), white.size()));
    waited = true;
  };
  s.display(bus, white.data(), nullptr, RefreshMode::Fast, false);
  assert(waited);
  bus.onRefreshWait = {};
  assert(count(bus, 0x00) == 1 && "waveform change re-inits the panel");
  assert(*lastData(bus, 0xE6) == Bytes({0x19}));
  data = lastData(bus, 0x10);
  assert((*data)[row0] == 0x55 && (*data)[row0 + 1] == 0xFF && "fast: (old 0, new 1)x4 then (1,1)x4");
  assert(count(bus, 0x02) == 0 && "fast keeps the rails on");

  // Another fast frame: same waveform, no re-init.
  bus.clear();
  s.display(bus, white.data(), nullptr, RefreshMode::Fast, false);
  assert(count(bus, 0x00) == 0 && *lastData(bus, 0xE6) == Bytes({0x19}));

  // A prepared power-on must settle before even the first OTP command.
  s.setReaderRefresh(true);
  s.display(bus, white.data(), nullptr, RefreshMode::Fast, true);
  assert(bus.writes.back().command == 0x02 && bus.busyWaitWriteCounts.back() == bus.writes.size());
  bus.clear();
  s.preparePowerOn(bus);
  s.preparePowerOn(bus);
  assert(bus.writes.size() == 1 && bus.writes.front().command == 0x04 && bus.waits == 0);
  bus.readBusy = [] { return true; };
  s.display(bus, white.data(), nullptr, RefreshMode::Fast, false);
  bus.readBusy = {};
  assert(bus.busyWaitWriteCounts.front() == 1 && bus.writes[1].command == 0xE0);
  assert(count(bus, 0x04) == 1 && count(bus, 0x02) == 0 && "fast reader turns keep the rails on");
  s.setReaderRefresh(false);

  // Absolute gray (stock gray4): no B/W base; the OTP gray waveform gets the
  // level index per pixel (00 black, 01 dark, 10 light, 11 white), then power
  // off; the next B/W frame is a full refresh.
  assert(s.grayscaleCapabilities(GrayscaleMode::Absolute).supported());
  assert(!s.grayscaleCapabilities(GrayscaleMode::Direct).supported());
  Bytes lsb(48000, 0xFF), msb(48000, 0xFF);
  lsb[0] = 0x5F;  // px 0-3: black 0, dark 1, light 0, white 1
  msb[0] = 0x3F;  // px 0-3: black 0, dark 0, light 1, white 1
  bus.clear();
  s.beginGrayscale(bus, white.data(), GrayscaleMode::Absolute, RefreshMode::Fast, false);
  auto& driver = static_cast<Ssd2677Driver&>(s);
  assert(driver._lsb && (!driver._textAa.ready() || driver._lsb == driver._textAa.ink()));
  assert(bus.writes.empty() && "no base refresh");
  s.copyGrayscaleLsb(bus, lsb.data());
  s.copyGrayscaleMsb(bus, msb.data());
  assert(*lastData(bus, 0xE6) == Bytes({0xFA}));
  data = lastData(bus, 0x10);
  assert(data && (*data)[row0] == 0x1B && (*data)[row0 + 1] == 0xFF && "00 01 10 11 then white");
  s.displayGray(bus, white.data(), false, nullptr, true);
  assert(count(bus, 0x12) == 1 && bus.writes.back().command == 0x02 && "gray refresh powers off");
  bus.clear();
  s.display(bus, white.data(), nullptr, RefreshMode::Fast, false);
  assert(*lastData(bus, 0xE6) == Bytes({0xEE}) && "B/W after a gray image is a full refresh");

  // AA (overlay): the base re-inks black pixels using the fast OTP waveform, then the masks
  // (MSB high, LSB low, dark pixels LSB-only, like the Picco) are nudged gray with the uploaded AA
  // waveform; the next frame re-runs init before latching its OTP waveform.
  assert(s.grayscaleCapabilities(GrayscaleMode::Overlay).supported());
  Bytes lsbMask(48000, 0x00), msbMask(48000, 0x00);
  lsbMask[0] = 0xF0;  // px 0-3 dark
  msbMask[0] = 0xCC;  // px 0,1,4,5 gray
  // Top four pixels: B->B, B->W, W->B, W->W. Check the reversed panel row
  // independently from the blank row at the start of the transfer.
  page[0] = 0x3F;
  s.display(bus, page.data(), nullptr, RefreshMode::Fast, false);
  page[0] = 0x5F;
  bus.clear();
  s.beginGrayscale(bus, page.data(), GrayscaleMode::Overlay, RefreshMode::Fast, false);
  assert(count(bus, 0x12) == 1 && *lastData(bus, 0xE6) == Bytes({0x19}) && "overlay base is a fast B/W refresh");
  data = lastData(bus, 0x10);
  assert(data && (*data)[row0] == 0x9B && (*data)[row0 + 1] == 0xFF && (*data)[0] == 0xFF);
  assert(count(bus, 0x02) == 0 && "fast overlay base keeps the rails on");
  bus.clear();
  s.copyGrayscaleLsb(bus, lsbMask.data());
  assert(driver._lsb && (!driver._textAa.ready() || driver._lsb == driver._textAa.ink()));
  s.copyGrayscaleMsb(bus, msbMask.data());
  assert(bus.busyWaitWriteCounts == std::vector<size_t>({0, 1, 10}));
  assert(count(bus, 0x00) == 1 && count(bus, 0xE6) == 0 && *lastData(bus, 0xE0) == Bytes({0x10}) &&
         "masks go out after a fresh init, no OTP latch");
  data = lastData(bus, 0x10);
  assert(data && (*data)[row0] == 0x55 && (*data)[row0 + 1] == 0xA0 && "px (msb,lsb) = 01 01 01 01 | 10 10 00 00");
  s.displayGray(bus, white.data(), false, nullptr, false);
  const Bytes* lut = lastData(bus, 0x20);
  assert(lut && *lut == Bytes(lut_picco_se0400_gray, lut_picco_se0400_gray + 535));
  assert(count(bus, 0x12) == 1);
  bus.clear();
  s.display(bus, white.data(), nullptr, RefreshMode::Fast, false);
  assert(count(bus, 0x00) == 1 && *lastData(bus, 0xE6) == Bytes({0x19}) && "next frame re-inits after the AA LUT");
  data = lastData(bus, 0x10);
  assert(data && (*data)[row0] == 0x77 && "ordinary fast erase uses the actual retained base");
  // The next base still waits after reset/initialization, OTP latch and power
  // on, and still performs its refresh. Only the duplicate init wait is gone.
  assert(bus.busyWaitWriteCounts == std::vector<size_t>({0, 1, 10, 13, 15}));
  assert(bus.waits == 6);

  // Deep sleep: the rails are on after a fast frame, so they go off first.
  bus.clear();
  s.display(bus, white.data(), nullptr, RefreshMode::Fast, false);
  bus.clear();
  s.deepSleep(bus);
  assert(bus.writes.size() >= 2 && bus.writes.front().command == 0x02 && *lastData(bus, 0x07) == Bytes({0xA5}));
  std::printf("Sticky SSD2677: probe, init, OTP latch, packing, row order, power, gray4 and AA passed\n");
  return 0;
}
