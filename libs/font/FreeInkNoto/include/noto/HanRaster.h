#pragma once
#include "FreeInkType.h"

namespace freeink::noto::han {
constexpr unsigned firstSign = 25072;  // End of the U+4E00..U+9FEF ideographs

// Keep the fitter and the reader in the same pixel box. A full-width Han
// drawing can extend a little past its advance. Kana use a taller box.
constexpr inktype::Metrics box(unsigned glyph, unsigned px, bool hangul = false) {
  unsigned units = 1000;
  if (glyph >= 25113 && glyph <= 25114) units = 250;
  if (glyph >= 25359 && glyph <= 25451) units = 920;
  if (glyph >= 25564 && glyph <= 25626) units = 500;
  if (hangul) units = 920;
  unsigned w = (1010 * px + 999) / 1000, top = (865 * px + 999) / 1000, h = top + (px + 9) / 10;
  if (glyph >= firstSign) {
    w = (units * px + 999) / 1000;
    top = (940 * px + 999) / 1000;
    h = top + (px + 3) / 4;
  }
  return {0, int(top), int(w), int(h), int((units * px * 16 + 500) / 1000)};
}

// Same scan conversion as inktype::render. Points are projected once instead of once for each band.
template <int Rows, int Limit = inktype::MAX_HITS, class Outline>
bool raster(Outline& out, unsigned px, int top, int width, int height, inktype::BandWorkspace<Rows>& work,
            uint8_t* pixels, unsigned hint) {
  using namespace inktype;
  if (px > 200 || width < 0 || width > CONTOUR_WIDTH || height < 1 || height > 255) return false;
  ScanRaster<false, false> scan{work.hits,
                                work.count,
                                work.ink,
                                Rows,
                                int((int64_t(px) * UNIT * 65536 + 500) / 1000),
                                width,
                                height,
                                0,
                                {0, top * UNIT},
                                px <= 13 && width <= 6 && height <= 6,
                                Limit,
                                false,
                                false};
  constexpr int slots = BandWorkspace<Rows>::capacity;
  if constexpr (Rows > 1) {  // The small workspace holds one row at the full stride
    const int wanted = slots / height;
    scan.stride = wanted > Limit ? Limit : wanted < int(hint) ? int(hint) : wanted;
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
      if (!scan.overflow || scan.stride == Limit) return false;
      scan.overflow = false;
      scan.stride = Limit;
      continue;
    }
    if (!(width <= CONTOUR_WIDTH - 2 ? scan.template emit<true>(pixels) : scan.emit(pixels))) return false;
    scan.band += scan.rows;
  }
  return true;
}

}  // namespace freeink::noto::han
