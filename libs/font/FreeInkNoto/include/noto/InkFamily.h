#pragma once
#include "InkCompanions.h"

// A read-only view for hosts that can map an entire v4 file. A card reader
// instead retains only its active index and fetches records with place().
namespace freeink::noto::card {
class Family {
 public:
  static constexpr unsigned maxExtras = Companions::limit, regional = 1u << 16;
  using Face = Companion;

 private:
  Face primary[4];
  Companions extra;
  const uint8_t* syllables = nullptr;
  const uint8_t* payload = nullptr;

  bool openPrimary(const uint8_t* data, unsigned length) {
    PrimaryDirectory dir;
    memcpy(&dir, data, sizeof(dir));
    const auto& index = dir.index;
    if (index.size && (!dir.valid(headerBytes, length) || check(data + index.offset, index.size) != index.hash))
      return false;
    unsigned end = length;
    for (unsigned style = 4; style-- > 0;) {
      auto& f = primary[style];
      f.records = nullptr;
      f.start = f.size = 0;
      f.layout = {};
      const auto& face = dir.faces[style];
      if (!face.length) continue;
      const unsigned base = dir.glyphs[style];
      if (!f.card.open(data + index.offset + face.offset, face.length) || !f.card.recordsFit(end - base)) return false;
      f.records = data + base;
      f.start = base;
      f.size = end - base;
      f.layout = dir.tables[style];
      if (f.layout.size && check(data + f.layout.offset, f.layout.size) != f.layout.hash) return false;
      end = base;
    }
    return true;
  }

 public:
  DisplayIndex bank;
  unsigned region = 0;
  Family() = default;
  Family(const Family&) = delete;
  Family& operator=(const Family&) = delete;

  // Memory and the Family object must remain at their original addresses.
  bool open(const uint8_t* data, unsigned bytes) {
    payload = syllables = nullptr;
    extra.count = 0;
    extra.alternate = maxExtras;
    Header h;
    if (!h.open(data, bytes, bytes) || !bank.open(data + h.index.offset, h.index.size, h, data + h.payload.offset) ||
        check(data + h.payload.offset, h.payload.size) != h.payload.hash || !openPrimary(data, h.index.offset))
      return false;
    if (h.companions) {
      unsigned start;
      if (!Companions::locate(h, bytes, start) ||
          !extra.open(h, bytes, data + start, bytes - start, data)) return false;
      if (extra.syllables) syllables = data + extra.syllables;
    }
    payload = data + h.payload.offset;
    region = h.region;
    return true;
  }

  int lookup(unsigned style, unsigned cp) const {
    if (!payload || style >= 4 || cp > 0x10ffff) return -1;
    const auto key = keyFor(cp);
    if (blank(key) || bank.has(key)) return int(regional + key);
    if (syllables && cp >= 0xac00 && cp <= 0xd7a3 && extra.korean.has(cp - 0xac00))
      return int(regional + keyCount + cp - 0xac00);
    auto& p = primary[style];
    if (p.records) {
      int g = inktype::lookup(p.card.face, cp);
      if (g >= 0) return g;
    }
    for (unsigned i = 0; i < extra.count; i++) {
      int g = inktype::lookup(extra.faces[i].card.face, cp);
      if (g >= 0) return int(((2 + i) << 16) + g);
    }
    return -1;
  }

  bool hasRegions(unsigned glyph) const {
    if (!payload) return false;
    if (glyph >= regional && glyph < regional + keyCount) return bank.has(glyph - regional);
    return extra.alternate < extra.count && (glyph >> 16) == 2 + extra.alternate;
  }

  int kern(unsigned style, int a, int b, int px) const {
    if (!payload || style >= 4 || !primary[style].records || unsigned(a) >= regional || unsigned(b) >= regional ||
        px < 1 || px > 512)
      return 0;
    return primary[style].card.kerning(a, b, px);
  }

  const Face* face(unsigned style, unsigned g, unsigned form) const {
    if (!payload || style >= 4) return nullptr;
    if (g < regional) return primary[style].records && g < primary[style].card.glyphs ? &primary[style] : nullptr;
    unsigned i = (g >> 16) - 2;
    if (form > 2) return nullptr;
    if (i == extra.alternate) i += form;
    return i < extra.count ? extra.faces + i : nullptr;
  }

  bool decode(unsigned key, unsigned script, DisplayOutline& out, unsigned& hint) const {
    uint32_t offset;
    unsigned bytes;
    if (!payload) return false;
    if (key < keyCount)
      return bank.place(key, offset, bytes) && bank.decode(key, script, payload + offset, bytes, out, hint);
    key -= keyCount;
    return syllables && key < 11172 && extra.korean.place(key, offset, bytes) &&
           extra.korean.decode(key, script, syllables + offset, bytes, out, hint);
  }
};
}  // namespace freeink::noto::card
