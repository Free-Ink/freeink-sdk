#pragma once

#include <FreeInkType.h>

// Six bytes per glyph and one to five bytes per contour reference.
// Only built-in data from tools/compact.py uses these codes.
namespace freeink::noto::compact {
struct Bank {
  const uint32_t* bounds;
  const uint16_t* spans;
  const uint8_t* refs;
  const uint8_t* origins;
  const uint8_t* geometry;
  const Bank* fallback;  // The corresponding Sans style for a partial Serif bank
  uint16_t length;
  uint8_t style;
  uint8_t fixed;

  inktype::Shape shape(unsigned index, unsigned advance) const;
};
}  // namespace freeink::noto::compact
