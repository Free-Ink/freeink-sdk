#pragma once
#include "Han.h"

#if FREEINK_NOTO_CJK
#include "Text.h"

namespace freeink::noto::han::bold {
namespace detail {
struct Point {
  int x, y;
};
struct Edge {
  int x, y, reach;
};

inline int magnitude(int n) { return n < 0 ? -n : n; }
inline int rounded(int value, int scale) {
  return (value + (value < 0 ? -scale / 2 : scale / 2)) / scale;
}
inline Point at(const Outline& path, unsigned i) { return {path.x[i] >> 1, path.y[i]}; }
inline void shift(Outline& path, unsigned i, int x, int y) {
  path.x[i] += 2 * x;  // Keep the on-curve flag.
  path.y[i] += y;
}

// A short edge often caps a stem. Extend it by 10/32 of the normal offset.
inline int reach(int length) { return length >= 36 && length <= 72 ? 10 : 32; }
inline Edge normal(Point a, Point b) {
  const int x = a.y - b.y, y = b.x - a.x;
  const int u = magnitude(x), v = magnitude(y);
  const int length = (u > v ? u : v) + ((3 * (u < v ? u : v) + 4) >> 3);
  if (!length) return {};
  // Use six fractional bits for the outward normal.
  return {rounded(64 * x, length), rounded(64 * y, length), reach(length)};
}

inline void apply(Outline& path) {
  // Distances are in thousandths of an em. More crowded characters need less ink.
  const int reduction = 3 * (path.strokes < 22 ? path.strokes : 22) / 4;
  const int sx = 28 - reduction, sy = 23 - reduction;
  unsigned i = 0;
  for (unsigned j = 0; j < path.strokes; ++j) {
    if (path.kind[j] < 2) {
      const auto a = at(path, i), b = at(path, i + 1);
      const int w = b.x - a.x, h = b.y - a.y;
      int x = rounded(sx * reach(h), 32), y = rounded(sy * reach(w), 32);
      if (path.kind[j]) {
        // Leave at least a quarter of a rectangular counter open.
        x = -(x < w * 3 / 8 ? x : w * 3 / 8);
        y = -(y < h * 3 / 8 ? y : h * 3 / 8);
      }
      shift(path, i++, -x, -y);
      shift(path, i++, x, y);
      continue;
    }
    const unsigned end = i + path.kind[j] - 1;
    const Point first = at(path, i);
    auto here = first;
    auto a = normal(at(path, end - 1), first);
    for (; i < end; ++i) {
      const auto next = i + 1 == end ? first : at(path, i + 1);
      const auto b = normal(here, next);
      // Limit the join at an acute corner. Use original neighbors even after moving this point.
      const int dot = (a.x * b.x + a.y * b.y + 32) >> 6;
      const int scale = 32 * (64 + (dot < 0 ? 0 : dot > 64 ? 64 : dot));
      shift(path, i, rounded(sx * (a.x * a.reach + b.x * b.reach), scale),
            rounded(sy * (a.y * a.reach + b.y * b.reach), scale));
      here = next;
      a = b;
    }
  }
}
}  // namespace detail

constexpr bool supports(unsigned glyph) {
  // The kana ranges share the Han outline format. Other signs keep their regular weight.
  constexpr unsigned kanaFirst = glyphFor(0x3041), kanaLast = glyphFor(0x30FF);
  constexpr unsigned doubleHyphen = glyphFor(0x30A0), middleDot = glyphFor(0x30FB);
  constexpr unsigned smallFirst = glyphFor(0x31F0), smallLast = glyphFor(0x31FF);
  constexpr unsigned halfFirst = glyphFor(0xFF66), halfLast = glyphFor(0xFF9F);
  if (glyph >= first && glyph < firstSign) return true;
  if (glyph >= kanaFirst && glyph <= kanaLast) return glyph != doubleHyphen && glyph != middleDot;
  return (glyph >= smallFirst && glyph <= smallLast) || (glyph >= halfFirst && glyph <= halfLast);
}

template <int Rows>
int draw(unsigned glyph, HanRegion region, unsigned px, int top, int width, int height,
         inktype::BandWorkspace<Rows>& work, uint8_t* pixels, size_t capacity) {
  static_assert(inktype::BandWorkspace<Rows>::capacity >= maxCrossings, "Bold Han needs at least two rows");
  if (!supports(glyph) || !px || px > maxPixels || !pixels || width <= 0 || height <= 0 ||
      width > inktype::CONTOUR_WIDTH || height > 255) return -1;
  const size_t bytes = size_t(width * height + 3) / 4;
  const auto* source = find(glyph, region);
  unsigned hint;
  if (!source || bytes > capacity || !decode(source, scratch, hint)) return -1;
  detail::apply(scratch);
  if (raster<Rows, maxCrossings>(scratch, px, top, width, height, work, pixels, hint)) return int(bytes);
  return han::draw(source, px, top, width, height, work, pixels, capacity);
}
}  // namespace freeink::noto::han::bold
#endif
