#pragma once
#include <stddef.h>
#include <stdint.h>

// Decodes the same records from linked arrays or the tables of a file.
namespace freeink::noto::components {
// One page covers 32 glyph numbers.
// The directory skips earlier drawings by length, without examining their data.
struct Directory {
  const uint8_t* data;
  unsigned bit = 0;
  unsigned read(unsigned n) {
    const auto* p = data + (bit >> 3);
    unsigned v = (p[0] | (p[1] << 8)) >> (bit & 7);
    bit += n;
    return v & ((1u << n) - 1);
  }
  unsigned length(unsigned tag) { return (tag & 31) ? tag & 31 : read(8); }
};

inline const uint8_t* findInPage(const uint8_t* p, unsigned bytes, unsigned key, unsigned region) {
  if (bytes < 5 || region >= 3) return nullptr;
  unsigned present = p[0] | (p[1] << 8) | (p[2] << 16) | (unsigned(p[3]) << 24);
  const unsigned target = 1u << (key & 31);
  if (!(present & target)) return nullptr;
  unsigned at = 5 + p[4];
  if (at >= bytes) return nullptr;
  Directory table{p + 5};
  for (;; present &= present - 1) {
    if (5 + (table.bit >> 3) + 7 > bytes) return nullptr;
    const bool here = !(present & (target - 1));
    const unsigned a = table.read(6);
    const unsigned n = table.length(a);
    if (a & 32) {
      const unsigned b = table.read(7);
      const unsigned mask = b >> 5;
      const unsigned m = table.length(b);
      if (here) {
        if (region == 1 && (!mask || (mask & 1))) at += n;
        if (region == 2 && (!mask || (mask & 2))) at += n + (mask ? 0 : m);
      } else {
        at += m;
        if (!mask) at += table.length(table.read(5));
      }
    }
    if (here) return at < bytes ? p + at : nullptr;
    at += n;
  }
}

struct Bits {
  const uint8_t* pos;
  const uint8_t* end;
  uint32_t word = 0;
  int left = 0, padding = 0;

  void fill() {
    // The longest bit request is 15 bits. Refill at most once per request.
    if (end - pos >= 2) {
      word |= ((uint32_t(pos[0]) << 8) | pos[1]) << (16 - left);
      pos += 2;
    } else if (pos < end) {
      word |= uint32_t(*pos++) << (24 - left);
      padding += 8;
    } else {
      padding += 16;
    }
    left += 16;
  }
  unsigned raw(unsigned n) {
    if (!n) return 0;
    if (left < int(n)) fill();
    const unsigned value = word >> (32 - n);
    word <<= n;
    left -= n;
    return value;
  }
};

// Each dictionary entry is an unordered set of placed contours. A drawing can
// mix references to these sets with single contours. References do not nest.
enum ComponentField { Count, Size, Literals, Leaf, Position, MoveX = Position + 12, MoveY, Gap, Knot = Gap + 3, Delta };
constexpr unsigned reference = 20;

template <class TableView, class Outline>
struct Decoder : TableView {
  using TableView::componentCount;
  using TableView::components;
  using TableView::componentsSize;
  using TableView::directShapes;
  using TableView::grid;
  using TableView::limits;
  using TableView::offsets;
  using TableView::prefix;
  using TableView::shapeCount;
  using TableView::shapeOffsets;
  using TableView::shapes;
  using TableView::shapesSize;
  using TableView::spans;
  using TableView::symbolCount;
  using TableView::symbols;

  static constexpr unsigned maxPoints = sizeof(Outline::x) / sizeof(int16_t);
  static constexpr unsigned maxStrokes = sizeof(Outline::kind);

  // Codes have at most 14 bits. One load finishes codes of up to six.
  unsigned symbol(Bits& input, unsigned field) const {
    auto& left = input.left;
    auto& word = input.word;
    if (left < 14) input.fill();
    const unsigned quick = prefix[field * 64 + (word >> 26)];
    unsigned n = quick & 15, value = quick >> 4;
    if (!n || n > 6) {
      const unsigned code = word >> 18;
      const uint16_t* stop = limits + 8 * field;
      for (n = 7; n < 14 && code >= stop[n - 7]; ++n) {
      }
      const unsigned at = uint16_t(offsets[8 * field + n - 7] + (code >> (14 - n)));
      value = at < symbolCount ? symbols[at] : 0;
    }
    word <<= n;
    left -= n;
    return value;
  }

  inline bool contour(Bits& input, Outline& out, unsigned tag, int dx = 0, int dy = 0) const {
    if (tag >= reference || out.strokes >= maxStrokes) return false;
    const unsigned group = tag < 4 ? tag : 4;
    unsigned id = 0;
    if (group == 4) {
      const unsigned k = tag - 4;
      id = (1u << k) + input.raw(k) - 1;
      if (id >= shapeCount) return false;
    }
    const unsigned field = Position + 4 * (tag < 2 ? tag : 2);
    int x = (int(symbol(input, field)) + dx) * grid;
    int vertical = int(symbol(input, field + 1));
    if (vertical == 255) vertical += int(input.raw(5));
    int y = (vertical - 64 + dy) * grid;
    const int w = int(symbol(input, field + 2)) * grid;
    const int h = int(symbol(input, field + 3)) * grid;
    if (w <= 0 || w > 1536 || h <= 0 || h > 1536 || x < -512 || x > 1536 || y < -512 || y > 1536) return false;
    if (tag < 4) {
      if (out.points + 2 > maxPoints) return false;
      if (tag == 0) y -= h / 2;
      if (tag == 1) x -= w / 2;
      out.kind[out.strokes++] = tag == 3;
      out.x[out.points] = x * 2 + 1;
      out.y[out.points++] = y;
      out.x[out.points] = (x + w) * 2 + 1;
      out.y[out.points++] = y + h;
      return true;
    }
    const unsigned at = shapeOffsets[id];
    if (at >= shapesSize) return false;
    const unsigned n = shapes[at], flags = (n + 7) / 8;
    if (n < 3 || n > 254 || out.points + n > maxPoints) return false;
    out.kind[out.strokes++] = n + 1;
    const uint8_t* on = shapes + at + 1;

    // 257/65536 is close to 1/255. Both endpoints still round exactly.
    const int sx = w * 257, sy = h * 257;
    if (id >= directShapes) {
      Bits stream{on, shapes + shapesSize};
      uint8_t u = 0, v = 0;
      for (unsigned i = 0; i < n; ++i) {
        const unsigned mark = symbol(stream, Knot);
        if (mark & 1) u += symbol(stream, Delta);
        if (mark & 2) v += symbol(stream, Delta);
        out.x[out.points] = (x + ((sx * u + 32768) >> 16)) * 2 + ((mark >> 2) & 1);
        out.y[out.points++] = y + ((sy * v + 32768) >> 16);
      }
      return stream.padding <= stream.left;
    }
    if (at + 1 + flags + n * 2 > shapesSize) return false;
    const uint8_t* p = on + flags;
    for (unsigned i = 0; i < n; ++i) {
      out.x[out.points] = (x + ((sx * *p++ + 32768) >> 16)) * 2 + ((on[i / 8] >> (i & 7)) & 1);
      out.y[out.points++] = y + ((sy * *p++ + 32768) >> 16);
    }
    return true;
  }

  inline bool expand(Bits& input, Outline& out, unsigned count) const {
    const unsigned literals = symbol(input, Literals);
    if (count > maxStrokes || literals > maxStrokes) return false;
    unsigned id = 0;
    for (unsigned left = count; left; --left) {
      const unsigned tag = symbol(input, Gap + (left >= 3 ? 2 : left - 1));
      const unsigned k = tag & 15;
      id += (1u << k) + input.raw(k) - 1;
      if (id >= componentCount) return false;
      int dx = 0, dy = 0;
      if (tag & 16) {
        dx = ((int(symbol(input, MoveX)) + 64) & 127) - 64;
      }
      if (tag & 32) {
        dy = ((int(symbol(input, MoveY)) + 64) & 127) - 64;
      }
      const unsigned span = spans[id / 8];
      const unsigned bit = (span & 0x1fffff) + (id & 7) * (span >> 21);
      if (bit >= componentsSize * 8) return false;
      Bits part{components + bit / 8, components + componentsSize};
      part.raw(bit & 7);
      const unsigned n = symbol(part, Size);
      if (!n || n > maxStrokes) return false;
      for (unsigned j = 0; j < n; ++j)
        if (!contour(part, out, symbol(part, Leaf), dx, dy)) return false;
      if (part.padding > part.left) return false;
    }
    for (unsigned i = 0; i < literals; ++i)
      if (!contour(input, out, symbol(input, Leaf))) return false;
    return input.padding <= input.left;
  }

  inline bool decode(const uint8_t* payload, const uint8_t* end, const uint8_t* source, Outline& out,
                     unsigned& hint) const {
    out.strokes = out.points = 0;
    if (!source || source < payload || source >= end) return false;
    Bits input{source, end};
    const unsigned count = symbol(input, Count);
    if (count >= 128) {
      if (!expand(input, out, count - 128) || !expand(input, out, symbol(input, Count))) return false;
    } else if (count >= 64) {
      // A regional variant reuses the common part of its first sibling.
      unsigned back = input.raw(5) + 1;
      if (back == 32) back += input.raw(7);
      if (!back || source - payload < back) return false;
      Bits other{source - back, source};
      const unsigned n = symbol(other, Count);
      if (n < 128 || !expand(other, out, n - 128) || !expand(input, out, count - 64)) return false;
    } else if (!expand(input, out, count)) {
      return false;
    }
    hint = out.strokes >= 14 ? 22 : out.strokes + 8;
    return out.strokes != 0;
  }
};
}  // namespace freeink::noto::components
