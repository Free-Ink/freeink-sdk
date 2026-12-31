# FreeInkType

This SDK library scales compressed outlines. Compile a TTF or OTF into a C++ header
to draw directly from flash, or load a standalone [`.inkfont` file](../FreeInkNoto/CARD-FONTS.md)
for a font stored separately. Each drawing scales to any size.

The [standalone CLI](https://github.com/Free-Ink/FreeInkType) builds two neural
targets. The reader model draws multilingual text on demand and accepts optional
`.inkpack` families. The watch model reproduces fixed-size system fonts in
board-specific resources. Neither requires the SDK outline renderer.

## Fonts compiled into a header

- No font file, heap or decompression buffer. Drawing needs one reusable workspace of about 1.9 KB.
- About 7 KB of code on the ESP32-C3, or 13 KB with hinting, kerning and ligatures, plus the font. A Latin face of 469 characters takes 17 KB to 26 KB, and its kerning often 3 KB to 15 KB more.
- Output is packed 2-bit gray, ready for an e-paper reader.

Use [FreeInkFont](../FreeInkFont) to load TTF or OTF files directly.

## Compile a font

The compiler needs Python 3 and fontTools. With [uv](https://docs.astral.sh/uv/):

```sh
uv run --with fonttools libs/font/FreeInkType/tools/inktype_font.py src/MyFont.h \
  regular=MyFont-Regular.ttf bold=MyFont-Bold.ttf
```

Each `NAME=FILE` becomes a face. Put the styles of a family in one header, because faces share repeated outlines.

| Option | Characters |
|---|---|
| `--latin` | Western and Central European and Vietnamese letters, with punctuation (the default) |
| `--chars 20-7E,400-4FF` | hexadecimal codepoints and ranges |
| `--text strings.txt` | every character used in a UTF-8 file |
| `--all` | everything in the font |

The options add up. The header also gets the font's kerning and ligatures, and measurements for hinting. `--no-kerning` leaves out the font's kerning, which can save a lot in fonts that kern every accented letter separately. The compiler prints how much it takes. `--no-ligatures` and `--no-hinting` save very little.

Set the axes of a variable font after an `@`, separated by commas: `regular=Family.ttf@wght=400,opsz=12`. If the font has an optical size axis (`opsz`), set it: some fonts default to a display size whose thin strokes vanish in body text.

The outlines keep the font's licence. Check that it allows embedding, and ship its notice with your firmware.

## Draw

```cpp
#include <FreeInkType.h>
#include "MyFont.h"

namespace inktype = freeink::inktype;

inktype::Workspace work;
uint8_t pixels[1024];
inktype::Metrics box;

int bytes = inktype::draw(work, my_font::regular, U'é', 29, box, pixels, sizeof pixels);
for (int y = 0; bytes > 0 && y < box.height; ++y)
  for (int x = 0; x < box.width; ++x)
    blend(penX + box.left + x, baseline - box.top + y, inktype::pixelAt(pixels, box.width, x, y));
penX16 += box.advance16;  // plus kerning(face, letter, next, size)
```

`draw` returns the bytes written, 0 for a blank glyph such as a space, or a negative error. Sizes are pixels per em. Pixels run from 0 to 3 (darkest), four to a byte from the high bits, with no padding between rows. `advance16` is in sixteenths of a pixel, so add up a line before rounding.

- `measure` gives the box and advance without drawing. The box can be slightly larger than the ink.
- `glyphAt(face, text, count, used)` finds the glyph for the start of a text, and `used` is how many characters it replaces. It is more than one for a ligature such as ffi. Measure, kern and draw the result with `measureGlyph`, `kerningGlyphs` and `drawGlyph`. Use `lookup` instead when letters are spaced out.
- `kerning(face, first, second, px)` is the space to add between two letters, in sixteenths of a pixel. It is usually negative. Add it to the pen before you draw the second letter.
- `drawRegion` draws part of a letter, for sizes too large to hold in memory.
- `Face::ascent`, `descent` and `lineGap` are in thousandths of an em.

Small text looks sharper with the automatic hinter in [InkTypeHint.h](include/InkTypeHint.h). `drawHinted` moves the stems and flat edges of Latin, Greek and Cyrillic letters to whole pixels, up to 64 pixels per em. It needs an `Outline` of about 0.8 KB as well as the workspace. The metrics do not change. The hinter can also make letters heavier for menus: see how [FreeInkNoto](../FreeInkNoto) calls `renderHinted`.

Cache drawn letters if you use them again. The engine keeps nothing between calls.

## Fonts from a file

A face can also be a file, for fonts that people install.

```sh
uv run --with fonttools libs/font/FreeInkType/tools/inktype_font.py MyFont.face regular=MyFont-Regular.ttf
uv run --with fonttools libs/font/FreeInkType/tools/inktype_font.py --card MyFont.index regular=MyFont-Regular.ttf
```

- The first command writes one block, because the name does not end in `.h`. Open it with `FaceFile` in [InkTypeFile.h](include/InkTypeFile.h) and draw as above. The whole block must be in memory or mapped flash.
- `--card` writes an index and `MyFont.index.glyphs`. Only the index has to be in memory. Open it with `CardFace` in [InkTypeCard.h](include/InkTypeCard.h). `place` tells where a letter is in the second file. Read those bytes, at most 2,040, and draw them with `CardGlyph`. Use this for large fonts: a Japanese style of about 24,000 letters has an index of 56 KB and 6 MB of outlines.
- To draw many letters of Han, give `drawGlyph` a `LargeWorkspace` (about 8.4 KB). It decodes each letter once, and the pixels are the same. Letters for which `CardGlyph::hinted()` is true still need `drawHinted`.
- `--fallback`, with `--card`, names a second font for characters the first one lacks.

Both readers check the data, so a damaged file is refused or draws wrong letters, but never reads outside its memory.

## Limits

- Kerning covers pairs of letters, to within 2/1000 em. Rules that depend on more than two letters are left out.
- Ligatures are the ones a font uses by default. Rules that look at the letters around them, and rules for one language, are left out.
- The hints in the font are not converted. Letters map one to one from codepoints, so Arabic, Indic and other scripts that need shaping will not join or reorder.
- Outlines are rounded to 1000 units per em, and very large glyphs to 500.
- A glyph can have 31 contours and 24 edges on any horizontal line. The compiler names the characters that do not fit. `--skip-unsupported` leaves them out.
- Chinese and Japanese fonts compile, but whole character sets are large, because this format stores each character in full.

## Test

```sh
sh libs/font/FreeInkType/test/host/run.sh
```
