#pragma once

// FreeInk SDK: automatic hinting for small text (FreeInkType).
//
// Moves the stems and the flat edges of a letter onto whole pixels before it is
// drawn, so strokes come out even and sharp. It works at any size and needs no
// hints in the font. The result always fits the unhinted pixel box, so measuring
// text does not depend on it.
//
// The glyph is unpacked once into Outline (about 0.9 KB). It can be made heavier
// first, for menu text.

#include "FreeInkType.h"

namespace freeink {
namespace inktype {

// Heights and usual stem widths of a face, in 1/1000 em. A zone is a flat edge and
// the overshoot of round letters at the same height.
struct HintStyle {
  struct Zone {
    int16_t flat, round;
  };
  Zone zones[5];  // Baseline first, x-height second
  uint8_t stemX, stemY;
};

struct HintOptions {
  const HintStyle* style = nullptr;  // None: weight and shades only, no hinting
  uint8_t boldX = 0, boldY = 0;  // Added to every stroke, in 1/1000 em
  bool mono = false;             // Pixels are black or white, with whole-pixel strokes
};

struct Outline {
  static constexpr unsigned MAX_POINTS = 176, MAX_CONTOURS = 24;
  int16_t x[MAX_POINTS], y[MAX_POINTS];
  uint8_t on[MAX_POINTS / 8];
  uint8_t ends[MAX_CONTOURS];  // One past the last point of each contour
  unsigned points, contours;

  bool isOn(unsigned i) const { return on[i / 8] >> (i & 7) & 1; }
  bool add(int px, int py, bool isOnCurve) {
    if (points == MAX_POINTS) return false;
    x[points] = int16_t(px);
    y[points] = int16_t(py);
    const uint8_t bit = uint8_t(1u << (points & 7));
    on[points / 8] = uint8_t(isOnCurve ? on[points / 8] | bit : on[points / 8] & ~bit);
    ++points;
    return true;
  }

  // False when the glyph is damaged or has too many points.
  bool load(const uint8_t* refs, unsigned count, const uint8_t* data, size_t length) {
    points = contours = 0;
    if (count > MAX_CONTOURS) return false;
    for (; count; --count, refs += 5) {
      int px = int(refs[0] + 256 * (refs[1] & 15)) - 2048, py = int((refs[1] >> 4) + 16 * refs[2]) - 2048;
      const size_t offset = refs[3] + 256u * refs[4];
      if (offset >= length) return false;
      PhraseCursor cursor{Cursor{data + offset, data + length, true, false}, data};
      const int header = cursor.read();
      if (header < 2 || !add(px, py, !(header & 1))) return false;
      int lastX = 0, lastY = 0;
      bool swapped = false;
      for (int i = 1; i < (header >> 1); ++i) {
        int dx, dy;
        bool curve;
        if (!cursor.delta(dx, dy, curve)) return false;
        if (lastX < 0) dx = -dx;
        if (lastY < 0) dy = -dy;
        if (swapped) {
          const int t = dx;
          dx = dy;
          dy = t;
        }
        swapped = (dy < 0 ? -dy : dy) > (dx < 0 ? -dx : dx);
        lastX = swapped ? dy : dx;
        lastY = swapped ? dx : dy;
        px += dx;
        py += dy;
        if (px < -4096 || px > 4096 || py < -4096 || py > 4096 || !add(px, py, curve)) return false;
      }
      ends[contours++] = uint8_t(points);
    }
    return true;
  }
};

class Hinter {
 public:
  // Changes the points to 1/128 pixel from the top left corner of the box, y down.
  static void fit(Outline& o, const HintOptions& options, int em, int ppem, int left, int top, int width, int height) {
    if (options.boldX || options.boldY) embolden(o, options.boldX * em / 1000, options.boldY * em / 1000);
    Hinter h{options, em, ppem};
    Map map;
    if (options.style) h.vertical(o, map, (top - height) * UNIT, top * UNIT);
    h.apply(o, o.y, map);
    // The other axis still needs the original heights only for overlaps, which survive the change.
    map.count = 0;
    if (options.style) h.horizontal(o, map, left * UNIT, (left + width) * UNIT);
    h.apply(o, o.x, map);
    for (unsigned i = 0; i < o.points; ++i) {
      o.x[i] = int16_t(clamp(o.x[i] - left * UNIT, 0, width * UNIT));
      o.y[i] = int16_t(clamp(top * UNIT - o.y[i], 0, height * UNIT));
    }
  }

 private:
  static constexpr unsigned MAX_EDGES = 28, MAX_STEMS = 12, MAX_PAIRS = 32;
  struct Edge {
    int16_t at, low, high;
    int8_t side;  // 1 where ink starts, -1 where it ends, in rising coordinates
  };
  struct Stem {
    int16_t from, to;  // Font units
    int32_t a, b;      // 1/128 pixel
  };
  struct Map {
    Stem stems[MAX_STEMS * 2];
    unsigned count = 0;
  };

  const HintOptions& options;
  int em, factor;  // Font units to 1/128 pixel, 16.16
  Edge edges[MAX_EDGES];
  unsigned edgeCount = 0;

  Hinter(const HintOptions& hintOptions, int unitsPerEm, int pixels)
      : options(hintOptions), em(unitsPerEm), factor((pixels * UNIT * 65536 + unitsPerEm / 2) / unitsPerEm) {}

  static int clamp(int v, int low, int high) { return v < low ? low : v > high ? high : v; }
  static int magnitude(int v) { return v < 0 ? -v : v; }
  static int roundPixel(int v) { return (v + UNIT / 2) & ~(UNIT - 1); }
  int scale(int units) const { return int((int64_t(units) * factor + 32768) >> 16); }

  static unsigned root(unsigned v) {
    unsigned r = 0;
    for (unsigned bit = 1u << 12; bit; bit >>= 1) {
      if ((r + bit) * (r + bit) <= v) r += bit;
    }
    return r;
  }

  // Moves every side outwards by half the strength. Ink is on the right of each contour.
  static void embolden(Outline& o, int strengthX, int strengthY) {
    unsigned first = 0;
    for (unsigned c = 0; c < o.contours; first = o.ends[c++]) {
      const unsigned end = o.ends[c];
      if (end - first < 3) continue;
      const int startX = o.x[first], startY = o.y[first];
      int px = o.x[end - 1], py = o.y[end - 1];
      for (unsigned i = first; i < end; ++i) {
        const int x = o.x[i], y = o.y[i];
        const int nx = i + 1 < end ? o.x[i + 1] : startX, ny = i + 1 < end ? o.y[i + 1] : startY;
        int ax = x - px, ay = y - py, bx = nx - x, by = ny - y;
        px = x;
        py = y;
        const int la = int(root(unsigned(ax * ax + ay * ay))), lb = int(root(unsigned(bx * bx + by * by)));
        if (!la && !lb) continue;
        ax = la ? ax * 256 / la : bx * 256 / lb;
        ay = la ? ay * 256 / la : by * 256 / lb;
        bx = lb ? bx * 256 / lb : ax;
        by = lb ? by * 256 / lb : ay;
        // Offset along the bisector. Sharp corners move no further than 1.6 times the strength.
        const int dot = (ax * bx + ay * by) / 256;
        const int d = 256 + dot < 160 ? 160 : 256 + dot;
        o.x[i] = int16_t(x - (ay + by) * strengthX / (2 * d));
        o.y[i] = int16_t(y + (ax + bx) * strengthY / (2 * d));
      }
    }
  }

  // Straight runs along one axis. The two control points around the top of a curve count too.
  void findEdges(const Outline& o, const int16_t* at, const int16_t* along, int shortest, int direction) {
    edgeCount = 0;
    unsigned first = 0;
    for (unsigned c = 0; c < o.contours; first = o.ends[c++]) {
      for (unsigned i = first; i < o.ends[c]; ++i) {
        const unsigned next = i + 1 < o.ends[c] ? i + 1 : first;
        const int run = along[next] - along[i], length = magnitude(run), drift = magnitude(at[next] - at[i]);
        if (length < shortest || drift * 16 > (length > 32 ? length : 32)) continue;
        const Edge e{int16_t((at[i] + at[next]) / 2), run > 0 ? along[i] : along[next], run > 0 ? along[next] : along[i],
                     int8_t(run > 0 ? direction : -direction)};
        unsigned k = 0;
        for (; k < edgeCount; ++k) {
          auto& old = edges[k];
          if (old.side != e.side || magnitude(old.at - e.at) > 6 * em / 1000 || e.low > old.high + 30 ||
              old.low > e.high + 30)
            continue;
          if (e.low < old.low) old.low = e.low;
          if (e.high > old.high) old.high = e.high;
          break;
        }
        if (k == edgeCount && edgeCount < MAX_EDGES) edges[edgeCount++] = e;
      }
    }
  }

  // Pairs of edges with ink between them, narrowest first, that do not overlap. Sorted by position.
  unsigned findStems(Stem* stems) const {
    struct Pair {
      int16_t width;
      uint8_t from, to;
    } pairs[MAX_PAIRS];
    unsigned found = 0;
    const int widest = 240 * em / 1000;
    for (unsigned i = 0; i < edgeCount; ++i) {
      const auto& a = edges[i];
      if (a.side < 0) continue;
      for (unsigned j = 0; j < edgeCount; ++j) {
        const auto& b = edges[j];
        const int w = b.at - a.at;
        if (b.side > 0 || w < 15 || w > widest) continue;
        const int overlap = (a.high < b.high ? a.high : b.high) - (a.low > b.low ? a.low : b.low);
        const int shorter = a.high - a.low < b.high - b.low ? a.high - a.low : b.high - b.low;
        if (overlap * 3 < shorter) continue;
        if (found == MAX_PAIRS) {
          if (w >= pairs[found - 1].width) continue;
          --found;
        }
        unsigned k = found++;
        for (; k && pairs[k - 1].width > w; --k) pairs[k] = pairs[k - 1];
        pairs[k] = {int16_t(w), uint8_t(i), uint8_t(j)};
      }
    }
    unsigned count = 0;
    for (unsigned i = 0; i < found && count < MAX_STEMS; ++i) {
      const int from = edges[pairs[i].from].at, to = edges[pairs[i].to].at;
      bool free = true;
      for (unsigned k = 0; k < count && free; ++k) free = to <= stems[k].from || from >= stems[k].to;
      if (free) insert(stems, count, {int16_t(from), int16_t(to), 0, 0});
    }
    return count;
  }

  static void insert(Stem* stems, unsigned& count, const Stem& s) {
    unsigned i = count++;
    for (; i && stems[i - 1].from > s.from; --i) stems[i] = stems[i - 1];
    stems[i] = s;
  }

  // Stem width in 1/128 pixel. Widths near the usual one become equal.
  int stemWidth(int units, int usual) const {
    int w = scale(units);
    const int standard = scale(usual * em / 1000);
    if (magnitude(w - standard) < UNIT * 45 / 100) w = standard;
    if (options.mono) return w < UNIT ? UNIT : roundPixel(w);
    if (w < UNIT) return UNIT;
    if (w >= 3 * UNIT) return roundPixel(w);
    const int whole = w & ~(UNIT - 1), rest = w - whole;
    return whole + (rest < 20 ? rest : rest < 64 ? 20 : rest < 108 ? 108 : rest);
  }

  bool snap(int units, int& pixels) const {
    int best = 5 * em / 1000 + 1;
    bool found = false;
    for (unsigned i = 0; i < 5; ++i) {
      const auto& z = options.style->zones[i];
      const int flat = z.flat * em / 1000, round = z.round * em / 1000;
      const int bold = i == 0 || z.round < z.flat ? -options.boldY : options.boldY;  // Thicker strokes reach further
      const int shift = bold * em / 2000;
      // x-height rounds up a little early, which keeps small letters open.
      const int f = scale(flat), target = i == 1 ? (f + UNIT * 6 / 10) & ~(UNIT - 1) : roundPixel(f);
      const int over = scale(round - flat);
      const int beyond = magnitude(over) < UNIT * 3 / 4 ? 0 : roundPixel(over);
      if (magnitude(units - flat - shift) < best) {
        best = magnitude(units - flat - shift);
        pixels = target;
        found = true;
      }
      if (magnitude(units - round - shift) < best) {
        best = magnitude(units - round - shift);
        pixels = target + beyond;
        found = true;
      }
    }
    return found;
  }

  int through(const Map& m, int units) const {
    const Stem *low = nullptr, *high = nullptr;
    for (unsigned i = 0; i < m.count; ++i) {
      const auto& s = m.stems[i];
      if (units >= s.from && units <= s.to)
        return s.from == s.to ? s.a : s.a + (units - s.from) * (s.b - s.a) / (s.to - s.from);
      if (s.to < units) low = &s;
      if (s.from > units && !high) high = &s;
    }
    if (low && high) return low->b + (units - low->to) * (high->a - low->b) / (high->from - low->to);
    if (low) return low->b + scale(units - low->to);
    if (high) return high->a - scale(high->from - units);
    return scale(units);
  }

  // The same as through() for every point, with one division for each stretch of the map.
  void apply(const Outline& o, int16_t* v, const Map& m) const {
    struct Stretch {
      int from, base, slope;
    } stretches[MAX_STEMS * 4 + 1];
    unsigned count = 0;
    if (!m.count) {
      stretches[count++] = {0, 0, factor};
    } else {
      stretches[count++] = {m.stems[0].from, m.stems[0].a, factor};
      for (unsigned i = 0; i < m.count; ++i) {
        const auto& s = m.stems[i];
        if (s.to > s.from) stretches[count++] = {s.from, s.a, (s.b - s.a) * 65536 / (s.to - s.from)};
        if (i + 1 == m.count) {
          stretches[count++] = {s.to, s.b, factor};
        } else if (const auto& n = m.stems[i + 1]; n.from > s.to) {
          stretches[count++] = {s.to, s.b, (n.a - s.b) * 65536 / (n.from - s.to)};
        }
      }
    }
    unsigned at = 0;  // Neighboring points mostly share a stretch
    for (unsigned i = 0; i < o.points; ++i) {
      const int u = v[i];
      while (at + 1 < count && u >= stretches[at + 1].from) ++at;
      while (at && u < stretches[at].from) --at;
      const auto& s = stretches[at];
      v[i] = int16_t(s.base + int((int64_t(u - s.from) * s.slope + 32768) >> 16));
    }
  }

  void vertical(const Outline& o, Map& m, int bottom, int top) {
    m.count = 0;
    findEdges(o, o.y, o.x, 18 * em / 1000, -1);
    Stem stems[MAX_STEMS + 1];
    const unsigned count = findStems(stems);
    bool placed[MAX_STEMS]{};
    for (unsigned i = 0; i < count; ++i) {
      auto s = stems[i];
      const int w = stemWidth(s.to - s.from, options.style->stemY + options.boldY);
      int a, b;
      const bool low = snap(s.from, a), high = snap(s.to, b);
      if (!low && !high) continue;
      // A stroke between two zones keeps the baseline side.
      const bool fromLow = low && (!high || s.from <= 5 * em / 1000);
      s.a = fromLow ? a : b - w;
      s.b = fromLow ? a + w : b;
      placed[i] = true;
      insert(m.stems, m.count, s);
    }
    for (unsigned i = 0; i < edgeCount && m.count < MAX_STEMS; ++i) {
      int a;
      const int at = edges[i].at;
      if (!snap(at, a)) continue;
      bool known = false;
      for (unsigned k = 0; k < m.count && !known; ++k) known = at >= m.stems[k].from - 4 && at <= m.stems[k].to + 4;
      for (unsigned k = 0; k < count && !known; ++k) known = !placed[k] && at >= stems[k].from && at <= stems[k].to;
      if (!known) insert(m.stems, m.count, {int16_t(at), int16_t(at), a, a});
    }
    order(m);
    for (unsigned i = 0; i < count; ++i) {
      if (placed[i]) continue;
      auto s = stems[i];
      const int w = stemWidth(s.to - s.from, options.style->stemY + options.boldY);
      s.a = roundPixel((through(m, s.from) + through(m, s.to) - w) / 2);
      s.b = s.a + w;
      if (s.b > top) {
        s.a -= s.b - top;
        s.b = top;
      }
      if (s.a < bottom) s.a = bottom;
      insert(m.stems, m.count, s);
      order(m);
    }
  }

  void horizontal(const Outline& o, Map& m, int left, int right) {
    m.count = 0;
    // Heights are pixels by now, so the shortest stroke is given in pixels.
    findEdges(o, o.x, o.y, scale(60 * em / 1000), 1);
    m.count = findStems(m.stems);
    for (unsigned i = 0; i < m.count; ++i) {
      auto& s = m.stems[i];
      const int w = stemWidth(s.to - s.from, options.style->stemX + options.boldX);
      int center = scale(s.from + s.to) / 2;
      if (i) {
        // Follow the stem before by half, so the space between them stays right.
        const auto& p = m.stems[i - 1];
        center += ((p.a + p.b) / 2 - scale(p.from + p.to) / 2) / 2;
      }
      s.a = roundPixel(center - w / 2);
      if (i && s.a < m.stems[i - 1].b + UNIT) s.a = m.stems[i - 1].b + UNIT;
      s.b = s.a + w;
    }
    // Keep the outer stems in the box.
    int limit = right;
    for (unsigned i = m.count; i--;) {
      auto& s = m.stems[i];
      if (s.b > limit) {
        const int back = (s.b - limit + UNIT - 1) & ~(UNIT - 1);
        s.a -= back;
        s.b -= back;
      }
      limit = s.a - UNIT;
    }
    limit = left;
    for (unsigned i = 0; i < m.count; ++i) {
      auto& s = m.stems[i];
      if (s.a >= limit) break;
      s.b += limit - s.a;
      s.a = limit;
      limit = s.b + UNIT / 2;
    }
    order(m);
  }

  // Positions never run backwards.
  static void order(Map& m) {
    for (unsigned i = 0; i < m.count; ++i) {
      auto& s = m.stems[i];
      if (i && s.a < m.stems[i - 1].b) s.a = m.stems[i - 1].b;
      if (s.b < s.a) s.b = s.a;
    }
  }
};

// Draws one glyph like render(), hinted. The box is the unhinted one, grown by the bold strengths.
template<int Rows>
int renderHinted(BandWorkspace<Rows>* memory, Outline& o, const HintOptions& options, const uint8_t* refs, int count,
                 const uint8_t* data, size_t length, int em, int ppem, int left, int top, int width, int height,
                 uint8_t* out, size_t capacity) {
  if (!memory || !refs || !data || !out || em < 250 || em > 1000 || ppem < 1 || ppem > 64 ||
      width < 0 || width > CONTOUR_WIDTH - 2 || height < 0 || height > 255)
    return -1;
  const size_t bytes = (width * height + 3) / 4;
  if (bytes > capacity) return -2;
  if (!o.load(refs, count, data, length)) return -3;
  Hinter::fit(o, options, em, ppem, left, top, width, height);
  memset(out, 0, bytes);
  ScanRaster<false> raster{memory->hits, memory->count, memory->ink, Rows, 0, width, height, 0, {0, 0},
                           false, MAX_HITS, false, false,
                           options.mono ? Shades::Mono : Shades::Even};
  constexpr int slots = BandWorkspace<Rows>::capacity;
  if constexpr (Rows > 1) {
    const int wanted = height > 0 ? slots / height : MAX_HITS;
    raster.stride = wanted > MAX_HITS ? MAX_HITS : wanted < 8 ? 8 : wanted;
  }
  while (raster.band < height) {
    raster.rows = slots / raster.stride;
    if (raster.rows > height - raster.band) raster.rows = height - raster.band;
    memset(raster.count, 0, raster.rows * SAMPLES);
    unsigned first = 0;
    for (unsigned c = 0; c < o.contours; first = o.ends[c++]) {
      if (!raster.points(o, first, o.ends[c])) break;
    }
    if (raster.overflow) {
      if (raster.stride == MAX_HITS) return -3;
      raster.overflow = false;
      raster.stride = MAX_HITS;
      continue;
    }
    if (!raster.template emit<true>(out)) return -4;
    raster.band += raster.rows;
  }
  return int(bytes);
}

// drawGlyph() with hinting. Letters that do not suit it, and sizes above 64, are drawn without.
inline int drawHinted(Workspace& work, Outline& outline, const Face& face, int index, int px, Metrics& box,
                      uint8_t* pixels, size_t capacity) {
  detail::Glyph glyph;
  if (!pixels || !detail::measure(face, index, px, box, glyph)) return -1;
  const Shape& shape = *glyph.shape;
  if (!face.hints || !shape.hinted() || px > 64 || box.width > CONTOUR_WIDTH - 2 || box.height > 255)
    return drawGlyph(work, face, index, px, box, pixels, capacity);
  const Bank& bank = *glyph.bank;
  HintOptions options;
  options.style = face.hints;
  return renderHinted(&work, outline, options, bank.refs + shape.offset(), int(shape.count()), bank.geometry,
                      bank.length, shape.em(), px, box.left, box.top, box.width, box.height, pixels, capacity);
}

}  // namespace inktype
}  // namespace freeink
