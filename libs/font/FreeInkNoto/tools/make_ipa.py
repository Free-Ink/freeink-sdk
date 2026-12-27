#!/usr/bin/env python3
"""Writes include/noto/IpaData.h: phonetic letters from Noto Sans, fitted to the other letters here.

    uv run --with fonttools tools/make_ipa.py NotoSans-Regular.ttf

Needs Noto Sans 2.015. Glyph numbers follow the order of CHARACTERS, so add new ones at the end.
"""
import re
import sys
import tempfile
from pathlib import Path

from fontTools.pens.transformPen import TransformPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT.parent / "FreeInkType/tools"))
import inktype_font

OUTPUT = ROOT / "include/noto/IpaData.h"
# IPA Extensions, Spacing Modifier Letters and a few more. Left out: letters that all faces have.
HAVE = {0x253, 0x254, 0x256, 0x257, 0x259, 0x25B, 0x263, 0x268, 0x269, 0x272, 0x289, 0x28A, 0x28B, 0x292, 0x294,
        0x2B7, 0x2BB, 0x2BC, 0x2C0, 0x2D0}
CHARACTERS = [c for c in range(0x250, 0x300) if c not in HAVE] + [0x1D4A, 0x1D7B, 0x1D7F, 0x2C71, 0xA71B, 0xA71C]

# The letters here are Noto Sans, 3% taller and with this much more room on each side. A new letter
# gets the room of the one it resembles.
STRETCH = 1.03
ROOM = {5: "ɐɑɒɡɠʠɖʙ", 8: "ɕɢʗʛ", -2: "ɘɚɵɞʂʘɸ", 3: "ɜɝʚʇʈ", 16: "ɟʝʄ", 23: "ɤʌʍ", 9: "ɥɦɧɥʜ", 20: "ɪɹɺɻɼɽɾɿʟʕʖʡʢ",
        18: "ɫɬɭʞ", 17: "ɮʓ", 7: "ɯɰɱ", 12: "ɳɴ", -5: "ɶɷ", 14: "ʃʅʆ", 19: "ʎʏ", 15: "ʐʑ", 10: "ʀʁ"}
USUAL_ROOM = 8


def fitted(path):
    font = TTFont(path)
    names, glyphs = font.getBestCmap(), font.getGlyphSet()
    room = {letter: units for units, letters in ROOM.items() for letter in letters}
    drawn = {}
    for code in CHARACTERS:
        name, side = names[code], room.get(chr(code), USUAL_ROOM)
        pen = TTGlyphPen(None)
        glyphs[name].draw(inktype_font.decompose_pen(glyphs, TransformPen(pen, (1, 0, 0, STRETCH, side, 0))))
        drawn[name] = pen.glyph(), glyphs[name].width + 2 * side
    for name, (glyph, width) in drawn.items():
        font["glyf"][name] = glyph
        font["hmtx"][name] = width, getattr(glyph, "xMin", 0)
    return font


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    with tempfile.TemporaryDirectory() as folder:
        path = Path(folder) / "ipa.ttf"
        fitted(sys.argv[1]).save(path)
        text, _ = inktype_font.build("ipa", {"face": str(path)}, sorted(CHARACTERS), False, "make_ipa.py")
    if len(re.findall(r"shapes\d+\[\]", text)) != 1 or sorted(CHARACTERS) != CHARACTERS:
        sys.exit("The letters must be one bank, in order")

    def table(name):
        return re.search(r"inline constexpr [\w:]+ " + name + r"0\[\] ?= ?\{.*?\};\n", text, re.S).group().replace(
            f"{name}0[]", f"{name}[]", 1).replace("freeink::inktype::", "inktype::")

    geometry = re.search(r"inline constexpr uint8_t geometry\[\] ?= ?\{.*?\};\n", text, re.S).group()
    bank = re.search(r"faceBanks\[\] = \{\{shapes0,refs0,geometry\+0,(\d+),(\d+)\}\}", text)
    rows, line = [], "   "
    for item in inktype_font.ranges(CHARACTERS):
        cell = f" {{0x{item[0]:X},0x{item[1]:X},{item[2]}}},"
        if len(line + cell) > 118:
            rows.append(line)
            line = "   "
        line += cell
    rows.append(line)
    OUTPUT.write_text(
        "#pragma once\n// Written by tools/make_ipa.py from Noto Sans. Do not edit.\n"
        "// Font data: SIL Open Font License 1.1, see licenses.\n// clang-format off\n#include <FreeInkType.h>\n\n"
        "namespace freeink {\nnamespace noto {\nnamespace ipa {\n"
        "// Codepoints first..last are glyphs ipa::first + index, ...\n"
        "inline constexpr inktype::Range ranges[]={\n" + "\n".join(rows) + "\n};\n"
        + geometry + table("shapes") + table("refs") + table("advances")
        + f"inline constexpr inktype::Bank bank={{shapes,refs,geometry,{bank[1]},{bank[2]}}};\n"
        "}  // namespace ipa\n}  // namespace noto\n}  // namespace freeink\n", encoding="utf-8")
    print(f"{OUTPUT.name}: {len(CHARACTERS)} letters")


main()
