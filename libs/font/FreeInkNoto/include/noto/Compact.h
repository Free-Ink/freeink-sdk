#pragma once

#include "CompactData.h"

namespace freeink::noto::compact {
// The prefix supplies the high bits of four coordinates. The right edge is relative to the advance.
inline inktype::Shape Bank::shape(unsigned index, unsigned advance) const {
  const unsigned word = bounds[index];
  const bool shortCode = (word >> 24) < shortBoxes;
  const unsigned bits = shortCode ? 6 : 5;
  const unsigned slot = shortCode ? word >> 24 : (word >> 20) - 15 * shortBoxes;
  const auto* p = boxCodes + slot * 3;
  const unsigned code = p[0] | p[1] << 8 | p[2] << 16;
  const unsigned mask = (1u << bits) - 1;
  const unsigned left = ((code & 31) << bits) | (word & mask);
  const unsigned bottom = (((code >> 5) & 63) << bits) | ((word >> bits) & mask);
  const unsigned top = (((code >> 11) & 63) << bits) | ((word >> (2 * bits)) & mask);
  const unsigned right = ((code >> 17) << bits) | ((word >> (3 * bits)) & mask);
  return {left | bottom << 10 | top << 21, (right + advance - 512) | (blocks[spans[index] >> 8] >> 8) << 24};
}

// Expand just the requested contours into the rasterizer's five-byte records.
static_assert(maxContours <= 24, "Compact contour references exceed the 120-byte stack budget");
using References = uint8_t[5 * maxContours];

inline unsigned expand(const Bank& bank, unsigned index, References& buffer) {
  const unsigned span = bank.spans[index];
  const unsigned block = blocks[span >> 8];
  const unsigned count = block >> 8;
  const uint8_t* src = bank.refs + ((block & 255) << 8) + (span & 255);
  uint8_t* out = buffer;
  for (unsigned i = 0; i < count; ++i) {
    const unsigned tag = *src++;
    if (tag < literalTag) {
      // Copy a repeated contour placement, with an optional horizontal shift.
      const uint8_t* origin = bank.origins + tag * 5;
      const unsigned low = origin[0] + (tag < bank.fixed ? 0 : *src++);
      *out++ = uint8_t(low);
      *out++ = uint8_t(origin[1] + (low >> 8));
      *out++ = origin[2];
      *out++ = origin[3];
      *out++ = origin[4];
    } else {
      // Literal x, y and geometry offset. The prefix can supply the entire y coordinate.
      *out++ = *src++;
      const unsigned pos = positions[tag - literalTag] | (tag < wideTag ? 0 : *src++ << 4);
      *out++ = uint8_t(pos);
      *out++ = uint8_t(pos >> 8);
      *out++ = *src++;
      *out++ = *src++;
    }
  }
  return count;
}
}  // namespace freeink::noto::compact
