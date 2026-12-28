#pragma once

#include <optional>

#include "Config.h"
#include "MenuData.h"

namespace freeink::noto::menu {

// The zero slot leaves the pair to the ordinary kerning tables.
constexpr unsigned slot(uint32_t cp) {
  constexpr unsigned first = 0x25A - 0x30, second = 0x1EFA - 0x1E00;
  static_assert(sizeof(slots) == first + second + 7);
  if (cp - 0x30 < first) return slots[cp - 0x30];
  if (cp - 0x1E00 < second) return slots[first + cp - 0x1E00];
  if (cp - 0xFB00 < 7) return slots[first + second + cp - 0xFB00];
  return 0;
}

// A class for each edge. Each nibble selects a distance in 1/64 em.
// Return the adjustment in sixteenths of a pixel, including an explicit zero.
inline std::optional<int8_t> kerning(bool serif, unsigned pixels, uint32_t left, uint32_t right) {
  if (pixels != 17 && pixels != 21 && pixels != 25) return std::nullopt;
  const unsigned a = slot(left), b = slot(right);
  if (!a || !b) return std::nullopt;
  const auto* classes = hasSerif && serif ? serifClasses : sansClasses;
  const auto* pairs = hasSerif && serif ? serifPairs : sansPairs;
  const unsigned at = (classes[a - 1] & ~31u) | (classes[b - 1] & 31u);
  const int units64 = units[(pairs[at / 2] >> (4 * (at % 2))) & 15];
  const int value = units64 * int(pixels);
  return int8_t((value + (value < 0 ? -2 : 2)) / 4);
}

}  // namespace freeink::noto::menu
