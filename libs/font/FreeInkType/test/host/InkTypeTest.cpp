// Compares compiled outlines with stb_truetype reading the original font, then checks tiles, limits and damaged data.
#include "FreeInkType.h"
#include "InkTypeHint.h"
#include "Fixture.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <random>
#include <vector>

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

using namespace freeink::inktype;

#define CHECK(condition)                                               \
  do {                                                                 \
    if (!(condition)) {                                                \
      printf("line %d: %s\n", __LINE__, #condition);                   \
      exit(1);                                                         \
    }                                                                  \
  } while (0)

static Workspace work;
static Outline outline;

static std::vector<uint32_t> characters(const Face& face) {
  std::vector<uint32_t> out;
  for (unsigned i = 0; i < face.rangeCount; ++i)
    for (uint32_t c = face.ranges[i].first; c <= face.ranges[i].last; ++c) out.push_back(c);
  return out;
}

static void compare(const Face& face, const stbtt_fontinfo& font, const char* name) {
  std::vector<uint8_t> pixels(400000), expected;
  long drawn = 0, total = 0, far = 0;
  for (int px : {8, 13, 29, 47, 130, 300}) {
    const float scale = stbtt_ScaleForMappingEmToPixels(&font, float(px));
    for (uint32_t c : characters(face)) {
      Metrics box;
      const int bytes = draw(work, face, c, px, box, pixels.data(), pixels.size());
      CHECK(bytes >= 0);
      int advance, bearing;
      stbtt_GetCodepointHMetrics(&font, int(c), &advance, &bearing);
      CHECK(abs(box.advance16 - int(advance * scale * 16 + 0.5f)) <= 1 + px / 100);
      if (!bytes) {
        CHECK(stbtt_IsGlyphEmpty(&font, stbtt_FindGlyphIndex(&font, int(c))));
        continue;
      }
      CHECK(bytes == (box.width * box.height + 3) / 4);
      // The box may be larger than the ink, because it covers control points.
      expected.assign(size_t(box.width) * box.height, 0);
      int x0, y0, x1, y1;
      stbtt_GetCodepointBitmapBox(&font, int(c), scale, scale, &x0, &y0, &x1, &y1);
      std::vector<uint8_t> ink(size_t(x1 - x0) * (y1 - y0) + 1);
      stbtt_MakeCodepointBitmap(&font, ink.data(), x1 - x0, y1 - y0, x1 - x0, scale, scale, int(c));
      for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
          const int col = x - box.left, row = y + box.top;
          const int value = ink[size_t(y - y0) * (x1 - x0) + (x - x0)];
          if (col >= 0 && row >= 0 && col < box.width && row < box.height)
            expected[size_t(row) * box.width + col] = uint8_t(value);
          else
            CHECK(value < 64);  // only rounding may fall outside
        }
      for (int y = 0; y < box.height; ++y)
        for (int x = 0; x < box.width; ++x) {
          const int want = expected[size_t(y) * box.width + x], got = pixelAt(pixels.data(), box.width, x, y) * 85;
          total += want || got;
          far += abs(want - got) > 96;
        }
      ++drawn;
    }
  }
  printf("%s: %ld drawings, %.3f%% of pixels differ by more than one shade\n", name, drawn, 100.0 * far / total);
  CHECK(far * 200 < total);  // under 0.5%
}

static void tiles(const Face& face) {
  std::vector<uint8_t> whole(200000), part(200000);
  for (int px : {29, 300}) for (uint32_t c : {uint32_t('g'), uint32_t('W'), uint32_t(0x1EA8)}) {
    Metrics box;
    CHECK(draw(work, face, c, px, box, whole.data(), whole.size()) > 0);
    for (int y = 0; y < box.height; y += 37)
      for (int x = 0; x < box.width; x += 53) {
        const Region area{x, y, box.width - x < 53 ? box.width - x : 53, box.height - y < 37 ? box.height - y : 37};
        CHECK(drawRegion(work, face, c, px, area, part.data(), part.size()) > 0);
        for (int v = 0; v < area.height; ++v)
          for (int u = 0; u < area.width; ++u)
            CHECK(pixelAt(part.data(), area.width, u, v) == pixelAt(whole.data(), box.width, x + u, y + v));
      }
    CHECK(drawRegion(work, face, c, px, {0, 0, box.width + 1, 1}, part.data(), part.size()) < 0);
    CHECK(drawRegion(work, face, c, px, {-1, 0, 1, 1}, part.data(), part.size()) < 0);
  }
}

static void kerningPairs(const Face& face, const stbtt_fontinfo& font) {
  const auto all = characters(face);
  int kerned = 0;
  const double em = 1 / stbtt_ScaleForMappingEmToPixels(&font, 1);
  for (uint32_t a : all)
    for (uint32_t b : all) {
      if (a == 0xAD || b == 0xAD) continue;  // invisible
      const double want = stbtt_GetCodepointKernAdvance(&font, int(a), int(b)) * 1000 / em;
      const double got = kerning(face, a, b, 1000) / 16.0;
      CHECK(want - got <= 2.01 && got - want <= 2.01);
      kerned += got != 0;
    }
  printf("%d kerned pairs\n", kerned);
  CHECK(kerned > 1000);
  CHECK(kerning(face, 'A', 'V', 29) < 0 && kerning(face, 'A', 'V', 29) == kerningGlyphs(face, lookup(face, 'A'), lookup(face, 'V'), 29));
  CHECK(kerning(face, 'A', 0x10FFFF, 29) == 0 && kerning(face, 0x10FFFF, 'V', 29) == 0);
  CHECK(kerning(face, 'A', 'V', 0) == 0 && kerning(face, 'A', 'V', MAX_PPEM + 1) == 0 && kerning(face, 'A', 'V', MAX_PPEM) < 0);
}

static void ligatures(const Face& face) {
  const uint32_t text[] = {'o', 'f', 'f', 'i', 'f', 'l', 'f'};
  int used = 0;
  CHECK(glyphAt(face, text, 7, used) == lookup(face, 'o') && used == 1);
  CHECK(glyphAt(face, text + 1, 6, used) == lookup(face, 0xFB03) && used == 3);
  CHECK(glyphAt(face, text + 1, 2, used) == lookup(face, 0xFB00) && used == 2);  // the text ends after ff
  CHECK(glyphAt(face, text + 4, 3, used) == lookup(face, 0xFB02) && used == 2);
  CHECK(glyphAt(face, text + 6, 1, used) == lookup(face, 'f') && used == 1);
  CHECK(glyphAt(face, text, 0, used) == -1);
  const uint32_t missing = 0x10FFFF;
  CHECK(glyphAt(face, &missing, 1, used) == -1 && used == 1);
}

static void hinting(const Face& face) {
  std::vector<uint8_t> pixels(20000), plain(20000);
  long hinted = 0, changed = 0;
  for (int px = 8; px <= 64; ++px)
    for (uint32_t c : characters(face)) {
      Metrics a, b;
      const int index = lookup(face, c);
      const int bytes = drawHinted(work, outline, face, index, px, a, pixels.data(), pixels.size());
      CHECK(bytes == drawGlyph(work, face, index, px, b, plain.data(), plain.size()));
      CHECK(bytes >= 0 && a.left == b.left && a.top == b.top && a.width == b.width && a.height == b.height);
      hinted += bytes > 0;
      changed += memcmp(pixels.data(), plain.data(), size_t(bytes)) != 0;
    }
  CHECK(changed * 10 > hinted * 9);
  // Flat and round letters end on the same row, and the x-height is one row too.
  for (int px = 17; px <= 46; ++px) {
    int top = -1000;
    for (char c : {'x', 'o', 'e', 's', 'z', 'n'}) {
      Metrics box;
      CHECK(drawHinted(work, outline, face, lookup(face, uint32_t(c)), px, box, pixels.data(), pixels.size()) > 0);
      int first = box.height, last = 0;
      for (int y = 0; y < box.height; ++y)
        for (int x = 0; x < box.width; ++x)
          if (pixelAt(pixels.data(), box.width, x, y) >= 2) {
            if (y < first) first = y;
            last = y + 1;
          }
      CHECK(box.top - last == 0);
      if (top == -1000) top = box.top - first;
      CHECK(box.top - first == top);
    }
  }
  Metrics box;
  CHECK(drawHinted(work, outline, face, -1, 29, box, pixels.data(), pixels.size()) == -1);
  CHECK(drawHinted(work, outline, face, lookup(face, 'g'), 29, box, pixels.data(), 3) == -2);
  CHECK(drawHinted(work, outline, face, lookup(face, 'g'), 200, box, pixels.data(), pixels.size()) > 0);  // without hinting
}

static void limits(const Face& face) {
  Metrics box;
  uint8_t pixels[512];
  memset(pixels, 0xA5, sizeof pixels);
  const int bytes = draw(work, face, 'g', 29, box, pixels, sizeof pixels);
  CHECK(bytes > 0 && pixels[bytes] == 0xA5);
  CHECK(draw(work, face, 'g', 29, box, pixels, size_t(bytes) - 1) == -2);
  CHECK(draw(work, face, ' ', 29, box, pixels, sizeof pixels) == 0 && box.advance16 > 0);
  CHECK(draw(work, face, 0x10FFFF, 29, box, pixels, sizeof pixels) == -1);
  CHECK(draw(work, face, 'g', 0, box, pixels, sizeof pixels) == -1);
  CHECK(draw(work, face, 'g', MAX_PPEM + 1, box, pixels, sizeof pixels) == -1);
  CHECK(draw(work, face, 'g', 29, box, nullptr, 0) == -1);
  CHECK(measureGlyph(face, -1, 29, box) == -1);
  CHECK(measure(face, 'g', MAX_PPEM, box) >= 0 && box.width > 0);
}

// Damaged outlines may draw badly or be refused, but must stay inside their memory. Exact-size heap
// copies let the address sanitizer see any read past the end.
static void damaged(const Face& face) {
  std::mt19937 random(1);
  std::vector<uint8_t> pixels(4096);
  long refused = 0, count = 0;
  for (unsigned b = 0; b < face.bankCount; ++b) {
    const Bank& good = face.banks[b];
    unsigned refs = 0;
    for (unsigned i = 0; i < good.glyphs; ++i) {
      const unsigned end = good.shapes[i].offset() + 5 * good.shapes[i].count();
      if (end > refs) refs = end;
    }
    for (int round = 0; round < 60; ++round) {
      std::vector<uint8_t> geometry(good.geometry, good.geometry + good.length), places(good.refs, good.refs + refs);
      for (int i = 0; i < 40 * (round % 8 + 1); ++i) geometry[random() % geometry.size()] = uint8_t(random());
      for (int i = 0; i < round; ++i) places[random() % places.size()] = uint8_t(random());
      const Bank bad{good.shapes, places.data(), geometry.data(), good.length, good.glyphs};
      Face copy = face;
      copy.banks = &bad;
      copy.bankCount = 1;
      for (int i = 0; i < good.glyphs; i += 1 + int(random() % 3)) {
        Metrics box;
        refused += drawGlyph(work, copy, i, 20 + round % 30, box, pixels.data(), pixels.size()) < 0;
        refused += drawHinted(work, outline, copy, i, 20 + round % 30, box, pixels.data(), pixels.size()) < 0;
        count += 2;
      }
    }
    break;  // every bank shares this format
  }
  CHECK(refused > 0);
  printf("%ld damaged drawings stayed in bounds, %ld refused\n", count, refused);
}

int main(int argc, char** argv) {
  CHECK(argc == 2);
  std::ifstream file(argv[1], std::ios::binary);
  const std::vector<uint8_t> data{std::istreambuf_iterator<char>(file), {}};
  stbtt_fontinfo font;
  CHECK(!data.empty() && stbtt_InitFont(&font, data.data(), 0));
  CHECK(fixture::all.bankCount > 1);
  compare(fixture::latin, font, "TrueType");
  compare(fixture::cubic, font, "CFF");
  compare(fixture::all, font, "every character, several banks");
  tiles(fixture::latin);
  kerningPairs(fixture::latin, font);
  CHECK(fixture::cubic.kerning == nullptr && kerning(fixture::cubic, 'A', 'V', 29) == 0);
  ligatures(fixture::latin);
  hinting(fixture::latin);
  hinting(fixture::cubic);
  limits(fixture::latin);
  damaged(fixture::latin);
}
