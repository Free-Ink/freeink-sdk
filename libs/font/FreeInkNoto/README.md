# FreeInkNoto

The Noto fonts, compiled for [FreeInkType](../FreeInkType). Firmware can draw books in many languages at any size with no font file on the card.

For optional files, see [building and reading regional .inkfont families](CARD-FONTS.md).

| Characters | Drawings |
|---|---|
| Latin, Greek and Cyrillic | Sans and Serif, each in regular, bold, italic and bold italic |
| Arabic, Hebrew, Ethiopic and further Latin | regular and bold |
| Chinese and Japanese | 10,891 Han, kana and related characters with regional forms. Optional bold for Han ideographs and kana. Korean text gets the Japanese forms |
| Korean | all 11,172 syllables, one weight |
| Phonetic letters (IPA), for pronunciations in dictionaries | regular, made heavier for bold |
| Chinese and Japanese signs and extra characters such as ☆ ① ㈱ ⑴ ㈠ 㗎, 157 drawings | regular |
| Thai, Lao, Thaana, the main Indic scripts and others | one weight |

Everything together takes about 1.8 MB of flash. Drawing uses no heap.

Choose the same build flags in every translation unit.

| Build | Flag | Fonts |
|---|---|---|
| Full | none | all of the above |
| Partial | `-DFREEINK_NOTO_PARTIAL=1` | no Serif, no Indic scripts |
| Compact Sans | `-DFREEINK_NOTO_PARTIAL=1 -DFREEINK_NOTO_COMPACT=1` | the same characters as Partial with smaller letter records |
| Latin Serif | `-DFREEINK_NOTO_PARTIAL=1 -DFREEINK_NOTO_LATIN_SERIF=1` | Compact Sans plus four styles of Latin Serif |
| Slim | `-DFREEINK_NOTO_SLIM=1` | Partial without Chinese, Japanese or Korean |

All builds include phonetic letters by default. [Config.h](include/noto/Config.h) also has a switch for each group. Text in a font that was left out needs another font.

To compile your own font instead, use the compiler in [FreeInkType](../FreeInkType/README.md).

### Latin Serif

Use `noto::hasSerif` to check whether a build offers a Serif choice. The
Latin option uses the same Serif outlines as Full for 571 glyphs in each
style. They include printable ASCII, Latin-1, Latin Extended-A, Ə and ə,
the remaining accented Latin letters in the four source fonts, common
punctuation and ligatures. For example, **Café**, **București** and
**Hà Nội** keep their accents in bold italic as well as in regular.
Other letters use the corresponding Sans style. The two families share
advances and book kerning. Black and white menus have separate kerning
for the two families.

Both compact choices store bounds and contour references separately from
the outlines. Measuring a letter only reads its metrics. Drawing expands
at most 24 references into a 120-byte local buffer, then uses the usual
rasterizer. The letter bank works across sizes. The optional `ready`
argument is ignored for partial Serif because those masks use Full Serif.

## Draw a glyph

```cpp
#include <FreeInkNoto.h>  // In one .cpp file only: the data is large

namespace noto = freeink::noto;

constexpr auto font = noto::font(false, noto::Style::Regular, 29);  // Sans, 29 pixels per em

freeink::inktype::Workspace work;
uint8_t pixels[1024];
noto::Glyph box;

noto::metrics(font, glyph, box);
int bytes = noto::draw(font, glyph, box, noto::han::region("ja"), work, pixels, sizeof pixels);
```

`glyph` is a number from the table in [FreeInkNoto.h](include/FreeInkNoto.h), not a codepoint. `noto::glyphFor` in [Text.h](include/noto/Text.h) gives it for a character. `draw` returns the bytes written or a negative error. Pixels are packed as FreeInkType describes.

- Han characters without a drawing still have metrics. `noto::han::find` tells whether one exists.
- Latin, Greek and Cyrillic are hinted. For menus with whole-pixel strokes, use [the monochrome menu face and its spacing](#black-and-white-menu-text).
- Han, Hangul and hinted letters share static scratch memory, so draw from one task at a time.
- `noto/Text.h` has the glyph of every character (`noto::glyphFor`), the ligatures, and kerning for Latin, Greek and Cyrillic. `noto::kerning::scale` gives the kerning of any size when your code is compiled.
- The codepoints of the phonetic letters are in `noto::ipa::ranges`. `tools/make_ipa.py` writes them. Some, such as `ə` and `ʒ`, are with the Latin letters instead.
- `noto::symbols::ranges` includes full-width `—`, `―`, `‥` and `…` for Chinese and Japanese text, plus `“` and `”` for Chinese. Select them by language. The default map keeps the Latin drawings.
- Complex scripts need shaping. `noto/LayoutData.h` holds their OpenType tables in compressed 4 KB blocks, and `noto/MarkRules.h` places marks for Thai, Lao and others. `noto/MarkAnchors.h` has the places of Hebrew and Arabic marks, by codepoint.

CrossPoint Reader's `BuiltinFonts` library shapes text and caches drawings. Use it as an example.

## Change the font data

Everything in `include/noto/*Data.h`, `MarkRules.h` and `MarkAnchors.h` is written by the tools here. Never edit it by hand. The fonts it comes from are in [source](source), as ordinary font files that any font editor opens:

| Source | Holds | Header |
|---|---|---|
| `FreeInkSans-*.ttf`, `FreeInkSerif-*.ttf`, `FreeInkExtension-*.ttf` | Latin, Greek, Cyrillic, then Arabic, Hebrew, Ethiopic and more | `LatinData.h` |
| `FreeInkMarks.ttf` | Thai, Lao, Thaana and other letters with marks | `MarkData.h` |
| `Thai.ttf`, `Lao.ttf` | the rules that place the marks | `MarkRules.h` |
| `Hebrew-*.ttf`, `Arabic-*.ttf` | Hebrew pair spacing and anchors for Hebrew and Arabic marks | `MarkAnchors.h` |
| `FreeInkDevanagari.ttf` to `FreeInkTelugu.ttf` | ten Indic scripts with their shaping tables | `ScriptData.h`, `LayoutData.h` |
| `FreeInkWorld.ttf` | the other scripts | `ScriptData.h` |
| `FreeInkHan.ttf`, `han.tsv`, `FreeInkHanSupplement.ttf`, `han-supplement.tsv` | Chinese and Japanese drawings by region | `HanData.h` |
| Rendered Latin letters and figures from the Sans and Serif faces | Monochrome menu spacing | `MenuData.h` |
| `hangul.json` | Korean letter shapes and the choice for each syllable | `HangulData.h` |
| the character maps of all of them, and the kerning of `FreeInkSans-*.ttf` | characters, ligatures and kerning | `TextData.h` |

The card compiler also uses `FreeInkCantonese.ttf` for seven characters
outside the basic Han block. `tools/make_symbols.py` generates this subset
and the built-in `SymbolData.h` from the same drawings.

Change a source, then run this from this folder:

```sh
uv run --with fonttools --with uharfbuzz --with numpy --with scipy --with zopfli==0.4.3 tools/build_data.py
```

Only the host that regenerates `layout` needs Zopfli. It emits independent 4 KB DEFLATE blocks for the existing reader decoder.

It takes about a minute. Name some of `latin`, `marks`, `compact`, `rules`, `anchors`, `scripts`, `layout`, `hangul`, `han`, `text` and `menu` to write only those. Then run the test below.

- Running `latin` or `marks` also regenerates `CompactData.h`. The compact
  generator reuses the Sans, extension and mark outlines and collects only
  the needed Serif contours. It preserves contour order because grid fitting
  can depend on that order.
- The order of the glyphs in a source is the glyph numbering. Callers store those numbers, so keep the order and add new glyphs at the end of a range only.
- The outlines are the ones in the firmware. They were changed from Noto, so a new version of Noto does not replace them directly. Chinese, Japanese and Korean do come straight from Noto: `tools/make_han_source.py` and `tools/fit_hangul.py` write their sources from the public fonts.
- `Hebrew-*.ttf` and `Arabic-*.ttf` are Noto Sans Hebrew and Noto Sans Arabic. Their outlines must equal those of `FreeInkExtension-*.ttf`, which `tools/mark_anchors.py` checks. Change a letter or mark in both.
- Sans and Serif share advances and book kerning. The Sans fonts provide the book kerning classes.
- A font file cannot map a character to its first glyph. `tools/text.py` lists those four, and the ranges of Chinese, Japanese and Korean.
- The Indic fonts are plain fonts. `tools/shaping.py` works out the prepared metrics and shaping plans that CrossPoint Reader's shaper expects. If that shaper changes, change it too.
- The Han packer needs a C++20 host compiler with 128-bit integers. It fits shared components and compares the results with the original outlines. Zopfli compresses the shaping tables. Other versions of NumPy, SciPy or Zopfli can give slightly different bytes. Every Han drawing is checked against the reader's own decoder in any case.
- `ReadyData.h`, `IpaData.h` and `SymbolData.h` have tools of their own: `make_ready.py`, `make_ipa.py` and `make_symbols.py`.

## Black and white menu text

Use `noto::menu::font` for Regular at 17, 21 and 25 px and Bold at 21 and
25 px. Include `noto/Menu.h` to use `noto::menu::kerning`. Add its result
to the left advance before rounding to pixels. An empty result means to
use normal kerning. Zero is an explicit adjustment.

Run `tools/build_data.py menu` after changing the letters, menu weights
or hinting. The host compiler renders both faces and measures the gap
between strokes on each row. It groups similar edges and fits one set
of distances per family across the five menu styles. The firmware stores
classes and distances in 1/64 em. It stores no menu bitmaps. The host
test checks every fitted pair after rounding.

## Han and kana

The 10,891 entries include 10,336 Han characters and 555 other entries,
including kana, Bopomofo, Korean jamo and punctuation. The separate symbol
bank covers further characters such as 㗎 and 𨋢, plus ⑴–⒇ and ㈠–㈩.
The input covers the original set and the Han in GB2312, JIS X 0208 and Big5
level 1. For a missing regional form, the compiler uses the lowest drawing
number assigned to that character in its source map. The symbol bank
handles U+5861 and U+9830 in text lookup.

Run `tools/build_data.py han` with the dependencies above. The two source
fonts and their maps are in this SDK. The compiler fits the 44 additions
in `han-supplement.tsv` independently so the original drawings stay the
same. Both groups share a single index and decoder. To keep a reviewed
group stable, add a new map and font to `SOURCES` in `tools/han.py`.

The compiler groups repeated contours,
fits their positions and repairs ambiguous strokes. It first places components
on an eight-unit grid. The second pass moves their edges in four-unit steps,
weighing errors along exposed edges more heavily. Both passes check joins
and gaps on a separate eight-unit grid. The final checks compare each drawing
with its source across 17, 23, 29 and 47 px combined. The absolute difference
in two-bit coverage sums to 11.92% of the original group’s source ink
and 9.64% for the supplement.
The limit per drawing across those four sizes is 19.9% for Han and 13.5% for signs.
The compiler also compares regional forms separately at each size from 17
to 47 px. If a visible difference disappears it fits both forms with their
own contours. The generator checks every regional lookup and every gap in
the directory against the source map.

This is a lossy fit. Review both dense characters and regional forms after
changing the source or the tolerances in `tools/han_components/run.h`.

The packer overlaps the end of a record with the start of another when
their bits match. It keeps each record independently addressable and
checks that unpacking it gives the same data.

The decoder reads one group of up to 32 characters from flash. It expands
one drawing into shared scratch, then uses the caller's band workspace.
The firmware does no fitting and needs no card data. The current tables take
391,945 bytes, including the index. The outline uses 1,164 bytes of static RAM.
Serialize drawing calls that share it. Each decode is bounded to a single
drawing and its referenced components in mapped flash.

### Bold Han and kana for gray text

Include `noto/HanBold.h` in a CJK build. If `noto::han::bold::supports(glyph)`
and the regular drawing exists, call `noto::han::bold::draw(glyph, region, px,
box.top, box.width, box.height, work, pixels, capacity)`. It uses the regular
metrics and shared Han scratch. Use a band workspace of at least two rows.
Keep the same weight across the black and gray planes and include weight,
size and region in the bitmap cache key. For monochrome text use the regular
drawing. Some fine distinctions disappear when a heavier outline is thresholded.

Bold uses the regular contours. The renderer moves adjacent edges outward
before rasterization. It limits the change at sharp corners and stroke ends
and adds less ink to crowded characters. Rectangular counters keep at least
a quarter of their width and height. The normal and bold paths use the
same scan converter. If the bold path exceeds its limit, drawing falls back
to regular. Check dense strokes and regional differences at reading sizes
when changing the outlines or the offsets.

### Hebrew spacing

`noto::kerning::hebrew(left, right, pixels, bold)` takes two base letters
in visual order after bidi reordering. It returns a signed adjustment in
sixteenths of a pixel. Use it for measurement and drawing. Marks still
attach to their base and have no advance. The compiler measures GPOS pairs
with HarfBuzz for the 27 letters U+05D0 through U+05EA. Regular and bold
share the pair index. Run `tools/build_data.py anchors` to regenerate it.

## Licences

The code is MIT. The font data, with the fonts in `source`, comes from Noto and Andika under the SIL Open Font License 1.1, and is a modified version of those fonts. The notices are in [licenses](licenses). Ship them with your firmware.

## Test

```sh
sh libs/font/FreeInkNoto/test/host/run.sh
```

It draws every glyph, in both workspaces, with memory checks on. The digest in the test changes only when a drawing does. After such a change, run `tools/make_ready.py` to redraw the stored letters.
