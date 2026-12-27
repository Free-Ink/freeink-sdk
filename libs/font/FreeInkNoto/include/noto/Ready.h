#pragma once
#include "ReadyData.h"

// Ready-drawn pixels for the commonest letters and sizes. They skip the outline raster.

namespace freeink {
namespace noto {
namespace ready {

// Only the font compiler produces these streams. Every copy stays in one glyph.
inline const uint8_t* unpack(const uint8_t* src, unsigned size, uint8_t* dst) {
  uint8_t* out = dst;
  while (out < dst + size) {
    const unsigned token = *src++;
    if (token < 254) {
      const uint32_t word = hotWords[token];
      *out++ = uint8_t(word);
      if (token >= hotEnd1) *out++ = uint8_t(word >> 8);
      if (token >= hotEnd2) *out++ = uint8_t(word >> 16);
      if (token >= hotEnd3) *out++ = uint8_t(word >> 24);
    } else if (token == 254) {
      const unsigned copy = *src++;
      const unsigned distance = (copy & 15) + 1;
      unsigned remaining = (copy >> 4) + 3;
      const auto* from = out - distance;
      do {
        *out++ = *from++;
      } while (--remaining);
    } else {
      *out++ = *src++;
    }
  }
  return dst;
}

// The 14 pt sets store plain pixels, the others compressed ones.
inline const uint8_t* draw(const Set& set, unsigned glyph, unsigned size, uint8_t* scratch) {
  const uint8_t* src = set.pixels + set.entries[glyph - set.first].offset;
  return &set == &set7 || &set == &other7 ? src : unpack(src, size, scratch);
}

// Other frequent letters at 14 pt. Null when the glyph is not one of them.
inline const uint8_t* drawFrequent(const Set* set, unsigned glyph, unsigned size, uint8_t* scratch) {
  if ((set != &set7 && set != &other7) || glyph < frequentIds[0]) return nullptr;
  constexpr unsigned count = sizeof(frequentIds) / sizeof(frequentIds[0]);
  unsigned lo = 0, hi = count;
  while (lo < hi) {
    const unsigned mid = (lo + hi) / 2;
    if (frequentIds[mid] == glyph) {
      const unsigned at = frequentOffsets[mid + (set == &other7 ? count : 0)];
      return unpack(frequentData + at, size, scratch);
    }
    if (frequentIds[mid] < glyph)
      lo = mid + 1;
    else
      hi = mid;
  }
  return nullptr;
}
}  // namespace ready
}  // namespace noto
}  // namespace freeink
