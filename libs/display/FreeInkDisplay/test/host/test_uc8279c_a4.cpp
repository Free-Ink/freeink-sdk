#include <esp_heap_caps.h>

#include <algorithm>
#include <cassert>
#include <iostream>
#include <vector>

#include "driver/A4DirectGray.h"
#include "driver/Uc8279cA4Driver.h"
#include "driver/UcVcom.h"

namespace freeink {
extern unsigned vcomRecords, sampleIndex, failAt, saves;
extern bool saveOk;
}  // namespace freeink
#include "esp_heap_caps.h"

static void checkGraySquares() {
  using freeink::A4DirectGray;
  std::vector<uint8_t> mask(A4DirectGray::bytes), expected(mask.size());
  uint32_t seed = 73;
  for (auto& byte : mask) {
    seed = seed * 1664525u + 1013904223u;
    byte = seed >> 24;
  }
  // Unpack one pixel at a time, including squares that span words.
  auto bit = [](int x) { return 128u >> (x % 8); };
  auto set = [&](int y, int x) { return mask[96 * y + x / 8] & bit(x); };
  for (int y = 0; y < 551; ++y) {
    for (int x = 0; x < 767; ++x) {
      if (set(y, x) && set(y, x + 1) && set(y + 1, x) && set(y + 1, x + 1)) {
        for (int row : {y, y + 1})
          for (int col : {x, x + 1}) expected[96 * row + col / 8] |= bit(col);
      }
    }
  }
  for (unsigned at = 0; at < mask.size(); at += 4)
    assert(A4DirectGray::grayField(mask.data(), at) == A4DirectGray::word(expected.data() + at));
}

int main(int argc, char** argv) {
  assert(argc == 2);
  checkGraySquares();
  using namespace freeink;
  constexpr size_t bytes = 768 / 8 * 552;
  std::vector<uint8_t> bw(bytes, 0xff), gray(bytes, 0xaa);
  EpdBus bus;
  auto& driver = uc8279cA4Driver();
  // Reading checks: a window around stock 0x32, a normal-length run, median of three.
  constexpr auto a4 = ucvcom::A4_WINDOW, x4 = ucvcom::X4_WINDOW;
  static_assert(ucvcom::validReading(0x3c, 9281, a4) && ucvcom::validReading(0x32, 9310, a4));
  static_assert(!ucvcom::validReading(0x00, 9281, a4) && !ucvcom::validReading(0x01, 9201, a4));
  static_assert(!ucvcom::validReading(0x10, 9281, a4) && !ucvcom::validReading(0x50, 9281, a4));
  static_assert(!ucvcom::validReading(0x3c, 40, a4) && !ucvcom::validReading(0x3c, 30000, a4));
  // X4 Pro / X4 Classic: around stock 0x14 (an X4 Classic read 0x16).
  static_assert(ucvcom::validReading(0x14, 9281, x4) && ucvcom::validReading(0x16, 9281, x4));
  static_assert(!ucvcom::validReading(0x04, 9281, x4) && !ucvcom::validReading(0x32, 9281, x4));
  static_assert(ucvcom::median3(0x3c, 0x3d, 0x3c) == 0x3c && ucvcom::median3(0x30, 0x46, 0x3a) == 0x3a);
  static_assert(ucvcom::median3(0x28, 0x3c, 0x3d) == 0x3c && ucvcom::median3(0x3d, 0x28, 0x3c) == 0x3c);

  driver.begin(bus);
  assert(bus.vcom == 0x3c && "B/W initialization must use the recorded VCOM");
  assert(vcomRecords == 0 && "wake must not measure");

  // A real reader AA turn: base -> gray masks -> restore base -> different page.
  // The target differs from both the old base and the gray selector planes.
  for (size_t i = 0; i < bytes; ++i) bw[i] = static_cast<uint8_t>(i * 37);
  driver.display(bus, bw.data(), nullptr, RefreshMode::Full, false);
  driver.copyGrayscaleLsb(bus, gray.data());
  driver.copyGrayscaleMsb(bus, gray.data());
  driver.displayGray(bus, bw.data(), false, nullptr, false);
  driver.cleanupGrayscaleBuffers(bus, bw.data());
  for (auto& b : bw) b = static_cast<uint8_t>(~b);
  driver.display(bus, bw.data(), nullptr, RefreshMode::Fast, false);
  assert(bus.interval == 0xd7 && bus.lutBytes == 49);
  // X4's post-AA FAST path drives every target pixel, including old text to white.
  for (size_t i = 0; i < bytes; ++i) {
    const auto physical = (551 - i / 96) * 96 + i % 96;
    assert(bus.newAtRefresh[physical] == bw[i]);
    assert(bus.oldAtRefresh[physical] == static_cast<uint8_t>(~bw[i]) &&
           "post-AA FAST leaves white target pixels without a clearing transition");
  }
  assert(bus.oldPlane == bus.newPlane && "displayed B/W frame was not retained as the next baseline");
  // The next ordinary FAST paint must diff against the displayed frame.
  const auto previous = bus.newAtRefresh;
  for (auto& b : bw) b = static_cast<uint8_t>(b ^ 0x5a);
  driver.display(bus, bw.data(), nullptr, RefreshMode::Fast, true);
  assert(bus.oldAtRefresh == previous && "ordinary FAST diff lost its previous displayed frame");
  assert(bus.oldPlane == bus.newPlane);
  // A changed run of gray dots is driven uniformly, without another pass.
  const auto beforeDots = bus.refreshes;
  const auto priorDots = bus.newAtRefresh;
  bw[0] = bw[1] = 0xaa;
  bw[96] = 0xff;
  bw[97] = 0x55;
  driver.display(bus, bw.data(), nullptr, RefreshMode::Fast, false);
  assert(bus.refreshes == beforeDots + 1 && bus.interval == 0xd7);
  assert(bus.oldAtRefresh[551 * 96] == 0x55 && bus.oldPlane == bus.newPlane);
  assert(bus.oldAtRefresh[551 * 96 + 1] == 0x55);
  // Re-driving the neighboring white line made dark popup ghosts on an older A4.
  assert(bus.oldAtRefresh[550 * 96] == priorDots[550 * 96]);
  assert(bus.oldAtRefresh[550 * 96 + 1] == priorDots[550 * 96 + 1]);
  assert(bus.oldAtRefresh[551 * 96 + 2] == bw[2]);
  // The first book page after a non-book paint stays fast with a longer VCOM
  // record (and to-black drive); the next book page sends the stock table.
  driver.setReaderRefresh(true);
  driver.display(bus, bw.data(), nullptr, RefreshMode::Fast, false);
  assert(bus.interval == 0xd7 && bus.lut20s.back()[1] == 0x32 + 12 && bus.lut24[1] == 0x64);
  driver.display(bus, bw.data(), nullptr, RefreshMode::Fast, false);
  assert(bus.interval == 0xd7 && bus.lut20s.back()[1] == 0x32);
  // Dark page: staying black gets 8 black frames, turning black ends with one
  // white frame. Light pages send the stock records.
  driver.setBackgroundHint(true);
  driver.display(bus, bw.data(), nullptr, RefreshMode::Fast, false);
  assert(bus.lut24[1] == (0x40 | 8) && bus.lut23[1] == 0x64 && bus.lut23[2] == 0x81);
  driver.setBackgroundHint(false);
  driver.display(bus, bw.data(), nullptr, RefreshMode::Fast, false);
  assert(bus.lut24[1] == 0x64 && bus.lut23[1] == 0x64 && bus.lut23[2] == 0x00);
  driver.setReaderRefresh(false);
  driver.begin(bus);

  // Unknown glass after boot still gets a full first paint.
  driver.display(bus, bw.data(), nullptr, RefreshMode::Fast, false);
  assert(bus.interval == 0x97 && bus.lutBytes == 49);

  // A progress tick holds unchanged black just like unchanged white, in both polarities.
  for (bool dark : {false, true}) {
    driver.setBackgroundHint(dark);
    for (int tick = 0; tick < 3; ++tick) {
      const auto previousFrame = bus.newAtRefresh;
      bw[100 * 96 + 2] ^= 0x40;
      driver.displayWindow(bus, bw.data(), nullptr, 16, 100, 8, 1, false);
      assert(bus.oldAtRefresh == previousFrame && bus.oldPlane == bus.newPlane);
      assert(bus.interval == 0xd7 && bus.lut24 == bus.lut21 && bus.lut24[1] == 0x24);
      assert(bus.lut20s.back()[1] == (dark ? 37 : 36) && bus.lut22[1] == 0xa4);
      assert(bus.lut23[1] == 0x64 && bus.lut23[2] == (dark ? 0x81 : 0x00));
      assert(bus.oldAtRefresh != bus.newAtRefresh);
    }
    const auto commands = bus.commands.size();
    driver.displayWindow(bus, bw.data(), nullptr, 16, 100, 8, 1, false);
    driver.display(bus, bw.data(), nullptr, RefreshMode::Fast, false);
    assert(bus.commands.size() == commands && "identical UI frames must not reach the panel");
    bw[42] ^= 0x08;
    driver.display(bus, bw.data(), nullptr, RefreshMode::Fast, false);
    assert(bus.lut24 == bus.lut21 && bus.lut24[1] == 0x24 && bus.oldAtRefresh != bus.newAtRefresh);
  }
  driver.setBackgroundHint(false);

  // Menu moves do not acquire an independent periodic-full cadence.
  for (int move = 0; move < 20; ++move) {
    bw[move] ^= 0x80;
    driver.display(bus, bw.data(), nullptr, RefreshMode::Fast, false);
    assert(bus.interval == 0xd7 && bus.lutBytes == 49 && "menu FAST request was promoted to FULL");
  }

  // Each AA page may be followed by a fast B/W base, including after cleanup.
  const std::vector<uint8_t> noDark(bytes, 0x00);
  for (bool cleanup : {false, true}) {
    for (int page = 0; page < 3; ++page) {
      driver.copyGrayscaleLsb(bus, noDark.data());
      driver.copyGrayscaleMsb(bus, gray.data());
      const auto before = bus.refreshes;
      driver.displayGray(bus, bw.data(), false, nullptr, false);
      assert(bus.refreshes == before + 1 && bus.interval == 0x00 && bus.lutBytes == 49 &&
             "an AA gray pass must be one Gray3 refresh");
      if (cleanup) driver.cleanupGrayscaleBuffers(bus, bw.data());
      for (auto& b : bw) b = static_cast<uint8_t>(b ^ 0x33);
      driver.display(bus, bw.data(), nullptr, RefreshMode::Fast, page == 2);
      assert(bus.vcom == 0x3c && "returning from grayscale must keep the measured VCOM");
      assert(bus.interval == 0xd7 && bus.lutBytes == 49 && "post-AA FAST request was promoted to FULL");
      for (size_t i = 0; i < bytes; ++i) {
        const auto physical = (551 - i / 96) * 96 + i % 96;
        assert(bus.newAtRefresh[physical] == bw[i]);
        // OLD is the gray page as shown (the previous frame, gray where masked),
        // with each gray pixel as the inverse of its target.
        const auto shownWhite = static_cast<uint8_t>((bw[i] ^ 0x33) & ~gray[i]);
        assert(bus.oldAtRefresh[physical] == static_cast<uint8_t>(shownWhite | (gray[i] & ~bw[i])));
      }
      assert(bus.oldPlane == bus.newPlane);
    }
  }

  // The caller still controls scheduled/manual cleanup.
  for (auto mode : {RefreshMode::Half, RefreshMode::Full}) {
    const auto refreshes = bus.refreshes;
    const auto powerOffs = bus.powerOffs;
    for (auto& b : bw) b = static_cast<uint8_t>(b ^ 0x99);  // a different screen, so OLD differs from NEW
    driver.display(bus, bw.data(), nullptr, mode, false);
    assert(bus.refreshes > refreshes && bus.powerOffs == powerOffs &&
           "B/W refreshes keep the panel powered, as stock's power hold does");
    assert(bus.interval == 0x97 && bus.lutBytes == 49);
    assert(bus.oldAtRefresh == bus.newAtRefresh &&
           "complete refreshes must put every pixel on the flashing same-state records");
    bw[0] ^= 1;
    driver.display(bus, bw.data(), nullptr, RefreshMode::Fast, false);
    assert(bus.interval == 0xd7 && bus.lutBytes == 49);
  }

  // Absolute planes go out as the stock firmware sends them: MSB -> DTM1,
  // LSB -> DTM2, uninverted, after stock's two-pass pre-clear to black.
  {
    std::vector<uint8_t> lsb(bytes), msb(bytes);
    for (size_t i = 0; i < bytes; ++i) {
      lsb[i] = static_cast<uint8_t>(i * 13);
      msb[i] = static_cast<uint8_t>(i * 29 + 7);
    }
    const auto before = bus.refreshes;
    driver.beginGrayscale(bus, bw.data(), GrayscaleMode::Direct, RefreshMode::Half, false);
    driver.copyGrayscaleLsb(bus, lsb.data());
    driver.copyGrayscaleMsb(bus, msb.data());
    driver.displayGray(bus, bw.data(), false, nullptr, true);
    assert(bus.refreshes == before + 3 && "absolute gray pre-clears twice, then paints");
    // Stock's halved GC record 0x20 (V1.0.3 lockscreen pre-clear).
    const std::vector<uint8_t> half20 = {0x01, 0x0c, 0x02, 0x07, 0x05, 0x01, 0x01, 0x01,
                                         0x05, 0x00, 0x00, 0x00, 0x01, 0x01, 0x01};
    bool sawHalf = false;
    for (const auto& r : bus.lut20s) sawHalf |= r.size() == 49 && std::equal(half20.begin(), half20.end(), r.begin());
    assert(sawHalf && "pre-clear must load stock's halved GC waveform");
    for (size_t i = 0; i < bytes; ++i) {
      const auto physical = (551 - i / 96) * 96 + i % 96;
      assert(bus.oldAtRefresh[physical] == msb[i] && bus.newAtRefresh[physical] == lsb[i]);
    }
  }

  // Gray3 (anti-aliased pages, stock's reader path). Byte 0 of row 0, bits 7..0:
  // white, black, dark (drawn black), gray, then white x4. Codes (DTM1, DTM2):
  // 10 black, 01 gray, 11 white-clear, 00 hold.
  const auto physical0 = static_cast<size_t>(551) * 96;  // row 0 is sent last
  std::vector<uint8_t> page(bytes, 0xff), lsbMask(bytes, 0), msbMask(bytes, 0);
  page[0] = 0b10001111;
  lsbMask[0] = 0b00100000;  // dark
  msbMask[0] = 0b00110000;  // dark | light
  const auto gray3Page = [&](const uint8_t* base, RefreshMode fallback) {
    driver.beginGrayscale(bus, base, GrayscaleMode::Overlay, fallback, false);
    driver.writeGrayscalePlaneStrip(bus, GrayPlane::Lsb, lsbMask.data(), 0, 552);
    driver.writeGrayscalePlaneStrip(bus, GrayPlane::Msb, msbMask.data(), 0, 552);
    driver.displayGray(bus, base, false, nullptr, false);
  };
  {
    // First Gray3 page after a B/W screen: the base goes out as a normal B/W
    // refresh with every ink pixel black (clearing the previous screen), then
    // one Gray3 refresh: black and dark are re-driven, the gray pixel takes
    // the gray record.
    driver.display(bus, bw.data(), nullptr, RefreshMode::Fast, false);
    const auto before = bus.refreshes;
    gray3Page(page.data(), RefreshMode::Fast);
    assert(bus.refreshes == before + 2 && "entry must be a B/W base refresh and one Gray3 refresh");
    assert(bus.interval == 0x00 && bus.lutBytes == 49);
    assert(bus.newAtPrevRefresh[physical0] == 0b10001111 && "the base goes out as rendered");
    assert(bus.oldAtRefresh[physical0] == 0b01100000 && bus.newAtRefresh[physical0] == 0b00010000 &&
           "black and dark 10, gray 01, white holds");
    assert(bus.oldAtRefresh[physical0 + 1] == 0x00 && bus.newAtRefresh[physical0 + 1] == 0x00);
    assert(bus.oldPlane.size() == 600 * 96 && bus.oldPlane[552 * 96] == 0x00 && "padding rows hold");
    // The gray record: stock's 18 black frames, then 5 white and 13 held.
    assert(bus.lut23.size() == 49 && bus.lut23[1] == 0x52 && bus.lut23[8] == 0x85 && bus.lut23[9] == 13);
  }
  {
    // Idle retains Gray3 history/session. The same page again must resume with
    // one power-on and one refresh, with no register reinitialization.
    fakeMillis() += 500;
    driver.controllerIdle(bus);
    const auto ons = bus.powerOns, settings = bus.panelSettings;
    const auto before = bus.refreshes;
    gray3Page(page.data(), RefreshMode::Fast);
    assert(bus.refreshes == before + 1);
    assert(bus.powerOns == ons + 1 && bus.panelSettings == settings);
    assert(bus.oldAtRefresh[physical0] == 0b01100000 && bus.newAtRefresh[physical0] == 0x00 &&
           "unchanged white/gray must hold, black re-driven");
    assert(bus.oldAtRefresh[physical0 + 1] == 0x00 && bus.newAtRefresh[physical0 + 1] == 0x00);

    // Either optional allocation may fail. The single-gray page still reaches
    // the panel, and the full-tone test below retries the missing buffer.
    driver.setOverlayFullTone(true);
    failOnAllocation = std::atoi(argv[1]);
    assert(failOnAllocation == 1 || failOnAllocation == 2);
    const auto beforeFallback = bus.refreshes;
    gray3Page(page.data(), RefreshMode::Fast);
    assert(failOnAllocation == 0 && bus.refreshes == beforeFallback + 1);
    assert(bus.oldAtRefresh[physical0] == 0b01100000 && bus.newAtRefresh[physical0] == 0x00);
    driver.setOverlayFullTone(false);
  }
  {
    // A page where those pixels change: gray -> white is cleared, white ->
    // gray takes the gray record, black -> white is cleared.
    std::vector<uint8_t> next(bytes, 0xff);
    next[0] = 0b11111111;  // all white base
    const auto savedLsb = lsbMask[0], savedMsb = msbMask[0];
    lsbMask[0] = 0;
    msbMask[0] = 0b10000000;  // bit 7 now gray
    gray3Page(next.data(), RefreshMode::Fast);
    // bit7 white->gray: 01; bits 6,5 black->white: 11; bit4 gray->white: 11.
    assert(bus.oldAtRefresh[physical0] == 0b01110000 && bus.newAtRefresh[physical0] == 0b11110000);
    // Gray -> dark is drawn black (10), in the same single refresh.
    next[0] = 0b01111111;
    lsbMask[0] = 0b10000000;
    auto before = bus.refreshes;
    gray3Page(next.data(), RefreshMode::Fast);
    assert(bus.refreshes == before + 1);
    assert(bus.oldAtRefresh[physical0] == 0b10000000 && bus.newAtRefresh[physical0] == 0x00);
    // Black -> gray takes the gray record (01).
    lsbMask[0] = 0;
    before = bus.refreshes;
    gray3Page(next.data(), RefreshMode::Fast);
    assert(bus.refreshes == before + 1);
    assert(bus.oldAtRefresh[physical0] == 0x00 && bus.newAtRefresh[physical0] == 0b10000000);
    lsbMask[0] = savedLsb;
    msbMask[0] = savedMsb;
  }
  {
    // Full tone: both overlay levels are gray. The gray record draws both
    // (01); a second refresh then lightens the light one (code 01 again, with
    // DTM1 all hold). The panel shows the previous block's page: bit 7 gray,
    // the rest white.
    driver.setOverlayFullTone(true);
    auto before = bus.refreshes;
    gray3Page(page.data(), RefreshMode::Fast);
    assert(bus.refreshes == before + 2 && "a page with a new light pixel takes the second refresh");
    assert(bus.oldAtPrevRefresh[physical0] == 0b11000000 && bus.newAtPrevRefresh[physical0] == 0b10110000 &&
           "gray -> white 11, black 10, both new grays 01");
    assert(bus.oldAtRefresh[physical0] == 0x00 && bus.newAtRefresh[physical0] == 0b00010000 &&
           "second refresh: only the light pixel is lightened");
    assert(bus.lut23[1] == (0x80 | 2) && bus.lut20s.back()[1] == 2 + 4);
    // The same page again: both grays hold, one refresh.
    before = bus.refreshes;
    gray3Page(page.data(), RefreshMode::Fast);
    assert(bus.refreshes == before + 1 && bus.oldAtRefresh[physical0] == 0b01000000 &&
           bus.newAtRefresh[physical0] == 0x00);
    // Back to one gray level: dark is black again (10) and the lightened
    // pixel is redrawn at the single gray level (01).
    driver.setOverlayFullTone(false);
    before = bus.refreshes;
    gray3Page(page.data(), RefreshMode::Fast);
    assert(bus.refreshes == before + 1 && bus.oldAtRefresh[physical0] == 0b01100000 &&
           bus.newAtRefresh[physical0] == 0b00010000);
  }
  {
    // A cleanup request runs stock's inverted page first, then the page, then
    // one more pass that re-drives the black.
    const auto before = bus.refreshes;
    gray3Page(page.data(), RefreshMode::Half);
    assert(bus.refreshes == before + 3 && "cleanup page must show the inverted page, then the page twice");
  }
  {
    // A stashed base whose gray pass never runs still reaches the panel.
    driver.beginGrayscale(bus, page.data(), GrayscaleMode::Overlay, RefreshMode::Fast, false);
    const auto before = bus.refreshes;
    const auto commands = bus.commands.size();
    driver.controllerIdle(bus);
    assert(bus.commands.size() == commands && "idle must not interrupt a pending grayscale base");
    driver.cleanupGrayscaleBuffers(bus, page.data());
    assert(bus.refreshes == before + 1 && bus.interval == 0xd7);
    for (size_t i = 0; i < bytes; ++i) assert(bus.newAtRefresh[(551 - i / 96) * 96 + i % 96] == page[i]);
  }
  {
    // A caller that shows the base with a plain display() and never announces
    // the overlay (image pages) still gets a Gray3 page on that base.
    driver.display(bus, page.data(), nullptr, RefreshMode::Half, false);
    driver.copyGrayscaleLsb(bus, lsbMask.data());
    driver.copyGrayscaleMsb(bus, msbMask.data());
    const auto before = bus.refreshes;
    driver.displayGray(bus, page.data(), false, nullptr, false);
    assert(bus.refreshes == before + 1 && bus.interval == 0x00 && bus.oldAtRefresh[physical0] == 0b01100000 &&
           bus.newAtRefresh[physical0] == 0b00010000 && "unannounced overlay: one Gray3 refresh on the shown base");
  }

  {
    // A status strip replaces only its exact pixels, including at unaligned byte
    // edges, and retains Gray3 history for the next ordinary page turn.
    driver.display(bus, bw.data(), nullptr, RefreshMode::Fast, false);
    assert(!driver.displayGrayscaleWindow(bus, page.data(), 0, 0, 8, 1));
    gray3Page(page.data(), RefreshMode::Fast);
    auto stripUpdate = page;
    stripUpdate[0] = 0b11000111;
    const auto beforeStrip = bus.refreshes;
    assert(driver.displayGrayscaleWindow(bus, stripUpdate.data(), 1, 0, 4, 1));
    assert(bus.refreshes == beforeStrip + 1);
    assert(bus.oldAtRefresh[physical0] == 0b01011000 && bus.newAtRefresh[physical0] == 0b01000000);
    for (size_t i = 0; i < bus.oldAtRefresh.size(); ++i) {
      if (i != physical0) assert(bus.oldAtRefresh[i] == 0 && bus.newAtRefresh[i] == 0);
    }
    assert(driver.displayGrayscaleWindow(bus, stripUpdate.data(), 1, 0, 4, 1));
    assert(bus.refreshes == beforeStrip + 1 && "unchanged strip must not activate the panel");
    gray3Page(page.data(), RefreshMode::Fast);
    assert(bus.refreshes == beforeStrip + 2);
    assert(bus.newAtRefresh[physical0] == 0b00011000 && "subsequent page must diff from the updated strip");
  }

  {
    // Gray3 page turns keep the panel powered, as stock's power hold does. The
    // next B/W refresh powers the held panel off only to reset the controller.
    const auto offs = bus.powerOffs;
    gray3Page(page.data(), RefreshMode::Fast);
    gray3Page(page.data(), RefreshMode::Fast);
    assert(bus.powerOffs == offs && "Gray3 page turns must not power off between pages");
    driver.display(bus, bw.data(), nullptr, RefreshMode::Fast, false);
    assert(bus.powerOffs == offs + 1 && "B/W after Gray3: power off the held panel for the reset only");
  }

  {
    // Refresh idle hook: one-shot host work during a Gray3 page-turn waveform.
    struct Calls {
      EpdBus* bus;
      unsigned count = 0, refreshesAtCall = 0;
    } calls{&bus};
    const auto hook = [](void* ctx) {
      auto* c = static_cast<Calls*>(ctx);
      ++c->count;
      c->refreshesAtCall = c->bus->refreshes;
    };
    gray3Page(page.data(), RefreshMode::Fast);  // back in a Gray3 session
    bus.busyPollsPerRefresh = 1000;             // still busy when the hook returns

    auto before = bus.refreshes;
    auto waits = bus.busyWaits;
    driver.setRefreshIdleHook(hook, &calls);
    gray3Page(page.data(), RefreshMode::Fast);
    assert(calls.count == 1 && calls.refreshesAtCall == before + 1 && "the hook runs once, after the refresh is fired");
    assert(bus.busyWaits == waits + 1 && "a waveform still running after the hook is waited out");
    gray3Page(page.data(), RefreshMode::Fast);
    assert(calls.count == 1 && "the hook is one-shot");

    // The waveform ends during the hook: no second wait, which would only time out.
    bus.busyPollsPerRefresh = 1;
    waits = bus.busyWaits;
    driver.setRefreshIdleHook(hook, &calls);
    gray3Page(page.data(), RefreshMode::Fast);
    assert(calls.count == 2 && bus.busyWaits == waits && "a refresh that finished during the hook is not waited on");

    // BUSY never asserts: the hook is dropped, not run late, and the normal wait runs.
    bus.busyPollsPerRefresh = 0;
    waits = bus.busyWaits;
    driver.setRefreshIdleHook(hook, &calls);
    gray3Page(page.data(), RefreshMode::Fast);
    bus.busyPollsPerRefresh = 1000;
    gray3Page(page.data(), RefreshMode::Fast);
    assert(calls.count == 2 && bus.busyWaits == waits + 2 && "a hook whose waveform never started must not run");

    // The hook lasts for one display call. A B/W refresh never runs it and
    // still ends it, so it cannot fire on a later page turn.
    driver.setRefreshIdleHook(hook, &calls);
    driver.display(bus, bw.data(), nullptr, RefreshMode::Fast, false);
    assert(calls.count == 2 && "the hook must not run during a B/W refresh");
    gray3Page(page.data(), RefreshMode::Fast);
    assert(calls.count == 2 && "a hook set before a B/W refresh must not survive it");

    // Nor does a four-gray image.
    {
      std::vector<uint8_t> planes(bytes, 0x5a);
      driver.beginGrayscale(bus, bw.data(), GrayscaleMode::Direct, RefreshMode::Half, false);
      driver.copyGrayscaleLsb(bus, planes.data());
      driver.copyGrayscaleMsb(bus, planes.data());
      driver.setRefreshIdleHook(hook, &calls);
      driver.displayGray(bus, bw.data(), false, nullptr, true);
      assert(calls.count == 2 && "the hook must not run during a four-gray refresh");
      // Tuned four-gray: light gray's first white pulse is 3 frames (stock 2).
      assert(bus.lut23.size() == 42 && bus.lut23[9] == 0x83);
      gray3Page(page.data(), RefreshMode::Fast);
      assert(calls.count == 2 && "a hook set before a four-gray refresh must not survive it");
    }

    // First text page after a B/W screen: the base goes out as a B/W refresh
    // inside the same call, and the hook still runs during the Gray3 refresh.
    driver.display(bus, bw.data(), nullptr, RefreshMode::Fast, false);
    before = bus.refreshes;
    driver.beginGrayscale(bus, page.data(), GrayscaleMode::Overlay, RefreshMode::Fast, false);
    driver.writeGrayscalePlaneStrip(bus, GrayPlane::Lsb, lsbMask.data(), 0, 552);
    driver.writeGrayscalePlaneStrip(bus, GrayPlane::Msb, msbMask.data(), 0, 552);
    driver.setRefreshIdleHook(hook, &calls);
    driver.displayGray(bus, page.data(), false, nullptr, false);
    assert(bus.refreshes == before + 2 && calls.count == 3 && calls.refreshesAtCall == before + 2 &&
           "the hook runs during the Gray3 refresh, not the B/W base before it");

    // A hook cleared by the host does not run.
    driver.setRefreshIdleHook(hook, &calls);
    driver.setRefreshIdleHook(nullptr, nullptr);
    gray3Page(page.data(), RefreshMode::Fast);
    assert(calls.count == 3 && "a cleared hook must not run");

    bus.busyPollsPerRefresh = 0;
  }

  {
    // Deep sleep powers a held panel off.
    const auto offs = bus.powerOffs;
    driver.deepSleep(bus);
    assert(bus.powerOffs == offs + 1 && "deep sleep must power the held panel off");
  }
  driver.begin(bus);
  driver.begin(bus);
  const auto wakeStart = bus.refreshes;
  driver.display(bus, bw.data(), nullptr, RefreshMode::Fast, false);
  assert(bus.interval == 0x97 && bus.lutBytes == 49);
  assert(bus.refreshes == wakeStart + 2 && "first paint after wake must drive inverse, then target");
  bw[0] ^= 1;
  driver.display(bus, bw.data(), nullptr, RefreshMode::Fast, false);
  assert(bus.interval == 0xd7 && bus.lutBytes == 49);
  {
    // Idle is POWER_OFF only, not deep sleep: registers and both RAM planes
    // survive, and each subsequent paint is still a differential FAST refresh.
    assert(bus.lut24.size() == 49 && bus.lut24 == bus.lut21 && "UI must hold unchanged pixels");
    for (int turn = 0; turn < 3; ++turn) {
      const auto shown = bus.oldPlane, newPlane = bus.newPlane;
      const auto offs = bus.powerOffs, ons = bus.powerOns, sleeps = bus.deepSleeps;
      const auto settings = bus.panelSettings;
      const auto commandCount = bus.commands.size();
      const auto refreshedAt = fakeMillis();
      driver.controllerIdle(bus);
      assert(bus.commands.size() == commandCount && "idle must not power off immediately after a refresh");
      fakeMillis() = refreshedAt + 498;  // millis() advances once per call in this harness
      driver.controllerIdle(bus);
      assert(bus.commands.size() == commandCount && "idle must retain power through 499 ms");
      driver.controllerIdle(bus);  // exactly 500 ms since the completed refresh
      driver.controllerIdle(bus);
      assert(bus.powerOffs == offs + 1 && bus.deepSleeps == sleeps);
      assert(bus.commands.size() == commandCount + 1 && bus.commands.back() == 0x02 &&
             "idle must send only POWER_OFF, once");
      assert(bus.oldPlane == shown && bus.newPlane == newPlane && "idle must preserve RAM");
      for (auto& b : bw) b = static_cast<uint8_t>(b ^ 0x0f);
      const auto before = bus.refreshes;
      driver.display(bus, bw.data(), nullptr, RefreshMode::Fast, false);
      assert(bus.refreshes == before + 1 && bus.interval == 0xd7 && "paint after idle stays one FAST refresh");
      assert(bus.powerOns == ons + 1 && bus.panelSettings == settings &&
             "paint after idle must power on without reinitializing registers");
      assert(bus.oldAtRefresh == shown && "paint after idle must diff against the displayed frame");
    }
    const auto offs = bus.powerOffs, sleeps = bus.deepSleeps;
    fakeMillis() += 500;
    driver.controllerIdle(bus);
    driver.deepSleep(bus);
    assert(bus.powerOffs == offs + 1 && "deep sleep after idle sends no second power-off");
    assert(bus.deepSleeps == sleeps + 1 && "real sleep still sends DEEP_SLEEP after idle");
    driver.begin(bus);
    const auto before = bus.refreshes;
    driver.display(bus, bw.data(), nullptr, RefreshMode::Fast, false);
    assert(bus.refreshes == before + 2 && bus.interval == 0x97 &&
           "real sleep/wake must still establish an unknown-glass baseline");
  }
  {
    // Gray3 codes against a per-pixel reference, over random page turns. Each
    // pixel has a level (0 white, 1 gray, 3 black); its code depends on the
    // level shown and the new one. The dark level (both masks) is not gray:
    // such a pixel is whatever the base says.
    const auto planeBit = [&](const std::vector<uint8_t>& plane, const size_t pixel) {
      const size_t i = pixel / 8;
      return (plane[(551 - i / 96) * 96 + i % 96] >> (7 - pixel % 8)) & 1;
    };
    const auto assertPaddingHolds = [&](const std::vector<uint8_t>& plane) {
      assert(plane.size() == 600 * 96);
      for (size_t i = bytes; i < plane.size(); ++i) assert(plane[i] == 0x00 && "padding rows must hold");
    };
    uint32_t seed = 0x2545f491;
    const auto next = [&] {
      seed ^= seed << 13;
      seed ^= seed >> 17;
      seed ^= seed << 5;
      return seed;
    };
    std::vector<uint8_t> base(bytes), msb(bytes), lsb(bytes), shown(bytes * 8), level(bytes * 8);
    bool history = false;  // the last refresh above was B/W
    for (int turn = 0; turn < 12; ++turn) {
      for (size_t i = 0; i < bytes; ++i) {
        base[i] = static_cast<uint8_t>(next() >> 8);
        // Sparse grays on most pages, none on one. The dark plane also has
        // bits outside the gray mask, which must be ignored.
        msb[i] = turn == 5 ? 0 : static_cast<uint8_t>((next() >> 8) & (next() >> 8));
        lsb[i] = static_cast<uint8_t>(next() >> 8);
        for (unsigned bit = 0; bit < 8; ++bit) {
          const uint8_t mask = static_cast<uint8_t>(0x80 >> bit);
          level[i * 8 + bit] = (msb[i] & ~lsb[i] & mask) ? 1 : (base[i] & mask ? 0 : 3);
          // Without Gray3 history the base is shown first, as plain B/W.
          if (!history) shown[i * 8 + bit] = base[i] & mask ? 0 : 3;
        }
      }
      const auto before = bus.refreshes;
      driver.beginGrayscale(bus, base.data(), GrayscaleMode::Overlay, RefreshMode::Fast, false);
      driver.copyGrayscaleLsb(bus, lsb.data());
      driver.copyGrayscaleMsb(bus, msb.data());
      driver.displayGray(bus, base.data(), false, nullptr, false);
      driver.cleanupGrayscaleBuffers(bus, base.data());
      assert(bus.refreshes == before + (history ? 1 : 2));
      assertPaddingHolds(bus.oldAtRefresh);
      assertPaddingHolds(bus.newAtRefresh);
      for (size_t px = 0; px < bytes * 8; ++px) {
        const uint8_t was = shown[px], now = level[px];
        unsigned code = 0;  // (DTM1, DTM2)
        if (now == 3) code = 0b10;
        else if (now == 0) code = was == 0 ? 0b00 : 0b11;
        else code = was == 1 ? 0b00 : 0b01;
        assert(static_cast<unsigned>(planeBit(bus.oldAtRefresh, px) << 1 | planeBit(bus.newAtRefresh, px)) == code);
      }
      shown = level;
      history = true;
    }
  }
  // Sleep-time VCOM refresh: one recorded reading, the recorded VCOM written,
  // and the next paint behaves as after wake (Gray3 history dropped).
  {
    const unsigned recordsBefore = vcomRecords;
    bus.vcom = 0;
    driver.refreshVcom(bus);
    assert(vcomRecords == recordsBefore + 1 && bus.vcom == 0x3c);
    const unsigned refreshesBefore = bus.refreshes;
    std::vector<uint8_t> page(bytes, 0xff);
    driver.display(bus, page.data(), nullptr, RefreshMode::Fast, false);
    assert(bus.refreshes > refreshesBefore);
  }
  // A manual batch never mixes earlier history into its result.
  for (failAt = 1; failAt <= 3; ++failAt) {
    sampleIndex = 0;
    assert(driver.calibrateVcom(bus) == 0);
    assert(sampleIndex == failAt && saves == 0 && bus.vcom == 0x3c);
  }
  failAt = sampleIndex = 0;
  saveOk = false;
  assert(driver.calibrateVcom(bus) == 0);
  assert(sampleIndex == 3 && saves == 1 && bus.vcom == 0x3c);
  sampleIndex = 0;
  saveOk = true;
  assert(driver.calibrateVcom(bus) == 0x44);
  assert(sampleIndex == 3 && saves == 2 && bus.vcom == 0x44);
  {
    Uc8279cA4Driver reader;
    EpdBus panel;
    reader.begin(panel);
    reader.enableDirectGray();
    std::vector<uint8_t> base(bytes, 255), edge(bytes, 0), zero(bytes, 0);
    reader.display(panel, base.data(), nullptr, RefreshMode::Full, false);
    reader.setReaderRefresh(true);
    reader.display(panel, base.data(), nullptr, RefreshMode::Fast, false);
    assert(panel.lut20s.back()[1] == 62);
    reader.display(panel, base.data(), nullptr, RefreshMode::Fast, false);
    assert(panel.lut20s.back()[1] == 12 && panel.lut22[1] == 0x8c && panel.lut23[1] == 0x4c);

    auto paint = [&](RefreshMode mode = RefreshMode::Fast) {
      reader.beginGrayscale(panel, base.data(), GrayscaleMode::Overlay, mode, false);
      reader.copyGrayscaleLsb(panel, zero.data());
      reader.copyGrayscaleMsb(panel, edge.data());
      reader.displayGray(panel, base.data(), false, nullptr, false);
      reader.cleanupGrayscaleBuffers(panel, base.data());
    };
    auto predict = [&]() {
      auto* planes = reader.nextGrayPage(bytes);
      assert(planes);
      std::copy(base.begin(), base.end(), planes);
      std::fill_n(planes + bytes, bytes, 0);
      std::copy(edge.begin(), edge.end(), planes + 2 * bytes);
      const auto count = panel.refreshes;
      reader.controllerIdle(panel);
      assert(panel.refreshes == count && "upload must not move pigment");
      panel.commands.clear();
    };
    // The six normal page buffers still render when the optional history fails.
    failOnAllocation = 6;
    paint();
    assert(!failOnAllocation && reader.canUpdateGrayscaleWindow() && !reader.nextGrayPage(bytes));
    paint();
    assert(!reader.nextGrayPage(bytes - 1));
    base[0] = 0x7f;
    edge[0] = 0x40;
    predict();
    fakeMillis() += 550;
    reader.controllerIdle(panel);
    paint();
    assert(std::count(panel.commands.begin(), panel.commands.end(), 0x10) == 0);
    assert(panel.oldAtRefresh[551 * 96] == 0x80 && panel.newAtRefresh[551 * 96] == 0x40);
    assert(panel.lut22[1] == 0x52 && panel.lut23[1] == 0x43 && panel.lut23[2] == 15);
    auto* queued = reader.nextGrayPage(bytes);
    assert(queued);
    std::fill_n(queued + bytes, bytes, 0x5a);
    reader.controllerIdle(panel);
    assert(panel.lut20s.back()[1] == 6 && panel.lut24[1] == 0x86);
    assert(std::all_of(queued + bytes, queued + 2 * bytes, [](uint8_t b) { return b == 0x5a; }));

    predict();
    edge[0] = 0;
    paint();
    assert(std::count(panel.commands.begin(), panel.commands.end(), 0x10) == 1);
    assert(panel.lut20s.back()[1] != 18);
    base[0] = 0xff;
    predict();
    paint();
    assert(!reader.canUpdateGrayscaleWindow() && "a window must not strand a partial erase");
    const auto midTurn = panel.refreshes;
    base[1] = 0xfe;
    paint();
    assert(panel.refreshes == midTurn + 1);
    reader.controllerIdle(panel);
    assert(panel.oldAtRefresh[551 * 96] == 0x80 && panel.newAtRefresh[551 * 96] == 0x80);
    predict();
    const auto beforeCleanup = panel.refreshes;
    paint(RefreshMode::Half);
    assert(panel.refreshes == beforeCleanup + 3);
    predict();
    panel.result = EpdBus::WaitResult::Stuck;
    paint();
    assert(!reader.canUpdateGrayscaleWindow() && !reader.nextGrayPage(bytes));
    panel.result = EpdBus::WaitResult::Complete;
    paint();
    assert(reader.canUpdateGrayscaleWindow());
    predict();
    base[1] ^= 1;
    paint();
    assert(std::count(panel.commands.begin(), panel.commands.end(), 0x10) == 1 && "a changed base must miss");
    predict();
    reader.setOverlayFullTone(true);
    edge[0] = 1;
    const auto beforeImage = panel.refreshes;
    paint();
    assert(panel.refreshes == beforeImage + 2 && !reader.nextGrayPage(bytes));
  }
  {
    // An unannounced overlay goes straight to Gray3, with no intervening B/W base.
    const auto overlay = [&] {
      driver.copyGrayscaleLsb(bus, lsbMask.data());
      driver.copyGrayscaleMsb(bus, msbMask.data());
      driver.displayGray(bus, page.data(), false, nullptr, false);
    };
    const auto expectReset = [&] {
      const auto resets = resetPulses, settings = bus.panelSettings, ons = bus.powerOns;
      overlay();
      assert(resetPulses == resets + 1 && bus.panelSettings == settings + 1 && bus.powerOns == ons + 1);
    };
    expectReset();  // VCOM calibration
    driver.display(bus, page.data(), nullptr, RefreshMode::Full, false);
    driver.refreshVcom(bus);
    expectReset();  // automatic VCOM measurement

    driver.begin(bus);
    const auto resets = resetPulses, before = bus.refreshes;
    gray3Page(page.data(), RefreshMode::Fast);
    assert(resetPulses == resets && bus.refreshes == before + 3 && "wake: inverse, B/W, then Gray3");

    driver.display(bus, page.data(), nullptr, RefreshMode::Full, false);
    assert(resetPulses == resets + 1 && "Gray3 to B/W must still reset after reuse");
    bus.commands.clear();
    overlay();
    const std::vector<uint8_t> shade = {0x10, 0x13, 0x50, 0x20, 0x21, 0x22, 0x23, 0x24, 0x12};
    assert(resetPulses == resets + 1 && bus.commands == shade && bus.interval == 0x00);
    assert(bus.oldAtRefresh.size() == 600 * 96 && bus.newAtRefresh.size() == 600 * 96);
    assert(bus.oldAtRefresh[physical0] == 0x60 && bus.newAtRefresh[physical0] == 0x10);
    for (const auto* record : {&bus.lut20s.back(), &bus.lut21, &bus.lut22, &bus.lut23, &bus.lut24})
      assert(record->size() == 49);

    driver.display(bus, page.data(), nullptr, RefreshMode::Full, false);
    driver.deepSleep(bus);
    driver.begin(bus);
    expectReset();  // powered, no completed B/W
    driver.display(bus, page.data(), nullptr, RefreshMode::Full, false);
    fakeMillis() += 500;
    driver.controllerIdle(bus);
    expectReset();

    driver.display(bus, page.data(), nullptr, RefreshMode::Full, false);
    driver.beginGrayscale(bus, page.data(), GrayscaleMode::Direct, RefreshMode::Full, false);
    const auto beforeImage = resetPulses;
    driver.displayGray(bus, page.data(), false, nullptr, true);
    assert(resetPulses == beforeImage + 1 && "entering FourGray must reset");
    expectReset();  // FourGray to Gray3

    driver.display(bus, page.data(), nullptr, RefreshMode::Full, false);
    driver.display(bus, bw.data(), nullptr, RefreshMode::Fast, false);
    assert(bus.interval == 0xd7);
    const auto afterFast = resetPulses;
    overlay();
    assert(resetPulses == afterFast && "a completed full-frame FAST paint also qualifies");

    driver.display(bus, page.data(), nullptr, RefreshMode::Full, false);
    driver.displayWindow(bus, bw.data(), nullptr, 0, 0, 8, 1, false);
    expectReset();  // a window is not a new full-page base

    for (const auto failure : {EpdBus::WaitResult::Missing, EpdBus::WaitResult::Stuck}) {
      driver.display(bus, page.data(), nullptr, RefreshMode::Full, false);
      bus.result = failure;
      driver.display(bus, page.data(), nullptr, RefreshMode::Full, false);
      bus.result = EpdBus::WaitResult::Complete;
      expectReset();  // a previous success cannot mask a failed target
    }
    driver.begin(bus);
    bus.stuckRefresh = bus.refreshes + 1;
    driver.display(bus, page.data(), nullptr, RefreshMode::Full, false);
    expectReset();  // a successful target cannot mask a failed inverse

    driver.deepSleep(bus);  // isolate the next power-on from power-off
    bus.result = EpdBus::WaitResult::Missing;
    driver.begin(bus);
    bus.result = EpdBus::WaitResult::Complete;
    driver.display(bus, page.data(), nullptr, RefreshMode::Full, false);
    expectReset();  // unconfirmed power-on
  }
  {
    // Single-gray text darkness shortens the Gray3 gray record's white frames
    // (Normal=5, Dark=4, Darker=3), redraws already-visible gray pixels when
    // darkness changes on the same page, and leaves two-gray mode at 5 frames.
    driver.setOverlayFullTone(false);
    driver.setTextDarkness(0);
    gray3Page(page.data(), RefreshMode::Fast);
    assert(bus.lut23[8] == (0x80 | 5) && bus.lut23[9] == 13);

    driver.setTextDarkness(1);
    gray3Page(page.data(), RefreshMode::Fast);
    assert(bus.lut23[8] == (0x80 | 4) && bus.lut23[9] == 14 && "Dark must use 4 white frames");
    assert(bus.newAtRefresh[physical0] == 0b00010000 && "changing darkness must redraw existing gray pixels");

    // Re-rendering the same page at the same darkness holds the gray pixel again.
    gray3Page(page.data(), RefreshMode::Fast);
    assert(bus.newAtRefresh[physical0] == 0x00 && "unchanged darkness must hold existing gray pixels");

    driver.setTextDarkness(2);
    gray3Page(page.data(), RefreshMode::Fast);
    assert(bus.lut23[8] == (0x80 | 3) && bus.lut23[9] == 15 && "Darker must use 3 white frames");
    assert(bus.newAtRefresh[physical0] == 0b00010000 && "Darker must redraw existing gray pixels");

    // Two-gray / image mode keeps the calibrated 5-frame gray pulse. Run twice
    // so the second pass has no new light pixels and leaves the main Gray3 LUT
    // (not the lighten pass LUT) in bus.lut23.
    driver.setOverlayFullTone(true);
    gray3Page(page.data(), RefreshMode::Fast);
    gray3Page(page.data(), RefreshMode::Fast);
    assert(bus.lut23[8] == (0x80 | 5) && bus.lut23[9] == 13 &&
           "two-gray mode must keep the default 5-frame gray pulse");
    driver.setOverlayFullTone(false);

    // Out-of-range values clamp back to Normal (0 -> 5 frames).
    driver.setTextDarkness(99);
    gray3Page(page.data(), RefreshMode::Fast);
    assert(bus.lut23[8] == (0x80 | 5) && bus.lut23[9] == 13);
  }
  {
    // A darkness change redraws even identical masks. Idle work must keep
    // the displayed page's level after the per-paint hint is cleared.
    Uc8279cA4Driver reader;
    EpdBus panel;
    reader.begin(panel);
    reader.enableDirectGray();
    reader.setReaderRefresh(true);
    std::vector<uint8_t> base(bytes, 255), edge(bytes, 0), zero(bytes, 0);
    edge[0] = 0x40;
    const auto paint = [&] {
      reader.beginGrayscale(panel, base.data(), GrayscaleMode::Overlay, RefreshMode::Fast, false);
      reader.copyGrayscaleLsb(panel, zero.data());
      reader.copyGrayscaleMsb(panel, edge.data());
      reader.displayGray(panel, base.data(), false, nullptr, false);
    };
    const auto preload = [&] {
      auto* planes = reader.nextGrayPage(bytes);
      if (!planes) return false;
      std::copy(base.begin(), base.end(), planes);
      std::fill_n(planes + bytes, bytes, 0);
      std::copy(edge.begin(), edge.end(), planes + 2 * bytes);
      reader.controllerIdle(panel);
      return true;
    };
    paint();
    for (uint8_t level : {1, 2, 0}) {
      assert(preload());
      reader.setTextDarkness(level);
      paint();
      assert(panel.lut23[8] == (0x80 | (5 - level)) && panel.newAtRefresh[551 * 96] == 0x40);
      paint();
      assert(panel.newAtRefresh[551 * 96] == 0x00 && "unchanged gray holds");

      // Put a new edge on paper and leave a black dot to erase next turn.
      base[0] = 0x7f;
      edge[0] = 0x60;
      reader.setTextDarkness(0);
      assert(preload());
      assert(panel.lut23[1] == 0x43 + level && panel.lut23[2] == 15 - level);
      assert(panel.lut22[1] == 0x52 && panel.lut24[1] == 0x92);
      panel.commands.clear();
      reader.setTextDarkness(level);
      paint();
      assert(std::count(panel.commands.begin(), panel.commands.end(), 0x10) == 0);
      assert(panel.newAtRefresh[551 * 96] == 0x20);
      reader.setTextDarkness(0);
      reader.controllerIdle(panel);
      assert(panel.lut22[1] == 0x83 - level && panel.lut22[2] == 3 + level);
      assert(panel.lut23[1] == 0x84 - level && panel.lut23[2] == 2 + level);
      assert(panel.lut24[1] == 0x86);
      edge[0] = 0x40;
      base[0] = 255;
      assert(preload());
      reader.setTextDarkness(level);
      paint();
      assert(!reader.canUpdateGrayscaleWindow());
      reader.controllerIdle(panel);
    }
    // Switch levels before the second half of an erase. Gray3 must clear
    // the old black dot as well as redraw the retained gray edge.
    base[0] = 0x7f;
    assert(preload());
    paint();
    reader.controllerIdle(panel);
    base[0] = 255;
    assert(preload());
    paint();
    assert(!reader.canUpdateGrayscaleWindow());
    reader.setTextDarkness(2);
    paint();
    assert(panel.oldAtRefresh[551 * 96] == 0x80 && panel.newAtRefresh[551 * 96] == 0xc0);
    assert(panel.lut23[8] == 0x83 && reader.canUpdateGrayscaleWindow());

    // A full-tone overlay can leave the single-tone hint untouched.
    // Its fallback must still finish an interrupted white drive.
    base[0] = 0x7f;
    assert(preload());
    paint();
    reader.controllerIdle(panel);
    base[0] = 255;
    assert(preload());
    paint();
    assert(!reader.canUpdateGrayscaleWindow());
    reader.setOverlayFullTone(true);
    edge[0] = 0;
    paint();
    assert(panel.oldAtRefresh[551 * 96] == 0xc0 && panel.newAtRefresh[551 * 96] == 0xc0);
    assert(!preload());
  }
  {
    // Non-blocking early power-on overlaps rail ramp-up with page composition.
    gray3Page(page.data(), RefreshMode::Fast);
    fakeMillis() += 500;
    driver.controllerIdle(bus);
    const auto ons = bus.powerOns, waits = bus.busyWaits, offs = bus.powerOffs;
    driver.preparePowerOn(bus);
    driver.preparePowerOn(bus);  // idempotent while settling
    assert(bus.powerOns == ons + 1 && bus.busyWaits == waits &&
           "preparePowerOn must send CMD_POWER_ON once without blocking");
    fakeMillis() += 100;
    driver.controllerIdle(bus);
    assert(bus.powerOffs == offs && "idle must hold a prepared power-on for the usual 500 ms");
    // Composition exceeded the 60 ms power-on window and BUSY is idle: no wait needed.
    const auto before = bus.refreshes;
    gray3Page(page.data(), RefreshMode::Fast);
    assert(bus.powerOns == ons + 1 && bus.refreshes == before + 1 &&
           bus.busyWaits == waits + 1 && "settled power-on must not re-power or wait again");

    // When BUSY is still asserted when settlePower() runs, waitActiveLow drains it.
    fakeMillis() += 500;
    driver.controllerIdle(bus);
    const auto ons2 = bus.powerOns, waits2 = bus.busyWaits;
    driver.preparePowerOn(bus);
    bus.busyPolls = 1;  // BUSY still asserted when showGray3 calls ensurePowerOn
    gray3Page(page.data(), RefreshMode::Fast);
    assert(bus.powerOns == ons2 + 1 && bus.busyWaits == waits2 + 2 &&
           "still-busy power-on must finish waiting before refresh");

    // beginGrayscale() also starts non-blocking power-on when resuming from idle.
    fakeMillis() += 500;
    driver.controllerIdle(bus);
    const auto ons3 = bus.powerOns, waits3 = bus.busyWaits;
    driver.beginGrayscale(bus, page.data(), GrayscaleMode::Overlay, RefreshMode::Fast, false);
    assert(bus.powerOns == ons3 + 1 && bus.busyWaits == waits3 &&
           "beginGrayscale from idle must overlap CMD_POWER_ON with plane rendering");
    driver.writeGrayscalePlaneStrip(bus, GrayPlane::Lsb, lsbMask.data(), 0, 552);
    driver.writeGrayscalePlaneStrip(bus, GrayPlane::Msb, msbMask.data(), 0, 552);
    fakeMillis() += 60;
    driver.displayGray(bus, page.data(), false, nullptr, false);
    assert(bus.powerOns == ons3 + 1 && bus.busyWaits == waits3 + 1);

    // A page that is never drawn does not leave the panel powered.
    fakeMillis() += 500;
    driver.controllerIdle(bus);
    const auto off4 = bus.powerOffs;
    driver.preparePowerOn(bus);
    fakeMillis() += 500;
    driver.controllerIdle(bus);
    assert(bus.powerOffs == off4 + 1 && "an unused prepared power-on must time out");

    // An unwatched power-on is not a confirmed one: Gray3 after B/W resets.
    driver.display(bus, page.data(), nullptr, RefreshMode::Full, false);
    fakeMillis() += 500;
    driver.controllerIdle(bus);
    driver.preparePowerOn(bus);
    const auto resets4 = resetPulses;
    gray3Page(page.data(), RefreshMode::Fast);
    assert(resetPulses > resets4);

    // Deep sleep straight after it settles, then powers off.
    fakeMillis() += 500;
    driver.controllerIdle(bus);
    driver.preparePowerOn(bus);
    bus.busyPolls = 1;
    const auto waits4 = bus.busyWaits, offs4 = bus.powerOffs;
    driver.deepSleep(bus);
    assert(bus.busyWaits == waits4 + 2 && bus.powerOffs == offs4 + 1);
    driver.begin(bus);
  }
  {
    // Quick Resume wake via restoreVisibleFrame(): seeds DTM1 and Gray3 history
    // so an AA reader wake paints in one Gray3 refresh without a B/W clear pass.
    driver.begin(bus);
    std::vector<uint8_t> saved(bytes, 0xff);
    saved[0] = 0b10111111;  // bit 6 was black on the Quick Resume frame
    const auto beforeRestore = bus.refreshes;
    assert(!driver.restoreVisibleFrame(bus, nullptr));
    assert(driver.restoreVisibleFrame(bus, saved.data()));
    assert(bus.refreshes == beforeRestore && "restoreVisibleFrame must not trigger a refresh");
    gray3Page(page.data(), RefreshMode::Fast);
    assert(bus.refreshes == beforeRestore + 1 && "Quick Resume AA wake must take one Gray3 refresh");
    assert(bus.interval == 0x00 && bus.oldAtRefresh[physical0] == 0b01100000 &&
           bus.newAtRefresh[physical0] == 0b00010000);
    // Quick Resume wake into a B/W screen (Home/menu) uses one FAST refresh
    // diffing against the restored frame.
    driver.begin(bus);
    assert(driver.restoreVisibleFrame(bus, saved.data()));
    const auto beforeBw = bus.refreshes;
    driver.display(bus, page.data(), nullptr, RefreshMode::Fast, false);
    assert(bus.refreshes == beforeBw + 1 && bus.interval == 0xd7 &&
           "Quick Resume B/W wake must take one FAST refresh");
    assert(bus.oldAtRefresh[physical0] == saved[0] && bus.newAtRefresh[physical0] == page[0]);
  }
  std::cout << "PASS: A4 FAST cadence, post-AA pixel transitions, retained baseline, explicit cleanup, four-gray and "
               "Gray3 wire encoding, refresh idle hook, stock power hold and wake, idle power-off, sleep-time VCOM "
               "refresh, Gray3 codes against "
               "a reference\n";
}
