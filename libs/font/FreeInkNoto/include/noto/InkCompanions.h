#pragma once
#include <InkTypeCard.h>

#include "HanCard.h"

namespace freeink::noto::card {
// Companion faces are optional. A reader can retain just their indexes and
// fetch individual outlines and layout tables using their file offsets.
struct Companion {
  inktype::CardFace card;
  const uint8_t* records = nullptr;
  unsigned size = 0, start = 0;
  Entry layout;

  // Blank glyphs have an advance and no outline. The caller can reuse the same record.
  bool openGlyph(unsigned g, inktype::CardGlyph& record) const {
    record.face = {};
    if (g >= card.glyphs) return false;
    uint32_t offset;
    unsigned length;
    if (!card.place(g, offset, length)) return true;
    if (!records || offset > size || length > size - offset) return false;
    const uint8_t* rec = records + offset;
    if (length == 8) {
      uint32_t at = start + offset;
      if (!resolveReference(rec, at, length)) return false;
      rec = records - start + at;
      if (readU32(rec) == referenceTag) return false;
    }
    return record.open(card, rec, length);
  }

  bool render(unsigned g, int px, inktype::Workspace& work, inktype::Outline& outline, inktype::Metrics& box,
              uint8_t* pixels, unsigned capacity) const {
    box = {};
    inktype::CardGlyph record;
    if (!openGlyph(g, record)) return false;
    if (record.face.banks && inktype::drawHinted(work, outline, record.face, 0, px, box, pixels, capacity) < 0)
      return false;
    box.advance16 = card.advance16(g, px);
    return true;
  }
};

struct Companions {
  static constexpr unsigned limit = 32, maxDirectory = 16 + 40 * limit;
  Companion faces[limit];
  unsigned count = 0, alternate = limit;
  DisplayIndex korean;
  unsigned syllables = 0;

  // The directory starts on the first 8-byte boundary after the Han records.
  static bool locate(const Header& h, unsigned bytes, unsigned& at) {
    const unsigned end = h.payload.offset + h.payload.size;
    const unsigned padding = (8 - end % 8) % 8;
    if (!h.companions || end > bytes || bytes - end < 16 + padding) return false;
    at = end + padding;
    return true;
  }

  struct Row {
    Entry parts[3];
    uint32_t kind;
  };
  static_assert(sizeof(Row) == 40);

  // Check the complete directory before loading an index or replacing an installed file.
  static bool validDirectory(const Header& h, unsigned bytes, const uint8_t* directory, unsigned n) {
    unsigned end;
    if (!locate(h, bytes, end) || !directory || n < 16) return false;
    const unsigned entries = readU32(directory + 8);
    if (memcmp(directory, "IKX1", 4) || !entries || entries > limit || readU32(directory + 4) != 40 * entries ||
        40 * entries > n - 16 || 40 * entries > bytes - end - 16 ||
        check(directory + 16, 40 * entries) != readU32(directory + 12))
      return false;
    end += 16 + 40 * entries;
    unsigned nextRegion = 0;
    bool hasHangul = false, hasVariants = false;
    for (unsigned i = 0; i < entries; ++i) {
      Row row;
      memcpy(&row, directory + 16 + 40 * i, sizeof row);
      const unsigned kind = row.kind;
      if (kind > 4 || ((kind >= 3 || nextRegion) && kind != nextRegion)) return false;
      for (const auto& block : row.parts) {
        if (!block.size) {
          if (block.offset || block.hash) return false;
          continue;
        }
        if (!block.fits(bytes) || block.offset < end || block.offset - end != (8 - end % 8) % 8) return false;
        end = block.offset + block.size;
      }
      const auto& index = row.parts[0];
      if (!index.size || index.size > (kind == 1 ? mappedLimit : maxIndex)) return false;
      if (kind == 1) {
        if (hasHangul || !row.parts[1].size || row.parts[2].size) return false;
        hasHangul = true;
      } else if (kind == 2) {
        if (hasVariants) return false;
        hasVariants = true;
      }
      nextRegion = kind == 2 || kind == 3 ? kind + 1 : 0;
    }
    return !nextRegion && end == bytes;
  }

  // A mapped file supplies data. A streaming caller supplies an index loader
  // whose aligned result stays alive at the same address as long as this view.
  using Load = const uint8_t* (*)(void* context, const Entry& index);
  bool open(const Header& h, unsigned bytes, const uint8_t* directory, unsigned n,
            const uint8_t* data, Load load = nullptr, void* context = nullptr) {
    count = syllables = 0;
    alternate = limit;
    if ((!data && !load) || !validDirectory(h, bytes, directory, n)) return false;
    const unsigned entries = readU32(directory + 8);
    for (unsigned i = 0; i < entries; ++i) {
      Row row;
      memcpy(&row, directory + 16 + 40 * i, sizeof row);
      const unsigned kind = row.kind;
      const auto& parts = row.parts;
      const auto& index = parts[0];
      const auto& body = parts[1];
      if (data) {
        for (unsigned j = 1; j < 3; ++j) {
          const auto& block = parts[j];
          if (block.size && check(data + block.offset, block.size) != block.hash) return false;
        }
      }
      const auto* address = data ? data + index.offset : load(context, index);
      if (!address) return false;
      if (kind == 1) {
        Header kr;
        kr.index = index;
        kr.payload = body;
        if (!korean.open(address, index.size, kr)) return false;
        syllables = body.offset;
        continue;
      }
      auto& f = faces[count];
      if (check(address, index.size) != index.hash || !f.card.open(address, index.size) ||
          !f.card.recordsFit(body.size)) return false;
      f.records = body.size && data ? data + body.offset : nullptr;
      f.size = body.size;
      f.start = body.offset;
      f.layout = parts[2];
      if (kind == 2) {
        alternate = count;
      } else if (kind == 3 || kind == 4) {
        const auto& ref = faces[alternate].card.face;
        const auto& form = f.card.face;
        if (form.rangeCount != ref.rangeCount || f.card.glyphs != faces[alternate].card.glyphs ||
            memcmp(form.ranges, ref.ranges, ref.rangeCount * sizeof(inktype::Range)))
          return false;
      }
      ++count;
    }
    return true;
  }
};
}  // namespace freeink::noto::card
