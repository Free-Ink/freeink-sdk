#pragma once

// FreeInk SDK: outline fonts in a file (FreeInkType).
//
// inktype_font.py writes one face to a file when the output does not end in .h.
// Keep the file where it can be read directly, in memory-mapped flash or in RAM,
// and open it. Nothing is copied: the Face points into the file.
//
//   freeink::inktype::FaceFile font;
//   if (font.open(data, length)) draw(work, font.face, 'g', 29, box, pixels, sizeof pixels);
//
// open() checks the whole file, so a damaged one is refused or draws badly, but
// never reads outside its data. Files are little-endian, like the supported chips.

#include "InkTypeHint.h"

namespace freeink {
namespace inktype {

namespace detail {
struct View {
  const uint8_t* data;
  size_t length;
  template<typename T> const T* at(uint32_t offset, size_t count) const {
    if (offset % alignof(T) || offset > length || count > (length - offset) / sizeof(T)) return nullptr;
    return reinterpret_cast<const T*>(data + offset);
  }
};

// h is the header of either kind of file. glyphs is how many have kerning classes.
template<typename Header> bool kerningFits(const Header& h, const Kerning& k, unsigned glyphs) {
  if (!k.classes || !k.rows || !k.used || !k.cells || !k.values || !k.stride) return false;
  for (unsigned i = 0; i < glyphs; ++i) {
    const uint8_t* p = k.classes + 3 * i;
    if (p[0] + 256u * (p[1] & 15) > h.kernRows || (p[1] >> 4) + 16u * p[2] > 8u * k.stride) return false;
  }
  for (unsigned row = 0; row < h.kernRows; ++row) {
    unsigned cells = 0;
    for (unsigned i = 0; i < k.stride; ++i) cells += unsigned(__builtin_popcount(k.used[row * k.stride + i]));
    if (k.rows[row] > h.kernCells || cells > h.kernCells - k.rows[row]) return false;
  }
  for (unsigned i = 0; i < h.kernCells; ++i)
    if (k.cells[i] >= h.kernValues) return false;
  return true;
}

inline bool ligaturesFit(const Ligatures& ligatures, unsigned glyphs) {
  const uint16_t* w = ligatures.words;
  if (!w) return false;
  for (unsigned left = ligatures.length; left; ) {
    if (left < 4 || w[1] < 2 || w[1] + 2u > left || w[0] >= glyphs || w[w[1] + 1] >= glyphs) return false;
    left -= w[1] + 2u;
    w += w[1] + 2u;
  }
  return true;
}
}  // namespace detail

struct FaceFile {
  static constexpr uint32_t MAGIC = 0x31544B49;  // "IKT1"
  static constexpr unsigned MAX_BANKS = 8;

  Face face{};

  // data must be aligned to 4 bytes and outlive this object.
  bool open(const uint8_t* data, size_t length) {
    face = {};
    if (!data || reinterpret_cast<uintptr_t>(data) & 3 || length < sizeof(Header)) return false;
    const auto& h = *reinterpret_cast<const Header*>(data);
    if (h.magic != MAGIC || h.length != length || !h.banks || h.banks > MAX_BANKS || !h.ranges) return false;
    const detail::View file{data, length};
    const auto* ranges = file.at<Range>(h.rangesAt, h.ranges);
    const auto* records = file.at<BankRecord>(h.banksAt, h.banks);
    if (!ranges || !records) return false;

    unsigned glyphs = 0;
    for (unsigned i = 0; i < h.banks; ++i) {
      const auto& r = records[i];
      const auto* shapes = file.at<Shape>(r.shapesAt, r.glyphs);
      const auto* refs = file.at<uint8_t>(r.refsAt, r.refsLength);
      const auto* geometry = file.at<uint8_t>(r.geometryAt, r.length);
      if (!r.glyphs || !shapes || !refs || !geometry) return false;
      for (unsigned k = 0; k < r.glyphs; ++k) {
        const Shape& s = shapes[k];
        if (s.offset() + 5 * s.count() > r.refsLength || s.xMax() < s.xMin() || s.yMax() < s.yMin()) return false;
      }
      banks[i] = {shapes, refs, geometry, r.length, r.glyphs};
      glyphs += r.glyphs;
    }
    for (unsigned i = 0; i < h.ranges; ++i) {
      const auto& r = ranges[i];
      if (r.last < r.first || (i && r.first <= ranges[i - 1].last) || r.index >= glyphs || r.last - r.first >= glyphs - r.index) return false;
    }
    const auto* advances = file.at<uint8_t>(h.advancesAt, (glyphs + 1) / 2 * 3);
    if (!advances) return false;

    if (h.kernRows) {
      kerning = {file.at<uint8_t>(h.kernClassesAt, 3 * glyphs), file.at<uint32_t>(h.kernRowsAt, h.kernRows),
                 file.at<uint8_t>(h.kernUsedAt, size_t(h.kernRows) * h.kernStride), file.at<uint8_t>(h.kernCellsAt, h.kernCells),
                 file.at<int16_t>(h.kernValuesAt, h.kernValues), h.kernStride};
      if (!detail::kerningFits(h, kerning, glyphs)) return false;
    }
    if (h.ligatureWords) {
      ligatures = {file.at<uint16_t>(h.ligaturesAt, h.ligatureWords), h.ligatureWords};
      if (!detail::ligaturesFit(ligatures, glyphs)) return false;
    }
    hints = h.hints;
    face = {ranges, banks, advances, h.ranges, h.banks, h.ascent, h.descent, h.lineGap,
            h.kernRows ? &kerning : nullptr, h.ligatureWords ? &ligatures : nullptr, h.hints.stemX ? &hints : nullptr};
    return true;
  }

  FaceFile() = default;
  FaceFile(const FaceFile&) = delete;  // face points into this object
  FaceFile& operator=(const FaceFile&) = delete;

 private:
  struct Header {
    uint32_t magic, length;
    uint32_t rangesAt, banksAt, advancesAt;
    uint32_t kernClassesAt, kernRowsAt, kernUsedAt, kernCellsAt, kernValuesAt, kernCells;
    uint32_t ligaturesAt;
    uint16_t ranges, banks;
    uint16_t kernRows, kernStride, kernValues, ligatureWords;
    int16_t ascent, descent, lineGap;
    HintStyle hints;
  };
  static_assert(sizeof(HintStyle) == 22 && sizeof(Header) == 88, "inktype_font.py writes these layouts");
  struct BankRecord {
    uint32_t shapesAt, refsAt, geometryAt, refsLength;
    uint16_t length, glyphs;
  };
  static_assert(sizeof(BankRecord) == 20);

  Bank banks[MAX_BANKS]{};
  Kerning kerning{};
  Ligatures ligatures{};
  HintStyle hints{};
};

}  // namespace inktype
}  // namespace freeink
