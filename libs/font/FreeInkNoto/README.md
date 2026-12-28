# FreeInkNoto

The Noto fonts, compiled for [FreeInkType](../FreeInkType). Firmware can draw books in many languages at any size with no font file on the card.

| Characters | Drawings |
|---|---|
| Latin, Greek and Cyrillic | Sans and Serif, each in regular, bold, italic and bold italic |
| Arabic, Hebrew, Ethiopic and further Latin | regular and bold |
| Chinese and Japanese | about 4,500 common characters, with regional forms, one weight. Korean text gets the Japanese forms |
| Korean | all 11,172 syllables, one weight |
| Phonetic letters (IPA), for pronunciations in dictionaries | regular, made heavier for bold |
| Signs of Japanese print: ☆ ① Ⅱ ℃ ㈱ and the like, 118 in all | regular |
| Thai, Lao, Thaana, the main Indic scripts and others | one weight |

Everything together takes about 1.8 MB of flash. Drawing uses no heap.

Three sizes, chosen with a build flag:

| Build | Flag | Fonts |
|---|---|---|
| Full | none | all of the above |
| Partial | `-DFREEINK_NOTO_PARTIAL=1` | no Serif, no Indic scripts |
| Slim | `-DFREEINK_NOTO_SLIM=1` | also no Chinese, Japanese or Korean |

All three have the phonetic letters. [Config.h](include/noto/Config.h) also has a switch for each group. Text in a font that was left out needs another font.

To compile your own font instead, use the compiler in [FreeInkType](../FreeInkType/README.md).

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
- Latin, Greek and Cyrillic are hinted. Pass `noto::Use::Menu` to `noto::font` for black and white menu text: heavier letters with whole-pixel strokes.
- Han, Hangul and hinted letters share static scratch memory, so draw from one task at a time.
- `noto/Text.h` has the glyph of every character (`noto::glyphFor`), the ligatures, and kerning for Latin, Greek and Cyrillic. `noto::kerning::scale` gives the kerning of any size when your code is compiled.
- The codepoints of the phonetic letters are in `noto::ipa::ranges`. `tools/make_ipa.py` writes them. Some, such as `ə` and `ʒ`, are with the Latin letters instead.
- The codepoints of the Japanese signs are in `noto::symbols::ranges`. `tools/make_symbols.py` writes them. Four of them, `—`, `―`, `‥` and `…`, are full-width drawings for Chinese and Japanese text. The Latin letters have their own.
- Complex scripts need shaping. `noto/LayoutData.h` holds their OpenType tables in compressed 4 KB blocks, and `noto/MarkRules.h` places marks for Thai, Lao and others.

CrossPoint Reader's `BuiltinFonts` library shapes text and caches drawings. Use it as an example.

## Change the font data

Everything in `include/noto/*Data.h` and `MarkRules.h` is written by the tools here. Never edit it by hand. The fonts it comes from are in [source](source), as ordinary font files that any font editor opens:

| Source | Holds | Header |
|---|---|---|
| `FreeInkSans-*.ttf`, `FreeInkSerif-*.ttf`, `FreeInkExtension-*.ttf` | Latin, Greek, Cyrillic, then Arabic, Hebrew, Ethiopic and more | `LatinData.h` |
| `FreeInkMarks.ttf` | Thai, Lao, Thaana and other letters with marks | `MarkData.h` |
| `Thai.ttf`, `Lao.ttf` | the rules that place the marks | `MarkRules.h` |
| `FreeInkDevanagari.ttf` to `FreeInkTelugu.ttf` | ten Indic scripts with their shaping tables | `ScriptData.h`, `LayoutData.h` |
| `FreeInkWorld.ttf` | the other scripts | `ScriptData.h` |
| `FreeInkHan.ttf`, `han.tsv` | Chinese and Japanese drawings, and which region uses which | `HanData.h` |
| `hangul.json` | Korean letter shapes and the choice for each syllable | `HangulData.h` |
| the character maps of all of them, and the kerning of `FreeInkSans-*.ttf` | characters, ligatures and kerning | `TextData.h` |

Change a source, then run this from this folder:

```sh
uv run --with fonttools --with uharfbuzz --with numpy --with scipy tools/build_data.py
```

It takes about a minute. Name some of `latin`, `marks`, `rules`, `scripts`, `layout`, `hangul`, `han` and `text` to write only those. Then run the test below.

- The order of the glyphs in a source is the glyph numbering. Callers store those numbers, so keep the order and add new glyphs at the end of a range only.
- The outlines are the ones in the firmware. They were changed from Noto, so a new version of Noto does not replace them directly. Chinese, Japanese and Korean do come straight from Noto: `tools/make_han_source.py` and `tools/fit_hangul.py` write their sources from the public fonts.
- Sans and Serif share their advances and their kerning. The kerning is in the Sans fonts, as one table of classes.
- A font file cannot map a character to its first glyph. `tools/text.py` lists those four, and the ranges of Chinese, Japanese and Korean.
- The Indic fonts are plain fonts. `tools/shaping.py` works out the prepared metrics and shaping plans that CrossPoint Reader's shaper expects. If that shaper changes, change it too.
- The Han packer uses floating-point math and the shaping tables use zlib. Other versions of numpy, scipy or zlib can give slightly different bytes. Every Han drawing is checked against the reader's own decoder in any case.
- `ReadyData.h`, `IpaData.h` and `SymbolData.h` have tools of their own: `make_ready.py`, `make_ipa.py` and `make_symbols.py`.

## Licences

The code is MIT. The font data, with the fonts in `source`, comes from Noto and Andika under the SIL Open Font License 1.1, and is a modified version of those fonts. The notices are in [licenses](licenses). Ship them with your firmware.

## Test

```sh
sh libs/font/FreeInkNoto/test/host/run.sh
```

It draws every glyph, in both workspaces, with memory checks on. The digest in the test changes only when a drawing does. After such a change, run `tools/make_ready.py` to redraw the stored letters.
