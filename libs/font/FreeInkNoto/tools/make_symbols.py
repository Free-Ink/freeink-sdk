#!/usr/bin/env python3
"""Write SymbolData.h and source/FreeInkCantonese.ttf from the same variable fonts as make_han_source.py.

    uv run --with fonttools tools/make_symbols.py FOLDER
    uv run --with fonttools tools/build_data.py text

FOLDER holds NotoSansJP.ttf, NotoSansTC.ttf and NotoSansSC.ttf.
"""
import sys
from pathlib import Path

from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont

import make_han_source as han
import small_bank

OUTPUT = Path(__file__).resolve().parents[1] / "include/noto/SymbolData.h"
# Dashes and dots at the middle of the line, for Chinese and Japanese text. All faces have Latin ones too.
PUNCTUATION = "\u2014\u2015\u2025\u2026"
# What the other glyphs here lack of the signs in JIS X 0208 (rows 1 and 2) and in the NEC and IBM
# extensions, which Japanese text files and books use, and a few more.
SIGNS = ("￣≦≧♂♀℃￥☆★○●◎◇◆■△▲▽▼⌒∽♯♭♪◯①②③④⑤⑥⑦⑧⑨⑩⑪⑫⑬⑭⑮⑯⑰⑱⑲⑳ⅠⅡⅢⅣⅤⅥⅦⅧⅨⅩⅰⅱⅲⅳⅴⅵⅶⅷⅸⅹ"
         "㍉㌔㌢㍍㌘㌧㌃㌶㍑㍗㌍㌦㌣㌫㍊㌻㎜㎝㎞㎎㎏㏄㎡㏍℡㊤㊥㊦㊧㊨㈱㈲㈹㍾㍽㍼㍻㋿∟⊿♡♥♫♬㊙㊗")
KANJI = "塡頰\U00020B9F"  # Preserve the existing Joyo glyph numbers.
# Keep the existing symbol numbers. The Han bank covers U+4E00..9FEF. The rest go here.
ORIGINAL = sorted(map(ord, PUNCTUATION + SIGNS + KANJI))
CANTONESE = sorted(map(ord, "㗎𠵱𨋢㖞𠺘㨃𥄫"))
EXTRA = sorted([*map(ord, "“”"), *CANTONESE, *range(0x2474, 0x2488), *range(0x3220, 0x322A)])
EXTRA.extend(map(ord, "‘’"))
CHARACTERS = ORIGINAL + EXTRA
assert len(set(CHARACTERS)) == len(CHARACTERS)


def bar(left, bottom, right, top):
    pen = TTGlyphPen(None)
    pen.moveTo((left, bottom))
    for point in ((left, top), (right, top), (right, bottom)):
        pen.lineTo(point)
    pen.closePath()
    return pen.glyph()


def symbol_font(codes, slots, letters):
    font = FontBuilder(1000)
    names = [f"u{c:X}" for c in codes]
    font.setupGlyphOrder([".notdef", *names])
    font.setupCharacterMap(dict(zip(slots, names)))
    font.setupGlyf({".notdef": TTGlyphPen(None).glyph(), **dict(zip(names, letters))})
    font.setupHorizontalMetrics({n: (1000, getattr(g, "xMin", 0)) for n, g in font.font["glyf"].glyphs.items()})
    font.setupHorizontalHeader(ascent=880, descent=-120)
    font.setupNameTable({"familyName": "FreeInk Symbols", "styleName": "Regular"})
    font.setupOS2()
    font.setupPost()
    return font


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    folder = Path(sys.argv[1])
    fonts = {name: sha for name, sha in han.FONTS}

    def outlines(region, codes):
        name = f"NotoSans{region}.ttf"
        return han.outlines((folder / name, fonts[name], set(codes)))

    drawings = outlines("JP", ORIGINAL)
    drawings.update(outlines("TC", EXTRA))
    drawings.update(outlines("SC", set(EXTRA) - drawings.keys()))
    letters = [han.glyph(drawings[c]) for c in CHARACTERS]
    # From edge to edge, so that two in a row join.
    for dash in (0x2014, 0x2015):
        letters[CHARACTERS.index(dash)] = bar(0, 355, 1000, 405)

    # The compiler sorts the temporary font by codepoint. Give it the desired glyph order.
    slots = range(0xE000, 0xE000 + len(CHARACTERS))
    font = symbol_font(CHARACTERS, slots, letters)
    small_bank.write(OUTPUT, "symbols", "Noto Sans JP, TC and SC", "make_symbols.py", font.font, CHARACTERS, slots)

    # The catalog fonts omit these seven ideographs outside the basic Han block.
    hk = symbol_font(CANTONESE, CANTONESE, [han.glyph(drawings[c]) for c in CANTONESE])
    with TTFont(han.SOURCE / "FreeInkHan.ttf", lazy=True) as source:
        hk.setupNameTable({
            "familyName": "FreeInk Cantonese",
            "styleName": "Regular",
            "fullName": "FreeInk Cantonese Regular",
            "psName": "FreeInkCantonese-Regular",
            "copyright": source["name"].getDebugName(0),
            "licenseDescription": source["name"].getDebugName(13),
        })
        hk.font.recalcTimestamp = False
        hk.font["head"].created = source["head"].created
        hk.font["head"].modified = source["head"].modified
    hk.save(han.SOURCE / "FreeInkCantonese.ttf")


if __name__ == "__main__":
    main()
