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
  static bool validDirectory(const Header& h, unsigned bytes, const uint8_t* directory, unsigned n,
                             Entry* indexes = nullptr) {
    unsigned at;
    if (!locate(h, bytes, at) || !directory || n < 16) return false;
    const unsigned entries = readU32(directory + 8);
    if (memcmp(directory, "IKX2", 4) || !entries || entries > limit || !readU32(directory + 12) ||
        40 * entries > n - 16 || 40 * entries > bytes - at - 16 ||
        check(directory + 8, 8 + 40 * entries) != readU32(directory + 4))
      return false;
    // Ordinary indexes come first, in one aligned span. Bodies and layouts follow in row order.
    const unsigned first = at + 16 + 40 * entries;
    unsigned end = first;
    for (unsigned i = 0; i < entries; ++i) {
      Row row;
      memcpy(&row, directory + 16 + 40 * i, sizeof row);
      const auto& index = row.parts[0];
      if (!index.fits(bytes) || index.size > maxIndex) return false;
      if (row.kind == 1) continue;
      const unsigned length = (index.size + 7) & ~7u;
      if (index.offset != end || bytes - end < length) return false;
      end += length;
    }
    if (end - first > maxIndex) return false;
    const Entry shared{first, end - first, readU32(directory + 12)};
    unsigned nextRegion = 0;
    bool hasHangul = false, hasVariants = false;
    for (unsigned i = 0; i < entries; ++i) {
      Row row;
      memcpy(&row, directory + 16 + 40 * i, sizeof row);
      const unsigned kind = row.kind;
      if (kind > 4 || ((kind >= 3 || nextRegion) && kind != nextRegion)) return false;
      for (unsigned j = kind == 1 ? 0 : 1; j < 3; ++j) {
        const auto& block = row.parts[j];
        if (!block.size) {
          if (block.offset || block.hash) return false;
          continue;
        }
        if (!block.fits(bytes) || block.offset < end || block.offset - end != (8 - end % 8) % 8) return false;
        end = block.offset + block.size;
      }
      if (kind == 1) {
        if (hasHangul || !row.parts[1].size || row.parts[2].size) return false;
        hasHangul = true;
      } else if (kind == 2) {
        if (hasVariants) return false;
        hasVariants = true;
      }
      nextRegion = kind == 2 || kind == 3 ? kind + 1 : 0;
    }
    if (nextRegion || end != bytes) return false;
    if (indexes) *indexes = shared;
    return true;
  }

  // A mapped file supplies data. A streaming caller supplies an index loader
  // whose aligned result stays alive at the same address as long as this view.
  bool open(const Header& h, unsigned bytes, const uint8_t* directory, unsigned n,
            const uint8_t* data, Load load = nullptr, void* context = nullptr) {
    count = syllables = 0;
    alternate = limit;
    Entry shared;
    if ((!data && !load) || !validDirectory(h, bytes, directory, n, &shared)) return false;
    const uint8_t* indexes = nullptr;
    if (shared.size) {
      indexes = data ? data + shared.offset : load(context, shared);
      if (!indexes || check(indexes, shared.size) != shared.hash) return false;
    }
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
      if (kind == 1) {
        const auto* address = data ? data + index.offset : load(context, index);
        Header kr;
        kr.index = index;
        kr.payload = body;
        if (!korean.open(address, index.size, kr, data ? data + body.offset : nullptr, load, context)) return false;
        syllables = body.offset;
        continue;
      }
      const auto* address = indexes + (index.offset - shared.offset);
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
