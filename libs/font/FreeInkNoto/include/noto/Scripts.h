#pragma once
#include "FreeInkType.h"
#include "ScriptData.h"

// Glyphs of the Indic scripts and, from scripts::worldFirst, of other scripts that need no shaping.

namespace freeink {
namespace noto {
namespace scripts {
constexpr unsigned end = tableFirst + sizeof(metricKeys) / sizeof(metricKeys[0]);

// ceil(2^38 / 1000). For uint32_t the excess is less than 1/1000.
inline unsigned thousandth(unsigned n) {
  constexpr uint64_t reciprocal = (uint64_t(1) << 38) / 1000 + 1;
  return unsigned((n * reciprocal) >> 38);
}

// A bias of a whole em keeps even -3583 at 255 px nonnegative.
inline int floorPixels(int units, unsigned px) { return int(thousandth(1024000 + units * int(px))) - 1024; }

// Five palettes for each 128 glyphs. The key holds four advance bits and an index into every palette.
template<typename Glyph>
inline void metrics(unsigned px, unsigned index, Glyph& g) {
  const unsigned i = index - tableFirst;
  const auto* base = metricBases + 5 * (i >> 7);
  const unsigned key = metricKeys[i];
  const int width = advanceBytes[i] | ((key & 15) << 8);
  const int left = metricValues[base[0] + ((key >> 4) & 127)];
  const int bottom = metricValues[base[1] + ((key >> 11) & 63)];
  const int right = metricValues[base[2] + ((key >> 17) & 127)] + width;
  const int top = metricValues[base[3] + ((key >> 24) & 63)];
  const int l = floorPixels(left - 1408, px);
  const int b = floorPixels(bottom - 768, px);
  const int r = -floorPixels(512 - right, px);
  const int t = -floorPixels(512 - top, px);
  const unsigned area = unsigned(r - l) * unsigned(t - b);
  g = {uint8_t(r - l), uint8_t(t - b), uint16_t(thousandth(width * px * 16 + 500)), int16_t(l), int16_t(t),
       uint16_t((area + 3) >> 2), index};
}

template<int Rows, typename Glyph>
int draw(const Glyph& g, unsigned index, unsigned px, inktype::BandWorkspace<Rows>& work, uint8_t* out,
         size_t capacity) {
  auto paint = [&](const uint8_t* refs, unsigned contours, const uint8_t* geometry, size_t length) {
    return inktype::render<Rows, false, false, true>(&work, refs, contours, geometry, length, 1000, px, g.left, g.top,
                                                     g.width, g.height, out, capacity, true);
  };
  int at = world::lookup(index);
  if (at >= 0) {
    const unsigned bank = world::bank(at);
    return paint(world::refs + world::start(at), world::count(at), world::geometry + bank,
                 sizeof(world::geometry) - bank);
  }
#if FREEINK_NOTO_INDIC
  at = local::lookup(index);
  if (at < 0) return -1;
  const unsigned place = span(index), bank = local::bank(at);
  return paint(local::refs + 5 * (place & 16383), place >> 14, local::geometry + bank, sizeof(local::geometry) - bank);
#else
  return -1;
#endif
}
}  // namespace scripts
}  // namespace noto
}  // namespace freeink
