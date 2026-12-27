#pragma once
#include "Config.h"
#include "FreeInkType.h"
#if FREEINK_NOTO_CJK
#include "HangulData.h"
#endif

// All 11,172 Hangul syllables, composed from letters. Each letter keeps an average drawing and
// weighted changes to it, so the 588 forms of a leading consonant share their storage.

namespace freeink {
namespace noto {
namespace hangul {
constexpr unsigned first = 25627;
constexpr unsigned limit = first + 11172;

#if FREEINK_NOTO_CJK
inline unsigned bits(const uint8_t* data, uint32_t at, unsigned width) {
  const uint8_t* p = data + at / 8;
  const uint32_t word = p[0] | p[1] << 8 | uint32_t(p[2]) << 16;
  return word >> (at % 8) & ((1u << width) - 1);
}

// Contours of one syllable in the format of inktype::render.
struct Outline {
  uint8_t refs[maxContours * 5];
  uint8_t geometry[room];
  unsigned contours = 0, bytes = 0;

  void number(unsigned value) {
    if (value >= 128) {
      geometry[bytes++] = (value & 127) | 128;
      value >>= 7;
    }
    geometry[bytes++] = value;
  }

  void place(uint64_t value) {
    for (unsigned i = 0; i < 5; ++i) refs[contours * 5 + i] = value >> (8 * i);
    ++contours;
  }

  void start(int x, int y, unsigned count) {
    place(uint32_t(x + 2048) | uint32_t(y + 2048) << 12 | uint64_t(bytes) << 24);
    number(count * 2);
  }

  void edge(int x, int y, bool on) {
    number((x < 0 ? -x * 2 - 1 : x * 2) * 2 + on);
    number(y < 0 ? -y * 2 - 1 : y * 2);
  }

  // Each letter keeps an average drawing and weighted changes to it.
  void add(unsigned letter, unsigned rank) {
    const Letter& entry = letters[letter];
    unsigned pick = bits(picks, entry.choices + rank * entry.bits, entry.bits);
    const Family* family = families + entry.family;
    while (pick >= family->drawings) pick -= family++->drawings;
    const unsigned changes = family->rank;
    int32_t factor[32];
    uint32_t basis[32];
    uint8_t width[32];
    uint32_t spot = family->numbers;
    unsigned total = 0;
    for (unsigned k = 0; k < changes; ++k, spot += 20) {
      factor[k] = bits(numbers, spot, 16);
      width[k] = bits(numbers, spot + 16, 4);
      total += width[k];
    }
    for (unsigned k = 0; k < changes; ++k) {
      basis[k] = spot;
      spot += width[k] * family->values;
    }
    spot += pick * total;
    for (unsigned k = 0; k < changes; ++k) {
      factor[k] *= int(bits(numbers, spot, width[k])) - (1 << (width[k] - 1));
      spot += width[k];
    }
    unsigned column = 0;
    auto next = [&]() {
      int32_t change = 32768;
      for (unsigned k = 0; k < changes; ++k) {
        change += factor[k] * (int(bits(numbers, basis[k], width[k])) - (1 << (width[k] - 1)));
        basis[k] += width[k];
      }
      const int value = int(bits(middles, (family->middle + column) * 10u, 10)) - 100 + (change >> 16);
      ++column;
      return value;
    };
    unsigned at = family->points;
    for (unsigned c = 0; c < family->contours; ++c) {
      const unsigned count = bits(points, at, 5);
      at += 5;
      if (!count) {
        const int l = next(), t = next(), r = next(), b = next();
        const bool wide = r - l > t - b;
        const unsigned thin = wide ? t - b : r - l, length = wide ? r - l : t - b;
        if (thin < 128) {
          place(uint32_t(l) | uint32_t(t + 128) << 10 | uint64_t(length) << 20 | uint64_t(wide) << 30 |
                uint64_t(thin) << 32 | uint64_t(1) << 39);
          continue;
        }
        start(l, t, 4);
        edge(r - l, 0, true);
        edge(0, b - t, true);
        edge(l - r, 0, true);
        continue;
      }
      int x = next(), y = next();
      start(x, y, count);
      ++at;
      for (unsigned i = 1; i < count; ++i) {
        const int u = next(), v = next();
        edge(u - x, v - y, bits(points, at++, 1));
        x = u;
        y = v;
      }
    }
  }
};

inline void compose(unsigned rank, Outline& outline) {
  const unsigned lead = rank / 588, vowel = rank / 28 % 21, tail = rank % 28;
  outline.add(lead, rank % 588);
  outline.add(19 + vowel, lead * 28 + tail);
  if (tail) outline.add(39 + tail, rank / 28);
}

inline Outline scratch;  // Too large for a small render stack. Not reentrant.

template<int Rows>
int draw(unsigned index, unsigned px, inktype::BandWorkspace<Rows>& work, uint8_t* out, size_t bytes) {
  if (index < first || index >= limit || !px || px > 255) return -1;
  scratch.contours = scratch.bytes = 0;
  compose(index - first, scratch);
  const unsigned width = (920 * px + 999) / 1000;
  const unsigned top = (940 * px + 999) / 1000;
  const unsigned height = top + (px + 3) / 4;
  return inktype::render(&work, scratch.refs, scratch.contours, scratch.geometry, scratch.bytes, 1000, px, 0, top,
                         width, height, out, bytes, false, 0, true);
}
#endif
}  // namespace hangul
}  // namespace noto
}  // namespace freeink
