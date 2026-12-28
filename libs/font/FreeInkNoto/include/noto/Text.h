#pragma once

// Text to glyphs: the glyph of every character, ligatures, and kerning for Latin, Greek and Cyrillic.
//
// The tables are constants. A caller can copy them into its own structures when it is compiled, and only
// the copies take flash. Text in scripts that need shaping uses LayoutData.h and MarkRules.h as well.

#include <array>
#include <cstddef>

#include "TextData.h"

namespace freeink {
namespace noto {

// The glyph number of a character, or -1.
constexpr int glyphFor(const uint32_t codepoint) {
  size_t low = 0, high = sizeof(characters) / sizeof(characters[0]);
  while (low < high) {
    const size_t middle = (low + high) / 2;
    if (codepoint > characters[middle].last) {
      low = middle + 1;
    } else if (codepoint < characters[middle].first) {
      high = middle;
    } else {
      return characters[middle].index + codepoint - characters[middle].first;
    }
  }
  return -1;
}

namespace kerning {

constexpr size_t unitCount = sizeof(units) / sizeof(units[0]);

// Every kerning value in sixteenths of a pixel, for a face of pixels / parts pixels per em. Face::values are
// indices into it. For a point size on a 150 dpi screen, pass points * 150 and 72.
constexpr std::array<int8_t, unitCount> scale(const int pixels, const int parts = 1) {
  std::array<int8_t, unitCount> result{};
  for (size_t i = 0; i < unitCount; ++i) {
    const int value = 16 * (units[i] < 0 ? -units[i] : units[i]) * pixels, whole = 1000 * parts;
    int rounded = value / whole;
    const int rest = 2 * (value % whole);
    if (rest > whole || (rest == whole && rounded % 2)) ++rounded;  // Halves go to the even number
    if (units[i] < 0) rounded = -rounded;
    result[i] = rounded > 127 ? 127 : rounded < -128 ? -128 : rounded;
  }
  return result;
}

}  // namespace kerning
}  // namespace noto
}  // namespace freeink
