#pragma once
#include <string.h>

#include <string_view>

#include "Config.h"
#include "FreeInkType.h"
#include "HanRaster.h"
#if FREEINK_NOTO_CJK
#include "HanCodec.h"
#include "HanData.h"
#endif

// Han and kana. Each drawing combines shared components and individual contours.
// Characters whose shape depends on the region have one drawing for each.

namespace freeink {
namespace noto {

enum class HanRegion : uint8_t { Simplified, Traditional, Japanese };

namespace han {
constexpr unsigned first = 4096;
constexpr unsigned count = 21531;
constexpr unsigned maxPixels = 47;
constexpr unsigned maxBytes = 900;

constexpr bool same(std::string_view tag, std::string_view lower) {
  if (tag.size() != lower.size()) return false;
  for (size_t i = 0; i < tag.size(); ++i) {
    char c = tag[i];
    if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    if (c != lower[i]) return false;
  }
  return true;
}

// Region whose shapes suit a BCP 47 language tag. Korean has no drawings of its own: its forms are
// mostly those of Japanese print. Other languages use the simplified shapes.
constexpr HanRegion region(std::string_view language) {
  auto part = [&]() {
    const auto n = language.find_first_of("-_");
    const auto token = language.substr(0, n);
    language.remove_prefix(n == language.npos ? language.size() : n + 1);
    return token;
  };
  const auto lang = part();
  if (same(lang, "ja") || same(lang, "ko")) return HanRegion::Japanese;
  if (!same(lang, "zh") && !same(lang, "cmn") && !same(lang, "yue")) return HanRegion::Simplified;
  while (!language.empty()) {
    const auto token = part();
    if (token.size() < 2) break;
    if (same(token, "hant") || same(token, "tw") || same(token, "hk") || same(token, "mo"))
      return HanRegion::Traditional;
    if (same(token, "hans") || same(token, "cn") || same(token, "sg")) return HanRegion::Simplified;
  }
  return same(lang, "yue") ? HanRegion::Traditional : HanRegion::Simplified;
}

#if FREEINK_NOTO_CJK
// Bars and gaps keep two corners. Curves keep every point, with the on-curve flag in the low bit of x.
struct Outline {
  unsigned points, strokes;
  int16_t x[maxPoints], y[maxPoints];
  int16_t low[maxStrokes], high[maxStrokes];
  uint8_t kind[maxStrokes];  // 0 is a bar, 1 a gap, otherwise one more than the points.
};

struct LinkedTables {
  static constexpr auto& prefix = han::prefix;
  static constexpr auto& limits = han::limits;
  static constexpr auto& offsets = han::offsets;
  static constexpr auto& symbols = han::symbols;
  static constexpr auto& components = han::components;
  static constexpr auto& spans = han::spans;
  static constexpr auto& shapes = han::shapes;
  static constexpr auto& shapeOffsets = han::shapeOffsets;
  static constexpr auto& componentCount = han::componentCount;
  static constexpr auto& shapeCount = han::shapeCount;
  static constexpr auto& symbolCount = han::symbolCount;
  static constexpr auto& directShapes = han::directShapes;
  static constexpr auto& grid = han::grid;
  static constexpr unsigned componentsSize = sizeof(components);
  static const uint8_t* curve(unsigned id, unsigned& bytes) {
    const unsigned at = shapeOffsets[id];
    if (at >= sizeof(shapes)) return nullptr;
    bytes = sizeof(shapes) - at;
    return shapes + at;
  }
};

inline const uint8_t* find(unsigned glyph, HanRegion region) {
  const unsigned key = glyph - first;
  if (key >= count) return nullptr;
  const auto* p = pages + 3 * (key >> 5);
  const unsigned offset = p[0] | (p[1] << 8) | (p[2] << 16);
  if (offset >= sizeof(payload)) return nullptr;
  return noto::components::findInPage(payload + offset, sizeof(payload) - offset, key, unsigned(region));
}

inline bool decode(const uint8_t* source, Outline& out, unsigned& hint) {
  constexpr noto::components::Decoder<LinkedTables, Outline> decoder{};
  return decoder.decode(payload, payload + sizeof(payload), source, out, hint);
}

inline Outline scratch;  // Kept off the render stack.

// Some bold outlines exceed 24 crossings. Use one scan converter for both weights when the workspace fits.
constexpr int maxCrossings = 28;

template <int Rows>
int draw(const uint8_t* source, unsigned px, int top, int width, int height, inktype::BandWorkspace<Rows>& work,
         uint8_t* pixels, size_t capacity) {
  const size_t bytes = size_t(width * height + 3) / 4;
  unsigned hint;
  if (bytes > capacity || !decode(source, scratch, hint)) return -1;
  constexpr int crossings = Rows > 1 ? maxCrossings : inktype::MAX_HITS;
  static_assert(inktype::BandWorkspace<Rows>::capacity >= crossings);
  return raster<Rows, crossings>(scratch, px, top, width, height, work, pixels, hint) ? int(bytes) : -1;
}
#else
inline const uint8_t* find(unsigned, HanRegion) { return nullptr; }
#endif
}  // namespace han
}  // namespace noto
}  // namespace freeink
