#pragma once

// FreeInk SDK: outline fonts read from a memory card (FreeInkType).
//
// For fonts too large to keep in memory. inktype_font.py --card writes two parts: an index with
// everything that laying out text needs, and one record per glyph. Keep the index where it can be
// read directly (memory-mapped flash or RAM) and read the records of the glyphs you draw.
//
//   freeink::inktype::CardFace font;
//   font.open(index, indexLength);
//   const int glyph = lookup(font.face, 0x65E5);
//   uint32_t at; unsigned length;
//   if (font.place(glyph, at, length)) read(file, at, record, length);  // record aligned to 4 bytes
//   freeink::inktype::CardGlyph drawing;
//   if (drawing.open(font, record, length)) drawHinted(work, outline, drawing.face, 0, 29, box, pixels, sizeof pixels);
//
// Like FaceFile, a damaged file is refused or draws badly, but never reads outside its data.

#include "InkTypeFile.h"

namespace freeink {
namespace inktype {

struct CardFace {
  static constexpr uint32_t MAGIC = 0x31434B49;  // "IKC1"
  static constexpr unsigned BLOCK = 16;          // Glyphs that share a file offset
  static constexpr unsigned UNIT_BYTES = 8;      // Of record lengths
  static constexpr unsigned MAX_RECORD = 255 * UNIT_BYTES;

  // Has no outlines: use it for lookup(), glyphAt() and its measures. For kerning call kerning() below.
  Face face{};
  unsigned glyphs = 0;

  // data must be aligned to 4 bytes and outlive this object.
  bool open(const uint8_t* data, size_t length) {
    face = {};
    glyphs = 0;
    if (!data || reinterpret_cast<uintptr_t>(data) & 3 || length < sizeof(Header)) return false;
    const auto& h = *reinterpret_cast<const Header*>(data);
    if (h.magic != MAGIC || h.length != length || !h.glyphs || h.glyphs > 0xFFFF || !h.ranges || h.kernGlyphs > h.glyphs) return false;
    const detail::View file{data, length};
    const unsigned blocks = (h.glyphs + BLOCK - 1) / BLOCK;
    const auto* ranges = file.at<Range>(h.rangesAt, h.ranges);
    offsets = file.at<uint32_t>(h.offsetsAt, blocks);
    widths = file.at<uint16_t>(h.widthsAt, blocks);
    lengths = file.at<uint8_t>(h.lengthsAt, h.glyphs);
    mixed = file.at<uint16_t>(h.mixedAt, size_t(h.mixed) * BLOCK);
    if (!ranges || !offsets || !widths || !lengths || !mixed) return false;
    for (unsigned i = 0; i < blocks; ++i)
      if (widths[i] & MIXED && (widths[i] & ~MIXED) >= h.mixed) return false;
    for (unsigned i = 0; i < h.ranges; ++i) {
      const auto& r = ranges[i];
      if (r.last < r.first || (i && r.first <= ranges[i - 1].last) || r.index >= h.glyphs || r.last - r.first >= h.glyphs - r.index) return false;
    }
    if (h.kernRows) {
      kern = {file.at<uint8_t>(h.kernClassesAt, 3u * h.kernGlyphs), file.at<uint32_t>(h.kernRowsAt, h.kernRows),
              file.at<uint8_t>(h.kernUsedAt, size_t(h.kernRows) * h.kernStride), file.at<uint8_t>(h.kernCellsAt, h.kernCells),
              file.at<int16_t>(h.kernValuesAt, h.kernValues), h.kernStride};
      if (!detail::kerningFits(h, kern, h.kernGlyphs)) return false;
    }
    if (h.ligatureWords) {
      ligatures = {file.at<uint16_t>(h.ligaturesAt, h.ligatureWords), h.ligatureWords};
      if (!detail::ligaturesFit(ligatures, h.glyphs)) return false;
    }
    hints = h.hints;
    kernGlyphs = h.kernRows ? int(h.kernGlyphs) : 0;
    glyphs = h.glyphs;
    face = {ranges, nullptr, nullptr, h.ranges, 0, h.ascent, h.descent, h.lineGap,
            nullptr, h.ligatureWords ? &ligatures : nullptr, h.hints.stemX ? &hints : nullptr};
    return true;
  }

  // Validate the contiguous record area before allowing card seeks through this index.
  bool recordsFit(unsigned bytes) const {
    unsigned cursor = 0;
    for (unsigned i = 0; i < glyphs; ++i) {
      if (!(i % BLOCK) && offsets[i / BLOCK] != cursor) return false;
      cursor += UNIT_BYTES * lengths[i];
    }
    return cursor == bytes;
  }

  // Check the last block when installing a file without mapping its index.
  // The full recordsFit check still runs when the face opens.
  template <typename Read>
  static bool lastBlockFits(unsigned length, unsigned bytes, Read read) {
    Header h;
    if (length < sizeof h || !read(0, &h, sizeof h) || h.magic != MAGIC || h.length != length ||
        !h.glyphs || h.glyphs > 0xFFFF) return false;
    const unsigned block = (h.glyphs - 1) / BLOCK;
    const unsigned first = block * BLOCK, count = h.glyphs - first;
    if (h.offsetsAt > length || (block + 1) * 4 > length - h.offsetsAt ||
        h.lengthsAt > length || h.glyphs > length - h.lengthsAt) return false;
    uint32_t at;
    uint8_t sizes[BLOCK];
    if (!read(h.offsetsAt + block * 4, &at, sizeof at) || at > bytes ||
        !read(h.lengthsAt + first, sizes, count)) return false;
    unsigned tail = 0;
    for (unsigned i = 0; i < count; ++i) tail += sizes[i] * UNIT_BYTES;
    return bytes - at == tail;
  }

  // Width in sixteenths of a pixel.
  int advance16(unsigned index, int px) const {
    if (index >= glyphs) return 0;
    const unsigned w = widths[index / BLOCK];
    const int units = w & MIXED ? mixed[(w & ~MIXED) * BLOCK + index % BLOCK] : int(w);
    return (units * px * 16 + 500) / 1000;
  }

  // Where the record of a glyph is, counted from the start of the records. False for a blank or missing glyph.
  bool place(int index, uint32_t& at, unsigned& length) const {
    if (index < 0 || unsigned(index) >= glyphs || !lengths[index]) return false;
    at = offsets[unsigned(index) / BLOCK];
    for (unsigned i = unsigned(index) / BLOCK * BLOCK; i < unsigned(index); ++i) at += UNIT_BYTES * lengths[i];
    length = UNIT_BYTES * lengths[index];
    return true;
  }

  // Sixteenths of a pixel, as kerningGlyphs() for other faces. Glyphs without kerning are numbered last.
  int kerning(int first, int second, int px) const {
    if (first < 0 || second < 0 || first >= kernGlyphs || second >= kernGlyphs) return 0;
    Face f{};
    f.kerning = &kern;
    return kerningGlyphs(f, first, second, px);
  }
  bool hasKerning() const { return kernGlyphs != 0; }

  CardFace() = default;
  CardFace(const CardFace&) = delete;  // face points into this object
  CardFace& operator=(const CardFace&) = delete;

 private:
  static constexpr unsigned MIXED = 0x8000;  // The block has a width for each glyph
  struct Header {
    uint32_t magic, length;
    uint32_t rangesAt, offsetsAt, widthsAt, lengthsAt, mixedAt;
    uint32_t kernClassesAt, kernRowsAt, kernUsedAt, kernCellsAt, kernValuesAt, kernCells;
    uint32_t ligaturesAt, glyphs;
    uint16_t ranges, mixed, kernGlyphs;
    uint16_t kernRows, kernStride, kernValues, ligatureWords;
    int16_t ascent, descent, lineGap;
    HintStyle hints;
    uint16_t spare;
  };
  static_assert(sizeof(Header) == 104, "inktype_font.py writes this layout");

  const uint32_t* offsets = nullptr;
  const uint16_t* widths = nullptr;
  const uint16_t* mixed = nullptr;
  const uint8_t* lengths = nullptr;
  Kerning kern{};
  int kernGlyphs = 0;
  Ligatures ligatures{};
  HintStyle hints{};
};

// One record as a face whose only glyph is 0. Its advance is not known here: use CardFace::advance16().
struct CardGlyph {
  Face face{};

  bool open(const CardFace& font, const uint8_t* record, size_t length) {
    static constexpr uint8_t none[3]{};
    if (!record || reinterpret_cast<uintptr_t>(record) & 3 || length < sizeof(Shape) || length > CardFace::MAX_RECORD) return false;
    const auto* shape = reinterpret_cast<const Shape*>(record);
    const size_t outlines = sizeof(Shape) + 5 * shape->count();
    if (shape->offset() || outlines > length || shape->xMax() < shape->xMin() || shape->yMax() < shape->yMin()) return false;
    bank = {shape, record + sizeof(Shape), record + outlines, uint16_t(length - outlines), 1};
    face = {nullptr, &bank, none, 0, 1, 0, 0, 0, nullptr, nullptr, font.face.hints};
    return true;
  }
  // Whether drawHinted() hints it. Others can also be drawn with a LargeWorkspace.
  bool hinted() const { return face.hints && bank.shapes->hinted(); }

  CardGlyph() = default;
  CardGlyph(const CardGlyph&) = delete;
  CardGlyph& operator=(const CardGlyph&) = delete;

 private:
  Bank bank{};
};

}  // namespace inktype
}  // namespace freeink
