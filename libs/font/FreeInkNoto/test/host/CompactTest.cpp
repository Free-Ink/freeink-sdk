// Compile with two namespaces. The reference uses the full Serif and original Sans tables.
#include <FreeInkNoto.h>
#include <noto/Text.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace n = freeink::noto;
struct Drawing {
  unsigned width, height, advance;
  int left, top;
  std::vector<uint8_t> pixels;
  bool operator==(const Drawing&) const = default;
};

static Drawing draw(bool serif, unsigned style, uint16_t px, unsigned glyph, bool menu, bool gray) {
  auto font = n::font(serif, n::Style(style), px, nullptr, menu ? n::Use::Menu : n::Use::Reader);
  if (gray) font.hint.mono = false;
  n::Glyph box{};
  n::metrics(font, glyph, box);
  Drawing drawing{box.width, box.height, box.advance, box.left, box.top, std::vector<uint8_t>(box.bytes)};
  static freeink::inktype::BandWorkspace<12> bands;
  if (box.bytes && n::draw(font, glyph, box, n::HanRegion::Simplified, bands, drawing.pixels.data(), box.bytes) != box.bytes)
    std::abort();
  return drawing;
}

Drawing original(bool serif, unsigned style, uint16_t px, unsigned glyph, bool menu, bool gray);

#if FREEINK_NOTO_SERIF
Drawing original(bool serif, unsigned style, uint16_t px, unsigned glyph, bool menu, bool gray) {
  return draw(serif, style, px, glyph, menu, gray);
}
#else
static_assert(FREEINK_NOTO_LATIN_SERIF);
int main() {
  std::array<bool, n::extensionFirst> selected{};
  auto include = [&](unsigned from, unsigned to) {
    for (unsigned cp = from; cp <= to; ++cp) {
      const int id = n::glyphFor(cp);
      if (id < 0 || unsigned(id) >= selected.size() || selected[id]) std::abort();
      selected[id] = true;
    }
  };
  include(0x20, 0x7e);
  include(0xa0, 0x17f);
  include(0x18f, 0x18f);
  include(0x259, 0x259);
  include(0x2010, 0x2026);
  include(0xfb00, 0xfb06);
  // The remaining accented Latin letters in the source fonts, including Vietnamese.
  constexpr unsigned accents[][2] = {
      {0x01a0, 0x01a1}, {0x01af, 0x01b0}, {0x01c4, 0x01c6}, {0x01cd, 0x01dc}, {0x01de, 0x01e3},
      {0x01e6, 0x01f0}, {0x01f4, 0x01f5}, {0x01f8, 0x021b}, {0x021e, 0x021f}, {0x1e0c, 0x1e0d},
      {0x1e10, 0x1e13}, {0x1e24, 0x1e25}, {0x1e36, 0x1e37}, {0x1e3a, 0x1e4b}, {0x1e5a, 0x1e5b},
      {0x1e62, 0x1e63}, {0x1e6c, 0x1e71}, {0x1e7c, 0x1e7d}, {0x1e80, 0x1e85}, {0x1e90, 0x1e93},
      {0x1ea0, 0x1ef9}};
  for (const auto& [lo, hi] : accents) include(lo, hi);
  if (n::font(true, n::Style::Regular, 29, &n::ready::other7).ready) std::abort();
  unsigned checked = 0;
  for (unsigned glyph = 0; glyph < n::marksFirst + n::marksCount; ++glyph) {
    const bool useSerif = glyph < selected.size() && selected[glyph];
    if (useSerif != (n::compact::serifSlot(glyph) >= 0)) std::abort();
    auto check = [&](unsigned style, uint16_t px, bool menu = false, bool gray = false) {
      const auto sans = original(false, style, px, glyph, menu, gray);
      const auto serif = useSerif ? original(true, style, px, glyph, menu, gray) : sans;
      if (sans.advance != serif.advance || draw(false, style, px, glyph, menu, gray) != sans ||
          draw(true, style, px, glyph, menu, gray) != serif) {
        std::fprintf(stderr, "glyph %u style %u at %u px menu %d gray %d\n", glyph, style, px, menu, gray);
        std::exit(1);
      }
      ++checked;
    };
    for (unsigned style = 0; style < 4; ++style) {
      for (unsigned px : {17, 23, 29, 33, 40, 46}) check(style, px);
      if (style < 2) {
        for (unsigned px : {17, 21, 25}) check(style, px, true);
        for (unsigned px : {25, 31, 38}) check(style, px, true, true);
      }
    }
  }
  std::printf("%u compact Sans and Serif comparisons passed\n", checked);
}
#endif
