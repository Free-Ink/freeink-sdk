#pragma once
#include <string.h>

#include <noto/HanCodec.h>
#include <noto/HanRaster.h>

// A mapped index and a single caller-owned block. No linked HanData.h is needed.
namespace freeink::noto::card {
constexpr unsigned keyCount = 21531, blocks = (keyCount + 31) / 32;
// Two spacing characters follow the 11,172 Hangul syllables. Neither needs a stored outline.
constexpr unsigned ideographicSpace = keyCount + 11172, hangulFiller = ideographicSpace + 1;
constexpr bool blank(unsigned key) { return key == ideographicSpace || key == hangulFiller; }
constexpr unsigned maxBlock = 2040, maxIndex = 128 * 1024;
constexpr unsigned headerBytes = 144, mappedLimit = 8 * 1024 * 1024;
constexpr uint8_t standalone = 4, shared = 0x84;
constexpr unsigned referenceTag = 0x31464552;  // REF1

inline unsigned readU32(const uint8_t* p) {
  uint32_t v;
  memcpy(&v, p, sizeof v);
  return v;
}

inline unsigned check(const uint8_t* p, unsigned n) {
  uint32_t h = 2166136261u;
  for (unsigned i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
  return h | 1;
}

// A one-unit ordinary record points to a full record earlier in the file.
// Resolve it once. Reject a target starting with referenceTag before drawing.
inline bool resolveReference(const uint8_t* record, uint32_t& position, unsigned& bytes) {
  if (!record || bytes != 8 || readU32(record) != referenceTag || position < headerBytes) return false;
  const unsigned value = readU32(record + 4);
  const unsigned back = (value >> 8) * 8u, length = (value & 255u) * 8u;
  if (length < 16 || back < length || back > position - headerBytes) return false;
  position -= back;
  bytes = length;
  return true;
}

struct Entry {
  uint32_t offset = 0, size = 0, hash = 0;
  bool fits(unsigned length, unsigned first = headerBytes) const {
    return offset >= first && !(offset & 3) && size && hash && offset <= length && size <= length - offset;
  }
  bool read(const uint8_t* p, unsigned length) {
    offset = readU32(p);
    size = readU32(p + 4);
    hash = readU32(p + 8);
    return fits(length);
  }
};

// The first 116 bytes describe the ordinary faces in both v3 and v4.
// The record area ends at EOF in v3 and at the regional index in v4.
struct PrimaryDirectory {
  char magic[8];
  Entry index;
  Entry tables[4];
  struct {
    uint32_t offset, length;
  } faces[4];
  uint32_t glyphs[4];
  uint8_t extension[28];

  bool valid(unsigned first, unsigned end) const {
    if (!faces[0].length || !index.fits(end, first) || index.size > maxIndex || (end & 7)) return false;
    for (unsigned i = 4; i-- > 0;) {
      const auto& face = faces[i];
      if (!face.length) {
        if (glyphs[i] || tables[i].size) return false;
        continue;
      }
      if ((face.offset & 3) || face.offset > index.size || face.length > index.size - face.offset ||
          glyphs[i] < index.offset + index.size || (glyphs[i] & 7) || glyphs[i] > end) return false;
      end = glyphs[i];
    }
    unsigned start = index.offset + index.size;
    for (const auto& layout : tables) {
      if (!layout.size) continue;
      if (!layout.fits(end, start)) return false;
      start = layout.offset + layout.size;
    }
    return true;
  }
};
static_assert(sizeof(PrimaryDirectory) == headerBytes);

struct Header {
  Entry index, payload;
  unsigned region = 0;
  bool companions = false;
  bool open(const uint8_t* data, unsigned n, unsigned fileSize, unsigned indexLimit = maxIndex) {
    if (!data || n < headerBytes || fileSize < headerBytes || memcmp(data, "INKFONT", 7)) return false;
    // Version 4 sets bit 7 for files with shared ordinary records. A standalone Han bank has none.
    if (data[7] != (readU32(data + 12) ? shared : standalone)) return false;
    if (data[7] == standalone) {
      for (unsigned i = 8; i < 116; ++i)
        if (data[i]) return false;
    }
    region = readU32(data + 140) & 255;
    companions = readU32(data + 140) & 256;
    if (region >= 3 || readU32(data + 140) >= 512 || !index.read(data + 116, fileSize) ||
        index.size > indexLimit || !payload.read(data + 128, fileSize) || payload.offset < index.offset + index.size ||
        payload.size > 1u << 24 || (!companions && payload.offset + payload.size != fileSize)) return false;
    if (data[7] == standalone) return true;
    Entry primary;
    return primary.read(data + 8, index.offset) && primary.size <= maxIndex && readU32(data + 72);
  }
};

// Keys follow the same sparse order as the SDK's Unicode ranges.
inline unsigned keyFor(unsigned cp) {
  if (cp == 0x3000) return ideographicSpace;
  if (cp == 0x3164) return hangulFiller;
  if (cp >= 0x4e00 && cp <= 0x9fef) return cp - 0x4e00;
  struct Range {
    uint16_t lo, hi, id;
  };
  constexpr Range extras[] = {{0x3001, 0x3029, 25072}, {0x302e, 0x3030, 25113}, {0x3033, 0x303f, 25116},
                              {0x3041, 0x3096, 25129}, {0x309b, 0x30ff, 25215}, {0x3105, 0x312f, 25316},
                              {0x3131, 0x3163, 25359}, {0x3165, 0x318e, 25410}, {0x31f0, 0x31ff, 25452},
                              {0xff01, 0xff9f, 25468}};
  for (auto r : extras)
    if (cp >= r.lo && cp <= r.hi) return r.id - 4096 + cp - r.lo;
  return keyCount;
}

template <unsigned Points>
struct Drawing {
  unsigned points, strokes;
  int16_t x[Points], y[Points], low[36], high[36];
  uint8_t kind[36];
};

using Outline = Drawing<256>;
using DisplayOutline = Drawing<512>;

struct Locations {
  const uint8_t* data;
  bool wide;
  unsigned operator[](unsigned i) const {
    if (wide) return readU32(data + 4 * i);
    uint16_t value;
    memcpy(&value, data + 2 * i, 2);
    return value;
  }
};

struct Tables {
  const uint16_t *prefix, *limits, *offsets;
  Locations shapeOffsets;
  const uint8_t *symbols, *components, *shapes;
  const uint32_t* spans;
  unsigned componentCount, shapeCount, symbolCount, directShapes, grid, componentsSize, shapesSize;
};

template <class OutlineType>
class ComponentIndex {
  components::Decoder<Tables, OutlineType> decoder{};
  static constexpr bool mapped = sizeof(OutlineType::x) > sizeof(Outline::x);
  const uint8_t *directory = nullptr, *masks = nullptr;
  static unsigned location(const uint8_t* p) { return p[0] + 256u * p[1] + 65536u * p[2]; }

 public:
  // The 4-byte aligned, little-endian index must outlive the view.
  bool open(const uint8_t* data, unsigned n, const Header& file) {
    masks = directory = nullptr;
    if (!data || (uintptr_t(data) & 3) || n < 40 || file.index.size != n) return false;
    const bool wide = mapped && !memcmp(data, "HNW1", 4);
    if (n > (wide ? mappedLimit : maxIndex) || (!wide && memcmp(data, "HNC1", 4)) || readU32(data + 4) != n ||
        readU32(data + 36) != file.payload.size || file.payload.size < 4 || check(data, n) != file.index.hash)
      return false;
    auto& t = decoder;
    t.grid = readU32(data + 8);
    t.symbolCount = readU32(data + 12);
    t.componentCount = readU32(data + 16);
    t.shapeCount = readU32(data + 20);
    t.directShapes = readU32(data + 24);
    t.componentsSize = readU32(data + 28);
    t.shapesSize = readU32(data + 32);
    if (!t.grid || t.grid > 64 || !t.symbolCount || t.symbolCount > 65535 || t.componentCount > 65535 ||
        t.shapeCount > 65535 || t.directShapes > t.shapeCount || t.componentsSize > n || t.shapesSize > n)
      return false;
    const unsigned groups = (t.componentCount + 7) / 8;
    constexpr unsigned fields = components::Delta + 1;
    if (40 + groups * 4 + fields * (64 + 8 + 8) * 2 + t.shapeCount * (wide ? 4 : 2) + t.symbolCount + t.componentsSize +
            t.shapesSize + 3 * (blocks + 1) + 4 * blocks !=
        n)
      return false;
    t.spans = reinterpret_cast<const uint32_t*>(data + 40);
    t.prefix = reinterpret_cast<const uint16_t*>(t.spans + groups);
    t.limits = t.prefix + fields * 64;
    t.offsets = t.limits + fields * 8;
    t.shapeOffsets = {reinterpret_cast<const uint8_t*>(t.offsets + fields * 8), wide};
    t.symbols = t.shapeOffsets.data + t.shapeCount * (wide ? 4 : 2);
    t.components = t.symbols + t.symbolCount;
    t.shapes = t.components + t.componentsSize;
    const uint8_t* pages = t.shapes + t.shapesSize;
    unsigned prev = 0;
    if (location(pages) != 0) return false;
    for (unsigned i = 1; i <= blocks; i++) {
      unsigned next = location(pages + 3 * i);
      if (next < prev + 5 || next - prev > maxBlock) return false;
      prev = next;
    }
    if (prev != file.payload.size - 4) return false;
    directory = pages;
    masks = pages + 3 * (blocks + 1);
    return true;
  }

  bool has(unsigned key) const { return masks && key < keyCount && (masks[key >> 3] & (1u << (key & 7))); }

  // The offset is relative to the start of the payload.
  bool place(unsigned key, uint32_t& at, unsigned& bytes) const {
    if (!has(key)) return false;
    const auto* p = directory + (key >> 5) * 3;
    at = location(p);
    bytes = location(p + 3) - at;
    return true;
  }

  bool decode(unsigned key, unsigned region, const uint8_t* data, unsigned bytes, OutlineType& out,
              unsigned& hint) const {
    uint32_t at;
    unsigned size;
    if (!data || !place(key, at, size) || bytes != size || readU32(data) != readU32(masks + 4 * (key >> 5))) return false;
    auto* source = components::findInPage(data, bytes, key, region);
    return decoder.decode(data, data + bytes, source, out, hint);
  }
};

using Index = ComponentIndex<Outline>;
using DisplayIndex = ComponentIndex<DisplayOutline>;

inline inktype::Metrics metrics(unsigned key, int px) {
  if (px < 1 || px > 512) return {};
  if (blank(key)) return {0, 0, 0, 0, key == ideographicSpace ? px * 16 : (920 * px * 16 + 500) / 1000};
  if (key >= keyCount) return {};
  return han::box(4096 + key, px);
}

// The optional full-size Hangul bank follows Han in a collection. Its
// outlines reach 960 units across while the advance is only 920 units.
inline inktype::Metrics collectionMetrics(unsigned key, int px) {
  if (key < keyCount || blank(key)) return metrics(key, px);
  if (key - keyCount >= 11172 || px < 1 || px > 512) return {};
  auto box = han::box(4096 + key, px, true);
  box.width = (960 * px + 999) / 1000;
  return box;
}

template <int Rows>
int draw(const Index& index, unsigned key, unsigned region, const uint8_t* data, unsigned length, int px, Outline& out,
         inktype::BandWorkspace<Rows>& work, uint8_t* dest, size_t capacity) {
  if (!dest || px < 8 || px > 47 || key >= keyCount) return -1;
  auto m = metrics(key, px);
  const size_t bytes = (m.width * m.height + 3) / 4;
  unsigned hint;
  if (capacity < bytes || !index.decode(key, region, data, length, out, hint)) return -1;
  return han::raster(out, px, m.top, m.width, m.height, work, dest, hint) ? int(bytes) : -1;
}
}  // namespace freeink::noto::card
