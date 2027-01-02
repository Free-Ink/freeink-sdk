#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <type_traits>
#include <vector>
// Inspect private state without adding test-only methods to the SDK API.
#define private public
#include "FreeInkDisplay.h"
#include "src/driver/Ssd1677Driver.h"
#include "src/driver/Uc8179Driver.h"
#include "src/driver/Uc8279X4Driver.h"
#include "src/driver/UcVcom.h"
#include "src/lut/Ssd1677Luts.h"
#include "src/lut/X4ProTextAaLuts.h"
#include "src/lut/X4ProImageLuts.h"
#undef private

using namespace freeink;
using Bytes = std::vector<uint8_t>;

static uint8_t lastRegister(const EpdBus& bus, uint8_t command) {
  for (auto i = bus.writes.rbegin(); i != bus.writes.rend(); ++i)
    if (i->command == command && !i->bytes.empty()) return i->bytes[0];
  assert(false);
  return 0;
}

static const Bytes& lastPlane(const EpdBus& bus, uint8_t command) {
  for (auto i = bus.writes.rbegin(); i != bus.writes.rend(); ++i)
    if (i->command == command) return i->bytes;
  assert(false);
  static const Bytes empty;
  return empty;
}

static Bytes frame(unsigned seed) {
  Bytes b(48000);
  for (size_t i = 0; i < b.size(); ++i) b[i] = uint8_t((i * 37 + i / 100 * 11 + seed) ^ (i >> 8));
  return b;
}

template <class Driver>
static void testStream(bool reverse, unsigned gateOffset) {
  Driver d;
  EpdBus bus;
  const auto a = frame(3), b = frame(89);
  for (bool invert : {false, true}) {
    bus.clear();
    d.streamPlane(bus, 0x13, a.data(), invert);
    assert(bus.writes.size() == 1);
    const auto& w = bus.writes.front();
    assert(w.transactions == 1 && w.bytes.size() == 60000);
    for (unsigned y = 0; y < 600; ++y)
      for (unsigned x = 0; x < 100; ++x) {
        uint8_t expected = 0xff;
        if (y >= gateOffset && y < gateOffset + 480) {
          unsigned row = y - gateOffset;
          if (reverse) row = 479 - row;
          expected = a[row * 100 + x];
          if (invert) expected = uint8_t(~expected);
        }
        assert(w.bytes[y * 100 + x] == expected);
      }
  }
  bus.clear();
  d.streamPlaneXor(bus, 0x13, a.data(), b.data());
  assert(bus.writes.size() == 1 && bus.writes[0].transactions == 1);
  assert(bus.writes[0].bytes.size() == 60000);
  for (unsigned y = 0; y < 600; ++y)
    for (unsigned x = 0; x < 100; ++x) {
      uint8_t expected = 0xff;
      if (y >= gateOffset && y < gateOffset + 480) {
        unsigned row = y - gateOffset;
        if (reverse) row = 479 - row;
        expected = a[row * 100 + x] ^ b[row * 100 + x];
      }
      assert(bus.writes[0].bytes[y * 100 + x] == expected);
    }
  d._grayRefreshedOnce = true;
  d._oldPlaneValid = true;
  d._needFullClear = false;
  bus.clear();
  d.displayGrayscaleBase(bus, a.data(), RefreshMode::Full, false);
  assert(lastRegister(bus, 0xe5) == 0x1e);  // honor Full even after an AA page
  for (const auto& w : bus.writes)
    if (w.command == 0x10 || w.command == 0x13) assert(w.transactions == 1);
}

static void testSsd() {
  const auto b = frame(33);
  // Outside the reader a fast refresh is the plain OTP one on every board.
  const uint8_t fastSeq = 0xfc;
  for (auto mode : {RefreshMode::Full, RefreshMode::Half, RefreshMode::Fast}) {
    EpdBus bus;
    Ssd1677Driver d;
    d.begin(bus);
    bus.clear();
    d.display(bus, b.data(), nullptr, mode, false);
    assert(lastRegister(bus, 0x22) == (mode == RefreshMode::Full ? 0xf7 : 0xd7));
    bus.clear();
    d.display(bus, b.data(), nullptr, RefreshMode::Fast, false);
    assert(lastRegister(bus, 0x22) == fastSeq);
  }
  // The first-paint-after-boot/wake promotion must survive turnOff. A caller that powers
  // the panel down on every refresh (CrossPoint's sunlight fading fix) otherwise never
  // consumes the one-shot, and its differential FAST cannot clear the sleep screen.
  {
    EpdBus bus;
    Ssd1677Driver d;
    d.begin(bus);
    // The activation value is not the LAST 0x22 write here: 0xfc does not self-power-off,
    // so the driver follows it with the separate 0x22=0x03 power-down sequence.
    const auto activated = [&bus](uint8_t seq) {
      for (const auto& w : bus.writes)
        if (w.command == 0x22 && !w.bytes.empty() && w.bytes[0] == seq) return true;
      return false;
    };
    bus.clear();
    d.display(bus, b.data(), nullptr, RefreshMode::Fast, true);
    assert(activated(0xd7) && !activated(0xfc));
    bus.clear();
    d.display(bus, b.data(), nullptr, RefreshMode::Fast, true);
    assert(activated(fastSeq) && !activated(0xd7));
    assert(lastRegister(bus, 0x22) == 3 && !d._isScreenOn);
  }
  EpdBus bus;
  Ssd1677Driver d;
  d.begin(bus);
  bus.clear();
  d.displayGray(bus, b.data(), false, nullptr, false);
  assert(lastRegister(bus, 0x22) == 0xcc && d._isScreenOn);
  d.deepSleep(bus);
  assert(lastRegister(bus, 0x22) == 3 && !d._isScreenOn);
  bus.clear();
  d.displayGray(bus, b.data(), true, nullptr, false);
  assert(lastRegister(bus, 0x22) == 0xcf && !d._isScreenOn);
}

template <class Driver>
static void testAsyncFrame() {
  Driver driver;
  FreeInkDisplay display(12, 11, 13, 18, 14, 6);
  display._driver = &driver;
  display.begin();
  const auto submitted = frame(27), redrawn = frame(94);
  std::memcpy(display.getFrameBuffer(), submitted.data(), submitted.size());
  display.displayBufferAsync(FreeInkDisplay::FAST_REFRESH);
  assert(display.isRefreshPending());
  std::memcpy(display.getFrameBuffer(), redrawn.data(), redrawn.size());
  display.completeDisplay();
  // Finish must sync the frame actually submitted, even after the caller draws.
  const auto& old = display._bus.writes.back();
  assert(old.command == 0x10 && old.bytes.size() == 60000);
  for (unsigned y = 0; y < 480; ++y) {
    unsigned dst;
    if constexpr (std::is_same<Driver, Uc8179Driver>::value)
      dst = 479 - y;
    else
      dst = 120 + y;
    assert(std::equal(submitted.begin() + y * 100, submitted.begin() + (y + 1) * 100, old.bytes.begin() + dst * 100));
  }
  assert(!display.isRefreshPending());
  // Shadow-free entry points require the live frame to survive until finish.
  std::memcpy(display.getFrameBuffer(), redrawn.data(), redrawn.size());
  display.triggerDisplay(FreeInkDisplay::FAST_REFRESH, false);
  display.completeDisplay();
  const auto& next = display._bus.writes.back();
  unsigned firstRow = std::is_same<Driver, Uc8179Driver>::value ? 479 : 0;
  unsigned offset = std::is_same<Driver, Uc8179Driver>::value ? 0 : 12000;
  assert(std::equal(redrawn.begin() + firstRow * 100, redrawn.begin() + (firstRow + 1) * 100,
                    next.bytes.begin() + offset));
#ifdef EINK_DISPLAY_SINGLE_BUFFER_MODE
  std::memcpy(display.getFrameBuffer(), submitted.data(), submitted.size());
  display.displayAsyncImpl(FreeInkDisplay::FAST_REFRESH, false, true);
  display.completeDisplay();
  const auto& noShadow = display._bus.writes.back();
  assert(std::equal(submitted.begin() + firstRow * 100, submitted.begin() + (firstRow + 1) * 100,
                    noShadow.bytes.begin() + offset));
#endif
  display.releaseBuffers();
  free(driver._grayBase);
}

// Hosts plan around fastRefreshNeedsHostFrame() and asyncRefreshHoldsFrameBuffer()
// instead of asking for the X3. Pin each answer per panel selection, and pin that the
// facade's own decisions follow it, with the same async-capable driver behind all three.
static void testPanelPredicates() {
  enum class Sel { X4, X3, M5 };
  for (Sel sel : {Sel::X4, Sel::X3, Sel::M5}) {
    Uc8179Driver driver;
    FreeInkDisplay display(12, 11, 13, 18, 14, 6);
    if (sel == Sel::X3) display.setDisplayX3();
    if (sel == Sel::M5) display.setDisplayM5PaperColor();
    assert(display.fastRefreshNeedsHostFrame() == (sel == Sel::X4));
    assert(display.asyncRefreshHoldsFrameBuffer() == (sel == Sel::X3));
    assert(display.asyncRefreshHoldsFrameBuffer() == display.isX3Mode());
    display._driver = &driver;
    display.begin();
    const bool holds = display.asyncRefreshHoldsFrameBuffer();
#ifdef EINK_DISPLAY_SINGLE_BUFFER_MODE
    const auto page = frame(41);
    std::memcpy(display.getFrameBuffer(), page.data(), page.size());
    // No shadow where the refresh holds the frame buffer: the refresh completes first.
    display.displayBufferAsync(FreeInkDisplay::FAST_REFRESH);
    assert(display.isRefreshPending() == !holds);
    assert((display._asyncShadow != nullptr) == !holds);
    display.completeDisplay();
    // Pending on every selection, but the finish reads the live frame buffer only there.
    display.triggerDisplayAsync(FreeInkDisplay::FAST_REFRESH, false);
    assert(display.isRefreshPending());
    assert((display._pendingSingleBufferFrame == display.getFrameBuffer()) == holds);
    display.completeDisplay();
#else
    (void)holds;
    // A released secondary turns FAST into HALF only where FAST diffs against the host frame.
    assert(display.releaseSecondaryBuffer());
    assert(display.resolveReleasedMode(FreeInkDisplay::FAST_REFRESH) ==
           (display.fastRefreshNeedsHostFrame() ? FreeInkDisplay::HALF_REFRESH : FreeInkDisplay::FAST_REFRESH));
    assert(display.resolveReleasedMode(FreeInkDisplay::HALF_REFRESH) == FreeInkDisplay::HALF_REFRESH);
    display.setSingleBufferFastDiff(true);
    assert(display.resolveReleasedMode(FreeInkDisplay::FAST_REFRESH) == FreeInkDisplay::FAST_REFRESH);
#endif
    display.releaseBuffers();
    free(driver._grayBase);
  }
}

#ifndef EINK_DISPLAY_SINGLE_BUFFER_MODE
// displayGrayscaleBase() shows a page without swapping the buffers. After the cleanup that ends the pass, that page
// is what the next FAST has to diff against: the SSD1677 gets it as the RED plane.
static void testFastAfterGrayBaseDiffsAgainstIt() {
  const auto board = BoardConfig::ACTIVE.board;
  BoardConfig::ACTIVE.board = BoardConfig::Board::XteinkX4;
  Ssd1677Driver driver;
  FreeInkDisplay display(12, 11, 13, 18, 14, 6);
  display._driver = &driver;
  display.begin();
  const auto draw = [&](const Bytes& page) { std::memcpy(display.getFrameBuffer(), page.data(), page.size()); };
  draw(frame(11));
  display.displayBuffer(FreeInkDisplay::HALF_REFRESH);
  const Bytes page = frame(22), next = frame(33);
  draw(page);
  display.displayGrayscaleBase(FreeInkDisplay::FAST_REFRESH);
  display.cleanupGrayscaleBuffers(display.getFrameBuffer());
  display._bus.clear();
  draw(next);
  display.displayBuffer(FreeInkDisplay::FAST_REFRESH);
  std::vector<Bytes> red;
  for (const auto& w : display._bus.writes)
    if (w.command == 0x26 && w.bytes.size() == page.size()) red.push_back(w.bytes);
  assert(!red.empty() && red.front() == page);
  assert(lastPlane(display._bus, 0x24) == next);
  display.releaseBuffers();
  BoardConfig::ACTIVE.board = board;
}

// cleanupGrayscaleWithPreviousBuffer() only ever runs at the tail (or abort point) of a
// grayscale plane pass, and those passes use the write framebuffer as plane scratch. So
// frameBufferActive is the only thing that can be the displayed B/W frame: with the secondary
// away the driver must be told there is no baseline, never handed the plane. Handing it over
// rebases the controller's previous-frame RAM from the page's own glyph plane.
static void testGrayCleanupBaseline() {
  const auto page = frame(51), planeScratch = frame(77);

  // Secondary resident: the displayed frame is the baseline, and the write buffer is restored
  // from it so the next B/W draw starts from a real frame rather than plane bytes.
  {
    Uc8279X4Driver driver;
    FreeInkDisplay display(12, 11, 13, 18, 14, 6);
    display._driver = &driver;
    display.begin();
    std::memcpy(display.getFrameBuffer(), page.data(), page.size());
    display.displayBuffer(FreeInkDisplay::FAST_REFRESH);  // swaps: frameBufferActive == page
    std::memcpy(display.getFrameBuffer(), planeScratch.data(), planeScratch.size());
    display._bus.clear();
    display.cleanupGrayscaleWithPreviousBuffer();
    assert(std::count_if(display._bus.writes.begin(), display._bus.writes.end(),
                         [](const auto& w) { return w.command == 0x10; }) == 1);
    assert(driver._oldPlaneValid);
    assert(std::equal(page.begin(), page.end(), display.getFrameBuffer()));
    display.releaseBuffers();
    free(driver._grayBase);
  }

  // Secondary released, then lent: in both cases no copy of the displayed frame exists, so
  // nothing may be streamed into controller RAM and the driver must fall back to a clean sync.
  for (bool lend : {false, true}) {
    Uc8279X4Driver driver;
    FreeInkDisplay display(12, 11, 13, 18, 14, 6);
    display._driver = &driver;
    display.begin();
    std::memcpy(display.getFrameBuffer(), page.data(), page.size());
    display.displayBuffer(FreeInkDisplay::FAST_REFRESH);
    assert(driver._oldPlaneValid);
    if (lend)
      assert(display.borrowSecondaryBuffer(nullptr) != nullptr);
    else
      assert(display.releaseSecondaryBuffer());
    std::memcpy(display.getFrameBuffer(), planeScratch.data(), planeScratch.size());
    display._bus.clear();
    display.cleanupGrayscaleWithPreviousBuffer();
    for (const auto& w : display._bus.writes) assert(w.command != 0x10 && w.command != 0x13);
    assert(driver._needFullClear && !driver._oldPlaneValid);
    if (lend) assert(display.returnSecondaryBuffer());
    display.releaseBuffers();
    free(driver._grayBase);
  }
}
#endif

// A driver with no grayscale implementation must never advertise support.
class BwOnlyDriver : public PanelDriver {
 public:
  uint32_t spiHz() const override { return 10000000; }
  BusyPolarity busyPolarity() const override { return BusyPolarity::ActiveHigh; }
  PanelGeometry geometry() const override { return {800, 480, 100, 48000}; }
  void begin(EpdBus&) override {}
  void deepSleep(EpdBus&) override {}
  void display(EpdBus&, const uint8_t*, const uint8_t*, RefreshMode, bool) override {}
};

class CombinedGrayDriver : public BwOnlyDriver {
 public:
  GrayscaleCapabilities grayscaleCapabilities(GrayscaleMode mode = GrayscaleMode::Overlay) const override {
    if (mode != GrayscaleMode::Overlay) return {};
    return {GrayscaleEncoding::OverlayMasks, GrayscaleBase::Combined, true, false, true};
  }
};

static void testCapabilities() {
  FreeInkDisplay display(1, 2, 3, 4, 5, 6);
  assert(!display.grayscaleCapabilities().supported());
  BwOnlyDriver bw;
  display._driver = &bw;
  assert(!display.grayscaleCapabilities().supported());
  assert(!display.supportsStripGrayscale());

  Ssd1677Driver ssd;
  display._driver = &ssd;
  auto caps = display.grayscaleCapabilities();
  assert(caps.supported() && caps.encoding == GrayscaleEncoding::OverlayMasks);
  assert(caps.stripUploads && caps.asyncBase && !caps.stagingWhileBusy);
  assert(caps.base == GrayscaleBase::Separate);
  assert(display.supportsStripGrayscale() == caps.stripUploads);
  assert(display.supportsAsyncGrayscaleBase() == caps.asyncBase);
  assert(display.grayscaleCapabilities(GrayscaleMode::Absolute).supported());
  assert(!display.grayscaleCapabilities(static_cast<GrayscaleMode>(255)).supported());
  display._inversionDirty = true;
  assert(!display.grayscaleCapabilities().asyncBase);
  assert(display.grayscaleCapabilities().stripUploads);
  assert(!display.supportsAsyncGrayscaleBase());
  display._inversionDirty = false;

  CombinedGrayDriver combined;
  display._driver = &combined;
  assert(display.combinesGrayscaleBase());
  assert(display.supportsBusyGrayscaleStaging());
  assert(!display.supportsAsyncGrayscaleBase());
  display._inverted = true;
  caps = display.grayscaleCapabilities();
  assert(!caps.supported() && !caps.stripUploads && !caps.asyncBase && !caps.stagingWhileBusy);
  assert(!display.combinesGrayscaleBase() && !display.supportsBusyGrayscaleStaging());
  assert(!display.supportsStripGrayscale());
  display._inverted = false;

  Uc8179Driver uc8179;
  Uc8279X4Driver uc8279;
  for (PanelDriver* driver : {static_cast<PanelDriver*>(&uc8179), static_cast<PanelDriver*>(&uc8279)}) {
    display._driver = driver;
    caps = display.grayscaleCapabilities();
    assert(caps.supported() && !caps.stripUploads && !caps.asyncBase && !caps.stagingWhileBusy);
    assert(display.grayscaleCapabilities(GrayscaleMode::Absolute).supported());
    assert(!display.grayscaleCapabilities(GrayscaleMode::Absolute).stripUploads);
  }
  // Queries must neither start a refresh nor write the panel bus.
  assert(display._bus.writes.empty() && !display.isRefreshPending());
}

static void testAbsolutePipeline() {
  Ssd1677Driver driver;
  FreeInkDisplay display(1, 2, 3, 4, 5, 6);
  display._driver = &driver;
  display.begin();
  const auto bw = frame(33), lsb = frame(14), msb = frame(29);
  std::memcpy(display.getFrameBuffer(), bw.data(), bw.size());
  const auto absolute = GrayscaleMode::Absolute;
  assert(display.grayscaleCapabilities(absolute).base == GrayscaleBase::Combined);
  for (bool strips : {false, true}) {
    display._bus.clear();
    assert(display.displayGrayscaleBase(absolute));
    assert(display._bus.writes.empty());
    if (strips) {
      for (unsigned y = 0; y < 480; y += 80) {
        display.writeGrayscalePlaneStrip(FreeInkDisplay::GRAY_PLANE_LSB, lsb.data() + y * 100, y, 80);
        display.writeGrayscalePlaneStrip(FreeInkDisplay::GRAY_PLANE_MSB, msb.data() + y * 100, y, 80);
      }
    } else
      display.copyGrayscaleBuffers(lsb.data(), msb.data());
    Bytes plane0, plane1;
    for (const auto& w : display._bus.writes) {
      if (w.command == 0x24) plane0.insert(plane0.end(), w.bytes.begin(), w.bytes.end());
      if (w.command == 0x26) plane1.insert(plane1.end(), w.bytes.begin(), w.bytes.end());
    }
    assert(plane0.size() == lsb.size() && plane1.size() == msb.size());
    for (size_t i = 0; i < lsb.size(); ++i) {
      assert(plane0[i] == uint8_t(~lsb[i]) && plane1[i] == uint8_t(~msb[i]));
    }
    for (const auto& w : display._bus.writes) assert(w.command != 0x20);
    display.displayGrayBuffer(false);
    assert(std::count_if(display._bus.writes.begin(), display._bus.writes.end(),
                         [](const auto& w) { return w.command == 0x20; }) == 1);
    assert(lastRegister(display._bus, 0x22) == 0xCC);
    assert(driver._isScreenOn && driver._needsGrayClear);
    display.cleanupGrayscaleBuffers(bw.data());
    assert(driver._needsGrayClear);
    display._bus.clear();
    display.displayBufferAsync(FreeInkDisplay::FAST_REFRESH);
    assert(lastRegister(display._bus, 0x22) == 0xD7);
    display.waitRefreshComplete();
    assert(!driver._needsGrayClear);
  }
  // Explicit shutdown must use its own activation after the gray refresh wait.
  assert(display.displayGrayscaleBase(absolute));
  display.copyGrayscaleBuffers(lsb.data(), msb.data());
  display._bus.clear();
  display.displayGrayBuffer(true);
  std::vector<uint8_t> activations;
  for (const auto& w : display._bus.writes) {
    if (w.command == 0x22) activations.push_back(w.bytes.at(0));
  }
  assert((activations == std::vector<uint8_t>{0xCC, 0x03}));
  assert(!driver._isScreenOn && driver._needsGrayClear);
  for (unsigned failure = 0; failure < 6; ++failure) {
    assert(display.displayGrayscaleBase(absolute));
    display._bus.clear();
    if (failure == 0) display.copyGrayscaleLsbBuffers(lsb.data());  // missing MSB
    if (failure == 1) display.writeGrayscalePlaneStrip(FreeInkDisplay::GRAY_PLANE_LSB, lsb.data(), 80, 80);
    if (failure == 2) display.writeGrayscalePlaneStrip(FreeInkDisplay::GRAY_PLANE_LSB, lsb.data(), 0, 481);
    if (failure == 3) display.copyGrayscaleLsbBuffers(nullptr);
    if (failure == 4) {
      display.copyGrayscaleBuffers(lsb.data(), msb.data());
      display.copyGrayscaleLsbBuffers(lsb.data());  // duplicate plane
    }
    if (failure == 5) {
      display.copyGrayscaleMsbBuffers(msb.data());
      display.copyGrayscaleLsbBuffers(lsb.data());
    }
    display.displayGrayBuffer();
    for (const auto& w : display._bus.writes) assert(w.command != 0x20);
    display.cleanupGrayscaleBuffers(nullptr);
    display._bus.clear();
    display.displayBuffer(FreeInkDisplay::FAST_REFRESH, true);
    assert(lastRegister(display._bus, 0x22) == 0xD7);
  }
  assert(display.displayGrayscaleBase(absolute));
  display.copyGrayscaleLsbBuffers(lsb.data());
  display.setInverted(true);
  assert(display._grayscaleMode == GrayscaleMode::Overlay);
  assert(!display.displayGrayscaleBase(absolute));
  display.setInverted(false);
  display._bus.clear();
  assert(display.displayGrayscaleBase(absolute));
  assert(display._bus.writes.empty() && display._inversionDirty);
  display.copyGrayscaleBuffers(lsb.data(), msb.data());
  display.displayGrayBuffer();
  assert(!display._inversionDirty);
  assert(display.displayGrayscaleBase(absolute));
  display.deepSleep();
  assert(display._grayscaleMode == GrayscaleMode::Overlay);
  display.releaseBuffers();

  Ssd1677Config unsupported = ssd1677DefaultConfig();
  unsupported.absoluteGrayscale = false;
  Ssd1677Driver other(unsupported);
  FreeInkDisplay noAbsolute(1, 2, 3, 4, 5, 6);
  noAbsolute._driver = &other;
  assert(!noAbsolute.displayGrayscaleBase(absolute));
  assert(noAbsolute._bus.writes.empty());
}

template <class Driver>
static void testUltraChipAbsolute(bool reverse, unsigned gateOffset, bool inverted) {
  for (bool snapshot : {false, true})
    for (bool turnOff : {false, true}) {
      Driver driver;
      FreeInkDisplay display(1, 2, 3, 4, 5, 6);
      display._driver = &driver;
      display.begin();
      if (!snapshot) {
        free(driver._grayBase);
        driver._grayBase = nullptr;
      }
      const auto bw = frame(91), lsb = frame(13), msb = frame(29);
      memcpy(display.getFrameBuffer(), bw.data(), bw.size());
      assert(display.displayGrayscaleBase(GrayscaleMode::Absolute));
      display._bus.clear();
      display.copyGrayscaleBuffers(lsb.data(), msb.data());
      for (unsigned p = 0; p < 2; ++p) {
        const auto& input = p ? msb : lsb;
        const auto command = p ? 0x13 : 0x10;
        const auto it = std::find_if(display._bus.writes.begin(), display._bus.writes.end(),
                                     [command](const auto& w) { return w.command == command; });
        assert(it != display._bus.writes.end() && it->bytes.size() == 60000);
        for (unsigned y = 0; y < 600; ++y)
          for (unsigned x = 0; x < 100; ++x) {
            uint8_t expected = 0xff;
            if (y >= gateOffset && y < gateOffset + 480) {
              unsigned row = y - gateOffset;
              if (reverse) row = 479 - row;
              expected = input[row * 100 + x];
              if (inverted) expected = uint8_t(~expected);
            }
            assert(it->bytes[y * 100 + x] == expected);
          }
      }
      if (snapshot) assert(memcmp(driver._grayBase, bw.data(), bw.size()) == 0);
      display.displayGrayBuffer(turnOff);
      assert(driver._isScreenOn == !turnOff);
      assert(driver._needFullClear && !driver._absoluteInput);
      display.cleanupGrayscaleBuffers(bw.data());
      assert(driver._needFullClear);
      display.displayBuffer(FreeInkDisplay::FAST_REFRESH);
      assert(!driver._needFullClear);
      // Incomplete uploads are canceled without a gray activation and still force a clean.
      assert(display.displayGrayscaleBase(GrayscaleMode::Absolute));
      display.copyGrayscaleLsbBuffers(lsb.data());
      display._bus.clear();
      display.displayGrayBuffer();
      for (const auto& w : display._bus.writes) assert(w.command != 0x12);
      display.cleanupGrayscaleBuffers(bw.data());
      assert(driver._needFullClear && !driver._absoluteInput);
      display.displayGrayscaleBase(FreeInkDisplay::HALF_REFRESH);
      assert(!driver._absoluteInput);
      display.releaseBuffers();
      free(driver._grayBase);
      driver._grayBase = nullptr;
    }
}

static void testUc8179GrayShadeSplit() {
  Uc8179Driver driver;
  freeink::EpdBus bus;
  driver.begin(bus);
  const auto bw = frame(91), lsb = frame(13), msb = frame(29);
  for (auto mode : {GrayscaleMode::Absolute, GrayscaleMode::Overlay}) {
    driver.beginGrayscale(bus, bw.data(), mode, RefreshMode::Half, false);
    driver.copyGrayscaleLsb(bus, lsb.data());
    driver.copyGrayscaleMsb(bus, msb.data());
    bus.clear();
    driver.displayGray(bus, bw.data(), false, nullptr, mode == GrayscaleMode::Absolute);
    const auto light =
        std::find_if(bus.writes.begin(), bus.writes.end(), [](const auto& w) { return w.command == 0x22; });
    const auto dark =
        std::find_if(bus.writes.begin(), bus.writes.end(), [](const auto& w) { return w.command == 0x23; });
    assert(light != bus.writes.end() && dark != bus.writes.end());
    assert(light->bytes.size() == 42 && dark->bytes.size() == 42);
    assert(light->bytes[0] == 0x20 && light->bytes[1] == 2 && light->bytes[2] == 2);
    auto expected = light->bytes;
    expected[2] = 1;
    expected[3] = 2;
    assert(dark->bytes == expected);
    std::vector<size_t> pllWrites;
    size_t refresh = bus.writes.size();
    for (size_t i = 0; i < bus.writes.size(); ++i) {
      if (bus.writes[i].command == 0x30 && bus.writes[i].bytes.size() == 1) pllWrites.push_back(i);
      if (bus.writes[i].command == 0x12) refresh = i;
    }
    if (mode == GrayscaleMode::Absolute) {
      assert(pllWrites.size() == 2);
      assert(bus.writes[pllWrites[0]].bytes[0] == 0x05 && bus.writes[pllWrites[1]].bytes[0] == 0x06);
      assert(pllWrites[0] < refresh && refresh < pllWrites[1]);
    } else {
      assert(pllWrites.empty());
    }
  }
  free(driver._grayBase);
}

template <class Driver>
static void testDirectSleep() {
  Driver driver;
  FreeInkDisplay display(1, 2, 3, 4, 5, 6);
  display._driver = &driver;
  display.begin();
  const auto bw = frame(11), lsb = frame(17), msb = frame(29);
  std::memcpy(display.getFrameBuffer(), bw.data(), bw.size());
  const auto activations = [&]() {
    return std::count_if(display._bus.writes.begin(), display._bus.writes.end(),
                         [](const auto& w) { return w.command == 0x12; });
  };
  assert(display.grayscaleCapabilities(GrayscaleMode::Direct).base == GrayscaleBase::Combined);
  for (auto fallback : {FreeInkDisplay::HALF_REFRESH, FreeInkDisplay::FAST_REFRESH}) {
    driver.setReaderRefresh(true);
    assert(display.displayGrayscaleBase(GrayscaleMode::Overlay));
    display.copyGrayscaleBuffers(lsb.data(), msb.data());
    display.displayGrayBuffer(false);
    display.cleanupGrayscaleBuffers(bw.data());
    display._bus.clear();
    assert(display.displayGrayscaleBase(GrayscaleMode::Direct, fallback));
    assert(activations() == 0);
    display.copyGrayscaleBuffers(lsb.data(), msb.data());
    assert(activations() == 0);
    if constexpr (std::is_same_v<Driver, Uc8279X4Driver>) {
      for (unsigned p = 0; p < 2; ++p) {
        const auto& source = p ? msb : lsb;
        const auto uploaded = lastPlane(display._bus, p ? 0x13 : 0x10);
        assert(uploaded.size() == 60000);
        for (unsigned i = 0; i < source.size(); ++i)
          assert(uploaded[12000 + i] == uint8_t(~source[i]));
      }
    }
    display.displayGrayBuffer(false);
    assert(activations() == 1);
    display.cleanupGrayscaleBuffers(bw.data());
    display.displayBuffer(FreeInkDisplay::FAST_REFRESH, false);
    assert(activations() > 1);
  }
  display._bus.clear();
  assert(display.displayGrayscaleBase(GrayscaleMode::Direct));
  display.copyGrayscaleLsbBuffers(lsb.data());
  display.displayGrayBuffer(false);
  assert(activations() == 0);
  display.deepSleep();
  free(driver._grayBase);
}

static void testUc8279X4WaveformSelection() {
  Uc8279X4Driver driver;
  EpdBus bus;
  driver.begin(bus);
  const auto bw = frame(11);
  Bytes lsb(48000, 0), msb(48000, 0);
  const auto bank = [&]() {
    std::vector<Bytes> rows(5);
    for (const auto& w : bus.writes)
      if (w.command >= 0x20 && w.command <= 0x24 && w.bytes.size() == 49) rows[w.command - 0x20] = w.bytes;
    for (const auto& row : rows) assert(row.size() == 49);
    return rows;
  };
  const auto render = [&](GrayscaleMode mode, uint8_t mask, bool factory) {
    std::fill(msb.begin(), msb.end(), mask);
    driver.beginGrayscale(bus, bw.data(), mode, RefreshMode::Half, false);
    driver.copyGrayscaleLsb(bus, lsb.data());
    driver.copyGrayscaleMsb(bus, msb.data());
    bus.clear();
    driver.displayGray(bus, bw.data(), false, nullptr, factory);
    unsigned panelSettings = 0;
    for (const auto& w : bus.writes) {
      if (w.command == 0x00) {
        assert(w.bytes == Bytes({driver._cfg.psr0, driver.psr1()}));
        ++panelSettings;
      }
    }
    assert(panelSettings == 2);
    return bank();
  };
  BoardConfig::ACTIVE.displayControllerVariant = 0x68;  // a ZHX panel with a quality packet
  const auto quality = render(GrayscaleMode::Direct, 0, false);
  assert(quality[2] != quality[3]);
  assert(render(GrayscaleMode::Absolute, 0, false) == quality);
  for (uint8_t variant : {0x02, 0x03, 0x67, 0x68, 0x69}) {
    BoardConfig::ACTIVE.displayControllerVariant = variant;
    assert(driver.grayscaleCapabilities(GrayscaleMode::Direct).supported());
    const auto quality = render(GrayscaleMode::Direct, 0, false);
    const auto* packet = kX4ProImage;
    constexpr unsigned packetRow[5] = {0, 1, 3, 2, 4};
    for (unsigned reg = 0; reg < 5; ++reg) {
      const unsigned row = packetRow[reg];
      assert(quality[reg] == Bytes(packet + 9 + row * 49, packet + 9 + (row + 1) * 49));
    }
    // Dark gray selects 0x22 and light gray 0x23, so 0x22 must end darker: fewer frames
    // towards white (rail 2) after the last frame towards black (rail 1).
    const auto whiteTail = [](const Bytes& lut) {
      int frames = 0;
      for (unsigned group = 0; group < 7; ++group)
        for (unsigned phase = 1; phase <= 4; ++phase) {
          const uint8_t cell = lut[group * 7 + phase];
          if ((cell >> 6) == 1) frames = 0;
          if ((cell >> 6) == 2) frames += cell & 0x3F;
        }
      return frames;
    };
    assert(whiteTail(quality[2]) < whiteTail(quality[3]));
    assert(lastPlane(bus, 0x01) == Bytes({0x17, 0, 0x78, 0x78, 0x14}));
    assert(lastPlane(bus, 0x2A) == Bytes({0, 0, 0}));
    assert(lastRegister(bus, 0x82) == 0x24);
    assert(lastRegister(bus, 0x30) == driver.pll());
    assert(lastRegister(bus, 0x03) == driver.pfs());
    assert(lastRegister(bus, 0xe1) == driver._cfg.gateScan);
    unsigned paints = 0;
    for (const auto& w : bus.writes) paints += w.command == 0x12;
    assert(paints == 1);
    for (uint8_t mask : {0x00, 0x01, 0x03}) {
      const auto text = render(GrayscaleMode::Overlay, mask, false);
      assert(text != quality);
      assert(text[2] == text[3]);
      const uint8_t timing = variant < 0x67 ? 2 : 3;
      for (unsigned t = 0; t < 5; ++t) {
        Bytes expected = {1, 2, timing, 1, 1, 1, 1, 0, 0, 0, 0, 0, 1, 1};
        expected.resize(49, 0);
        if (t == 1) expected[3] |= 0x40;
        if (t == 2 || t == 3) expected[2] |= 0x80;
        if (t == 4) expected[3] |= 0x80;
        assert(text[t] == expected);
      }
    }
    assert(render(GrayscaleMode::Overlay, 0x07, false) == quality);
    assert(render(GrayscaleMode::Overlay, 0, true) == quality);
    // An image pass must not leave the next sparse page on the quality bank.
    assert(render(GrayscaleMode::Overlay, 0x01, false) != quality);
  }
  BoardConfig::ACTIVE.board = BoardConfig::Board::XteinkX4;
  BoardConfig::ACTIVE.displayControllerVariant = 0x68;
  const auto legacy = render(GrayscaleMode::Direct, 0, false);
  assert(legacy != quality);
  BoardConfig::ACTIVE.board = BoardConfig::Board::XteinkX4Classic;
  for (uint8_t variant : {0x02, 0x03, 0x68, 0x69}) {
    BoardConfig::ACTIVE.displayControllerVariant = variant;
    const auto classic = render(GrayscaleMode::Direct, 0, false);
    assert(classic == legacy);
    for (const auto& w : bus.writes)
      assert(w.command != 0x01 && w.command != 0x2A && w.command != 0x82);
    unsigned paints = 0;
    for (const auto& w : bus.writes) paints += w.command == 0x12;
    assert(paints == 1);
    assert(render(GrayscaleMode::Absolute, 0, false) == classic);
    assert(render(GrayscaleMode::Overlay, 0x07, false) == classic);
    assert(render(GrayscaleMode::Overlay, 0, true) == classic);
    assert(render(GrayscaleMode::Overlay, 0x01, false) != classic);
  }
  BoardConfig::ACTIVE.displayControllerVariant = 0x67;
  assert(!driver.grayscaleCapabilities(GrayscaleMode::Direct).supported());
  BoardConfig::ACTIVE.board = BoardConfig::Board::XteinkX4;
  BoardConfig::ACTIVE.displayControllerVariant = 0x68;
  assert(render(GrayscaleMode::Direct, 0, false) == legacy);
  BoardConfig::ACTIVE.displayControllerVariant = 0x67;
  assert(!driver.grayscaleCapabilities(GrayscaleMode::Direct).supported());
  BoardConfig::ACTIVE.board = BoardConfig::Board::XteinkX4Pro;
  BoardConfig::ACTIVE.displayControllerVariant = 0xff;
  assert(render(GrayscaleMode::Direct, 0, false) == legacy);
  BoardConfig::ACTIVE.displayControllerVariant = 0x68;
  free(driver._grayBase);
}

static void testStickyAbsolute() {
  BoardConfig::ACTIVE.board = BoardConfig::Board::Sticky;
  auto& driver = static_cast<Ssd1677Driver&>(ssd1677Driver());
  assert(driver._cfg.grayPowerUpFirst);
  assert(driver._cfg.fullSeqOverride == 0xF7);
  assert(driver.grayscaleCapabilities(GrayscaleMode::Absolute).supported());
  FreeInkDisplay display(1, 2, 3, 4, 5, 6);
  display._driver = &driver;
  display.begin();
  const auto bw = frame(33), lsb = frame(14), msb = frame(29);
  std::memcpy(display.getFrameBuffer(), bw.data(), bw.size());
  display._bus.clear();
  assert(display.displayGrayscaleBase(GrayscaleMode::Absolute));
  assert(display._bus.writes.empty());
  display.copyGrayscaleBuffers(lsb.data(), msb.data());
  display.displayGrayBuffer(false);
  assert(lastRegister(display._bus, 0x22) == 0xCC);
  assert(driver._isScreenOn);
  display.cleanupGrayscaleBuffers(bw.data());
  display._bus.clear();
  display.displayBuffer(FreeInkDisplay::FAST_REFRESH);
  assert(lastRegister(display._bus, 0x22) == 0xF7);
  display.releaseBuffers();
}

static void testMetalio() {
  BoardConfig::ACTIVE.board = BoardConfig::Board::MetalioEInk4;
  auto& driver = static_cast<Ssd1677Driver&>(ssd1677Driver());
  EpdBus bus;
  driver.begin(bus);
  assert(lastRegister(bus, 0x3C) == 0x01);
  assert(driver.grayscaleCapabilities(GrayscaleMode::Absolute).supported());
  assert(driver.grayscaleCapabilities().supported());
  const auto bw = frame(42);
  bus.clear();
  // Cold FAST uses the demo's two-partial black pulse, never OTP D7. Both
  // phases run the vendor B/W fast LUT (0xCC activation, no OTP 0xFC).
  driver.display(bus, bw.data(), nullptr, RefreshMode::Fast, false);
  assert(lastRegister(bus, 0x22) == 0xCC);
  unsigned activations = 0;
  std::vector<Bytes> oldPlanes;
  for (const auto& w : bus.writes) {
    if (w.command == 0x20) ++activations;
    if (w.command == 0x26) oldPlanes.push_back(w.bytes);
    if (w.command == 0x22) assert(w.bytes == Bytes({0xCC}));
    if (w.command == 0x32) assert(w.bytes == Bytes(lut_fast_metalio, lut_fast_metalio + 105));
    assert(w.command != 0x1A);
  }
  assert(activations == 2 && bus.waits == 2);
  assert(oldPlanes.size() == 3);
  assert(oldPlanes[0] == Bytes(bw.size(), 0xFF));
  assert(oldPlanes[1] == Bytes(bw.size(), 0x00));
  assert(oldPlanes[2] == bw);
  assert(!driver._customLutActive);
  bus.clear();
  driver.display(bus, bw.data(), nullptr, RefreshMode::Fast, false);
  assert(lastRegister(bus, 0x22) == 0xCC);
  assert(lastRegister(bus, 0x18) == 0x80);
  assert(lastRegister(bus, 0x3C) == 0x80);
  assert(lastRegister(bus, 0x2C) == 0x10);
  for (const auto& w : bus.writes)
    if (w.command == 0x21) assert(w.bytes == Bytes({0, 0}));
  assert(driver._isScreenOn);
  bus.clear();
  driver.displayGray(bus, bw.data(), false, nullptr, false);
  // X4 external-LUT AA path: LUT + voltage tail written, border parked at 0xC0,
  // absolute 0xCC activation.
  assert(lastRegister(bus, 0x22) == 0xCC);
  assert(lastRegister(bus, 0x3C) == 0xC0);
  bool lutWritten = false;
  for (const auto& w : bus.writes)
    if (w.command == 0x32) lutWritten = true;
  assert(lutWritten);
  // Exit grayscale the way the facade does so the next FAST isn't promoted.
  driver.cleanupGrayscaleBuffers(bus, bw.data());
  bus.clear();
  driver.displayStart(bus, bw.data(), bw.data(), RefreshMode::Fast, true);
  assert(lastRegister(bus, 0x22) == 0xCF);  // LUT paint, then analog/clock off
  driver.displayFinish(bus, bw.data());
  assert(lastRegister(bus, 0x22) == 0xCF);
  assert(!driver._isScreenOn);
  // Deferred FAST must resync both planes from the frame retained by the facade.
  assert(lastPlane(bus, 0x24) == bw && lastPlane(bus, 0x26) == bw);
  bus.clear();
  driver.displayStart(bus, bw.data(), nullptr, RefreshMode::Half, true);
  assert(bus.waits == 1);  // black pulse done; target waveform still pending
  unsigned pulses = 0;
  for (const auto& w : bus.writes)
    if (w.command == 0x20) ++pulses;
  assert(pulses == 2);
  assert(lastPlane(bus, 0x26) == Bytes(bw.size(), 0));
  driver.displayFinish(bus, bw.data());
  assert(lastPlane(bus, 0x26) == bw && lastPlane(bus, 0x24) == bw);
  assert(lastRegister(bus, 0x22) == 0xCF);
  driver.deepSleep(bus);
  assert(lastRegister(bus, 0x10) == 0x03);
}

static void testOnePage() {
  BoardConfig::ACTIVE.board = BoardConfig::Board::OnePage;
  auto& driver = static_cast<Ssd1677Driver&>(ssd1677Driver());
  EpdBus bus;
  driver.begin(bus);
  assert(lastPlane(bus, 0x0C) == Bytes({0xAE, 0xC7, 0xC3, 0xC0, 0x80}));
  assert(lastRegister(bus, 0x3C) == 0x01);
  const auto bw = frame(42), next = frame(67);
  // Quick Resume can paint first with sunlight compensation already enabled.
  bus.clear();
  driver.display(bus, bw.data(), nullptr, RefreshMode::Fast, true);
  assert(lastRegister(bus, 0x22) == 0xD7);
  assert(!driver._isScreenOn);
  bus.clear();
  driver.display(bus, next.data(), nullptr, RefreshMode::Fast, true);
  assert(lastRegister(bus, 0x22) == 0x03);
  assert(!driver._isScreenOn);
  driver.begin(bus);
  // A cold paint clears the old screen; warm turns use Osptek's 0xFC.
  bus.clear();
  driver.display(bus, bw.data(), nullptr, RefreshMode::Fast, false);
  assert(lastRegister(bus, 0x22) == 0xD4);
  assert(lastRegister(bus, 0x1A) == 0x5A);
  bus.clear();
  driver.display(bus, next.data(), nullptr, RefreshMode::Fast, false);
  assert(lastRegister(bus, 0x22) == 0xFC);
  assert(lastPlane(bus, 0x26) == next);
  assert(driver._isScreenOn);
  for (auto mode : {RefreshMode::Half, RefreshMode::Full}) {
    bus.clear();
    driver.display(bus, bw.data(), nullptr, mode, false);
    assert(lastRegister(bus, 0x22) == (mode == RefreshMode::Half ? 0xD4 : 0x34));
  }
  // The partial sequence keeps power on; sunlight compensation powers off separately.
  bus.clear();
  driver.display(bus, bw.data(), nullptr, RefreshMode::Fast, true);
  assert(lastRegister(bus, 0x22) == 0x03);
  assert(!driver._isScreenOn);
  assert(std::count_if(bus.writes.begin(), bus.writes.end(), [](const auto& w) { return w.command == 0x20; }) == 2);
  bus.clear();
  driver.display(bus, bw.data(), nullptr, RefreshMode::Fast, true);
  assert(lastRegister(bus, 0x22) == 0x03);
  assert(!driver._isScreenOn);
  // Keep the facade's deferred-refresh and grayscale cleanup contracts.
  bus.clear();
  driver.displayStart(bus, next.data(), bw.data(), RefreshMode::Fast, false);
  assert(lastRegister(bus, 0x22) == 0xD4);
  assert(bus.waits == 0);
  driver.displayFinish(bus, next.data());
  assert(bus.waits == 1);
  bus.clear();
  driver.displayGray(bus, next.data(), false, nullptr, false);
  assert(lastPlane(bus, 0x32) == Bytes(lut_grayscale, lut_grayscale + 105));
  assert(lastRegister(bus, 0x2C) == 0x30);
  driver.cleanupGrayscaleBuffers(bus, next.data());
  bus.clear();
  driver.displayStart(bus, bw.data(), next.data(), RefreshMode::Fast, false);
  assert(lastRegister(bus, 0x22) == 0xFC);
  driver.displayFinish(bus, bw.data());
  // Power-off waits for the deferred partial update to finish.
  bus.clear();
  driver.displayStart(bus, next.data(), bw.data(), RefreshMode::Fast, true);
  assert(lastRegister(bus, 0x22) == 0xFC);
  assert(bus.waits == 0);
  assert(driver._isScreenOn && driver._pendingPowerOff);
  driver.displayFinish(bus, next.data());
  assert(lastRegister(bus, 0x22) == 0x03);
  assert(!driver._isScreenOn && !driver._pendingPowerOff);
}

static void testUc8179Progress() {
  Uc8179Driver d;
  EpdBus bus;
  d.begin(bus);
  Bytes page(48000, 0xff);
  page[0] = 0;
  d.display(bus, page.data(), nullptr, RefreshMode::Full, false);
  Bytes held = {0, 10, 0, 0, 0, 1};
  held.resize(42);
  for (int tick = 0; tick < 3; ++tick) {
    bus.clear();
    page[50] ^= 0x80;
    d.displayWindow(bus, page.data(), nullptr, 400, 0, 8, 1, false);
    assert(lastPlane(bus, 0x21) == held && lastPlane(bus, 0x24) == held);
    assert(lastPlane(bus, 0x22)[0] == 0xAA && lastPlane(bus, 0x23)[0] == 0x55);
    assert(lastPlane(bus, 0x10) == lastPlane(bus, 0x13));
    assert(lastRegister(bus, 0x00) & 0x20);
  }
  bus.clear();
  d.display(bus, page.data(), nullptr, RefreshMode::Fast, false);
  assert(!(lastRegister(bus, 0x00) & 0x20));
  free(d._grayBase);
}

static void testDeferredGrayBase() {
  Uc8179Driver blocking, deferred;
  EpdBus first, second;
  const auto a = frame(3), b = frame(89), lsb = frame(14), msb = frame(29);
  for (auto pair : {std::pair<Uc8179Driver*, EpdBus*>{&blocking, &first}, {&deferred, &second}}) {
    auto& driver = *pair.first;
    auto& bus = *pair.second;
    driver.begin(bus);
    driver.beginGrayscale(bus, a.data(), GrayscaleMode::Overlay, RefreshMode::Fast, false);
    driver.copyGrayscaleLsb(bus, lsb.data());
    driver.copyGrayscaleMsb(bus, msb.data());
    driver.displayGray(bus, a.data(), false, nullptr, false);
    driver.cleanupGrayscaleBuffers(bus, a.data());
    bus.clear();
  }
  blocking.beginGrayscale(first, b.data(), GrayscaleMode::Overlay, RefreshMode::Fast, false);
  assert(deferred.supportsDeferredGrayscaleBase());
  assert(deferred.displayGrayscaleBaseStart(second, b.data(), RefreshMode::Fast, false));
  assert(deferred._pendingGrayBase && deferred._pendingRefresh);
  // The post-waveform OLD-plane upload must not happen while the base is running.
  assert(second.writes.size() < first.writes.size());
  deferred.displayFinish(second, b.data());
  assert(!deferred._pendingGrayBase && !deferred._pendingRefresh);
  assert(first.writes.size() == second.writes.size());
  for (size_t i = 0; i < first.writes.size(); ++i) {
    assert(first.writes[i].command == second.writes[i].command);
    assert(first.writes[i].bytes == second.writes[i].bytes);
  }
  assert(deferred._bwPlanesSynced && deferred._oldPlaneValid);
  assert(!deferred._redriveAfterGray);
}

static void testDeferredGrayFacadeUsesCurrentDrawFrame() {
  Uc8179Driver driver;
  FreeInkDisplay display(12, 11, 13, 18, 14, 6);
  display._driver = &driver;
  display.begin();
  const auto oldPage = frame(3), nextPage = frame(89);
  memcpy(display.getFrameBuffer(), oldPage.data(), oldPage.size());
  display.displayBuffer(FreeInkDisplay::FAST_REFRESH);
  memcpy(display.getFrameBuffer(), nextPage.data(), nextPage.size());
  display._bus.clear();
#ifdef EINK_DISPLAY_SINGLE_BUFFER_MODE
  assert(display.supportsDeferredGrayscaleBase());
  assert(display.displayGrayscaleBaseAsync(FreeInkDisplay::FAST_REFRESH));
#else
  assert(!display.supportsDeferredGrayscaleBase());
  assert(!display.displayGrayscaleBaseAsync(FreeInkDisplay::FAST_REFRESH));
#endif
  display.waitRefreshComplete();
  // Both the deferred single-buffer path and blocking dual-buffer fallback
  // must upload the newly drawn page, never the previous displayed buffer.
  for (auto command : {0x10, 0x13}) {
    const auto& bytes = lastPlane(display._bus, command);
    assert(bytes.size() == 60000);
    for (unsigned y = 0; y < 600; ++y)
      for (unsigned x = 0; x < 100; ++x) assert(bytes[y * 100 + x] == (y < 480 ? nextPage[(479 - y) * 100 + x] : 0xff));
  }
  display.releaseBuffers();
  free(driver._grayBase);
}

static void testGrayscaleWindowBounds() {
  Ssd1677Driver driver;
  FreeInkDisplay display(12, 11, 13, 18, 14, 6);
  display._driver = &driver;
  display.begin();
  driver._textAa._onPanel = true;
  assert(display.canUpdateGrayscaleWindow());

  display._bus.clear();
  assert(!display.displayGrayscaleWindow(0, 0, 0, 1));
  assert(!display.displayGrayscaleWindow(0, 0, 1, 0));
  assert(!display.displayGrayscaleWindow(display.getDisplayWidth(), 0, 1, 1));
  assert(!display.displayGrayscaleWindow(0, display.getDisplayHeight(), 1, 1));
  assert(!display.displayGrayscaleWindow(1, 0, UINT16_MAX, 1));
  assert(!display.displayGrayscaleWindow(0, 1, 1, UINT16_MAX));
  assert(display._bus.writes.empty());
  display.releaseBuffers();
}


static void testTextWaveforms() {
  auto polarity = [](unsigned level) { return level == 1 ? 1 : level == 2 ? -1 : 0; };
  const int ssdDose[] = {17, -2, -2, -24};
  for (unsigned row = 0; row < 4; ++row) {
    int dose = 0;
    for (unsigned group = 0; group < 10; ++group)
      for (unsigned phase = 0; phase < 4; ++phase)
        dose += polarity((kX4ProTextSsd1677[row * 10 + group] >> (6 - phase * 2)) & 3) *
                kX4ProTextSsd1677[50 + group * 5 + phase];
    assert(dose == ssdDose[row]);
  }
  // Stock 26120701 one-pass profiles, doses as stock computes them (black, gray, hold, white).
  const struct { const uint8_t* profile; int dose[4]; } profiles[] = {
      {kTextUc8279Normal, {6, 6, 0, -6}},
      {kTextUc8279First, {6, 6, 0, -6}},
      {kTextUc8279Periodic, {6, 6, 0, -6}},
      {kTextUc8279Clean, {0, 6, 6, 0}},
  };
  for (const auto& p : profiles) {
    int dose[4];
    textProfileDoses(p.profile, dose);
    for (unsigned c = 0; c < 4; ++c) assert(dose[c] == p.dose[c]);
  }
}

template<class Driver>
static void testLegacyTextStrips() {
  Driver whole, strips;
  EpdBus a, b;
  whole.begin(a);
  strips.begin(b);
  const auto base = frame(2), lsb = frame(19), msb = frame(25);
  whole.display(a, base.data(), nullptr, RefreshMode::Full, false);
  strips.display(b, base.data(), nullptr, RefreshMode::Full, false);
  strips.setReaderRefresh(true); // image pages still paint their base separately
  a.clear(); b.clear();
  whole.copyGrayscaleLsb(a, lsb.data());
  whole.copyGrayscaleMsb(a, msb.data());
  for (auto plane : {GrayPlane::Lsb, GrayPlane::Msb})
    for (unsigned y = 0; y < 480; y += 80)
      strips.writeGrayscalePlaneStrip(b, plane, (plane == GrayPlane::Lsb ? lsb : msb).data() + y * 100, y, 80);
  assert(lastPlane(a, 0x10) == lastPlane(b, 0x10));
  assert(lastPlane(a, 0x13) == lastPlane(b, 0x13));
  free(whole._grayBase); free(strips._grayBase);
}

static void testTextAaCharge() {
  X4ProTextAa aa;
  aa.allocate(true, 100, 480);
  assert(aa.ready());
  Bytes base(48000, 0xff), zero(48000, 0);
  base[0] = 0x7f;
  auto compose = [&] {
    aa.begin(base.data());
    aa.stage(0, zero.data(), 0, 480);
    aa.stage(1, zero.data(), 0, 480);
    assert(aa.compose());
  };
  compose();
  assert(aa.high()[0] == 0x7f && aa.low()[0] == 0x7f);
  aa.finish(17, -2, -2, -24);
  assert(aa._median == -24);
  compose();
  assert(aa.high()[1] == 0xff && aa.low()[1] == 0); // unchanged white holds
  aa.finish(17, -2, -2, -24);
  base[0] = 0xff;
  compose();
  assert(aa.low()[0] == 0x80); // old black must receive the white drive
  aa.finish(17, -2, -2, -24);
  compose();
  assert(aa.low()[0] == 0x80); // accumulated positive charge needs another pulse
  aa.finish(17, -2, -2, -24);
  for (int i = 0; i < 200; ++i) { compose(); aa.finish(17, -2, -2, -24); }
  assert(aa.low()[0] == 0); // white eventually settles back to hold
  aa.begin(base.data());
  aa.stage(0, zero.data(), 80, 80);
  assert(!aa.compose());
  aa.invalidate();
  assert(!aa.onPanel() && !aa._chargeValid);
  fakeHeapCapsFail = true;
  X4ProTextAa failed;
  failed.allocate(true, 100, 480);
  assert(!failed.ready());
  fakeHeapCapsFail = false;
  // Hold-gray (EEGO-style) codes: (high, low) 00 black, 01 gray, 10 hold, 11 white.
  {
    X4ProTextAa g;
    g.allocate(true, 1, 1);
    g.setHoldGray(true);
    const uint8_t page = 0x0f, grayA = 0x30, none = 0;
    auto show = [&](uint8_t bw, uint8_t gray) {
      g.begin(&bw);
      g.stage(0, &gray, 0, 1);
      g.stage(1, &none, 0, 1);
      assert(g.compose());
      const uint8_t hi = g.high()[0], lo = g.low()[0];
      g.finish(0, 0, 0, 0);
      assert(g.high()[0] == static_cast<uint8_t>(bw & ~gray));  // shown page's white mask
      return std::make_pair(hi, lo);
    };
    auto first = show(page, grayA);  // no history: gray drawn, white driven
    assert(first.first == 0x0f && first.second == 0x3f);
    auto same = show(page, grayA);   // same page: gray and white hold, black re-driven
    assert(same.first == 0x3f && same.second == 0x00);
    // Gray moves into white paper: the new gray is drawn, the old gray turns white
    // and is driven white, white that stays white holds.
    auto moved = show(0x3f, 0x0c);
    assert(moved.first == 0x33 && moved.second == 0x3c);
    assert(g.beginWindow(&page, 0, 0, 8, 1));  // a B/W window forgets the gray it covers
    g.finish(0, 0, 0, 0);
    auto after = show(page, grayA);  // gray is drawn again, not held
    assert(after.first == 0x0f && after.second == 0x30);
  }
  // Sized to the panel: a 768x552 page stages in strips and composes whole.
  X4ProTextAa other;
  other.allocate(true, 96, 552);
  Bytes page(96 * 552, 0xff), mask(96 * 552, 0);
  page.back() = 0xfe;
  mask.back() = 0x02;
  other.begin(page.data());
  for (unsigned y = 0; y < 552; y += 184)
    for (unsigned plane = 0; plane < 2; ++plane) other.stage(plane, mask.data() + y * 96, y, 184);
  assert(other.planeComplete(0) && other.planeComplete(1) && other.compose());
  assert(other.high()[96 * 552 - 1] == 0xfc && other.low()[96 * 552 - 1] == 0xfe);
  other.stage(0, mask.data(), 552, 1);  // past the last row
  assert(!other.planeComplete(0));
}

template<class Driver>
static void testOnePassText() {
  Driver d;
  EpdBus bus;
  d.begin(bus);
  Bytes base(48000, 0xff), lsb(48000, 0), msb(48000, 0);
  base[0] = 0x7f;
  lsb[0] = 0x40;
  msb[0] = 0x20;
  d.display(bus, base.data(), nullptr, RefreshMode::Full, false);
  const auto imageEncoding = d.grayscaleCapabilities(GrayscaleMode::Absolute).encoding;
  d.setReaderRefresh(true);
  const auto caps = d.grayscaleCapabilities();
  assert(caps.base == GrayscaleBase::Combined && caps.stripUploads && !caps.asyncBase);
  assert(d.grayscaleCapabilities(GrayscaleMode::Absolute).encoding == imageEncoding);
  const bool x4Pro = BoardConfig::ACTIVE.board == BoardConfig::Board::XteinkX4Pro;
  for (bool off : {false, true}) {
    base[1] = off ? 0x0f : 0xf0; // the next page must replace, not overlay, the previous text
    bus.clear();
    d.beginGrayscale(bus, base.data(), GrayscaleMode::Overlay, RefreshMode::Fast, off);
    for (unsigned y = 0; y < 480; y += 80) {
      d.writeGrayscalePlaneStrip(bus, GrayPlane::Lsb, lsb.data() + y * 100, y, 80);
      d.writeGrayscalePlaneStrip(bus, GrayPlane::Msb, msb.data() + y * 100, y, 80);
    }
    assert(bus.writes.empty()); // no intermediate B/W presentation
    d.displayGray(bus, base.data(), off, nullptr, false);
    assert(d._textAa.onPanel() && !d._textAa.active());
    // With gray holding, the second page's unchanged gray and white pixels hold (code 10).
    const bool held = d._textAa.holdsGray() && off;
    if constexpr (std::is_same_v<Driver, Uc8179Driver> || std::is_same_v<Driver, Uc8279X4Driver>) {
      // Stock 26120701 holds black that stays black (code 10): high() keeps
      // the codes, ink() the shown page (black and gray).
      assert(d._textAa.high()[0] == (off ? 0x9f : 0x1f));
      assert(d._textAa.ink()[0] == static_cast<uint8_t>(~0x1f));
    } else {
      assert(d._textAa.high()[0] == 0x1f);  // after the refresh: the shown page's white mask
    }
    assert(d._textAa.high()[1] == base[1]);
    assert((d._textAa.low()[1] & static_cast<uint8_t>(~base[1])) == 0);
    assert((d._textAa.low()[0] & 0xe0) == (held ? 0x00 : 0x60)); // black + both gray masks
    unsigned activations = 0;
    for (const auto& w : bus.writes) {
      if constexpr (std::is_same_v<Driver, Ssd1677Driver>) {
        if (w.command == 0x22 && w.bytes == Bytes{0xcc}) ++activations;
      } else if (w.command == 0x12) ++activations;
    }
    assert(activations == 1 && d._isScreenOn == !off);
    if constexpr (std::is_same_v<Driver, Uc8179Driver> || std::is_same_v<Driver, Uc8279X4Driver>) {
      // Like stock, the page returns while its waveform runs; a power-off page blocks.
      assert(d.grayRefreshInFlight() == !off);
    }
    if constexpr (std::is_same_v<Driver, Ssd1677Driver>) {
      Bytes sentHigh(d._textAa.high(), d._textAa.high() + 48000);
      if (held) sentHigh[0] = 0x7f;  // the held page's codes, before high() became its white mask
      assert(lastPlane(bus, 0x24) == sentHigh);
      // X4 Pro uploads the hold row on whole-page updates: the stock normal
      // table there (the Full ran before the reader), whose hold row is empty.
      const unsigned char* table = d._stockTextPages ? kTextSsd1677Normal : d._textLut;
      const Bytes lut = lastPlane(bus, 0x32);
      for (unsigned i = 10; i < 20; ++i)
        assert(lut[i] == (x4Pro ? table[i] : 0));
      assert(lut[0] == table[0] && lut[20] == table[20]);
      assert(lastPlane(bus, 0x26) == Bytes(d._textAa.low(), d._textAa.low() + 48000));
    } else {
      const unsigned row = std::is_same_v<Driver, Uc8179Driver> ? 479 : 120;
      assert(lastPlane(bus, 0x10)[row * 100] == d._textAa.low()[0]);
      assert(lastPlane(bus, 0x13)[row * 100] == (held ? 0x7f : d._textAa.high()[0]));
      if constexpr (std::is_same_v<Driver, Uc8279X4Driver>) {
        // Stock 26120701 one-pass writes no PLL.
        for (const auto& w : bus.writes) assert(w.command != 0x30);
        // AA uses the same RAM row order as B/W, including after power-on.
        unsigned panelSettings = 0;
        for (const auto& w : bus.writes) {
          if (w.command != 0x00) continue;
          assert(w.bytes == Bytes({d._cfg.psr0, 0x48}));  // stock one-pass PSR byte 1
          ++panelSettings;
        }
        assert(panelSettings == 2);
        // No voltage block any more, on any vendor id; the shared profiles go
        // up as they are. ZHX starts clean even after a separate B/W refresh.
        for (const auto& w : bus.writes) assert(w.command != 0x01);
        const bool initialClean = !off && BoardConfig::ACTIVE.displayControllerVariant == 0x68;
        const auto* bank = initialClean ? kTextUc8279Clean : kTextUc8279Normal;
        for (unsigned r = 0; r < 5; ++r) assert(lastPlane(bus, 0x20 + r) == Bytes(bank + r * 49, bank + r * 49 + 49));
      }
    }
    bus.clear();
    if constexpr (std::is_same_v<Driver, Ssd1677Driver>) {
      // Change three white pixels across a byte boundary on the second row.
      auto update = base;
      update[100] = 0;
      update[101] = 0x7f;
      assert(d.canUpdateGrayscaleWindow());
      assert(d.displayGrayscaleWindow(bus, update.data(), 6, 1, 3, 1));
      const Bytes lut = lastPlane(bus, 0x32);
      for (unsigned i = 10; i < 20; ++i) assert(lut[i] == 0);
      const auto& high = lastPlane(bus, 0x24);
      const auto& low = lastPlane(bus, 0x26);
      assert(high[100] == 0xfc && high[101] == 0x7f);
      assert(low[100] == 0 && low[101] == 0);
      assert(d._textAa.high()[0] == 0x1f && d._textAa.high()[100] == 0xfc && d._textAa.high()[101] == 0x7f);
      assert(d._textAa.base()[100] == 0xfc && d._textAa.base()[101] == 0x7f);
      for (size_t i = 0; i < 48000; ++i) {
        if (i != 100 && i != 101) assert(high[i] == 0xff && low[i] == 0);
      }
    } else {
      // The affected UltraChip drivers must leave the page on the panel.
      assert(!d.canUpdateGrayscaleWindow());
      assert(!d.displayGrayscaleWindow(bus, base.data(), 0, 0, 480, 24));
      assert(bus.writes.empty() && d._textAa.onPanel());
    }
    bus.clear();
    d.cleanupGrayscaleBuffers(bus, base.data());
    for (const auto& w : bus.writes) assert(w.command != 0x12 && w.command != 0x20);
    if constexpr (std::is_same_v<Driver, Uc8179Driver>) {
      // UC8179 cleanup only flags the restore, so the waveform stays in flight.
      assert(d.grayRefreshInFlight() == !off && bus.writes.empty());
    } else if constexpr (std::is_same_v<Driver, Uc8279X4Driver>) {
      assert(!d.grayRefreshInFlight());  // its cleanup writes RAM, so it waited first
    }
    const unsigned waitsBefore = bus.waits;
    d.displayFinish(bus, base.data());
    assert(!d.grayRefreshInFlight());
    if constexpr (std::is_same_v<Driver, Uc8179Driver>) assert(bus.waits == waitsBefore + (off ? 0 : 1));
  }
  d.setReaderRefresh(false);
  bus.clear();
  d.display(bus, base.data(), nullptr, RefreshMode::Fast, true);
  assert(!d._textAa.onPanel() && !bus.writes.empty());
  d.setReaderRefresh(true);
  d.beginGrayscale(bus, base.data(), GrayscaleMode::Overlay, RefreshMode::Fast, false);
  bus.clear();
  d.cleanupGrayscaleBuffers(bus, base.data());
  assert(!d._textAa.active() && !d._textAa.onPanel() && !bus.writes.empty());
  d.beginGrayscale(bus, base.data(), GrayscaleMode::Overlay, RefreshMode::Fast, false);
  d.copyGrayscaleLsb(bus, lsb.data());
  bus.clear();
  d.displayGray(bus, base.data(), false, nullptr, false);
  assert(bus.writes.empty() && !d._textAa.onPanel()); // refuse incomplete page
  d.setReaderRefresh(false);
  d.display(bus, base.data(), nullptr, RefreshMode::Fast, true);
  assert(!d._textAa.onPanel());
  if constexpr (!std::is_same_v<Driver, Ssd1677Driver>) free(d._grayBase);
}

static void testUc8179ClearsRecentInk() {
  Uc8179Driver driver;
  EpdBus bus;
  driver.begin(bus);
  Bytes page(48000, 0xff), noGray(48000, 0);
  driver.display(bus, page.data(), nullptr, RefreshMode::Full, false);
  driver.setReaderRefresh(true);
  const auto turnPage = [&] {
    bus.clear();
    driver.beginGrayscale(bus, page.data(), GrayscaleMode::Overlay, RefreshMode::Fast, false);
    driver.copyGrayscaleLsb(bus, noGray.data());
    driver.copyGrayscaleMsb(bus, noGray.data());
    driver.displayGray(bus, page.data(), false, nullptr, false);
    assert(driver._textAa.onPanel());
    // The first source byte appears on controller row 479.
    return lastPlane(bus, 0x10)[479 * 100];
  };

  page[0] = 0x7f;
  assert(turnPage() == 0x7f);
  page[0] = 0xff;
  assert(turnPage() == 0x80);
  // With stock 26120701 doses (black +6, white -6) the erased pixel is no
  // longer above the hot threshold on the next page, so it holds.
  assert(turnPage() == 0x00);
}

// UC8179 cleanup leaves text selectors in RAM. The next text page overwrites
// them; a B/W refresh first restores the shown page into DTM1.
// Stock 26120701 one-pass policy on X4 Pro / X4C (UC8179 and UC8279): the
// waveform per page, VCOM_DC per page, held black, and the clean pass in
// place of a reader GC.
template <typename Driver>
static void testStockTextPolicy() {
  Driver d;
  EpdBus bus;
  d.begin(bus);
  Bytes base(48000, 0xff), lsb(48000, 0), msb(48000, 0);
  base[0] = 0x7f;  // pixel 0 black on every page
  d.setReaderRefresh(true);
  const auto vcomAtRefresh = [&] {
    int vcom = -1;
    for (const auto& w : bus.writes) {
      if (w.command == 0x82) vcom = w.bytes[0];
    }
    return vcom;
  };
  const auto refreshes = [&] {
    unsigned n = 0;
    for (const auto& w : bus.writes) n += w.command == 0x12;
    return n;
  };
  const auto page = [&](RefreshMode fallback) {
    bus.clear();
    d.beginGrayscale(bus, base.data(), GrayscaleMode::Overlay, fallback, false);
    d.writeGrayscalePlaneStrip(bus, GrayPlane::Lsb, lsb.data(), 0, 480);
    d.writeGrayscalePlaneStrip(bus, GrayPlane::Msb, msb.data(), 0, 480);
    d.displayGray(bus, base.data(), false, nullptr, false);
    assert(d._textAa.onPanel());
  };
  constexpr bool uc8179 = std::is_same_v<Driver, Uc8179Driver>;
  // Which stock waveform the last text page uploaded.
  const auto uploaded = [&](const uint8_t* profile) {
    if constexpr (uc8179) {
      // Converted rows: the VCOM row's timing and the hold/white level bytes tell them apart.
      const Bytes& vcom = lastPlane(bus, 0x20);
      if (profile == kTextUc8279First) return vcom[2] == 0x03;
      if (profile == kTextUc8279Clean) return lastPlane(bus, 0x21)[0] == 0x55 && lastPlane(bus, 0x21)[6] == 0xAA;
      if (BoardConfig::isX4Pro()) {
        // The Pro starts new strokes a frame early relative to the erase.
        // Decode the actual banks, including the second group's last white frame.
        const bool periodic = profile == kTextUc8279Periodic;
        const unsigned frames = periodic ? 20 : 19;
        const char* expected[] = {"....................", ".WWWWWWWWWWWWWWWWWW.",
                                  periodic ? "......WW............" : "....................",
                                  "BBBBBW..............", "BBBBBBBBBBBBBBBBBB.."};
        for (unsigned r = 0; r < 5; ++r) {
          const auto& lut = lastPlane(bus, 0x20 + r);
          unsigned pos = 0;
          for (unsigned g = 0; g < 42; g += 6) {
            for (unsigned j = 0; j < lut[g + 5]; ++j) {
              for (unsigned phase = 0; phase < 4; ++phase) {
                const auto level = (lut[g] >> (6 - 2 * phase)) & 3;
                for (unsigned n = 0; n < lut[g + 1 + phase]; ++n) {
                  if (pos >= frames || expected[r][pos++] != ".BW?"[level]) return false;
                }
              }
            }
          }
          if (pos != frames) return false;
        }
        return true;
      }
      if (profile == kTextUc8279Periodic) return vcom[2] == 0x02 && vcom[7] == 0x02 && lastPlane(bus, 0x22)[0] == 0x20;
      return vcom[2] == 0x02 && vcom[7] == 0x01 && lastPlane(bus, 0x22)[0] == 0x00;
    } else {
      for (unsigned r = 0; r < 5; ++r)
        if (lastPlane(bus, 0x20 + r) != Bytes(profile + r * 49, profile + r * 49 + 49)) return false;
      return true;
    }
  };
  const unsigned row = uc8179 ? 479 : 120;  // controller row of source row 0

  const bool zhx = !uc8179 && BoardConfig::ACTIVE.displayControllerVariant == 0x68;
  const auto* periodic = zhx ? kTextUc8279Normal : kTextUc8279Periodic;
  page(RefreshMode::Full);
  assert(refreshes() == 2 && uploaded(zhx ? kTextUc8279Clean : kTextUc8279First) && vcomAtRefresh() == 0x14);
  // Normal pages: VCOM_DC 0x04 and black that stays black held (code 10).
  for (int i = 0; i < 3; ++i) {
    page(RefreshMode::Fast);
    assert(refreshes() == 1 && uploaded(kTextUc8279Normal) && vcomAtRefresh() == 0x04);
    assert((lastPlane(bus, 0x13)[row * 100] & 0x80) && !(lastPlane(bus, 0x10)[row * 100] & 0x80));
  }
  // On 0x68 the fourth turn should still hold the unchanged black pixel.
  page(RefreshMode::Fast);
  assert(uploaded(periodic) && vcomAtRefresh() == 0x04);
  if (zhx) assert((lastPlane(bus, 0x13)[row * 100] & 0x80) && !(lastPlane(bus, 0x10)[row * 100] & 0x80));
  // A B/W refresh restores the default VCOM_DC before it runs.
  d.setReaderRefresh(false);
  bus.clear();
  d.display(bus, base.data(), nullptr, RefreshMode::Fast, false);
  assert(vcomAtRefresh() == 0x14);
  d.setReaderRefresh(true);
  page(RefreshMode::Full);  // back into the reader: GC + first page
  page(RefreshMode::Fast);
  // A full refresh asked for inside the reader is the clean pass: no OTP GC.
  page(RefreshMode::Half);
  assert(refreshes() == 1 && uploaded(kTextUc8279Clean) && vcomAtRefresh() == 0x14);
  if constexpr (!uc8179) assert(lastRegister(bus, 0x50) == 0x97);
  // The same periodic policy applies immediately after a clean pass.
  page(RefreshMode::Fast);
  assert(uploaded(periodic));
  if constexpr (!uc8179) assert(lastRegister(bus, 0x50) == 0xD7);
  // Doses are stock's: first phase of each group only.
  int doses[4];
  textProfileDoses(kTextUc8279Normal, doses);
  assert(doses[0] == 6 && doses[1] == 6 && doses[2] == 0 && doses[3] == -6);
  std::printf("%s stock 26120701 one-pass text policy passed\n", uc8179 ? "UC8179" : "UC8279");
}

static void testUc8179DeferredTextRestore() {
  Uc8179Driver d;
  EpdBus bus;
  d.begin(bus);
  Bytes base(48000, 0xff), lsb(48000, 0), msb(48000, 0);
  base[0] = 0x7f;
  lsb[0] = 0x40;
  msb[0] = 0x20;
  d.display(bus, base.data(), nullptr, RefreshMode::Full, false);
  d.setReaderRefresh(true);
  const auto textPage = [&] {
    d.beginGrayscale(bus, base.data(), GrayscaleMode::Overlay, RefreshMode::Fast, true);
    d.writeGrayscalePlaneStrip(bus, GrayPlane::Lsb, lsb.data(), 0, 480);
    d.writeGrayscalePlaneStrip(bus, GrayPlane::Msb, msb.data(), 0, 480);
    d.displayGray(bus, base.data(), true, nullptr, false);
    assert(d._textAa.onPanel());
  };
  const auto planeWrites = [&] {
    unsigned n = 0;
    for (const auto& w : bus.writes) n += w.command == 0x10 || w.command == 0x13;
    return n;
  };
  // The shown page's white mask; high() holds codes, and held black is 10.
  const auto shownPage = [&] {
    Bytes page(48000);
    for (size_t i = 0; i < page.size(); ++i) page[i] = static_cast<uint8_t>(~d._textAa.ink()[i]);
    return page;
  };
  textPage();
  const Bytes shown = shownPage();
  bus.clear();
  d.cleanupGrayscaleBuffers(bus, base.data());
  assert(bus.writes.empty());

  textPage();
  assert(planeWrites() == 2);  // only the new selectors
  const Bytes shownNext = shownPage();
  d.cleanupGrayscaleBuffers(bus, base.data());
  assert(shownNext == shown);

  EpdBus expected;
  d.streamPlane(expected, 0x10, shown.data());
  bus.clear();
  // Inside the reader, a fast B/W refresh restores the shown page first.
  d.display(bus, base.data(), nullptr, RefreshMode::Fast, true);
  assert(bus.writes.size() >= 2);
  assert(bus.writes[0].command == 0x10 && bus.writes[0].bytes == expected.writes[0].bytes);
  assert(bus.writes[1].command != 0x10);
  // The refresh still writes its own DTM2 before activation.
  size_t refresh = 0;
  while (refresh < bus.writes.size() && bus.writes[refresh].command != 0x12) ++refresh;
  bool newPlane = false;
  for (size_t i = 1; i < refresh; ++i) newPlane |= bus.writes[i].command == 0x13;
  assert(refresh < bus.writes.size() && newPlane);
  assert(!d._textAaRestoreOwed);

  // Half overwrites DTM1 with the scrub plane, so it skips the restore.
  d.setReaderRefresh(true);
  textPage();
  d.cleanupGrayscaleBuffers(bus, base.data());
  bus.clear();
  d.setReaderRefresh(false);
  d.display(bus, base.data(), nullptr, RefreshMode::Half, true);
  unsigned oldPlanes = 0;
  for (const auto& w : bus.writes) {
    if (w.command == 0x12) break;
    oldPlanes += w.command == 0x10;
  }
  assert(oldPlanes == 1 && !d._textAaRestoreOwed);
  const auto halfWrites = bus.writes;

  // Leaving the reader: a fast refresh after a text page is the same Half.
  d.setReaderRefresh(true);
  textPage();
  d.cleanupGrayscaleBuffers(bus, base.data());
  bus.clear();
  d.setReaderRefresh(false);
  d.display(bus, base.data(), nullptr, RefreshMode::Fast, true);
  assert(bus.writes.size() == halfWrites.size());
  for (size_t i = 0; i < halfWrites.size(); ++i)
    assert(bus.writes[i].command == halfWrites[i].command && bus.writes[i].bytes == halfWrites[i].bytes);
  free(d._grayBase);
}

// UC8279 X4: leaving the reader, a fast refresh after a text page runs the
// same Half (charge scrub) as an explicit Half request.
static void testUc8279X4LeavingReaderHalf() {
  const auto run = [](RefreshMode mode) {
    Uc8279X4Driver d;
    EpdBus bus;
    d.begin(bus);
    Bytes base(48000, 0xff), lsb(48000, 0), msb(48000, 0);
    base[0] = 0x7f;
    lsb[0] = 0x40;
    msb[0] = 0x20;
    d.display(bus, base.data(), nullptr, RefreshMode::Full, false);
    d.setReaderRefresh(true);
    d.beginGrayscale(bus, base.data(), GrayscaleMode::Overlay, RefreshMode::Fast, true);
    d.writeGrayscalePlaneStrip(bus, GrayPlane::Lsb, lsb.data(), 0, 480);
    d.writeGrayscalePlaneStrip(bus, GrayPlane::Msb, msb.data(), 0, 480);
    d.displayGray(bus, base.data(), true, nullptr, false);
    assert(d._textAa.onPanel());
    d.cleanupGrayscaleBuffers(bus, base.data());
    bus.clear();
    d.setReaderRefresh(false);
    d.display(bus, base.data(), nullptr, mode, true);
    auto writes = bus.writes;
    free(d._grayBase);
    return writes;
  };
  const auto half = run(RefreshMode::Half);
  const auto fast = run(RefreshMode::Fast);
  assert(fast.size() == half.size());
  for (size_t i = 0; i < half.size(); ++i) assert(fast[i].command == half[i].command && fast[i].bytes == half[i].bytes);
}

// A fast turn must keep the previous page until refresh, then sync the new one.
template <class Driver>
static void checkReaderTurns(Driver& d, EpdBus& bus, const Bytes& a, const Bytes& b) {
  for (const auto* page : {&b, &b, &a}) {
    bus.clear();
    d.display(bus, page->data(), nullptr, RefreshMode::Fast, false);
    bool partial = false, refreshed = false;
    for (const auto& w : bus.writes) {
      if (w.command == 0x91) partial = true;
      if (w.command == 0x12) {
        assert(partial && !refreshed);
        refreshed = true;
      }
      if (w.command == 0x10) assert(refreshed);
    }
    const auto& target = lastPlane(bus, 0x13);
    assert(refreshed && target == lastPlane(bus, 0x10));
    const unsigned offset = std::is_same_v<Driver, Uc8179Driver> ? 47900 : 12000;
    assert(target.size() == 60000 && std::equal(page->begin(), page->begin() + 100, target.begin() + offset));
  }
}

// The old plane never claims a transition that does not happen: Half and Full
// seed it white, also right after a Direct gray image, with one refresh each.
// Pro and Classic use turn tables except on 0x68, which uses built-in DU.
static void testUc8279X4OldPlaneAndReaderTurn() {
  const auto board = BoardConfig::ACTIVE.board;
  Uc8279X4Driver d;
  EpdBus bus;
  d.begin(bus);
  Bytes a(48000, 0xff), b(48000, 0xff);
  a[0] = 0x00;
  b[1] = 0x00;
  const auto count = [&](uint8_t command) {
    unsigned n = 0;
    for (const auto& w : bus.writes) n += w.command == command;
    return n;
  };
  // The DTM1 upload in front of the refresh command.
  const auto oldPlaneIsWhite = [&] {
    const Bytes* old = nullptr;
    for (const auto& w : bus.writes) {
      if (w.command == 0x12) break;
      if (w.command == 0x10) old = &w.bytes;
    }
    assert(old && !old->empty());
    for (const uint8_t v : *old) assert(v == 0xff);
  };
  for (const auto mode : {RefreshMode::Full, RefreshMode::Half}) {
    bus.clear();
    d.display(bus, a.data(), nullptr, mode, false);
    assert(count(0x12) == 1);
    oldPlaneIsWhite();
  }
  d.beginGrayscale(bus, a.data(), GrayscaleMode::Direct, RefreshMode::Fast, false);
  d.copyGrayscaleLsb(bus, a.data());
  d.copyGrayscaleMsb(bus, b.data());
  d.displayGray(bus, a.data(), false, nullptr, false);
  bus.clear();
  d.display(bus, b.data(), nullptr, RefreshMode::Fast, false);
  assert(count(0x12) == 1);
  oldPlaneIsWhite();

  const bool stock = board == BoardConfig::Board::XteinkX4Pro || board == BoardConfig::Board::XteinkX4Classic;
  d.setReaderRefresh(true);
  bus.clear();
  d.display(bus, a.data(), nullptr, RefreshMode::Fast, false);
  assert(count(0x12) == 1 && count(0x91) == 1);
  if (stock && BoardConfig::ACTIVE.displayControllerVariant != 0x68) {
    for (uint8_t reg = 0x20; reg <= 0x24; ++reg) assert(count(reg) == 1 && lastPlane(bus, reg).size() == 49);
    const Bytes& toWhite = lastPlane(bus, 0x22);
    const Bytes& toBlack = lastPlane(bus, 0x23);
    assert(Bytes(toWhite.begin(), toWhite.begin() + 7) == Bytes({0x01, 0x8a, 0x81, 0x89, 0x01, 0x01, 0x01}));
    assert(Bytes(toBlack.begin(), toBlack.begin() + 7) == Bytes({0x01, 0x4a, 0x41, 0x49, 0x01, 0x01, 0x01}));
    for (const uint8_t reg : {0x20, 0x21, 0x24})
      for (const uint8_t v : lastPlane(bus, reg)) assert((v >> 6) == 0);
    assert(lastRegister(bus, 0x00) & 0x20);
  } else {
    for (uint8_t reg = 0x20; reg <= 0x24; ++reg) assert(count(reg) == 0);
    assert(!(lastRegister(bus, 0x00) & 0x20));
  }
  checkReaderTurns(d, bus, a, b);
  d.setReaderRefresh(false);
  bus.clear();
  d.display(bus, b.data(), nullptr, RefreshMode::Fast, false);
  assert(count(0x12) == 1 && count(0x22) == 0 && !(lastRegister(bus, 0x00) & 0x20));
  free(d._grayBase);
}

// UC8179: same rules as the UC8279 test above. Reader page turns run stock's
// transition tables with a no-drive table for held black pixels.
static void testUc8179OldPlaneAndReaderTurn() {
  const auto board = BoardConfig::ACTIVE.board;
  Uc8179Driver d;
  EpdBus bus;
  d.begin(bus);
  Bytes a(48000, 0xff), b(48000, 0xff);
  a[0] = 0x00;
  b[1] = 0x00;
  const auto count = [&](uint8_t command) {
    unsigned n = 0;
    for (const auto& w : bus.writes) n += w.command == command;
    return n;
  };
  const auto oldPlaneIsWhite = [&] {
    const Bytes* old = nullptr;
    for (const auto& w : bus.writes) {
      if (w.command == 0x12) break;
      if (w.command == 0x10) old = &w.bytes;
    }
    assert(old && !old->empty());
    for (const uint8_t v : *old) assert(v == 0xff);
  };
  for (const auto mode : {RefreshMode::Full, RefreshMode::Half}) {
    bus.clear();
    d.display(bus, a.data(), nullptr, mode, false);
    assert(count(0x12) == 1);
    oldPlaneIsWhite();
  }
  d.beginGrayscale(bus, a.data(), GrayscaleMode::Direct, RefreshMode::Fast, false);
  d.copyGrayscaleLsb(bus, a.data());
  d.copyGrayscaleMsb(bus, b.data());
  d.displayGray(bus, a.data(), false, nullptr, false);
  bus.clear();
  d.display(bus, b.data(), nullptr, RefreshMode::Fast, false);
  assert(count(0x12) == 1);
  oldPlaneIsWhite();

  const bool stock = board == BoardConfig::Board::XteinkX4Pro || board == BoardConfig::Board::XteinkX4Classic;
  d.setReaderRefresh(true);
  bus.clear();
  d.display(bus, a.data(), nullptr, RefreshMode::Fast, false);
  assert(count(0x12) == 1 && count(0x91) == 1);
  if (stock) {
    for (uint8_t reg = 0x20; reg <= 0x24; ++reg) assert(count(reg) == 1 && lastPlane(bus, reg).size() == 42);
    assert(lastPlane(bus, 0x22)[0] == 0xAA && lastPlane(bus, 0x23)[0] == 0x55);
    Bytes held = {0x00, 0x0A, 0x00, 0x00, 0x00, 0x01};
    held.resize(42, 0);
    assert(lastPlane(bus, 0x24) == held);
    assert(lastRegister(bus, 0x00) & 0x20);
  } else {
    assert(count(0x22) == 0 && !(lastRegister(bus, 0x00) & 0x20));
  }
  checkReaderTurns(d, bus, a, b);
  d.setReaderRefresh(false);
  bus.clear();
  d.display(bus, b.data(), nullptr, RefreshMode::Fast, false);
  assert(count(0x12) == 1 && count(0x22) == 0 && !(lastRegister(bus, 0x00) & 0x20));
  free(d._grayBase);
}

// SSD1677 page turn on X4 Pro / X4 Classic: the OTP fast table is loaded with
// its unchanged-pixel row zeroed, the RAMs get only the pixels that change, and
// paths that read the RAM as a frame get the frame back first.
static void testSsd1677StockTurn() {
  const bool turns = BoardConfig::ACTIVE.board == BoardConfig::Board::XteinkX4Pro || BoardConfig::isX4Classic();
  Ssd1677Driver d;
  EpdBus bus;
  d.begin(bus);
  Bytes a(48000, 0xff), b(48000, 0xff);
  a[0] = 0x0f;
  b[0] = 0x3c;
  const auto activations = [&] {
    Bytes seq;
    for (const auto& w : bus.writes)
      if (w.command == 0x22 && !w.bytes.empty()) seq.push_back(w.bytes[0]);
    return seq;
  };
  const auto first = [&](uint8_t command) -> const Bytes& {
    for (const auto& w : bus.writes)
      if (w.command == command) return w.bytes;
    assert(false);
    return bus.writes.front().bytes;
  };
  d.display(bus, a.data(), nullptr, RefreshMode::Half, false);
  // Outside the reader a fast refresh is the plain OTP one on every board.
  bus.clear();
  d.display(bus, a.data(), nullptr, RefreshMode::Fast, false);
  assert(activations() == Bytes({0xfc}));
  d.display(bus, a.data(), nullptr, RefreshMode::Half, false);
  d.setReaderRefresh(true);
  bus.clear();
  d.display(bus, b.data(), nullptr, RefreshMode::Fast, false);
  if (!turns) {
    assert(activations() == Bytes({0xfc}));
    return;
  }
  // The clean before it powered the rails down: the table load brings them up.
  assert(activations() == Bytes({0xf8, 0xcc}) && d._isScreenOn);
  assert(lastPlane(bus, 0x32) == Bytes(10, 0x00));
  Bytes toWhite(48000, 0x00), toBlack(48000, 0x00);
  toWhite[0] = 0x3c & ~0x0f;  // black in a, white in b
  toBlack[0] = 0x0f & ~0x3c;  // white in a, black in b
  assert(lastPlane(bus, 0x24) == toWhite && lastPlane(bus, 0x26) == toBlack);
  // The same frame again changes nothing: both planes are empty.
  bus.clear();
  d.display(bus, b.data(), nullptr, RefreshMode::Fast, false);
  assert(activations() == Bytes({0xb8, 0xcc}));
  assert(lastPlane(bus, 0x24) == Bytes(48000, 0x00) && lastPlane(bus, 0x26) == Bytes(48000, 0x00));
  // Leaving the reader: the RAM gets the shown frame back and the UI refresh
  // is the plain OTP one.
  d.setReaderRefresh(false);
  bus.clear();
  d.display(bus, a.data(), nullptr, RefreshMode::Fast, false);
  assert(first(0x24) == b && first(0x26) == b && activations() == Bytes({0xfc}));
  d.setReaderRefresh(true);
  bus.clear();
  d.display(bus, b.data(), nullptr, RefreshMode::Fast, false);
  // A windowed refresh reads the RAM as the previous frame.
  bus.clear();
  d.displayWindow(bus, a.data(), nullptr, 0, 0, 8, 8, false);
  assert(first(0x24) == b && first(0x26) == b);
  assert(activations() == Bytes({0xfc}));
  // After the window the baseline holds its rows: a turn back to b changes them only.
  bus.clear();
  d.display(bus, b.data(), nullptr, RefreshMode::Fast, false);
  assert(lastPlane(bus, 0x24) == toWhite && lastPlane(bus, 0x26) == toBlack);
  // Gray on the glass: the next B/W refresh is a clean, not a turn.
  d.displayGray(bus, a.data(), false, nullptr, false);
  bus.clear();
  d.display(bus, b.data(), nullptr, RefreshMode::Fast, false);
  assert(activations() == Bytes({0xd7}));
  bus.clear();
  d.display(bus, a.data(), nullptr, RefreshMode::Fast, false);
  assert(activations() == Bytes({0xf8, 0xcc}));
}

// SSD1677 text pages on X4 Pro, as stock firmware 26120902 runs them: the
// table per page, unchanged black and gray held on normal pages, and the clean
// pass in place of a clean refresh asked for inside the reader.
static void testSsd1677StockTextPages() {
  Ssd1677Driver d;
  EpdBus bus;
  d.begin(bus);
  if (!d._stockTextPages) return;
  Bytes base(48000, 0xff), lsb(48000, 0), msb(48000, 0);
  base[0] = 0x7f;  // pixel 0 black on every page
  lsb[0] = 0x40;   // pixel 1 gray on every page
  d.setReaderRefresh(true);
  const auto page = [&](RefreshMode fallback) {
    bus.clear();
    d.beginGrayscale(bus, base.data(), GrayscaleMode::Overlay, fallback, false);
    d.copyGrayscaleLsb(bus, lsb.data());
    d.copyGrayscaleMsb(bus, msb.data());
    d.displayGray(bus, base.data(), false, nullptr, false);
    assert(d._textAa.onPanel());
    d.cleanupGrayscaleBuffers(bus, base.data());
  };
  const auto uploaded = [&](const uint8_t* table) {
    return lastPlane(bus, 0x32) == Bytes(table, table + 105) && lastRegister(bus, 0x2c) == table[109];
  };
  const auto activations = [&] {
    unsigned n = 0;
    for (const auto& w : bus.writes) n += w.command == 0x20;
    return n;
  };
  // Codes (0x24, 0x26) of the first two pixels: 10 holds, 00 black, 01 gray.
  const auto codes = [&] {
    return (lastPlane(bus, 0x24)[0] & 0xc0) << 8 | (lastPlane(bus, 0x26)[0] & 0xc0);
  };
  // Into the reader: an OTP clean, power back on, then the first-page table
  // with everything driven.
  page(RefreshMode::Half);
  assert(activations() == 3 && uploaded(kTextSsd1677First));
  assert(codes() == 0x0040);
  // Normal pages hold the black and the gray that stay.
  for (int i = 0; i < 3; ++i) {
    page(RefreshMode::Fast);
    assert(activations() == 1 && uploaded(kTextSsd1677Normal));
    assert(codes() == 0xc000);
  }
  // Fourth page since the first: periodic, which drives them again.
  page(RefreshMode::Fast);
  assert(uploaded(kTextSsd1677Periodic));
  assert(codes() == 0x0040);
  // A clean asked for inside the reader is the clean pass: no OTP refresh.
  page(RefreshMode::Half);
  assert(activations() == 1 && uploaded(kTextSsd1677Clean));
  assert(codes() == 0x0040);
  // The page after the clean pass is periodic.
  page(RefreshMode::Fast);
  assert(uploaded(kTextSsd1677Periodic));
}

// SSD1677 cleanup leaves text selectors in RED. The next text page overwrites
// them; a B/W refresh that diffs against RED first restores the shown page.
static void testSsd1677DeferredTextRestore() {
  Ssd1677Driver d;
  EpdBus bus;
  d.begin(bus);
  Bytes base(48000, 0xff), lsb(48000, 0), msb(48000, 0);
  base[0] = 0x7f;
  lsb[0] = 0x40;
  msb[0] = 0x20;
  d.display(bus, base.data(), nullptr, RefreshMode::Full, false);
  d.setReaderRefresh(true);
  const auto stagePage = [&] {
    d.beginGrayscale(bus, base.data(), GrayscaleMode::Overlay, RefreshMode::Fast, true);
    d.writeGrayscalePlaneStrip(bus, GrayPlane::Lsb, lsb.data(), 0, 480);
    d.writeGrayscalePlaneStrip(bus, GrayPlane::Msb, msb.data(), 0, 480);
  };
  const auto textPage = [&] {
    stagePage();
    d.displayGray(bus, base.data(), true, nullptr, false);
    assert(d._textAa.onPanel());
  };
  // RED planes written before the first activation.
  const auto redBeforeRefresh = [&] {
    std::vector<const Bytes*> red;
    for (const auto& w : bus.writes) {
      if (w.command == 0x20) break;
      if (w.command == 0x26) red.push_back(&w.bytes);
    }
    return red;
  };
  textPage();
  const Bytes shown(d._textAa.high(), d._textAa.high() + 48000);
  bus.clear();
  d.cleanupGrayscaleBuffers(bus, base.data());
  assert(bus.writes.empty());

  textPage();
  unsigned redWrites = 0;
  for (const auto& w : bus.writes) redWrites += w.command == 0x26;
  assert(redWrites == 1);  // only the new selectors
  d.cleanupGrayscaleBuffers(bus, base.data());
  bus.clear();
  d.setReaderRefresh(false);
  d.display(bus, base.data(), nullptr, RefreshMode::Fast, true);
  auto red = redBeforeRefresh();
  // Outside a reader page this refresh is promoted to a clean Half, which
  // writes the new frame to both planes instead of restoring the shown page.
  assert(red.size() == 1 && *red[0] == base && !d._textAaRestoreOwed);

  // A skipped page has new planes staged; RED still gets the shown page.
  d.setReaderRefresh(true);
  textPage();
  d.cleanupGrayscaleBuffers(bus, base.data());
  stagePage();
  bus.clear();
  d.cleanupGrayscaleBuffers(bus, base.data());
  red = redBeforeRefresh();
  assert(!red.empty() && *red[0] == shown && !d._textAaRestoreOwed);

  // An incomplete page fails compose; RED gets the shown page back at once.
  textPage();
  d.cleanupGrayscaleBuffers(bus, base.data());
  d.beginGrayscale(bus, base.data(), GrayscaleMode::Overlay, RefreshMode::Fast, true);
  d.writeGrayscalePlaneStrip(bus, GrayPlane::Lsb, lsb.data(), 0, 480);
  bus.clear();
  d.displayGray(bus, base.data(), true, nullptr, false);
  assert(lastPlane(bus, 0x26) == shown && !d._textAaRestoreOwed);
  d.setReaderRefresh(false);
  d.display(bus, base.data(), nullptr, RefreshMode::Full, true);

  // Half rewrites RED from the frame, so it skips the restore.
  d.setReaderRefresh(true);
  textPage();
  d.cleanupGrayscaleBuffers(bus, base.data());
  bus.clear();
  d.setReaderRefresh(false);
  d.display(bus, base.data(), nullptr, RefreshMode::Half, true);
  red = redBeforeRefresh();
  assert(red.size() == 1 && *red[0] == base && !d._textAaRestoreOwed);

  // A B/W window changes the glass, so the text state no longer describes it.
  d.setReaderRefresh(true);
  textPage();
  d.cleanupGrayscaleBuffers(bus, base.data());
  bus.clear();
  d.displayWindow(bus, base.data(), nullptr, 0, 0, 8, 8, true);
  red = redBeforeRefresh();
  assert(!red.empty() && *red[0] == shown);
  assert(!d._textAa.onPanel() && !d.canUpdateGrayscaleWindow());
}

// A black-pulse board turns a Full into a Half that reads RED.
static void testSsd1677BlackPulseTextRestore() {
  Ssd1677Config cfg = ssd1677DefaultConfig();
  cfg.blackPulseClean = true;
  Ssd1677Driver d(cfg);
  EpdBus bus;
  d.begin(bus);
  Bytes base(48000, 0xff), lsb(48000, 0), msb(48000, 0);
  base[0] = 0x7f;
  lsb[0] = 0x40;
  d.display(bus, base.data(), nullptr, RefreshMode::Full, false);
  d.setReaderRefresh(true);
  d.beginGrayscale(bus, base.data(), GrayscaleMode::Overlay, RefreshMode::Fast, true);
  d.writeGrayscalePlaneStrip(bus, GrayPlane::Lsb, lsb.data(), 0, 480);
  d.writeGrayscalePlaneStrip(bus, GrayPlane::Msb, msb.data(), 0, 480);
  d.displayGray(bus, base.data(), true, nullptr, false);
  assert(d._textAa.onPanel());
  const Bytes shown(d._textAa.high(), d._textAa.high() + 48000);
  d.cleanupGrayscaleBuffers(bus, base.data());
  bus.clear();
  d.setReaderRefresh(false);
  d.display(bus, base.data(), nullptr, RefreshMode::Full, false);
  // RED must hold the shown page before the first pulse.
  const Bytes* red = nullptr;
  for (const auto& w : bus.writes) {
    if (w.command == 0x20) break;
    if (w.command == 0x26) {
      red = &w.bytes;
      break;
    }
  }
  assert(red && *red == shown);
}

template<class Driver>
static void testTextAaAllocationFailure() {
  Driver d;
  EpdBus bus;
  fakeHeapCapsFail = true;
  d.begin(bus);
  fakeHeapCapsFail = false;
  d.setReaderRefresh(true);
  assert(!d._textAa.ready());
  assert(d.grayscaleCapabilities().base == GrayscaleBase::Separate);
  if constexpr (!std::is_same_v<Driver, Ssd1677Driver>) free(d._grayBase);
}

// A 16-level image reaches only a driver that takes one, and not while inverted.
static void testGray16Image() {
  struct Gray16Driver : Ssd1677Driver {
    int draws = 0;
    const uint8_t* levels = nullptr;
    bool turnOff = false, fast = false, captureFirst = false;
    uint8_t first = 0;
    bool supportsGray16Image() const override { return true; }
    bool displayGray16Image(EpdBus&, const uint8_t* l, bool off, bool f, bool inverted) override {
      ++draws;
      levels = l;
      if (captureFirst) first = l[0] ^ (inverted ? 0xFF : 0);
      turnOff = off;
      fast = f;
      return true;
    }
  };
  const uint8_t image[4] = {};
  {
    Ssd1677Driver plain;
    FreeInkDisplay display(12, 11, 13, 18, 14, 6);
    display._driver = &plain;
    display.begin();
    assert(!display.supportsGray16Image() && !display.displayGray16Image(image));
    uint8_t paths[16][3] = {};
    assert(!display.setGray16Levels(paths) && !display.getGray16Levels(paths));
  }
  Gray16Driver driver;
  FreeInkDisplay display(12, 11, 13, 18, 14, 6);
  display._driver = &driver;
  display.begin();
  assert(display.supportsGray16Image());
  assert(!display.displayGray16Image(nullptr) && driver.draws == 0);
  assert(display.displayGray16Image(image) && driver.levels == image && driver.turnOff && !driver.fast);
  assert(display.displayGray16Image(image, false, true) && !driver.turnOff && driver.fast && driver.draws == 2);
  // Inverted output: levels reach the driver complemented, every pixel is
  // driven on the first frame after the change, and the caller's image is restored.
  const size_t imageBytes = static_cast<size_t>(display.getDisplayWidth() / 2) * display.getDisplayHeight();
  std::vector<uint8_t> big(imageBytes, 0x1E);
  driver.captureFirst = true;
  display.setInverted(true);
  assert(display.supportsGray16Image());
  assert(display.displayGray16Image(big.data(), true, true) && driver.draws == 3);
  assert(driver.first == 0xE1 && !driver.fast && big[0] == 0x1E && big[imageBytes - 1] == 0x1E);
  assert(display.displayGray16Image(big.data(), true, true) && driver.fast && driver.first == 0xE1);
  display.setInverted(false);
  assert(display.displayGray16Image(big.data(), true, true) && driver.first == 0x1E && !driver.fast);
}

// Stock 26120701's text-page VCOM_DC from the panel's default.
namespace freeink {
extern uint8_t vcomHistory;
extern unsigned vcomRecords;
extern uint8_t vcomWindowMin, vcomWindowMax;
}

// X4 Pro / X4 Classic: wake uses the recorded median (stock 0x14 without one)
// and never measures; refreshVcom records one reading in the X4 window.
template <typename Driver>
static void testX4VcomHistory() {
  const auto board = BoardConfig::ACTIVE.board;
  EpdBus bus;
  Driver driver;
  vcomRecords = 0;
  vcomHistory = 0;
  driver.begin(bus);
  assert(driver._vcomDc == 0x14 && vcomRecords == 0);
  vcomHistory = 0x16;
  driver.begin(bus);
  assert(driver._vcomDc == 0x16 && vcomRecords == 0);
  vcomHistory = 0x18;
  driver.refreshVcom(bus);
  assert(vcomRecords == 1 && driver._vcomDc == 0x18 && driver._isScreenOn);
  assert(vcomWindowMin == ucvcom::X4_WINDOW.minReading && vcomWindowMax == ucvcom::X4_WINDOW.maxReading);
  // Other boards on these drivers keep the fixed value and never measure.
  BoardConfig::ACTIVE.board = BoardConfig::Board::XteinkX4;
  driver.begin(bus);
  driver.refreshVcom(bus);
  assert(vcomRecords == 1 && driver._vcomDc == 0x14);
  BoardConfig::ACTIVE.board = board;
  vcomHistory = 0;
  free(driver._grayBase);
}

static void testTextVcom() {
  assert(TextPagePolicy::textVcom(0x14) == 0x04);
  assert(TextPagePolicy::textVcom(0x15) == 0x05);
  assert(TextPagePolicy::textVcom(0x10) == 0x00);
  assert(TextPagePolicy::textVcom(0x28) == 0x18);
  assert(TextPagePolicy::textVcom(0x29) == 0x09);
  assert(TextPagePolicy::textVcom(0x3c) == 0x1c);
}

static void testWs397() {
  BoardConfig::ACTIVE.board = BoardConfig::Board::WsEpaper397;
  auto& driver = static_cast<Ssd1677Driver&>(ssd1677Driver());
  assert(driver._cfg.halfSeqOverride == 0xD7);
  assert(driver._cfg.halfRefreshTemp == 0x6A);
  assert(driver._cfg.grayPowerUpFirst && driver._cfg.grayPowerDownAfter);
  assert(driver.grayscaleCapabilities(GrayscaleMode::Absolute).supported());

  FreeInkDisplay display(1, 2, 3, 4, 5, 6);
  display._driver = &driver;
  display.begin();
  const auto bw = frame(33), lsb = frame(14), msb = frame(29);
  std::memcpy(display.getFrameBuffer(), bw.data(), bw.size());

  // First paint promotes FAST to WS397's vendor fast-clean HALF (0x1A=0x6A, 0x22=0xD7).
  display._bus.clear();
  display.displayBuffer(FreeInkDisplay::FAST_REFRESH);
  assert(lastRegister(display._bus, 0x1A) == 0x6A);
  assert(lastRegister(display._bus, 0x22) == 0xD7);
  assert(lastRegister(display._bus, 0x3C) == 0x01);
  assert(!driver._isScreenOn);

  // Warm FAST uses 0xFF/0x80; explicit HALF uses 0xD7/0x6A/0x01; FULL keeps 0xF7/0x01.
  display._bus.clear();
  display.displayBuffer(FreeInkDisplay::FAST_REFRESH);
  assert(lastRegister(display._bus, 0x22) == 0xFF);
  assert(lastRegister(display._bus, 0x3C) == 0x80);
  assert(!driver._isScreenOn);

  display._bus.clear();
  display.displayBuffer(FreeInkDisplay::HALF_REFRESH);
  assert(lastRegister(display._bus, 0x1A) == 0x6A);
  assert(lastRegister(display._bus, 0x22) == 0xD7);
  assert(lastRegister(display._bus, 0x3C) == 0x01);

  display._bus.clear();
  display.displayBuffer(FreeInkDisplay::FULL_REFRESH);
  assert(lastRegister(display._bus, 0x22) == 0xF7);
  assert(lastRegister(display._bus, 0x3C) == 0x01);

  // Overlay gray pass powers up first (0xC0) and powers down (0xCF) even with turnOff=false.
  display._bus.clear();
  driver.displayGray(display._bus, bw.data(), false, nullptr, false);
  std::vector<uint8_t> activations;
  for (const auto& w : display._bus.writes)
    if (w.command == 0x22) activations.push_back(w.bytes.at(0));
  assert((activations == std::vector<uint8_t>{0xC0, 0xCF}));
  assert(!driver._isScreenOn);

  // Absolute gray pass also powers down via powerOffController() when turnOff=false,
  // and subsequent FAST promotes to HALF (0xD7/0x6A) to clear grayscale.
  display._bus.clear();
  assert(display.displayGrayscaleBase(GrayscaleMode::Absolute));
  display.copyGrayscaleBuffers(lsb.data(), msb.data());
  display._bus.clear();
  display.displayGrayBuffer(false);
  activations.clear();
  for (const auto& w : display._bus.writes)
    if (w.command == 0x22) activations.push_back(w.bytes.at(0));
  assert((activations == std::vector<uint8_t>{0xCC, 0x03}));
  assert(!driver._isScreenOn && driver._needsGrayClear);

  display.cleanupGrayscaleBuffers(bw.data());
  display._bus.clear();
  display.displayBuffer(FreeInkDisplay::FAST_REFRESH);
  assert(lastRegister(display._bus, 0x1A) == 0x6A);
  assert(lastRegister(display._bus, 0x22) == 0xD7);
  display.releaseBuffers();
}

template <typename Driver>
static void testUcRestoreVisibleFrame() {
  Driver d;
  EpdBus bus;
  d.begin(bus);
  Bytes sleepFrame(48000, 0xff), homeFrame(48000, 0xff), nextFrame(48000, 0xff), lsb(48000, 0), msb(48000, 0);
  sleepFrame[0] = 0x0f;  // black sleep moon in high nibble
  sleepFrame[2] = 0x00;  // unchanged black text
  homeFrame[0] = 0xff;   // moon erased
  homeFrame[1] = 0x00;   // new black pixels
  homeFrame[2] = 0x00;   // unchanged black text
  homeFrame[3] = 0x7f;   // anti-aliased edge pixel (bit 7)
  lsb[3] = 0x80;         // gray edge on wake page
  nextFrame[2] = 0xff;   // flipped text on next page
  bus.clear();
  assert(d.restoreVisibleFrame(bus, sleepFrame.data()));
  assert(d._oldPlaneValid && !d._needFullClear && d._needOtpPrime && !d._textAa.onPanel() && d._isScreenOn);
  if constexpr (std::is_same_v<Driver, Uc8179Driver>) assert(!d._textAaRestoreOwed);
  unsigned dtm1 = 0, dtm2 = 0, refreshes = 0;
  int ponIdx = -1, dtm1Idx = -1;
  for (size_t i = 0; i < bus.writes.size(); ++i) {
    const auto& w = bus.writes[i];
    if (w.command == 0x04 && ponIdx < 0) ponIdx = static_cast<int>(i);
    if (w.command == 0x10) {
      if (dtm1Idx < 0) dtm1Idx = static_cast<int>(i);
      ++dtm1;
    }
    dtm2 += w.command == 0x13;
    refreshes += w.command == 0x12;
  }
  assert(dtm1 == 1 && dtm2 == 1 && refreshes == 0);
  assert(ponIdx >= 0 && dtm1Idx > ponIdx);

  // Waking into Home stays a differential Fast OTP DU (PTIN 0x91, PSR REG=0) without full clear.
  bus.clear();
  d.setReaderRefresh(false);
  d.display(bus, homeFrame.data(), nullptr, RefreshMode::Fast, false);
  bool sawPartial = false, sawRefresh = false, sawOtpPsr = false;
  for (const auto& w : bus.writes) {
    if (w.command == 0x91) sawPartial = true;
    if (w.command == 0x12) sawRefresh = true;
    if (w.command == 0x00 && !w.bytes.empty() && (w.bytes[0] & 0x20) == 0) sawOtpPsr = true;
  }
  assert(sawPartial && sawRefresh && sawOtpPsr && !d._needOtpPrime);

  // Waking into Reader (B/W): first Fast runs REG=0 OTP DU to prime cold
  // controller registers, then subsequent B/W turns use stock turn tables.
  d.begin(bus);
  assert(d.restoreVisibleFrame(bus, sleepFrame.data()));
  bus.clear();
  d.setReaderRefresh(true);
  d.display(bus, homeFrame.data(), nullptr, RefreshMode::Fast, false);
  assert(!d._needOtpPrime && !(lastRegister(bus, 0x00) & 0x20));
  if (BoardConfig::ACTIVE.displayControllerVariant != 0x68) {
    bus.clear();
    d.display(bus, nextFrame.data(), nullptr, RefreshMode::Fast, false);
    assert((lastRegister(bus, 0x00) & 0x20) != 0);
  }

  // Waking into Reader (Text AA): beginGrayscale runs one non-flashing
  // differential OTP DU (PTIN 0x91, PSR REG=0) to clear the sleep moon and
  // prime OTP voltages/PLL before displayGray runs external-LUT text AA.
  d.begin(bus);
  assert(d.restoreVisibleFrame(bus, sleepFrame.data()));
  bus.clear();
  d.setReaderRefresh(true);
  d.beginGrayscale(bus, homeFrame.data(), GrayscaleMode::Overlay, RefreshMode::Fast, false);
  unsigned baseRefreshes = 0, basePartials = 0;
  for (const auto& w : bus.writes) {
    baseRefreshes += w.command == 0x12;
    basePartials += w.command == 0x91;
  }
  assert(baseRefreshes == 1 && basePartials == 1 && !d._needOtpPrime && d._textAa.onPanel());
  assert(!(lastRegister(bus, 0x00) & 0x20));  // REG=0 OTP DU ran
  bus.clear();
  d.writeGrayscalePlaneStrip(bus, GrayPlane::Lsb, lsb.data(), 0, 480);
  d.writeGrayscalePlaneStrip(bus, GrayPlane::Msb, msb.data(), 0, 480);
  d.displayGray(bus, homeFrame.data(), false, nullptr, false);
  refreshes = 0;
  for (const auto& w : bus.writes) refreshes += w.command == 0x12;
  assert(refreshes == 1 && (lastRegister(bus, 0x00) & 0x20) != 0);
  if constexpr (std::is_same_v<Driver, Uc8279X4Driver>) {
    // Even on ZHX 0x68, the wake AA pass stays non-flashing (CDI 0xD7, not Clean 0x97).
    assert(lastRegister(bus, 0x50) == 0xD7);
  }
  // All solid B/W pixels were already set by the OTP DU and hold (hi=1, lo=0);
  // the AA gray edge pixel (byte 3 bit 7) is driven gray (hi=0, lo=1).
  assert(d._textAa.high()[0] == 0xff && d._textAa.low()[0] == 0x00);
  assert(d._textAa.high()[1] == 0xff && d._textAa.low()[1] == 0x00);
  assert(d._textAa.high()[2] == 0xff && d._textAa.low()[2] == 0x00);
  assert(d._textAa.high()[3] == 0x7f && d._textAa.low()[3] == 0x80);

  // Subsequent page turns run a single external-LUT text pass with no OTP DU.
  bus.clear();
  d.beginGrayscale(bus, nextFrame.data(), GrayscaleMode::Overlay, RefreshMode::Fast, false);
  assert(bus.writes.empty());
  d.writeGrayscalePlaneStrip(bus, GrayPlane::Lsb, msb.data(), 0, 480);
  d.writeGrayscalePlaneStrip(bus, GrayPlane::Msb, msb.data(), 0, 480);
  d.displayGray(bus, nextFrame.data(), false, nullptr, false);
  refreshes = 0;
  for (const auto& w : bus.writes) refreshes += w.command == 0x12;
  assert(refreshes == 1 && (lastRegister(bus, 0x00) & 0x20) != 0);
  free(d._grayBase);
}

static void testSsd1677RestoreVisibleFrame() {
  Ssd1677Driver d;
  EpdBus bus;
  d.begin(bus);
  Bytes sleepFrame(48000, 0xff), homeFrame(48000, 0xff), lsb(48000, 0), msb(48000, 0);
  sleepFrame[0] = 0x0f;
  homeFrame[1] = 0x00;
  bus.clear();
  assert(d.restoreVisibleFrame(bus, sleepFrame.data()));
  assert(!d._needsInitialFull && d._isScreenOn && d._textAa.onPanel());
  assert(lastRegister(bus, 0x22) == 0xf8);

  // Waking into Home runs a Fast update without an initial Half clean.
  bus.clear();
  d.setReaderRefresh(false);
  d.display(bus, homeFrame.data(), nullptr, RefreshMode::Fast, false);
  assert(d._isScreenOn);
  const uint8_t ctrl2 = lastRegister(bus, 0x22);
  assert((ctrl2 & 0x08) != 0 && ctrl2 != 0xd7 && ctrl2 != 0xf7);

  // Waking into Reader runs one-pass text AA that drives the erased moon white.
  d.begin(bus);
  assert(d.restoreVisibleFrame(bus, sleepFrame.data()));
  bus.clear();
  d.setReaderRefresh(true);
  d.beginGrayscale(bus, homeFrame.data(), GrayscaleMode::Overlay, RefreshMode::Fast, false);
  d.writeGrayscalePlaneStrip(bus, GrayPlane::Lsb, lsb.data(), 0, 480);
  d.writeGrayscalePlaneStrip(bus, GrayPlane::Msb, msb.data(), 0, 480);
  d.displayGray(bus, homeFrame.data(), false, nullptr, false);
  assert(lastRegister(bus, 0x22) == 0xcc);
  assert(lastPlane(bus, 0x24)[0] == 0xff && lastPlane(bus, 0x26)[0] == 0xf0);
  free(d._turnPrev);
}

int main(int argc, char** argv) {
  if (argc > 1 && std::strcmp(argv[1], "ws397") == 0) {
    testWs397();
    std::puts("WS397 fast-clean HALF and grayscale power-down passed");
    return 0;
  }
  if (argc > 1 && std::strcmp(argv[1], "onepage") == 0) {
    testOnePage();
    std::puts("OnePage Osptek init, partial refresh, power state and grayscale cleanup passed");
    return 0;
  }
  if (argc > 1 && std::strcmp(argv[1], "metalio") == 0) {
    testMetalio();
    std::puts("Metalio refresh, temperature, grayscale fallback and async power-down passed");
    return 0;
  }
  if (argc > 1) {
    testStickyAbsolute();
    std::puts("Sticky absolute capability, activation, power-down and B/W recovery passed");
    return 0;
  }
  testGray16Image();
  testTextVcom();
  testTextWaveforms();
  testLegacyTextStrips<Uc8179Driver>();
  testLegacyTextStrips<Uc8279X4Driver>();
  testTextAaCharge();
  for (auto board : {BoardConfig::Board::XteinkX4, BoardConfig::Board::XteinkX4Pro, BoardConfig::Board::XteinkX4Classic}) {
    BoardConfig::ACTIVE.board = board;
    BoardConfig::ACTIVE.displayControllerVariant = 0;
    testSsd1677StockTurn();
    for (uint8_t id : {0x00, 0x01, 0x40}) {
      BoardConfig::ACTIVE.displayControllerVariant = id;
      testUc8179OldPlaneAndReaderTurn();
    }
    for (uint8_t id : {0x00, 0x02, 0x03, 0x41, 0x42, 0x67, 0x68, 0x69}) {
      BoardConfig::ACTIVE.displayControllerVariant = id;
      testUc8279X4OldPlaneAndReaderTurn();
    }
  }
  BoardConfig::ACTIVE.displayControllerVariant = 0;
  for (auto board : {BoardConfig::Board::XteinkX4Pro, BoardConfig::Board::XteinkX4Classic}) {
    BoardConfig::ACTIVE.board = board;
    testOnePassText<Ssd1677Driver>();
    testSsd1677DeferredTextRestore();
    testSsd1677StockTextPages();
    testSsd1677BlackPulseTextRestore();
    testOnePassText<Uc8179Driver>();
    testUc8179ClearsRecentInk();
    testUc8179DeferredTextRestore();
    testStockTextPolicy<Uc8179Driver>();
    for (uint8_t id : {0x02, 0x68}) {
      BoardConfig::ACTIVE.displayControllerVariant = id;
      testStockTextPolicy<Uc8279X4Driver>();
    }
    BoardConfig::ACTIVE.displayControllerVariant = 0;
    testUc8279X4LeavingReaderHalf();
    testTextAaAllocationFailure<Ssd1677Driver>();
    testTextAaAllocationFailure<Uc8179Driver>();
    testTextAaAllocationFailure<Uc8279X4Driver>();
    testX4VcomHistory<Uc8179Driver>();
    testX4VcomHistory<Uc8279X4Driver>();
    testUcRestoreVisibleFrame<Uc8179Driver>();
    for (uint8_t id : {0x02, 0x68}) {
      BoardConfig::ACTIVE.displayControllerVariant = id;
      testUcRestoreVisibleFrame<Uc8279X4Driver>();
    }
    BoardConfig::ACTIVE.displayControllerVariant = 0;
    testSsd1677RestoreVisibleFrame();
    for (uint8_t variant : {0x02, 0x03, 0x67, 0x68, 0x69, 0x41, 0x42}) {
      BoardConfig::ACTIVE.displayControllerVariant = variant;
      testOnePassText<Uc8279X4Driver>();
    }
  }
  BoardConfig::ACTIVE.board = BoardConfig::Board::XteinkX4Pro;
  testUc8179Progress();
  testDeferredGrayBase();
  testDeferredGrayFacadeUsesCurrentDrawFrame();
  testGrayscaleWindowBounds();
  testUc8179GrayShadeSplit();
  testUc8279X4WaveformSelection();
  testPanelPredicates();
  testDirectSleep<Uc8179Driver>();
  testDirectSleep<Uc8279X4Driver>();
  testUltraChipAbsolute<Uc8179Driver>(true, 0, false);
  for (uint8_t variant : {0x02, 0x68, 0x69}) {
    BoardConfig::ACTIVE.displayControllerVariant = variant;
    testUltraChipAbsolute<Uc8279X4Driver>(false, 120, true);
  }
  testAbsolutePipeline();
  testCapabilities();
  testStream<Uc8179Driver>(true, 0);
  testStream<Uc8279X4Driver>(false, 120);
  testSsd();
  testAsyncFrame<Uc8179Driver>();
  testAsyncFrame<Uc8279X4Driver>();
#ifndef EINK_DISPLAY_SINGLE_BUFFER_MODE
  testFastAfterGrayBaseDiffsAgainstIt();
  testGrayCleanupBaseline();
#endif
  std::puts("Pro plane bytes, transaction counts, clean refreshes, power state and async frame ownership passed");
}
