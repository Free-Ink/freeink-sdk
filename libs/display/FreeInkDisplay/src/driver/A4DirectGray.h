// Direct Gray for the UC8279C, adapted from Distraction.
// Copyright (c) 2026 Jesse Vincent
// SPDX-License-Identifier: MIT
#pragma once

#include <array>
#include <cstdint>
#include <cstring>

namespace freeink {

// One reader session, owned by the A4 driver in PSRAM. The visible masks are
// shared with Gray3. Only a completed refresh can change pigment history.
struct A4DirectGray {
  static constexpr unsigned bytes = 96 * 552;
  struct Target {
    const uint8_t *base, *edge;
  };
  struct History {
    uint8_t *white, *middle, *erasing;
  };
  enum class Prediction { Empty, Queued, Loaded };
  Prediction prediction = Prediction::Empty;
  bool active = false;
  bool pending = false;
  uint8_t planes[3 * bytes];

  static uint32_t word(const uint8_t* ptr) {
    uint32_t value;
    std::memcpy(&value, ptr, sizeof(value));
    return value;
  }
  void reset() {
    active = false;
    pending = false;
    prediction = Prediction::Empty;
  }
  void start() {
    for (auto& plane : level) plane.fill(0);
    for (auto& plane : edgeAge) plane.fill(0);
    active = true;
  }
  Target predicted() const { return {planes, planes + 2 * bytes}; }
  bool matches(Target page) const {
    return prediction == Prediction::Loaded && !std::memcmp(planes, page.base, bytes) &&
           !std::memcmp(planes + 2 * bytes, page.edge, bytes);
  }

  // Four bits of ink exposure and two bits of edge age per dot.
  std::array<uint32_t, bytes / 4> level[4]{};
  // Gray alternating with paper never accumulates in the exposure
  // counter. Remember the last local edge for three paper updates.
  std::array<uint32_t, bytes / 4> edgeAge[2]{};
  uint32_t edges(unsigned i) const { return edgeAge[0][i] | edgeAge[1][i]; }

  static uint32_t nearbyPaper(Target page, unsigned i) {
    auto paper = [&](unsigned at) { return word(page.base + 4 * at) & ~word(page.edge + 4 * at); };
    // A uniform dark block adds no local contrast. Look for paper
    // in the same eight-dot group or four scanlines to either side.
    uint32_t bits = paper(i);
    bits |= bits >> 4;
    bits |= bits >> 2;
    bits |= bits >> 1;
    uint32_t near = (bits & 0x01010101u) * 255;
    if (i >= 96) near |= paper(i - 96);
    if (i + 96 < bytes / 4) near |= paper(i + 96);
    return near;
  }

  void record(Target page) {
    for (unsigned i = 0; i < bytes / 4; ++i) {
      uint32_t gray = word(page.edge + 4 * i);
      uint32_t ink = ~word(page.base + 4 * i) & ~gray;
      auto& a = level[0][i];
      auto& b = level[1][i];
      auto& c = level[2][i];
      auto& d = level[3][i];
      // Solid ink adds two, gray adds one, paper ages by one.
      // Saturate rather than wrapping on long runs of the same tone.
      uint32_t paper = ~(ink | gray);
      uint32_t down = paper & (a | b | c | d);
      if (ink | gray) {
        uint32_t near = nearbyPaper(page, i);
        ink &= near;
        gray &= near;
      }
      {
        auto& lo = edgeAge[0][i];
        auto& hi = edgeAge[1][i];
        uint32_t age = paper & (lo | hi);
        hi = ((hi ^ (age & ~lo)) & ~ink) | gray;
        lo = ((lo ^ age) & ~ink) | gray;
      }
      uint32_t up = gray & ~(a & b & c & d);
      uint32_t two = ink & ~(b & c & d);
      a |= ink & b & c & d;
      uint32_t carry = (up & a) | two, borrow = down & ~a;
      a ^= up | down;
      uint32_t high = carry & b, low = borrow & ~b;
      b ^= carry | borrow;
      d ^= (high & c) | (low & ~c);
      c ^= high | low;
    }
  }
  // The Bayer ordering spreads a fractional change in lift over each
  // 4x4 area without adding a new transition or a third refresh.
  static uint32_t dots(unsigned count, unsigned at) {
    static constexpr auto patterns = [] {
      constexpr unsigned ranks[][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
      std::array<std::array<uint32_t, 4>, 17> masks{};
      for (unsigned n = 1; n < masks.size(); ++n)
        for (unsigned y = 0; y < 4; ++y)
          for (unsigned x = 0; x < 4; ++x)
            if (ranks[y][x] < n) masks[n][y] |= 0x88888888u >> x;
      return masks;
    }();
    return patterns[count][at / 96 % 4];
  }
  // A solid gray field contains 2x2 squares. Keep the field and
  // its boundary together even when the square crosses a byte seam.
  static uint32_t grayField(const uint8_t* edges, unsigned at) {
    const uint32_t current = word(edges + at);
    auto pairs = [&](unsigned other) {
      const uint32_t shared = current & word(edges + other);
      if (!shared) return uint32_t(0);
      // Words are little-endian with MSB-first pixels in each byte.
      // Adjacent pixels spanning a byte boundary are 15 bits apart.
      uint32_t beside = ((shared << 1) & 0xfefefefeu) | ((shared >> 1) & 0x7f7f7f7fu);
      beside |= ((shared << 15) & 0x80808080u) | ((shared >> 15) & 0x01010101u);
      if (at % 96) beside |= uint32_t(edges[at - 1] & edges[other - 1] & 1) << 7;
      if (at % 96 != 92) beside |= uint32_t(edges[at + 4] & edges[other + 4] & 128) << 17;
      return shared & beside;
    };
    uint32_t field = at >= 96 ? pairs(at - 96) : 0;
    if (at + 96 < bytes) field |= pairs(at + 96);
    return field;
  }

  struct Plan {
    uint32_t high, low, white, middle, erasing;
  };
  Plan plan(Target page, History history, unsigned at, bool refining) const {
    const uint32_t edge = word(page.edge + at);
    const uint32_t white = word(page.base + at) & ~edge;
    const uint32_t middle = edge & word(history.middle + at);
    const uint32_t wasWhite = word(history.white + at);
    const uint32_t scratch = pending ? word(history.erasing + at) : 0;
    const uint32_t owed = white & wasWhite & scratch;
    if (refining) {
      // A replacement page can inherit a partially erased patch of paper.
      const uint32_t lift = edge & ~middle;
      return {(lift & scratch) | owed, (lift & ~scratch) | owed, white, edge, 0};
    }
    const uint32_t erase = white & ~wasWhite;
    const uint32_t black = ~(white | edge);
    const uint32_t field = edge ? grayField(page.edge, at) : 0;
    // An isolated edge gets a short drive only on paper. Keep a settled
    // edge unchanged. Gray over old black needs only the finishing lift.
    const uint32_t stroke = edge & ~field;
    const uint32_t settled = stroke & (wasWhite | middle);
    uint32_t brief = field & ((wasWhite & ~dots(8, at)) | (middle & ~dots(5, at)));
    if (field) brief &= ~(edges(at / 4) & ~dots(12, at));
    const uint32_t overInk = stroke & ~settled;
    if (overInk) brief |= overInk & ~level[3][at / 4] & dots(2, at);
    return {black | field | erase, (stroke & wasWhite) | erase, white, settled, erase | owed | brief};
  }

  void commit(Target page, History history, bool refining) {
    if (refining) {
      // The confirmed preview already published white. Its finishing
      // pass settles every edge and pays all outstanding paper erases.
      std::memcpy(history.middle, page.edge, bytes);
      std::memset(history.erasing, 0, bytes);
      pending = false;
      return;
    }
    uint32_t remaining = 0;
    for (unsigned at = 0; at < bytes; at += 4) {
      auto bits = plan(page, history, at, false);
      remaining |= bits.erasing | (~bits.white & ~bits.middle);
      std::memcpy(history.white + at, &bits.white, 4);
      std::memcpy(history.middle + at, &bits.middle, 4);
      std::memcpy(history.erasing + at, &bits.erasing, 4);
    }
    pending = remaining != 0;
    record(page);
  }
};
}  // namespace freeink
