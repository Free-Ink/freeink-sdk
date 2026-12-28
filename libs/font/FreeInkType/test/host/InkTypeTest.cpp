// Compares compiled outlines with stb_truetype reading the original font, then checks tiles, limits and damaged data.
#include "FreeInkType.h"
#include "InkTypeCard.h"
#include "Fixture.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <random>
#include <string>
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

static std::vector<uint32_t> load(const std::string& path) {
  std::ifstream file(path, std::ios::binary);
  const std::vector<char> bytes{std::istreambuf_iterator<char>(file), {}};
  CHECK(!bytes.empty() && bytes.size() % 4 == 0);
  std::vector<uint32_t> words(bytes.size() / 4);
  memcpy(words.data(), bytes.data(), bytes.size());
  return words;
}

// A file draws and kerns exactly like the header, and damaged files stay inside their memory.
static void files(const std::string& path, const Face& face, bool damage) {
  const auto words = load(path);
  const auto* data = reinterpret_cast<const uint8_t*>(words.data());
  const size_t length = words.size() * 4;
  FaceFile file;
  CHECK(file.open(data, length));
  CHECK(!FaceFile().open(data, length - 4) && !FaceFile().open(data + 1, length) && !FaceFile().open(nullptr, 0));
  CHECK(file.face.ascent == face.ascent && file.face.descent == face.descent && file.face.lineGap == face.lineGap);
  const auto all = characters(face);
  CHECK(characters(file.face) == all);
  std::vector<uint8_t> a(20000), b(20000);
  for (uint32_t c : all) {
    Metrics x, y;
    const int index = lookup(face, c), size = drawHinted(work, outline, face, index, 29, x, a.data(), a.size());
    CHECK(lookup(file.face, c) == index && drawHinted(work, outline, file.face, index, 29, y, b.data(), b.size()) == size);
    CHECK(x.advance16 == y.advance16 && x.left == y.left && x.top == y.top && !memcmp(a.data(), b.data(), size_t(size)));
    for (uint32_t d : {uint32_t('A'), uint32_t('V'), uint32_t('o'), uint32_t('.')})
      CHECK(kerning(face, c, d, 29) == kerning(file.face, c, d, 29) && kerning(face, d, c, 29) == kerning(file.face, d, c, 29));
  }
  const uint32_t text[] = {'f', 'f', 'i'};
  int used, other;
  CHECK(glyphAt(face, text, 3, used) == glyphAt(file.face, text, 3, other) && used == 3 && other == 3);
  if (!damage) return;
  std::mt19937 random(2);
  int opened = 0;
  for (int round = 0; round < 3000; ++round) {
    auto bad = words;
    auto* bytes = reinterpret_cast<uint8_t*>(bad.data());
    for (int i = 0; i <= round % 4; ++i) bytes[random() % (round % 3 ? length : 700)] = uint8_t(random());
    FaceFile f;
    if (!f.open(bytes, length)) continue;
    ++opened;
    for (int i = 0; i < 40; ++i) {
      const uint32_t c = all[random() % all.size()], d = all[random() % all.size()];
      Metrics box;
      drawHinted(work, outline, f.face, lookup(f.face, c), 20 + i % 20, box, a.data(), a.size());
      kerning(f.face, c, d, 29);
      glyphAt(f.face, text, 3, used);
    }
  }
  CHECK(opened > 500 && opened < 2990);
  printf("%d of 3000 damaged files opened and stayed in bounds\n", opened);
}

// A card font draws, kerns and joins like the header. Glyphs are numbered differently.
static void cards(const std::string& path, const Face& face, bool damage) {
  const auto index = load(path + ".card"), records = load(path + ".glyphs");
  const auto* data = reinterpret_cast<const uint8_t*>(index.data());
  const auto* bytes = reinterpret_cast<const uint8_t*>(records.data());
  const size_t length = index.size() * 4, size = records.size() * 4;
  CardFace card;
  CHECK(card.open(data, length));
  CHECK(card.recordsFit(size) && !card.recordsFit(size - 1) && !card.recordsFit(size + 1));
  CHECK(!CardFace().open(data, length - 4) && !CardFace().open(data + 1, length) && !CardFace().open(nullptr, 0));
  const auto all = characters(face);
  std::vector<uint8_t> a(20000), b(20000);
  int drawn = 0;
  for (uint32_t c : all) {
    if (c >= 0x110000) continue;
    Metrics x, y;
    const int glyph = lookup(card.face, c), wanted = drawGlyph(work, face, lookup(face, c), 29, x, a.data(), a.size());
    CHECK(glyph >= 0 && card.advance16(unsigned(glyph), 29) == x.advance16);
    uint32_t at;
    unsigned bytesUsed;
    if (!card.place(glyph, at, bytesUsed)) {
      CHECK(wanted == 0);
      continue;
    }
    CHECK(at + bytesUsed <= size);
    CardGlyph one;
    CHECK(one.open(card, bytes + at, bytesUsed));
    // Hinting can depend on the order of the contours, which differs, so only its size is compared.
    CHECK(drawHinted(work, outline, one.face, 0, 29, y, b.data(), b.size()) == wanted);
    CHECK(drawGlyph(work, one.face, 0, 29, y, b.data(), b.size()) == wanted);
    static LargeWorkspace large;
    for (const int px : {8, 17, 29, 46, 90}) {
      const int usual = drawGlyph(work, one.face, 0, px, y, b.data(), b.size());
      std::vector<uint8_t> once(b.size());
      const int whole = drawGlyph(large, one.face, 0, px, y, once.data(), once.size());
      CHECK(whole == (usual > 0 && y.width > CONTOUR_WIDTH ? -1 : usual));
      CHECK(whole <= 0 || !memcmp(once.data(), b.data(), usual));
    }
    CHECK(drawGlyph(work, one.face, 0, 29, y, b.data(), b.size()) == wanted);
    CHECK(x.left == y.left && x.top == y.top && x.width == y.width && !memcmp(a.data(), b.data(), size_t(wanted)));
    ++drawn;
    for (uint32_t d : {uint32_t('A'), uint32_t('V'), uint32_t('o'), uint32_t('.')}) {
      const int other = lookup(card.face, d);
      CHECK(kerning(face, c, d, 29) == card.kerning(glyph, other, 29) && kerning(face, d, c, 29) == card.kerning(other, glyph, 29));
    }
  }
  CHECK(drawn > 100);
  const uint32_t text[] = {'f', 'f', 'i'};
  int used;
  CHECK(glyphAt(card.face, text, 3, used) >= 0 && used == 3);
  if (!damage) return;
  std::mt19937 random(3);
  int opened = 0;
  for (int round = 0; round < 3000; ++round) {
    auto bad = index;
    auto* p = reinterpret_cast<uint8_t*>(bad.data());
    for (int i = 0; i <= round % 4; ++i) p[random() % (round % 3 ? length : 700)] = uint8_t(random());
    CardFace f;
    if (!f.open(p, length)) continue;
    ++opened;
    for (int i = 0; i < 40; ++i) {
      const int glyph = lookup(f.face, all[random() % all.size()]);
      f.kerning(glyph, lookup(f.face, all[random() % all.size()]), 29);
      f.advance16(unsigned(glyph), 29);
      glyphAt(f.face, text, 3, used);
      uint32_t at;
      unsigned count;
      if (!f.place(glyph, at, count) || at > size || count > size - at || at & 3) continue;
      std::vector<uint32_t> record((count + 3) / 4);
      memcpy(record.data(), bytes + at, count);
      auto* q = reinterpret_cast<uint8_t*>(record.data());
      if (i & 1) q[random() % count] = uint8_t(random());
      CardGlyph one;
      Metrics box;
      if (one.open(f, q, count)) drawHinted(work, outline, one.face, 0, 20 + i % 20, box, a.data(), a.size());
    }
  }
  CHECK(opened > 500 && opened < 2990);
  printf("%d of 3000 damaged card fonts opened and stayed in bounds\n", opened);
}

int main(int argc, char** argv) {
  CHECK(argc == 3);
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
  files(std::string(argv[2]) + "/latin.bin", fixture::latin, true);
  files(std::string(argv[2]) + "/all.bin", fixture::all, false);
  cards(std::string(argv[2]) + "/latin", fixture::latin, true);
  cards(std::string(argv[2]) + "/all", fixture::all, false);
  const auto filled = load(std::string(argv[2]) + "/filled.card");
  CardFace card;
  CHECK(card.open(reinterpret_cast<const uint8_t*>(filled.data()), filled.size() * 4));
  CHECK(lookup(card.face, 'A') >= 0 && lookup(card.face, 0x2654) >= 0);  // the second from the fallback font
}
