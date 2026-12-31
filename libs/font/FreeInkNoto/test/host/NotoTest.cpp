// Draws every glyph and checks its size, its limits and that both workspaces agree.
#include <FreeInkNoto.h>
#include <noto/HanBold.h>
#include <noto/MarkAnchors.h>
#include <noto/SymbolData.h>
#include <noto/Text.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <vector>

namespace noto = freeink::noto;
namespace inktype = freeink::inktype;

#define CHECK(ok, ...)                              \
  do {                                              \
    if (!(ok)) {                                    \
      std::printf("%s:%d: ", __FILE__, __LINE__);   \
      std::printf(__VA_ARGS__);                     \
      std::puts("");                                \
      std::exit(1);                                 \
    }                                               \
  } while (0)

// Changes only when a drawing or an advance does.
static constexpr uint64_t EXPECTED_DIGEST =
    FREEINK_NOTO_SLIM ? 0x0669bd388524dc0eull : FREEINK_NOTO_PARTIAL ? 0x78a182c587f097d0ull : 0x3dfad7f0a2e711b2ull;
static uint64_t digest = 1469598103934665603ull;
static void add(const void* data, size_t bytes) {
  const auto* p = static_cast<const uint8_t*>(data);
  while (bytes--) digest = (digest ^ *p++) * 1099511628211ull;
}

static unsigned drawAll(const noto::Font& font, unsigned from, unsigned to, noto::HanRegion region) {
  static inktype::BandWorkspace<12> fast;
  static inktype::BandWorkspace<1> small;
  static inktype::BandWorkspace<2> twoRows;
  unsigned drawn = 0;
  for (unsigned glyph = from; glyph < to; ++glyph) {
    noto::Glyph box{};
    noto::metrics(font, glyph, box);
    CHECK(box.bytes == (box.width * box.height + 3) / 4, "glyph %u: box", glyph);
    add(&box.advance, sizeof box.advance);
    if (!box.bytes) continue;
    if (font.isReady(glyph)) continue;
    // Exactly the promised size, so the sanitizer catches one byte more.
    std::vector<uint8_t> a(box.bytes), b(box.bytes);
    const int size = noto::draw(font, glyph, box, region, fast, a.data(), a.size());
    if (size < 0 && glyph >= noto::han::first && glyph < noto::hangul::first && !noto::han::find(glyph, region)) continue;
    CHECK(size == box.bytes, "glyph %u at %u: %d bytes, expected %u", glyph, font.size, size, box.bytes);
    CHECK(noto::draw(font, glyph, box, region, small, b.data(), b.size()) == size && a == b, "glyph %u: bands", glyph);
    CHECK(noto::draw(font, glyph, box, region, twoRows, b.data(), b.size()) == size && a == b, "glyph %u: two rows", glyph);
    CHECK(noto::draw(font, glyph, box, region, fast, b.data(), b.size() - 1) < 0, "glyph %u: short buffer", glyph);
    add(a.data(), a.size());
    ++drawn;
  }
  return drawn;
}

// The stored letters must be what the engine draws. If not, run tools/make_ready.py.
static void checkReady(const noto::Font& font, const noto::ready::Set& set) {
  static inktype::BandWorkspace<12> work;
  auto stored = font;
  stored.ready = &set;
  for (unsigned glyph = set.first; set.contains(glyph); ++glyph) {
    noto::Glyph full{}, box{};
    noto::metrics(font, glyph, full);
    noto::metrics(stored, glyph, box);
    std::vector<uint8_t> a(full.bytes + 1), b(box.bytes + 1);
    CHECK(noto::draw(font, glyph, full, noto::HanRegion::Simplified, work, a.data(), a.size()) == full.bytes, "ready %u", glyph);
    const auto* pixels = noto::ready::draw(set, glyph, box.bytes, b.data());
    auto at = [](const uint8_t* p, int i) { return p[i / 4] >> (6 - 2 * (i & 3)) & 3; };
    for (int y = 0; y < full.height; ++y) {
      for (int x = 0; x < full.width; ++x) {
        const int bx = x + full.left - box.left, by = y + box.top - full.top;
        const bool in = bx >= 0 && by >= 0 && bx < box.width && by < box.height;
        CHECK(at(a.data(), y * full.width + x) == (in ? at(pixels, by * box.width + bx) : 0), "ready %u at %u", glyph, font.size);
      }
    }
  }
}

// Every character has a glyph of this build, and kerning is within its tables.
void checkText() {
  uint32_t next = 0;
  for (const auto& range : noto::characters) {
    CHECK(range.first >= next && range.last >= range.first, "characters at %x", unsigned(range.first));
    next = range.last + 1;
    for (const uint32_t c : {range.first, range.last}) CHECK(noto::glyphFor(c) == int(range.index + c - range.first), "character %x", unsigned(c));
    const unsigned glyph = range.index + range.last - range.first;
    const unsigned end = glyph < noto::symbols::first ? noto::ipa::first + noto::ipa::bank.glyphs
                                                      : noto::symbols::first + noto::symbols::bank.glyphs;
    CHECK(glyph < end, "glyph %u", glyph);
  }
  CHECK(noto::glyphFor('A') == 36 && noto::glyphFor(0x110000) == -1, "characters");
  constexpr auto sixteenths = noto::kerning::scale(12 * 150, 72);
  static_assert(sixteenths[0] < 0 && sixteenths[noto::kerning::unitCount - 1] > 0);
  for (const auto& face : noto::kerning::faces) {
    auto find = [](const uint16_t* codepoints, const uint8_t* classes, unsigned count, unsigned limit, uint16_t c) {
      unsigned found = 0;
      for (unsigned i = 0; i < count; ++i) {
        CHECK((!i || codepoints[i] > codepoints[i - 1]) && classes[i] && classes[i] <= limit, "kerning of %x", codepoints[i]);
        if (codepoints[i] == c) found = classes[i];
      }
      return found;
    };
    const unsigned row = find(face.left, face.leftClasses, face.leftCount, face.leftClassCount, 'A');
    const unsigned column = find(face.right, face.rightClasses, face.rightCount, face.rightClassCount, 'V');
    CHECK(row && column, "A and V have kerning");
    int value = 0;
    for (unsigned i = 0; i < face.rows[face.leftClassCount]; ++i) {
      CHECK(face.columns[i] < face.rightClassCount && unsigned(face.values[i]) < noto::kerning::unitCount, "kerning entry %u", i);
      if (i >= face.rows[row - 1] && i < face.rows[row] && face.columns[i] + 1u == column) value = sixteenths[face.values[i]];
    }
    CHECK(value < 0, "A and V are closer: %d", value);
  }
}

void checkAnchors() {
  namespace anchors = noto::anchors;
  unsigned last = 0, index = 0;
  for (const auto& letters : anchors::letters) {
    CHECK(letters.first > last && letters.last >= letters.first && letters.index == index, "letters at %x", letters.first);
    for (unsigned c = letters.first; c <= letters.last; ++c) CHECK(noto::glyphFor(c) >= 0, "letter %x", c);
    last = letters.last;
    index += (letters.last - letters.first + 1u) * letters.slots;
  }
  CHECK(index == std::size(anchors::regular) && index == std::size(anchors::bold), "%u points", index);
  last = 0;
  for (const auto& mark : anchors::marks) {
    CHECK(mark.codepoint > last && noto::glyphFor(mark.codepoint) >= 0, "mark %x", mark.codepoint);
    CHECK(mark.slot < (mark.codepoint < 0x600 ? 5 : 2), "slot of %x", mark.codepoint);
    last = mark.codepoint;
  }
}

static void checkHebrewPairs() {
  namespace anchors = noto::anchors;
  unsigned previous = 0;
  for (const unsigned entry : anchors::hebrewPairs) {
    const unsigned key = entry >> 6;
    CHECK(key < 27 * 27 && key + 1 > previous, "Hebrew pair order %u", key);
    CHECK(2 * (entry & 63) + 1 < std::size(anchors::hebrewShifts), "Hebrew shift %u", key);
    previous = key + 1;
  }
  CHECK(noto::kerning::hebrew(0x05DB, 0x05D0, 29, false) == -3, "regular Hebrew");
  CHECK(noto::kerning::hebrew(0x05DB, 0x05D0, 29, true) == -5, "bold Hebrew");
  CHECK(noto::kerning::hebrew(0x05D0, 0x05DB, 29, true) == 0, "visual order");
  CHECK(noto::kerning::hebrew(0x05DB, 'a', 29, true) == 0, "other scripts");
}

#if FREEINK_NOTO_CJK
static void checkBoldHan() {
  namespace han = noto::han;
  inktype::BandWorkspace<1> narrow;
  inktype::BandWorkspace<2> small;
  inktype::BandWorkspace<12> large;
  CHECK(!han::bold::supports(han::firstSign), "signs");
  for (unsigned cp : {0x3001u, 0x3002u, 0x30A0u, 0x30FBu, 0x3105u, 0xFF01u, 0xFF65u}) {
    CHECK(!han::bold::supports(noto::glyphFor(cp)), "non-kana %x", cp);
  }
  CHECK(!han::bold::supports(noto::glyphFor(0xAC00)), "Hangul");
  for (unsigned px : {17, 29, 46}) {
    const auto font = noto::font(false, noto::Style::Regular, px);
    // Bold U+91C5 needs more than 24 crossings and would fall back to regular.
    for (unsigned cp : {0x4E2Du, 0x9AA8u, 0x76F4u, 0x9119u, 0x91C5u, 0x304Bu, 0x304Cu, 0x30ABu,
                        0x30D1u, 0x30FCu, 0x31F0u, 0xFF76u}) {
      const unsigned glyph = noto::glyphFor(cp);
      noto::Glyph box{};
      noto::metrics(font, glyph, box);
      std::vector<uint8_t> regular(box.bytes), a(box.bytes), b(box.bytes);
      for (auto region : {noto::HanRegion::Simplified, noto::HanRegion::Traditional, noto::HanRegion::Japanese}) {
        auto draw = [&](auto& work, auto& mask, size_t bytes) {
          return han::bold::draw(glyph, region, px, box.top, box.width, box.height, work, mask.data(), bytes);
        };
        CHECK(noto::draw(font, glyph, box, region, large, regular.data(), regular.size()) == box.bytes, "regular %x", cp);
        CHECK(han::draw(han::find(glyph, region), px, box.top, box.width, box.height, narrow, a.data(), a.size()) ==
                  box.bytes && a == regular, "regular bands %x", cp);
        CHECK(draw(large, a, a.size()) == box.bytes && a != regular, "bold %x", cp);
        CHECK(draw(small, b, b.size()) == box.bytes && a == b, "bold bands %x", cp);
        CHECK(draw(large, b, b.size() - 1) < 0 && a == b, "short bold buffer %x", cp);
      }
    }
  }
}
#endif

int main() {
  checkText();
  checkAnchors();
  checkHebrewPairs();
#if FREEINK_NOTO_CJK
  checkBoldHan();
#endif
  const auto region = noto::HanRegion::Simplified;
  unsigned drawn = 0;
#if FREEINK_NOTO_SERIF
  const std::vector<bool> families = {false, true};
#else
  const std::vector<bool> families = {false};
#endif
  for (const bool serif : families) {
    for (unsigned style = 0; style < 4; ++style) {
      for (const uint16_t size : {17, 29, 46}) {
        drawn += drawAll(noto::font(serif, noto::Style(style), size), 0, serif ? noto::extensionFirst : noto::marksFirst + noto::marksCount,
                         region);
      }
    }
  }
  for (const bool serif : families) {
    for (const auto style : {noto::Style::Regular, noto::Style::Bold}) {
      for (const uint16_t size : {17, 21, 25}) {
        drawn += drawAll(noto::font(serif, style, size, nullptr, noto::Use::Menu), 0, noto::marksFirst, region);
      }
    }
  }
  {
    using namespace noto::ready;
    using noto::Style;
    using noto::Use;
    const Set* reader[2][4] = {{&set3, &set7, &set11, &set15}, {&other3, &other7, &other11, &other15}};
    const uint16_t sizes[4] = {25, 29, 33, 38};
    for (int i = 0; i < (FREEINK_NOTO_SERIF ? 8 : 4); ++i) checkReady(noto::font(i / 4, Style::Regular, sizes[i % 4]), *reader[i / 4][i % 4]);
    checkReady(noto::font(false, Style::Regular, 17, nullptr, Use::Menu), set20);
    checkReady(noto::font(false, Style::Regular, 21, nullptr, Use::Menu), set17);
    checkReady(noto::font(false, Style::Bold, 21, nullptr, Use::Menu), set16);
    checkReady(noto::font(false, Style::Regular, 25, nullptr, Use::Menu), set19);
    checkReady(noto::font(false, Style::Bold, 25, nullptr, Use::Menu), set18);
  }

  const auto regular = noto::font(false, noto::Style::Regular, 29);
  if (FREEINK_NOTO_CJK) {
    for (const auto form : {region, noto::HanRegion::Traditional, noto::HanRegion::Japanese}) {
      const unsigned count = drawAll(regular, noto::han::first, noto::hangul::first, form);
      CHECK(count == 10891, "Han and kana in region %u: %u drawings", unsigned(form), count);
      CHECK(!noto::han::find(noto::han::first - 1, form) && !noto::han::find(noto::hangul::first, form), "Han limits");
      drawn += count;
    }
    drawn += drawAll(regular, noto::hangul::first, noto::hangul::limit, region);
  }
  if (FREEINK_NOTO_INDIC) drawn += drawAll(regular, noto::scripts::first, noto::scripts::worldFirst, region);
  drawn += drawAll(regular, noto::scripts::worldFirst, noto::scripts::end, region);

  // Phonetic letters. The ranges must cover them all, in order.
  unsigned next = 0;
  for (const auto& range : noto::ipa::ranges) {
    CHECK(range.index == next && range.last >= range.first, "ipa range %x", range.first);
    next += range.last - range.first + 1;
  }
  CHECK(next == noto::ipa::bank.glyphs, "ipa ranges");
  for (const auto use : {noto::Use::Reader, noto::Use::Menu}) {
    for (const auto style : {noto::Style::Regular, noto::Style::Bold}) {
      for (const uint16_t size : {17, 29, 46}) {
        drawn += drawAll(noto::font(false, style, size, nullptr, use), noto::ipa::first, noto::ipa::first + next, region);
      }
    }
  }

#if FREEINK_NOTO_CJK
  next = 0;
  unsigned dash = 0, quotes = 0, previous = 0;
  bool seen[noto::symbols::bank.glyphs]{};
  for (const auto& range : noto::symbols::ranges) {
    CHECK(range.first > previous && range.last >= range.first, "symbol range %x", unsigned(range.first));
    previous = range.last;
    if (range.first == 0x2014) dash = noto::symbols::first + range.index;
    if (range.first == 0x2018 && range.last == 0x2019) quotes = noto::symbols::first + range.index;
    for (auto c = range.first; c <= range.last; ++c) {
      const unsigned index = range.index + c - range.first;
      CHECK(index < noto::symbols::bank.glyphs && !seen[index], "symbol index %u", index);
      seen[index] = true;
      ++next;
    }
  }
  CHECK(noto::glyphFor(0x20B9F) == 46617, "Japanese symbol numbers");
  CHECK(next == noto::symbols::bank.glyphs, "symbol ranges");
  CHECK(quotes && unsigned(noto::glyphFor(0x2018)) < noto::symbols::first &&
        unsigned(noto::glyphFor(0x2019)) < noto::symbols::first, "separate Latin and Chinese quotes");
  for (const uint16_t size : {17, 29, 46}) {
    const auto font = noto::font(false, noto::Style::Regular, size);
    drawn += drawAll(font, noto::symbols::first, noto::symbols::first + next, region);
    noto::Glyph box{};
    noto::metrics(font, dash, box);
    CHECK(dash && !box.left && box.width * 16 == box.advance, "two dashes join");
    noto::metrics(font, quotes, box);
    CHECK(box.advance == size * 16 && box.left > size / 2, "opening quote on the right");
    noto::metrics(font, quotes + 1, box);
    CHECK(box.advance == size * 16 && box.left + box.width < size / 2, "closing quote on the left");
  }
#endif

  CHECK(noto::han::region("ja") != noto::han::region("zh"), "regions");
  CHECK(noto::han::region("ko-KR") == noto::HanRegion::Japanese, "Korean");
  std::printf("%u drawings, digest %016llx\n", drawn, static_cast<unsigned long long>(digest));
  CHECK(digest == EXPECTED_DIGEST, "drawings changed");
}
