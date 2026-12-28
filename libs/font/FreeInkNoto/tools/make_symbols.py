#!/usr/bin/env python3
"""Writes include/noto/SymbolData.h: signs of Japanese print and three rare kanji, from Noto Sans JP.

    uv run --with fonttools tools/make_symbols.py NotoSansJP.ttf

Needs the variable Noto Sans JP. Adding a character renumbers the ones after it: update the tables of
the callers.
"""
import sys
from pathlib import Path

from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont

import small_bank

OUTPUT = Path(__file__).resolve().parents[1] / "include/noto/SymbolData.h"
# Dashes and dots at the middle of the line, for Chinese and Japanese text. All faces have Latin ones too.
PUNCTUATION = "\u2014\u2015\u2025\u2026"
# What the other glyphs here lack of the signs in JIS X 0208 (rows 1 and 2) and in the NEC and IBM
# extensions, which Japanese text files and books use, and a few more.
SIGNS = ("￣≦≧♂♀℃￥☆★○●◎◇◆■△▲▽▼⌒∽♯♭♪◯①②③④⑤⑥⑦⑧⑨⑩⑪⑫⑬⑭⑮⑯⑰⑱⑲⑳ⅠⅡⅢⅣⅤⅥⅦⅧⅨⅩⅰⅱⅲⅳⅴⅵⅶⅷⅸⅹ"
         "㍉㌔㌢㍍㌘㌧㌃㌶㍑㍗㌍㌦㌣㌫㍊㌻㎜㎝㎞㎎㎏㏄㎡㏍℡㊤㊥㊦㊧㊨㈱㈲㈹㍾㍽㍼㍻㋿∟⊿♡♥♫♬㊙㊗")
KANJI = "塡頰\U00020B9F"  # In the Joyo list, but not in Han.h
CHARACTERS = sorted(map(ord, PUNCTUATION + SIGNS + KANJI))
assert len(set(CHARACTERS)) == len(CHARACTERS)


def bar(left, bottom, right, top):
    pen = TTGlyphPen(None)
    pen.moveTo((left, bottom))
    for point in ((left, top), (right, top), (right, bottom)):
        pen.lineTo(point)
    pen.closePath()
    return pen.glyph()


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    font = instantiateVariableFont(TTFont(sys.argv[1]), {"wght": 400})
    names = font.getBestCmap()
    # From edge to edge, so that two in a row join.
    for dash in (0x2014, 0x2015):
        font["glyf"][names[dash]] = bar(0, 355, 1000, 405)
        font["hmtx"][names[dash]] = 1000, 0
    small_bank.write(OUTPUT, "symbols", "Noto Sans JP", "make_symbols.py", font, CHARACTERS)


main()
