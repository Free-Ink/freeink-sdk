// Scalar reference for the charge history: optimizations must preserve every
// transition, charge byte and median, including after cancellation/reset.
#include <array>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>
#define private public
#include "X4ProTextAa.h"
#undef private

struct Reference {
  std::vector<uint8_t> base, lo, hi, ink;
  std::vector<int8_t> charge;
  int median = 0;
  bool valid = false;
  explicit Reference(size_t n) : base(n), lo(n), hi(n), ink(n), charge(n * 8) {}
  void compose() {
    for (size_t i = 0; i < base.size(); ++i) {
      const uint8_t gray = lo[i] | hi[i];
      const uint8_t white = base[i] & ~gray;
      uint8_t hold = valid ? static_cast<uint8_t>(white & ~ink[i]) : 0;
      if (valid) {
        for (unsigned bit = 0; bit < 8; ++bit)
          if (charge[i * 8 + bit] > median + 11) hold &= static_cast<uint8_t>(~(0x80 >> bit));
      }
      lo[i] = gray | (white & ~hold);
      hi[i] = white;
    }
  }
  void finish(const std::array<int, 4>& doses) {
    uint32_t histogram[256] = {};
    for (size_t i = 0; i < base.size(); ++i) {
      ink[i] = ~hi[i];
      for (unsigned bit = 0; bit < 8; ++bit) {
        const unsigned shift = 7 - bit;
        const unsigned code = ((hi[i] >> shift) & 1) * 2 + ((lo[i] >> shift) & 1);
        int v = 0;
        if (valid) {
          v = ((static_cast<int>(charge[i * 8 + bit]) - median) * 998 + 512) >> 10;
        }
        v += doses[code];
        v = v < -127 ? -127 : v > 127 ? 127 : v;
        charge[i * 8 + bit] = static_cast<int8_t>(v);
        ++histogram[v + 128];
      }
    }
    uint32_t count = 0;
    for (int i = 0; i < 256; ++i) {
      count += histogram[i];
      if (count > base.size() * 4 - 1) {
        median = i - 128;
        break;
      }
    }
    valid = true;
  }
};

static void compare(const freeink::X4ProTextAa& aa, const Reference& ref) {
  const size_t n = ref.base.size();
  assert(memcmp(aa.low(), ref.lo.data(), n) == 0);
  assert(memcmp(aa.high(), ref.hi.data(), n) == 0);
  assert(memcmp(aa._storage + n * 3, ref.ink.data(), n) == 0);
  assert(memcmp(aa._storage + n * 4, ref.charge.data(), n * 8) == 0);
  assert(aa._median == ref.median && aa._chargeValid == ref.valid);
}

static void testHistory(freeink::X4ProTextAa::Layout layout) {
  freeink::X4ProTextAa aa(layout);
  aa.allocate(true, 100, 480);
  Reference ref(aa._size);
  std::mt19937 random(12345);
  const std::array<int, 4> doses[] = {{{24, 15, -1, -24}}, {{20, 2, 2, -15}}, {{-127, 127, -1, 0}}};
  for (int page = 0; page < 400; ++page) {
    if (page % 37 == 0) {
      aa.invalidate();
      ref.valid = false;
      ref.median = 0;
    }
    for (size_t i = 0; i < ref.base.size(); ++i) {
      // Mix uniform paper/strokes with arbitrary byte patterns and grays.
      ref.base[i] = i % 4 ? (page % 3 ? 0xff : 0) : random();
      ref.lo[i] = i % 4 ? 0 : random();
      ref.hi[i] = i % 4 ? 0 : random();
    }
    aa.begin(ref.base.data());
    aa.stage(0, ref.lo.data(), 0, 480);
    aa.stage(1, ref.hi.data(), 0, 480);
    assert(aa.compose());
    ref.compose();
    assert(memcmp(aa.low(), ref.lo.data(), ref.lo.size()) == 0);
    assert(memcmp(aa.high(), ref.hi.data(), ref.hi.size()) == 0);
    const auto& d = doses[page % 3];
    aa.finish(d[0], d[1], d[2], d[3]);
    ref.finish(d);
    compare(aa, ref);
  }
  // Cover every prior charge and transition code in each full-size frame.
  // Repeat for every valid median, keeping the fixed-size production API.
  const size_t n = ref.base.size();
  for (int median = -127; median <= 127; ++median) {
    for (size_t i = 0; i < n; ++i) {
      const unsigned code = i % 4;
      const int previous = static_cast<int>((i / 4) % 255) - 127;
      aa._storage[n + i] = ref.lo[i] = code & 1 ? 0xff : 0;
      aa._storage[n * 2 + i] = ref.hi[i] = code & 2 ? 0xff : 0;
      memset(aa._storage + n * 4 + i * 8, static_cast<uint8_t>(previous), 8);
      memset(ref.charge.data() + i * 8, static_cast<uint8_t>(previous), 8);
    }
    aa._chargeValid = ref.valid = true;
    aa._median = ref.median = median;
    aa.finish(24, 15, -1, -24);
    ref.finish(doses[0]);
    compare(aa, ref);
  }
}

static void testWindowTransitions(freeink::X4ProTextAa::Layout layout) {
  freeink::X4ProTextAa aa(layout);
  aa.allocate(true, 1, 1);
  const uint8_t base = 0x58;
  const uint8_t gray = 0x31;
  const uint8_t empty = 0;
  aa.begin(&base);
  aa.stage(0, &gray, 0, 1);
  aa.stage(1, &empty, 0, 1);
  if (layout == freeink::X4ProTextAa::Layout::NormalOnly) {
    for (auto pass : {freeink::TextPass::HoldBlack, freeink::TextPass::Periodic, freeink::TextPass::Clean})
      assert(!aa.compose(pass));
  }
  assert(aa.compose());
  aa.finish(24, 15, -1, -24);

  // Keep black at x=0 and white at x=1. Replace gray with black at x=2
  // and with white at x=3. Keep the gray at x=7 outside the window.
  uint8_t grayMask = 0;
  aa.writeGrayMask(&grayMask);
  const uint8_t update = 0x58;
  for (uint8_t expectedHigh : {0xdf, 0xff}) {
    assert(aa.beginWindow(&update, 0, 0, 4, 1));
    assert(aa.high()[0] == expectedHigh);
    assert(aa.low()[0] == (expectedHigh == 0xdf ? 0x10 : 0));
    aa.finish(24, 15, -1, -24);
    aa.writeGrayMask(&grayMask);
    assert(grayMask == 0x01);
  }

  // Later windows still recognize the untouched gray, even over a black base.
  assert(aa.beginWindow(&update, 7, 0, 1, 1));
  assert(aa.high()[0] == 0xfe && aa.low()[0] == 0);
  aa.finish(24, 15, -1, -24);
  aa.writeGrayMask(&grayMask);
  assert(grayMask == 0);
}

static void testBorrowedBase(freeink::X4ProTextAa::Layout layout) {
  freeink::X4ProTextAa aa(layout);
  aa.allocate(true, 1, 1);
  uint8_t shown = 0xff;
  aa.setShownBase(&shown);
  const uint8_t black = 0, gray = 0x80;
  const auto present = [&] {
    aa.begin(&black);
    aa.stage(0, &gray, 0, 1);
    aa.stage(1, &black, 0, 1);
    assert(aa.compose());
    aa.finish(24, 15, -1, -24);
  };
  present();
  assert(shown == gray && aa.base()[0] == black);
  assert(aa.beginWindow(&black, 0, 0, 1, 1));
  assert(shown == black && aa.high()[0] == 0x7f);
  aa.finish(24, 15, -1, -24);

  // Even when reusing the allocation, the previous loan has ended.
  aa.allocate(true, 1, 1);
  present();
  assert(shown == black && aa.base()[0] == gray);
}

static void testPassAndHoldGrayParity() {
  std::mt19937 rng(67890);
  // Check both 4-byte-aligned and non-multiple-of-4 plane sizes so the word
  // loop and byte tail stay bit-identical to the scalar definition.
  for (auto [wb, h] : std::array<std::pair<uint16_t, uint16_t>, 2>{{{100, 12}, {7, 3}}}) {
    const size_t n = size_t(wb) * h;
    for (bool passHoldsGray : {false, true}) {
      freeink::X4ProTextAa aa(freeink::X4ProTextAa::Layout::AllPasses);
      aa.allocate(true, wb, h);
      aa.setPassHoldsGray(passHoldsGray);
      std::vector<uint8_t> base(n), lo(n), hi(n), ink(n), hot(n), prevWhite(n), prevBlack(n);
      bool onPanel = false, pageValid = false, chargeValid = false;
      const freeink::TextPass passes[] = {freeink::TextPass::Clean, freeink::TextPass::HoldBlack,
                                          freeink::TextPass::HoldBlack, freeink::TextPass::Periodic,
                                          freeink::TextPass::HoldBlack};
      for (auto pass : passes) {
        for (size_t i = 0; i < n; ++i) {
          base[i] = static_cast<uint8_t>(rng());
          lo[i] = static_cast<uint8_t>(rng());
          hi[i] = static_cast<uint8_t>(rng());
          hot[i] = static_cast<uint8_t>(rng());
        }
        memcpy(aa._storage + n * 12, hot.data(), n);
        aa._chargeValid = chargeValid;
        aa.begin(base.data());
        aa.stage(0, lo.data(), 0, h);
        aa.stage(1, hi.data(), 0, h);
        assert(aa.compose(pass));

        std::vector<uint8_t> expLo(n), expHi(n), expWhite(n), expBlack(n), expMask(n);
        const bool holdWhite = onPanel && pass != freeink::TextPass::Clean;
        const bool holdBlack = onPanel && pageValid && pass == freeink::TextPass::HoldBlack;
        const bool useHot = chargeValid && pass == freeink::TextPass::HoldBlack;
        const bool holdGray = holdBlack && passHoldsGray;
        for (size_t i = 0; i < n; ++i) {
          const uint8_t gray = lo[i] | hi[i];
          const uint8_t white = static_cast<uint8_t>(base[i] & ~gray);
          const uint8_t black = static_cast<uint8_t>(~(base[i] | gray));
          uint8_t hold = holdWhite ? static_cast<uint8_t>(white & ~ink[i]) : 0;
          if (useHot) hold &= static_cast<uint8_t>(~hot[i]);
          const uint8_t blackHold = holdBlack ? static_cast<uint8_t>(black & prevBlack[i]) : 0;
          const uint8_t grayHold = holdGray ? static_cast<uint8_t>(gray & ~(prevWhite[i] | prevBlack[i])) : 0;
          expLo[i] = static_cast<uint8_t>((gray & ~grayHold) | (white & ~hold));
          expHi[i] = static_cast<uint8_t>(white | blackHold | grayHold);
          expWhite[i] = white;
          expBlack[i] = black;
          expMask[i] = static_cast<uint8_t>(expLo[i] & ~expHi[i]);
        }
        assert(memcmp(aa.low(), expLo.data(), n) == 0);
        assert(memcmp(aa.high(), expHi.data(), n) == 0);
        std::vector<uint8_t> gotMask(n);
        aa.writeGrayMask(gotMask.data());
        assert(gotMask == expMask);
        aa.finish(6, 6, 0, -6);
        for (size_t i = 0; i < n; ++i) ink[i] = static_cast<uint8_t>(~expWhite[i]);
        prevWhite = expWhite;
        prevBlack = expBlack;
        onPanel = pageValid = chargeValid = true;
      }
    }

    // HoldGray mode (compose + finishHoldGray, full page and window).
    freeink::X4ProTextAa hg;
    hg.allocate(true, wb, h);
    hg.setHoldGray(true);
    std::vector<uint8_t> base(n), lo(n), hi(n), ink(n), wasGray(n);
    bool onPanel = false;
    for (int step = 0; step < 4; ++step) {
      for (size_t i = 0; i < n; ++i) {
        base[i] = static_cast<uint8_t>(rng());
        lo[i] = static_cast<uint8_t>(rng());
        hi[i] = static_cast<uint8_t>(rng());
      }
      hg.begin(base.data());
      hg.stage(0, lo.data(), 0, h);
      hg.stage(1, hi.data(), 0, h);
      assert(hg.compose());
      std::vector<uint8_t> expLo(n), expHi(n), expInk(n), expBase(n), expWasGray(n), expWhite(n);
      for (size_t i = 0; i < n; ++i) {
        const uint8_t gray = lo[i] | hi[i];
        const uint8_t white = static_cast<uint8_t>(base[i] & ~gray);
        const uint8_t hold = onPanel ? static_cast<uint8_t>(white & ~ink[i]) : 0;
        const uint8_t grayHold = onPanel ? static_cast<uint8_t>(gray & wasGray[i]) : 0;
        expLo[i] = static_cast<uint8_t>((gray & ~grayHold) | (white & ~hold));
        expHi[i] = static_cast<uint8_t>(white | grayHold);
        expWhite[i] = static_cast<uint8_t>(expHi[i] & ~gray);
        expInk[i] = static_cast<uint8_t>(~expWhite[i]);
        expBase[i] = static_cast<uint8_t>(expWhite[i] | gray);
        expWasGray[i] = gray;
      }
      assert(memcmp(hg.low(), expLo.data(), n) == 0);
      assert(memcmp(hg.high(), expHi.data(), n) == 0);
      hg.finish(0, 0, 0, 0);
      assert(memcmp(hg.ink(), expInk.data(), n) == 0);
      assert(memcmp(hg.base(), expBase.data(), n) == 0);
      assert(memcmp(hg.high(), expWhite.data(), n) == 0);
      ink = expInk;
      wasGray = expWasGray;
      onPanel = true;
    }
    // Window update under HoldGray exercises the window branch of finishHoldGray.
    assert(hg.beginWindow(base.data(), 0, 0, 8, 1));
    hg.finish(0, 0, 0, 0);
    for (size_t i = 0; i < n; ++i) assert(hg.high()[i] == static_cast<uint8_t>(~hg.ink()[i]));
  }
}

int main() {
  using Layout = freeink::X4ProTextAa::Layout;
  for (auto layout : {Layout::NormalOnly, Layout::AllPasses}) {
    testHistory(layout);
    testWindowTransitions(layout);
    testBorrowedBase(layout);
  }
  testPassAndHoldGrayParity();
  puts("Text AA: scalar parity across 400 pages and all charge/median/code combinations passed");
}
