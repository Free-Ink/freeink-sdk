// The display facade over the Murphy's UC8253 driver, both real, driven the way a reader drives them: the page goes to
// displayGrayscaleBase(), then each gray mask is drawn into the same framebuffer and copied, and the page is put back
// at the end. The recorded writes are replayed into a model of the glass, which has to show each page with its gray.
// run_uc8253_murphy.py builds it with one framebuffer and with two.
#include <BoardConfig.h>

#include <cassert>
#include <cstring>
#include <functional>
#include <iostream>
#include <vector>

#define private public
#include "FreeInkDisplay.h"
#undef private
#include "lut/Uc8253MurphyLuts.h"

using namespace freeink;

namespace {
using Bytes = std::vector<uint8_t>;
constexpr size_t kSize = 52u * 240u;
enum Level : uint8_t { Black, White, Light, Dark, OneGray };

struct Page {
  Bytes bw = Bytes(kSize, 0xFF), lsb = Bytes(kSize, 0x00), msb = Bytes(kSize, 0x00);
};

// Text of a sort: black runs whose places depend on the seed, some of them light or dark gray in the masks.
Page makePage(unsigned seed) {
  Page p;
  for (size_t i = 0; i < kSize; ++i) {
    const unsigned r = (static_cast<unsigned>(i) * 2654435761u + seed * 40503u) >> 13;
    if (r % 3 == 0) p.bw[i] = static_cast<uint8_t>(r >> 5);
    const uint8_t black = static_cast<uint8_t>(~p.bw[i]);
    p.msb[i] = black & static_cast<uint8_t>(r >> 9);
    p.lsb[i] = p.msb[i] & static_cast<uint8_t>(r >> 7);
  }
  return p;
}

// What the panel does with the bytes the driver sent. It latches a waveform bank and two planes, and every refresh
// after a reset but the first reads the planes in each other's role.
struct Glass {
  std::vector<uint8_t> level = std::vector<uint8_t>(kSize * 8, White);
  unsigned refreshes = 0, fulls = 0;
  size_t read = 0;
  Bytes dtm1, dtm2, lut22;
  unsigned sinceReset = 0;

  static bool is(const Bytes& lut, const uint8_t* table, size_t len) {
    return lut.size() == len && !std::memcmp(lut.data(), table, len);
  }
  static bool bit(const Bytes& ram, size_t pixel) {  // the framebuffer's pixel in the rotated controller RAM
    const size_t x = pixel % 416, cx = 239 - pixel / 416;
    return (ram[x * 30 + (cx >> 3)] >> (7 - (cx & 7))) & 1;
  }
  void replay(const EpdBus& bus) {
    for (; read < bus.writes.size(); ++read) {
      const auto& w = bus.writes[read];
      if (w.command == 0x01) sinceReset = 0;  // the init that follows every reset
      if (w.command == 0x10) dtm1 = w.bytes;
      if (w.command == 0x13) dtm2 = w.bytes;
      if (w.command == 0x22) lut22 = w.bytes;
      if (w.command == 0x12) refresh();
    }
  }
  void refresh() {
    ++refreshes;
    const Bytes& one = sinceReset % 2 ? dtm2 : dtm1;
    const Bytes& two = sinceReset % 2 ? dtm1 : dtm2;
    ++sinceReset;
    const bool full = is(lut22, MURPHY_LUT_22_DEFAULT, sizeof(MURPHY_LUT_22_DEFAULT));
    const bool fast = is(lut22, MURPHY_LUT_22_FAST, sizeof(MURPHY_LUT_22_FAST));
    const bool nudge = is(lut22, MURPHY_LUT_22_GRAY, sizeof(MURPHY_LUT_22_GRAY));
    const bool text = is(lut22, MURPHY_LUT_22_TEXT, sizeof(MURPHY_LUT_22_TEXT));
    assert(full + fast + nudge + text == 1);
    fulls += full;
    for (size_t i = 0; i < level.size(); ++i) {
      const bool a = bit(one, i), b = bit(two, i);
      uint8_t& px = level[i];
      if (full) {
        assert(a == b);
        px = b ? White : Black;
      } else if (fast) {
        if (a != b) px = b ? White : Black;  // unchanged pixels rest
      } else if (nudge) {
        if ((a || b) && px == Black) px = a ? Dark : Light;
      } else if (!(a && b)) {
        px = b ? White : a ? OneGray : Black;
      }
    }
  }
  bool shows(const Page& p, bool onePass, bool withGray = true) const {
    for (size_t i = 0; i < level.size(); ++i) {
      const uint8_t mask = 0x80 >> (i & 7);
      uint8_t want = p.bw[i >> 3] & mask ? White : Black;
      if (withGray && (p.msb[i >> 3] & mask)) want = onePass ? OneGray : p.lsb[i >> 3] & mask ? Dark : Light;
      if (level[i] != want) return false;
    }
    return true;
  }
};

struct Reader {
  FreeInkDisplay display{1, 2, 3, 4, 5, 6};
  Glass glass;
  Reader() { display.begin(); }
  void draw(const Bytes& frame) { std::memcpy(display.getFrameBuffer(), frame.data(), frame.size()); }
  void masks(const Page& p) {
    draw(p.lsb);
    display.copyGrayscaleLsbBuffers(display.getFrameBuffer());
    draw(p.msb);
    display.copyGrayscaleMsbBuffers(display.getFrameBuffer());
    display.displayGrayBuffer();
  }
  void putBack(const Page& p) {
    draw(p.bw);
    display.cleanupGrayscaleBuffers(display.getFrameBuffer());
    glass.replay(display._bus);
  }
  void textPage(const Page& p, FreeInkDisplay::RefreshMode mode = FreeInkDisplay::FAST_REFRESH) {
    draw(p.bw);
    display.displayGrayscaleBase(mode);
    masks(p);
    putBack(p);
  }
  void plain(const Page& p, FreeInkDisplay::RefreshMode mode) {
    draw(p.bw);
    display.displayBuffer(mode);
    glass.replay(display._bus);
  }
  unsigned refreshesOf(const std::function<void()>& step) {
    const unsigned before = glass.refreshes;
    step();
    return glass.refreshes - before;
  }
};

void testTwoPassPages() {
  Reader r;
  r.plain(makePage(1), FreeInkDisplay::HALF_REFRESH);
  const unsigned fulls = r.glass.fulls;
  for (unsigned n = 2; n < 6; ++n) {
    const Page p = makePage(n);
    assert(r.refreshesOf([&] { r.textPage(p); }) == 2);  // the page, then its nudge
    assert(r.glass.shows(p, false));
  }
  const Page menu = makePage(6);
  r.plain(menu, FreeInkDisplay::FAST_REFRESH);  // B/W over a gray page
  assert(r.glass.shows(menu, false, false));
  assert(r.glass.fulls == fulls);  // FAST stayed FAST
}

void testOnePassPages() {
  Reader r;
  r.display.setReaderRefresh(true);
  r.plain(makePage(1), FreeInkDisplay::HALF_REFRESH);
  const unsigned fulls = r.glass.fulls;
  for (unsigned n = 2; n < 6; ++n) {
    const Page p = makePage(n);
    assert(r.refreshesOf([&] { r.textPage(p); }) == 1);
    assert(r.glass.shows(p, true));
  }
  const Page menu = makePage(6);
  r.plain(menu, FreeInkDisplay::FAST_REFRESH);
  assert(r.glass.shows(menu, true, false));
  const Page back = makePage(5);
  assert(r.refreshesOf([&] { r.textPage(back); }) == 1);
  assert(r.glass.shows(back, true));
  assert(r.glass.fulls == fulls);

  // A page with a picture: the host shows it B/W and adds both of its grays.
  const Page picture = makePage(7);
  r.display.setOverlayFullTone(true);
  assert(r.display.grayscaleCapabilities().base == GrayscaleBase::Separate);
  assert(r.refreshesOf([&] { r.textPage(picture); }) == 2);
  assert(r.glass.shows(picture, false));
  r.display.setOverlayFullTone(false);

  // A clean refresh keeps its two passes.
  const Page clean = makePage(8);
  assert(r.refreshesOf([&] { r.textPage(clean, FreeInkDisplay::HALF_REFRESH); }) == 2);
  assert(r.glass.shows(clean, false));
}

// A host that runs out of memory for the masks cleans up without a gray pass: the page still has to come up.
void testAnAbandonedPassShowsItsPage() {
  Reader r;
  r.display.setReaderRefresh(true);
  r.plain(makePage(1), FreeInkDisplay::HALF_REFRESH);
  const Page p = makePage(2);
  r.draw(p.bw);
  r.display.displayGrayscaleBase(FreeInkDisplay::FAST_REFRESH);
  assert(r.refreshesOf([&] { r.putBack(p); }) == 1);
  assert(r.glass.shows(p, true, false));
  assert(r.refreshesOf([&] { r.putBack(p); }) == 0);  // once
}
}  // namespace

int main() {
  BoardConfig::ACTIVE.displayWidth = 416;
  BoardConfig::ACTIVE.displayHeight = 240;
  testTwoPassPages();
  testOnePassPages();
  testAnAbandonedPassShowsItsPage();
  std::cout << "PASS: display facade over the UC8253 Murphy driver, a reader's page flow\n";
}
