#pragma once

// FreeInk SDK: Noto faces for the outline engine (FreeInkNoto).
//
// Sans and Serif in four styles, with Han, kana, Hangul, Arabic, Hebrew, Ethiopic,
// Thai, Lao, the Indic scripts and more, drawn at any size from one copy in flash.
//
// A glyph is one number for all fonts:
//
//       0 -  1196  Latin, Greek and Cyrillic, one drawing in each of the eight faces
//    1197 -  2509  extension: Arabic, Hebrew, Ethiopic and more Latin, regular and bold
//    2510 -  3149  Thai, Lao and small scripts that place marks (MarkRules.h)
//    4096 - 25626  Han, kana and full-width forms, some drawn differently for each region
//   25627 - 36798  Hangul syllables
//   37000 - 45194  Indic (layout tables in LayoutData.h) and further scripts
//   46000 - 46161  phonetic letters and marks (ipa::ranges), one drawing, made heavier for bold
//   46500 - 46656  CJK signs and extra Han characters (symbols::ranges), one drawing for all styles, as for Han
//
// noto/Text.h has the glyph of every character, ligatures and kerning. Shaping is left to the caller.
// Include this from one .cpp file. The data is large and only what is used is linked.
// To leave out Serif, the Indic scripts or Han, kana and Hangul, see noto/Config.h.
// The code is MIT. The font data is under the SIL Open Font License 1.1.

#include <FreeInkType.h>
#include <InkTypeHint.h>

#include "noto/Config.h"
#include "noto/Han.h"
#include "noto/Hangul.h"
#if FREEINK_NOTO_IPA
#include "noto/IpaData.h"
#endif
#include "noto/LatinData.h"
#include "noto/MarkData.h"
#if FREEINK_NOTO_COMPACT
#include "noto/Compact.h"
#endif
#include "noto/MarkRules.h"
#include "noto/Ready.h"
#include "noto/Scripts.h"
#if FREEINK_NOTO_CJK
#include "noto/SymbolData.h"
#endif

namespace freeink {
namespace noto {

// Goes up when an existing glyph gets another number. Check it where you map text to glyphs.
constexpr unsigned glyphNumbering = 1;

constexpr unsigned extensionFirst = 1197;
constexpr unsigned hintedEnd = 1318;  // Latin, Greek and Cyrillic are hinted
constexpr unsigned marksFirst = 2510;
constexpr unsigned marksCount = sizeof(marks::widths) / sizeof(marks::widths[0]);
constexpr unsigned maxPixels = 47;  // Largest size every script supports

namespace ipa {
constexpr unsigned first = 46000;
static_assert(first >= scripts::end);
}  // namespace ipa

// Stars, circled numbers, units and so on. Also dashes and dots at the middle of the line, which
// Chinese and Japanese books use in place of the Latin ones at the same codepoints.
namespace symbols {
constexpr unsigned first = 46500;
#if FREEINK_NOTO_IPA
static_assert(first >= ipa::first + ipa::bank.glyphs);
#endif
}  // namespace symbols

enum class Style : uint8_t { Regular, Bold, Italic, BoldItalic };

// Reader draws the face in four grays. Menu is for black and white text: heavier (Regular becomes
// about SemiBold, Bold about ExtraBold), with whole-pixel strokes. Small Regular text is a little
// heavier still, to keep its thin strokes. Clear hint.mono to draw the same weights in grays.
enum class Use : uint8_t { Reader, Menu };

#if FREEINK_NOTO_COMPACT
using LetterBank = compact::Bank;
#else
using LetterBank = inktype::Bank;
#endif

struct Font {
  const LetterBank* face;
  const uint8_t* advances;
  const LetterBank* extension;
  const uint8_t* extensionAdvances;
  const ready::Set* ready;     // Optional ready-drawn pixels of this face at this size
  uint16_t size;               // Pixels per em
  inktype::HintOptions hint;   // For glyphs below marksFirst

#if FREEINK_NOTO_COMPACT
  const LetterBank& bank(unsigned glyph, unsigned& index) const {
    index = local(glyph);
    if (glyph >= marksFirst) return compact::markStyle;
    if (glyph >= extensionFirst) return *extension;
    if (!FREEINK_NOTO_LATIN_SERIF || !face->fallback) return *face;
    const int slot = compact::serifSlot(glyph);
    if (slot < 0) return *face->fallback;
    index = unsigned(slot);
    return *face;
  }
  bool isBold() const { return extension == &compact::extensionBold; }
#else
  const LetterBank& bank(unsigned glyph) const {
    return glyph >= marksFirst ? markStyle : glyph >= extensionFirst ? *extension : *face;
  }
  bool isBold() const { return extension == &extensionBold; }
#endif
  static unsigned local(unsigned glyph) {
    return glyph >= marksFirst ? glyph - marksFirst : glyph >= extensionFirst ? glyph - extensionFirst : glyph;
  }
  bool isReady(unsigned glyph) const { return ready && ready->contains(glyph); }

  // Design units of a glyph below han::first.
  uint16_t width(unsigned glyph) const {
    unsigned i = local(glyph);
    if (glyph >= marksFirst) return marks::widths[i];
#if FREEINK_NOTO_COMPACT
    if (glyph < extensionFirst) i = compact::advanceClass[i];
#endif
    const auto* pair = (glyph < extensionFirst ? advances : extensionAdvances) + (i / 2) * 3;
    const unsigned side = i & 1;
    return pair[side] + 256u * ((pair[2] >> (4 * side)) & 15);
  }
  uint16_t advance(unsigned glyph) const { return (width(glyph) * size * 16 + 500) / 1000; }
};

// Measured from the letters x o H O d f p, l and e of these faces.
inline constexpr inktype::HintStyle hintStyles[2][4] = {
    {{{{0, -10}, {552, 562}, {735, 747}, {783, 788}, {-247, -247}}, 90, 72},
     {{{0, -10}, {552, 562}, {722, 733}, {768, 774}, {-243, -243}}, 151, 113},
     {{{0, -10}, {552, 560}, {735, 747}, {783, 788}, {-247, -247}}, 88, 72},
     {{{0, -10}, {552, 562}, {722, 733}, {768, 774}, {-243, -243}}, 151, 112}},
    {{{{0, -10}, {552, 563}, {735, 747}, {783, 793}, {-247, -247}}, 98, 57},
     {{{0, -10}, {552, 566}, {735, 747}, {783, 792}, {-243, -243}}, 155, 66},
     {{{0, -10}, {552, 563}, {735, 747}, {783, 793}, {-247, -247}}, 100, 55},
     {{{0, -10}, {552, 563}, {735, 747}, {783, 793}, {-247, -247}}, 152, 63}}};

// A partial Serif face falls back to Sans in the requested style.
constexpr Font font(bool serif, Style style, uint16_t size, const ready::Set* ready = nullptr,
                    Use use = Use::Reader) {
#if FREEINK_NOTO_COMPACT
  constexpr const LetterBank* faces[][4] = {
      {&compact::sansRegular, &compact::sansBold, &compact::sansItalic, &compact::sansBoldItalic},
      {&compact::serifRegular, &compact::serifBold, &compact::serifItalic, &compact::serifBoldItalic}};
  using compact::extensionRegular;
  using compact::extensionBold;
  constexpr const uint8_t* widths[4] = {compact::widthsRegular, compact::widthsBold, compact::widthsItalic,
                                         compact::widthsBoldItalic};
#else
  constexpr const uint8_t* widths[4] = {advancesRegular, advancesBold, advancesItalic, advancesBoldItalic};
  constexpr const LetterBank* faces[][4] = {{&sansRegular, &sansBold, &sansItalic, &sansBoldItalic},
#if FREEINK_NOTO_SERIF
                                               {&serifRegular, &serifBold, &serifItalic, &serifBoldItalic}
#endif
  };
#endif
  if (!hasSerif) serif = false;
  // The stored Serif sizes assume full coverage, including letters that use Sans here.
  if (FREEINK_NOTO_LATIN_SERIF && serif) ready = nullptr;
  const bool bold = style == Style::Bold || style == Style::BoldItalic, menu = use == Use::Menu;
  const bool small = size < 24;
  return {faces[serif][unsigned(style)],
          widths[unsigned(style)],
          bold ? &extensionBold : &extensionRegular,
          bold ? extensionBoldAdvances : extensionRegularAdvances,
          ready,
          size,
          {&hintStyles[serif][unsigned(style)], uint8_t(!menu ? 0 : bold ? 18 : small ? 51 : 35), uint8_t(!menu ? 0 : bold ? 14 : small ? 38 : 26),
           menu}};
}

// Black and white menus. Whole-pixel stems need less extra weight than gray text.
// Keep these weights and the optical kerning together when fitting another face.
namespace menu {
constexpr Font font(bool serif, Style style, uint16_t pixels) {
  auto face = noto::font(serif, style, pixels, nullptr, Use::Menu);
  const bool bold = style == Style::Bold || style == Style::BoldItalic;
  face.hint.boldX = bold ? 9 : pixels < 24 ? 18 : 10;
  face.hint.boldY = bold ? 11 : 22;
  return face;
}
}  // namespace menu

#if FREEINK_NOTO_IPA
namespace ipa {
constexpr unsigned boldX = 61, boldY = 41, boldAdvance = 50;  // From regular to bold Sans, in 1/1000 em

// Pixels a bold letter moves right, to keep its heavier strokes off the letter before.
inline int shift(const Font& font) { return font.isBold() ? (font.size * boldAdvance + 1000) / 2000 : 0; }

inline inktype::HintOptions hint(const Font& font) {
  auto options = font.hint;
  options.style = &hintStyles[0][0];
  if (font.isBold()) {
    options.boldX += boldX;
    options.boldY += boldY;
  }
  return options;
}
}  // namespace ipa
#endif

// Box of an outline with room for heavier strokes.
template<typename Glyph>
inline void outlineBox(const inktype::Shape& shape, int size, int growX, int growY, unsigned advance, unsigned glyph,
                       Glyph& out) {
  auto floorPixels = [&](int v) { return (v * size - (v < 0 ? 999 : 0)) / 1000; };
  const int unit = 1000 / shape.em();  // Simple shapes are on a coarser grid
  const int left = floorPixels(shape.xMin() * unit - growX), top = -floorPixels(-shape.yMax() * unit - growY);
  const int w = -floorPixels(-shape.xMax() * unit - growX) - left, h = top - floorPixels(shape.yMin() * unit - growY);
  out = {uint8_t(w), uint8_t(h), uint16_t(advance), int16_t(left), int16_t(top), uint16_t((w * h + 3) / 4), glyph};
}

// Bounds, advance and packed size. Glyph needs the fields width, height, advance (sixteenths of
// a pixel), left, top, bytes and index, in that order.
struct Glyph {
  uint8_t width, height;
  uint16_t advance;
  int16_t left, top;
  uint16_t bytes;
  uint32_t index;
};

template<typename Glyph>
inline void metrics(const Font& font, unsigned glyph, Glyph& out) {
  const unsigned px = font.size;
  if (glyph >= symbols::first) {
#if FREEINK_NOTO_CJK
    const unsigned i = glyph - symbols::first;
    const auto* pair = symbols::advances + (i / 2) * 3;
    const unsigned units = pair[i & 1] + 256u * ((pair[2] >> (4 * (i & 1))) & 15);
    outlineBox(symbols::bank.shapes[i], px, 0, 0, (units * px * 16 + 500) / 1000, glyph, out);
#else
    out = {0, 0, uint16_t(px * 16), 0, 0, 0, glyph};
#endif
    return;
  }
#if FREEINK_NOTO_IPA
  if (glyph >= ipa::first) {
    const unsigned i = glyph - ipa::first;
    const auto* pair = ipa::advances + (i / 2) * 3;
    const unsigned units = pair[i & 1] + 256u * ((pair[2] >> (4 * (i & 1))) & 15) + font.isBold() * ipa::boldAdvance;
    const auto hint = ipa::hint(font);
    outlineBox(ipa::bank.shapes[i], px, (hint.boldX + 1) / 2, (hint.boldY + 1) / 2, (units * px * 16 + 500) / 1000,
               glyph, out);
    out.left += ipa::shift(font);
    return;
  }
#endif
  if (glyph >= scripts::first) {
    scripts::metrics(px, glyph, out);
    return;
  }
  if (glyph >= hangul::limit) {  // Two blanks: the Hangul fillers
    out = {0, 0, uint16_t(glyph == hangul::limit ? px * 16 : (920 * px * 16 + 500) / 1000), 0, 0, 0, glyph};
    return;
  }
  if (glyph >= han::first) {
    const auto m = han::box(glyph, px, glyph >= hangul::first);
    out = {uint8_t(m.width), uint8_t(m.height), uint16_t(m.advance16), 0, int16_t(m.top),
           uint16_t((m.width * m.height + 3) / 4), glyph};
    return;
  }
  if (font.isReady(glyph)) {
    const auto& e = font.ready->entries[glyph - font.ready->first];
    out = {e.width, e.height, font.advance(glyph), e.left, e.top, uint16_t((e.width * e.height + 3) / 4), glyph};
    return;
  }
  const auto width = font.width(glyph);
#if FREEINK_NOTO_COMPACT
  unsigned slot;
  const auto& bank = font.bank(glyph, slot);
  const auto shape = bank.shape(slot, width);
#else
  const auto& shape = font.bank(glyph).shapes[Font::local(glyph)];
#endif
  const bool grown = glyph < marksFirst && shape.count();
  outlineBox(shape, font.size, grown ? (font.hint.boldX + 1) / 2 : 0, grown ? (font.hint.boldY + 1) / 2 : 0,
             (width * font.size * 16 + 500) / 1000, glyph, out);
}

inline inktype::Outline hinted;  // Too large for a small render stack

// Draws a glyph measured by metrics(): two bits a pixel, darkest = 3, four to a byte from the high
// bits, rows not padded. Returns the bytes written, or a negative error. BandWorkspace<12> is the
// fast workspace. Han, Hangul and hinted letters also use static scratch, so draw from one task at a time.
template<int Rows, typename Glyph>
int draw(const Font& font, unsigned glyph, const Glyph& box, [[maybe_unused]] HanRegion region,
         inktype::BandWorkspace<Rows>& work, uint8_t* out, size_t capacity) {
  if (glyph >= symbols::first) {
#if FREEINK_NOTO_CJK
    const auto& shape = symbols::bank.shapes[glyph - symbols::first];
    return inktype::render<Rows, false, false, true>(&work, symbols::bank.refs + shape.offset(), shape.count(),
                                                     symbols::bank.geometry, symbols::bank.length, shape.em(),
                                                     font.size, box.left, box.top, box.width, box.height, out, capacity,
                                                     true);
#else
    return -1;
#endif
  }
#if FREEINK_NOTO_IPA
  if (glyph >= ipa::first) {
    const auto& shape = ipa::bank.shapes[glyph - ipa::first];
    return inktype::renderHinted(&work, hinted, ipa::hint(font), ipa::bank.refs + shape.offset(), shape.count(),
                                 ipa::bank.geometry, ipa::bank.length, shape.em(), font.size,
                                 box.left - ipa::shift(font), box.top, box.width, box.height, out, capacity);
  }
#endif
  if (glyph >= scripts::first) return scripts::draw(box, glyph, font.size, work, out, capacity);
#if FREEINK_NOTO_CJK
  if (glyph >= hangul::first) return hangul::draw(glyph, font.size, work, out, capacity);
  if (glyph >= han::first) {
    const auto* source = font.size <= maxPixels ? han::find(glyph, region) : nullptr;
    return source ? han::draw(source, font.size, box.top, box.width, box.height, work, out, capacity) : -1;
  }
#else
  if (glyph >= han::first) return -1;
#endif
#if FREEINK_NOTO_COMPACT
  unsigned slot;
  const auto& bank = font.bank(glyph, slot);
  compact::References refs;
  const unsigned count = compact::expand(bank, slot, refs);
  constexpr unsigned em = 1000;
#else
  const auto& bank = font.bank(glyph);
  const auto& shape = bank.shapes[Font::local(glyph)];
  const auto* refs = bank.refs + shape.offset();
  const unsigned count = shape.count(), em = shape.em();
#endif
  if (glyph < hintedEnd || (font.hint.boldX && glyph < marksFirst)) {
    auto hint = font.hint;
#if FREEINK_NOTO_LATIN_SERIF
    if (font.face->fallback && &bank != font.face) hint.style = &hintStyles[0][font.face->style];
#endif
    if (glyph >= hintedEnd) hint.style = nullptr;
    return inktype::renderHinted(&work, hinted, hint, refs, count, bank.geometry, bank.length, em,
                                 font.size, box.left, box.top, box.width, box.height, out, capacity);
  }
  return inktype::render<Rows, false, false, true>(&work, refs, count, bank.geometry, bank.length, em,
                                                   font.size, box.left, box.top, box.width, box.height, out, capacity,
                                                   true);
}
}  // namespace noto
}  // namespace freeink
