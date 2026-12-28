#pragma once
#include <string.h>

#include <string_view>

#include "Config.h"
#include "FreeInkType.h"
#if FREEINK_NOTO_CJK
#include "HanData.h"
#endif

// Han and kana. A drawing is a list of stretched parts from one shared stroke library.
// Characters whose shape depends on the region have one drawing for each.

namespace freeink {
namespace noto {

enum class HanRegion : uint8_t { Simplified, Traditional, Japanese };

namespace han {
constexpr unsigned first = 4096;
constexpr unsigned count = 21531;
constexpr unsigned maxPixels = 47;
constexpr unsigned maxBytes = 900;

constexpr bool same(std::string_view tag, std::string_view lower) {
  if (tag.size() != lower.size()) return false;
  for (size_t i = 0; i < tag.size(); ++i) {
    char c = tag[i];
    if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    if (c != lower[i]) return false;
  }
  return true;
}

// Region whose shapes suit a BCP 47 language tag. Korean has no drawings of its own: its forms are
// mostly those of Japanese print. Other languages use the simplified shapes.
constexpr HanRegion region(std::string_view language) {
  auto part = [&]() {
    const auto n = language.find_first_of("-_");
    const auto token = language.substr(0, n);
    language.remove_prefix(n == language.npos ? language.size() : n + 1);
    return token;
  };
  const auto lang = part();
  if (same(lang, "ja") || same(lang, "ko")) return HanRegion::Japanese;
  if (!same(lang, "zh") && !same(lang, "cmn") && !same(lang, "yue")) return HanRegion::Simplified;
  while (!language.empty()) {
    const auto token = part();
    if (token.size() < 2) break;
    if (same(token, "hant") || same(token, "tw") || same(token, "hk") || same(token, "mo"))
      return HanRegion::Traditional;
    if (same(token, "hans") || same(token, "cn") || same(token, "sg")) return HanRegion::Simplified;
  }
  return same(lang, "yue") ? HanRegion::Traditional : HanRegion::Simplified;
}

#if FREEINK_NOTO_CJK
// Compressed drawing of a glyph. A book may quote characters its own region never uses, so any
// other region's drawing is returned when the wanted one does not exist.
inline const uint8_t* find(unsigned glyph, HanRegion region) {
  if (glyph < first || glyph >= first + count) return nullptr;
  const unsigned key = glyph - first;
  constexpr unsigned size = sizeof(keys) / sizeof(keys[0]);
  unsigned lo = 0, hi = size;
  while (lo < hi) {
    const unsigned mid = (lo + hi) / 2;
    if (keys[mid] < key)
      lo = mid + 1;
    else
      hi = mid;
  }
  const uint8_t* other = nullptr;
  // The high three bits select the regions sharing this exact drawing.
  for (; lo < size && keys[lo] == key; ++lo) {
    const auto* pos = pointer + 3 * lo;
    const auto* drawing = payload + pos[0] + 256 * pos[1] + 65536 * (pos[2] & 31);
    if (pos[2] & (32u << unsigned(region))) return drawing;
    if (!other) other = drawing;
  }
  return other;
}

enum Field { Item, Part, MoveX, MoveY, GrowX, GrowY, Fix, Stroke, StepX, StepY, BarLength, BarWidth, PointField };
constexpr int GRID = 4;

struct Bits {
  const uint8_t* pos;
  const uint8_t* end;
  uint32_t word = 0;
  int left = 0;

  void fill() {
    while (left <= 24) {
      if (pos < end) word |= uint32_t(*pos++) << (24 - left);
      left += 8;
    }
  }
  unsigned raw(unsigned n) {
    if (!n) return 0;
    if (left < int(n)) fill();
    const unsigned value = word >> (32 - n);
    word <<= n;
    left -= n;
    return value;
  }
  // Codes have at most 14 bits. One load finishes codes of up to six.
  unsigned symbol(unsigned field) {
    if (left < 14) fill();
    const unsigned quick = prefix[field * 64 + (word >> 26)];
    unsigned n = quick & 15, value = quick >> 4;
    if (!n) {
      const unsigned code = word >> 18;
      const uint16_t* stop = limits + 8 * field;
      for (n = 7; n < 14 && code >= stop[n - 7]; ++n) {}
      const unsigned at = uint16_t(offsets[8 * field + n - 7] + (code >> (14 - n)));
      value = at < symbolCount ? symbols[at] : 0;
    }
    word <<= n;
    left -= n;
    return value;
  }
  int number(unsigned field) {
    const unsigned s = symbol(field), k = s >> 1;
    if (!k) return 0;
    const int value = int((1u << (k - 1)) | raw(k - 1));
    return s & 1 ? -value : value;
  }
};

// Bars and gaps keep two corners. Curves keep every point, with the on-curve flag in the low bit of x.
struct Outline {
  unsigned points, strokes;
  int16_t x[maxPoints], y[maxPoints];
  int16_t low[maxStrokes], high[maxStrokes];
  uint8_t kind[maxStrokes];  // 0 is a bar, 1 a gap, otherwise one more than the points.
};

inline bool readStroke(Bits& bits, Outline& out, unsigned kind, int x, int y) {
  const unsigned count = kind < 2 ? 2 : kind - 1;
  if (out.strokes == maxStrokes || out.points + count > maxPoints || kind == 2) return false;
  out.kind[out.strokes++] = kind;
  int16_t* px = out.x + out.points;
  int16_t* py = out.y + out.points;
  out.points += count;
  *px++ = x * 2 + 1;
  *py++ = y;
  if (kind < 2) {
    const bool wide = bits.raw(1);
    const int length = bits.number(BarLength) * GRID, width = bits.symbol(BarWidth) * GRID;
    *px = (x + (wide ? length : width)) * 2 + 1;
    *py = y + (wide ? width : length);
    return true;
  }
  unsigned near = 0;
  for (unsigned i = 1; i < count; ++i) {
    const unsigned s = bits.symbol(PointField + near), p = s & 15, q = (s >> 4) & 15, on = (s >> 8) & 1;
    int u = p ? int((1u << (p - 1)) | bits.raw(p - 1)) * GRID : 0;
    int v = q ? int((1u << (q - 1)) | bits.raw(q - 1)) * GRID : 0;
    x += s & 512 ? -u : u;
    y += s & 1024 ? -v : v;
    *px++ = x * 2 + on;
    *py++ = y;
    near = 1 + on * 9 + (p > 3 ? 2 : p / 2) * 3 + (q > 3 ? 2 : q / 2);
  }
  return true;
}

// Stretch one axis of a run to its box. The shift skips the flag kept below x.
inline bool stretch(int16_t* p, unsigned count, unsigned shift, int start, int grow) {
  int low = p[0], high = p[0];
  for (unsigned i = 1; i < count; ++i) {
    if (p[i] < low) low = p[i];
    if (p[i] > high) high = p[i];
  }
  low >>= shift;
  high >>= shift;
  const int width = high > low ? high - low : 1, size = high - low + grow;
  if (size < 0 || size > 4000 || width > 4000) return false;
  const int flag = (1 << shift) - 1;
  if (!grow) {
    const int move = (start - low) * (1 << shift);
    for (unsigned i = 0; i < count; ++i) p[i] += move;
    return true;
  }
  const int scale = ((size << 16) + width / 2) / width;
  for (unsigned i = 0; i < count; ++i)
    p[i] = (start + ((((p[i] >> shift) - low) * scale + 32768) >> 16)) * (1 << shift) | (p[i] & flag);
  return true;
}

inline bool decode(const uint8_t* source, Outline& out, unsigned& hint) {
  Bits bits{source, payload + sizeof(payload)};
  hint = 8 + 2 * bits.raw(3);
  out.points = out.strokes = 0;
  int x = 0, y = 0;
  while (const unsigned item = bits.symbol(Item)) {
    if (item > 2) {
      x += bits.number(MoveX) * GRID;
      y += bits.number(MoveY) * GRID;
      if (!readStroke(bits, out, item < 5 ? item - 3 : item - 4, x, y)) return false;
      continue;
    }
    const unsigned k = bits.symbol(Part);
    if (!k || k > 13) return false;
    const unsigned index = ((1u << (k - 1)) | bits.raw(k - 1)) - 1;
    if (index >= partCount) return false;
    x += bits.number(MoveX) * GRID;
    y += bits.number(MoveY) * GRID;
    const int gx = bits.number(GrowX) * GRID, gy = bits.number(GrowY) * GRID;
    const uint8_t* at = part + 3 * index;
    const unsigned where = at[0] + 256 * at[1] + 65536 * (at[2] & 31), run = 1 + (at[2] >> 5);
    const unsigned first = out.points, stroke = out.strokes;
    Bits shape{library + where / 8, library + sizeof(library)};
    shape.raw(where % 8);
    int sx = 0, sy = 0;
    for (unsigned i = 0; i < run; ++i) {
      const unsigned kind = shape.symbol(Stroke);
      if (i) {
        sx += shape.number(StepX) * GRID;
        sy += shape.number(StepY) * GRID;
      }
      if (!readStroke(shape, out, kind, sx, sy)) return false;
    }
    const unsigned count = out.points - first;
    if (!stretch(out.x + first, count, 1, x, gx) || !stretch(out.y + first, count, 0, y, gy)) return false;
    if (item == 2) {
      unsigned p = first;
      for (unsigned i = stroke; i < out.strokes; ++i) {
        const unsigned n = out.kind[i] < 2 ? 2 : out.kind[i] - 1;
        if (run == 1 || bits.raw(1)) {
          for (unsigned j = p; j < p + n; ++j) {
            const unsigned s = bits.symbol(Fix);
            out.x[j] += (int(s >> 4) - 7) * 4 * tolerance;
            out.y[j] += (int(s & 15) - 7) * 2 * tolerance;
          }
        }
        p += n;
      }
    }
  }
  return true;
}

// Same scan conversion as inktype::render. Points are projected once instead of once for each band.
template<int Rows>
bool raster(Outline& out, unsigned px, int top, int width, int height, inktype::BandWorkspace<Rows>& work, uint8_t* pixels, unsigned hint) {
  using namespace inktype;
  if (px > 200 || width < 0 || width > CONTOUR_WIDTH || height < 1 || height > 255) return false;
  ScanRaster<false, false> scan{work.hits, work.count, work.ink, Rows, int((int64_t(px) * UNIT * 65536 + 500) / 1000), width, height, 0,
                                {0, top * UNIT}, px <= 13 && width <= 6 && height <= 6, MAX_HITS, false, false};
  constexpr int slots = BandWorkspace<Rows>::capacity;
  if constexpr (Rows > 1) {  // The small workspace holds one row at the full stride
    const int wanted = slots / height;
    scan.stride = wanted > MAX_HITS ? MAX_HITS : wanted < int(hint) ? int(hint) : wanted;
  }
  unsigned p = 0;
  for (unsigned i = 0; i < out.strokes; ++i) {
    const unsigned stop = p + (out.kind[i] < 2 ? 2 : out.kind[i] - 1);
    int low = INT16_MAX, high = 0;
    for (; p < stop; ++p) {
      const int on = out.x[p] & 1;
      // Boxes fit the original outlines. Points may land a few units outside, so bring them back in.
      Point q = scan.project(out.x[p] >> 1, out.y[p]);
      q.x = q.x < 0 ? 0 : q.x > width * UNIT ? width * UNIT : q.x;
      q.y = q.y < 0 ? 0 : q.y > height * UNIT ? height * UNIT : q.y;
      if (q.y < low) low = q.y;
      if (q.y > high) high = q.y;
      out.x[p] = q.x;
      out.y[p] = on ? q.y : ~q.y;  // Projected points are never negative, so the sign can hold the flag.
    }
    out.low[i] = low;
    out.high[i] = high;
  }
  memset(pixels, 0, (width * height + 3) / 4);
  while (scan.band < height) {
    scan.rows = slots / scan.stride;
    if (scan.rows > height - scan.band) scan.rows = height - scan.band;
    memset(scan.count, 0, scan.rows * SAMPLES);
    const int begin = scan.band * UNIT, end = (scan.band + scan.rows) * UNIT;
    bool ok = true;
    p = 0;
    for (unsigned i = 0; ok && i < out.strokes; ++i) {
      const unsigned first = p, n = out.kind[i] < 2 ? 2 : out.kind[i] - 1;
      p += n;
      if (out.high[i] < begin || out.low[i] >= end) continue;
      if (out.kind[i] < 2) {
        // The first corner is the lower left in font units, so it has the larger y here.
        Point a{out.x[first], out.y[first]}, b{out.x[first + 1], out.y[first + 1]};
        if (out.kind[i]) {
          const int t = a.x;
          a.x = b.x;
          b.x = t;
        }
        ok = scan.line({a.x, a.y}, {a.x, b.y}) && scan.line({b.x, b.y}, {b.x, a.y});
        continue;
      }
      const Point start{out.x[first], out.y[first]};
      Point current = start, control = start;
      bool pending = false;
      for (unsigned j = first + 1; ok && j < p; ++j) {
        const int y = out.y[j];
        const Point q{out.x[j], y < 0 ? ~y : y};
        if (y >= 0) {
          ok = pending ? scan.curve(current, control, q) : scan.line(current, q);
          current = q;
          pending = false;
        } else {
          if (pending) {
            const Point m = middle(control, q);
            ok = scan.curve(current, control, m);
            current = m;
          }
          control = q;
          pending = true;
        }
      }
      ok = ok && (pending ? scan.curve(current, control, start) : scan.line(current, start));
    }
    if (!ok) {
      if (!scan.overflow || scan.stride == MAX_HITS) return false;
      scan.overflow = false;
      scan.stride = MAX_HITS;
      continue;
    }
    if (!(width <= CONTOUR_WIDTH - 2 ? scan.template emit<true>(pixels) : scan.emit(pixels))) return false;
    scan.band += scan.rows;
  }
  return true;
}

inline Outline scratch;  // About 1.6 KB, too large for a small render stack.

template<int Rows>
int draw(const uint8_t* source, unsigned px, int top, int width, int height, inktype::BandWorkspace<Rows>& work,
         uint8_t* pixels, size_t capacity) {
  const size_t bytes = size_t(width * height + 3) / 4;
  unsigned hint;
  if (bytes > capacity || !decode(source, scratch, hint)) return -1;
  return raster(scratch, px, top, width, height, work, pixels, hint) ? int(bytes) : -1;
}
#else
inline const uint8_t* find(unsigned, HanRegion) { return nullptr; }
#endif
}  // namespace han
}  // namespace noto
}  // namespace freeink
