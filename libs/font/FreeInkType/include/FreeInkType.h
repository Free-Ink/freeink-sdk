#pragma once

// FreeInk SDK: compact outline fonts (FreeInkType).
//
// A Face is a font compiled into the firmware as compressed outlines. It draws
// at any pixel size, needs no font file and no heap, and stores each letter once
// instead of once per size. Make one from a TTF or OTF with tools/inktype_font.py.
//
//   #include <FreeInkType.h>
//   #include "MyFont.h"                       // written by inktype_font.py
//
//   freeink::inktype::Workspace work;         // about 1.9 KB, reusable
//   uint8_t pixels[1024];
//   freeink::inktype::Metrics box;
//   int bytes = freeink::inktype::draw(work, my_font::regular, 'g', 29, box, pixels, sizeof pixels);
//
// Pixels are 2-bit, darkest = 3, packed four to a byte from the high bits with
// no padding between rows. Sizes are pixels per em.

#include "InkTypeRaster.h"

namespace freeink {
namespace inktype {

// Bounds and contour list of one glyph. inktype_font.py packs these fields.
struct Shape {
  uint32_t vertical, record;
  int xMin() const { return int(vertical & 1023) - 640; }
  int yMin() const { return int((vertical >> 10) & 2047) - 768; }
  int yMax() const { return int(vertical >> 21) - 256; }
  int xMax() const { return int(record & 4095) - 512; }
  unsigned offset() const { return 5 * ((record >> 12) & 4095); }
  unsigned count() const { return (record >> 24) & 31; }
  int em() const { return 1000 >> ((record >> 29) & 3); }
  bool hinted() const { return record >> 31; }  // Suits the hinter in InkTypeHint.h
};
static_assert(sizeof(Shape) == 8, "Shape is stored in flash as two words");

// Codepoints first..last use glyphs index, index + 1, ...
struct Range {
  uint32_t first, last, index;
};

// A run of glyphs whose contours share one 64 KB window.
struct Bank {
  const Shape* shapes;
  const uint8_t* refs;
  const uint8_t* geometry;
  uint16_t length;
  uint16_t glyphs;
};

// Kerning by class: letters that kern alike share a row (first letter) or a column (second letter).
struct Kerning {
  const uint8_t* classes;  // Three bytes per glyph: 12-bit row, then 12-bit column. 0 is no kerning.
  const uint32_t* rows;    // First cell of each row
  const uint8_t* used;     // A bit per column, in every row: whether the row has a cell there
  const uint8_t* cells;    // Index into values
  const int16_t* values;   // 1000 units per em
  uint16_t stride;         // Bytes of used per row
};

// Entries of first glyph, number of letters, the other letters and the glyph that replaces them all.
struct Ligatures {
  const uint16_t* words;  // Sorted by first glyph, longest first
  uint16_t length;
};

struct HintStyle;  // InkTypeHint.h

struct Face {
  const Range* ranges;
  const Bank* banks;
  const uint8_t* advances;  // Two 12-bit advances in every three bytes, 1000 units per em
  uint16_t rangeCount;
  uint16_t bankCount;
  int16_t ascent, descent, lineGap;  // 1000 units per em, descent is negative
  const Kerning* kerning;            // These three are nullptr if the face has none
  const Ligatures* ligatures;
  const HintStyle* hints;
};

struct Metrics {
  int left, top;      // Offset of the top left pixel from the pen, y up
  int width, height;
  int advance16;      // Advance in sixteenths of a pixel
};

struct Region {
  int x, y, width, height;
};

using Workspace = BandWorkspace<BAND>;
// Room to scan a whole letter of Han at once, up to 40 pixels high. About 8.4 KB. The usual workspace
// decodes such a letter several times, because it holds a few rows at a time.
using LargeWorkspace = BandWorkspace<60>;
constexpr int MAX_PPEM = 65535;

// Glyph index of a codepoint, or -1 if the face does not have it.
inline int lookup(const Face& face, uint32_t codepoint) {
  unsigned low = 0, high = face.rangeCount;
  while (low < high) {
    const unsigned mid = (low + high) / 2;
    const Range& r = face.ranges[mid];
    if (codepoint < r.first)
      high = mid;
    else if (codepoint > r.last)
      low = mid + 1;
    else
      return int(r.index + (codepoint - r.first));
  }
  return -1;
}

// Glyph index for the start of a text, or -1 if the face does not have it. used is the number of
// codepoints it stands for: more than one for a ligature.
inline int glyphAt(const Face& face, const uint32_t* text, int count, int& used) {
  used = 1;
  if (count < 1) return -1;
  const int first = lookup(face, text[0]);
  if (first < 0 || !face.ligatures) return first;
  const uint16_t* w = face.ligatures->words;
  const uint16_t* const end = w + face.ligatures->length;
  for (; w < end && w[0] <= first; w += w[1] + 2) {
    const int letters = w[1];
    if (w[0] != first || letters > count) continue;
    int i = 1;
    while (i < letters && lookup(face, text[i]) == w[1 + i]) ++i;
    if (i < letters) continue;
    used = letters;
    return w[letters + 1];
  }
  return first;
}

namespace detail {
struct Glyph {
  const Bank* bank;
  const Shape* shape;
};

inline bool find(const Face& face, int index, Glyph& out) {
  if (index < 0) return false;
  for (unsigned i = 0; i < face.bankCount; ++i) {
    const Bank& bank = face.banks[i];
    if (index < bank.glyphs) {
      out = {&bank, bank.shapes + index};
      return true;
    }
    index -= bank.glyphs;
  }
  return false;
}

__attribute__((noinline)) inline int drawTiles(Workspace& work, const Glyph& glyph, int px, const Metrics& box, Region area, uint8_t* pixels,
                     size_t capacity) {
  if (!pixels || area.x < 0 || area.y < 0 || area.width <= 0 || area.height <= 0 || area.width > box.width - area.x ||
      area.height > box.height - area.y)
    return -1;
  const int64_t count = int64_t(area.width) * area.height;
  if (count > INT32_MAX || size_t((count + 3) / 4) > capacity) return -2;
  const int bytes = int((count + 3) / 4);
  memset(pixels, 0, bytes);
  const Bank& bank = *glyph.bank;
  const Shape& shape = *glyph.shape;
  const int em = shape.em();
  const int64_t factor = (int64_t(px) * UNIT * 65536 + em / 2) / em;
  for (int col = 0; col < area.width; col += CONTOUR_WIDTH) {
    const int width = area.width - col < CONTOUR_WIDTH ? area.width - col : CONTOUR_WIDTH;
    ScanRaster<true> raster{work.hits,
                            work.count,
                            work.ink,
                            0,
                            {factor, area.x + col, box.width},
                            width,
                            box.height,
                            area.y,
                            {box.left * UNIT, box.top * UNIT},
                            px <= 13 && box.width <= 6 && box.height <= 6,
                            8,
                            false,
                            px >= 17 && px <= 25};
    const int end = area.y + area.height;
    while (raster.band < end) {
      raster.rows = Workspace::capacity / raster.stride;
      if (raster.rows > end - raster.band) raster.rows = end - raster.band;
      memset(work.count, 0, raster.rows * SAMPLES);
      for (unsigned i = 0; i < shape.count(); ++i) {
        const uint8_t* p = bank.refs + shape.offset() + 5 * i;
        const int x = int(p[0] + 256 * (p[1] & 15)) - 2048;
        const int y = int((p[1] >> 4) + 16 * p[2]) - 2048;
        const unsigned offset = p[3] + 256 * p[4];
        if (offset >= bank.length) return -3;
        const Cursor cursor{bank.geometry + offset, bank.geometry + bank.length, true, false};
        if (!raster.contour(PhraseCursor{cursor, bank.geometry}, x, y)) {
          if (!raster.overflow || raster.stride == MAX_HITS) return -3;
          break;
        }
      }
      if (raster.overflow) {
        raster.overflow = false;
        raster.stride = MAX_HITS;
        continue;
      }
      if (!raster.emit(pixels, area.y, area.width, col)) return -4;
      raster.band += raster.rows;
    }
  }
  return bytes;
}

__attribute__((noinline)) inline bool measure(const Face& face, int index, int px, Metrics& box, Glyph& glyph) {
  if (px < 1 || px > MAX_PPEM || !find(face, index, glyph)) return false;
  const Shape& s = *glyph.shape;
  const int em = s.em();
  // 32 bits are enough at the usual sizes, and much faster on a chip without 64-bit division.
  const bool small = px < 1024;
  auto down = [&](int v) {
    const int up = v < 0 ? em - 1 : 0;
    return small ? (v * px - up) / em : int((int64_t(v) * px - up) / em);
  };
  const uint8_t* pair = face.advances + (index / 2) * 3;
  const unsigned side = index & 1;
  const int advance = pair[side] + 256 * ((pair[2] >> (4 * side)) & 15);
  box.left = down(s.xMin());
  box.top = -down(-s.yMax());
  box.width = -down(-s.xMax()) - box.left;
  box.height = box.top - down(s.yMin());
  box.advance16 = small ? (advance * px * 16 + 500) / 1000 : int((int64_t(advance) * px * 16 + 500) / 1000);
  return true;
}
}  // namespace detail

// Bounds and advance of one glyph. Returns its index, or -1 if there is none.
inline int measureGlyph(const Face& face, int index, int px, Metrics& box) {
  detail::Glyph glyph;
  return detail::measure(face, index, px, box, glyph) ? index : -1;
}

inline int measure(const Face& face, uint32_t codepoint, int px, Metrics& box) {
  return measureGlyph(face, lookup(face, codepoint), px, box);
}

// Space to add between two glyphs in sixteenths of a pixel, usually negative. 0 if either is missing.
inline int kerningGlyphs(const Face& face, int first, int second, int px) {
  if (!face.kerning || first < 0 || second < 0 || px < 1 || px > MAX_PPEM) return 0;
  const Kerning& k = *face.kerning;
  const uint8_t* a = k.classes + 3 * first;
  const uint8_t* b = k.classes + 3 * second;
  const unsigned row = a[0] + 256 * (a[1] & 15), column = (b[1] >> 4) + 16 * b[2];
  if (!row || !column) return 0;
  const uint8_t* used = k.used + (row - 1) * k.stride;
  const unsigned byte = (column - 1) / 8, bit = (column - 1) & 7;
  if (!(used[byte] >> bit & 1)) return 0;
  unsigned cell = k.rows[row - 1] + unsigned(__builtin_popcount(used[byte] & ((1u << bit) - 1)));
  for (unsigned i = 0; i < byte; ++i) cell += unsigned(__builtin_popcount(used[i]));
  const int value = k.values[k.cells[cell]];
  if (px < 1024) return (value * px * 16 + (value < 0 ? -500 : 500)) / 1000;
  return int((int64_t(value) * px * 16 + (value < 0 ? -500 : 500)) / 1000);
}

inline int kerning(const Face& face, uint32_t first, uint32_t second, int px) {
  return face.kerning ? kerningGlyphs(face, lookup(face, first), lookup(face, second), px) : 0;
}

// Draws one glyph by index. Returns the bytes written, 0 for a blank glyph, -1 for a missing
// glyph or bad size, -2 if the buffer is too small, or -3 and -4 for damaged font data.
// Give it a LargeWorkspace to draw many complex letters faster. The pixels are the same.
template <int Rows>
__attribute__((noinline)) int drawGlyph(BandWorkspace<Rows>& work, const Face& face, int index, int px, Metrics& box, uint8_t* pixels, size_t capacity) {
  static_assert(Rows >= BAND, "Use Workspace or LargeWorkspace");
  detail::Glyph glyph;
  if (!pixels || !detail::measure(face, index, px, box, glyph)) return -1;
  const Shape& shape = *glyph.shape;
  if (!shape.count()) return 0;
  if (px > 255 || box.width > CONTOUR_WIDTH || box.height > 255) {
    if constexpr (Rows == BAND) return detail::drawTiles(work, glyph, px, box, {0, 0, box.width, box.height}, pixels, capacity);
    return -1;  // Only Workspace draws letters this large
  }
  const Bank& bank = *glyph.bank;
  return render<Rows, false, false, true>(&work, bank.refs + shape.offset(), shape.count(), bank.geometry, bank.length, shape.em(), px,
                                          box.left, box.top, box.width, box.height, pixels, capacity, true);
}

inline int draw(Workspace& work, const Face& face, uint32_t codepoint, int px, Metrics& box, uint8_t* pixels, size_t capacity) {
  return drawGlyph(work, face, lookup(face, codepoint), px, box, pixels, capacity);
}

// Draws part of a glyph, for letters larger than memory allows. The area starts at the top left of
// the measured glyph.
inline int drawRegion(Workspace& work, const Face& face, uint32_t codepoint, int px, Region area, uint8_t* pixels, size_t capacity) {
  detail::Glyph glyph;
  Metrics box;
  if (!detail::measure(face, lookup(face, codepoint), px, box, glyph)) return -1;
  return detail::drawTiles(work, glyph, px, box, area, pixels, capacity);
}

inline int pixelAt(const uint8_t* pixels, int width, int x, int y) {
  const int i = y * width + x;
  return pixels[i / 4] >> (6 - 2 * (i & 3)) & 3;
}

}  // namespace inktype
}  // namespace freeink
