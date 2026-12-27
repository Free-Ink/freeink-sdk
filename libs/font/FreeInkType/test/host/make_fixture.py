"""Compile the test faces: DejaVu Sans, the same outlines as a CFF font, and every character it has."""
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
import inktype_font as tool
from fontTools.fontBuilder import FontBuilder
from fontTools.pens.t2CharStringPen import T2CharStringPen
from fontTools.ttLib import TTFont

source, work = Path(sys.argv[1]), Path(sys.argv[2])


def cubic(path):
    font = TTFont(source)
    glyphs, cmap = font.getGlyphSet(), font.getBestCmap()
    wanted = [c for c in sorted(tool.parse_characters(tool.LATIN)) if c in cmap]
    names = [".notdef"] + sorted({cmap[c] for c in wanted})
    charstrings = {}
    for name in names:
        pen = T2CharStringPen(glyphs[name].width, glyphs)
        glyphs[name].draw(pen)
        charstrings[name] = pen.getCharString()
    out = FontBuilder(font["head"].unitsPerEm, isTTF=False)
    out.setupGlyphOrder(names)
    out.setupCharacterMap({c: cmap[c] for c in wanted})
    out.setupCFF("Fixture", {}, charstrings, {})
    out.setupHorizontalMetrics({n: (glyphs[n].width, 0) for n in names})
    out.setupHorizontalHeader(ascent=font["hhea"].ascent, descent=font["hhea"].descent)
    out.setupNameTable({"familyName": "Fixture", "styleName": "Regular"})
    out.setupPost()
    out.save(path)


cubic(work / "cubic.otf")
latin = sorted(tool.parse_characters(tool.LATIN))
small, size = tool.build("fixture", {"latin": str(source), "cubic": str(work / "cubic.otf")}, latin)
large, _ = tool.build("fixture_all", {"all": str(source)}, None, skip=True)
again, _ = tool.build("fixture", {"latin": str(source), "cubic": str(work / "cubic.otf")}, latin)
assert small == again, "The same fonts must give the same header"
(work / "Small.h").write_text(small)
(work / "Large.h").write_text(large)
(work / "Fixture.h").write_text('#pragma once\n#include "Small.h"\n#include "Large.h"\nnamespace fixture { using fixture_all::all; }\n')

for bad in ({"a": str(source) + "@wght=400"},):  # not a variable font
    try:
        tool.build("x", bad, [65])
    except SystemExit:
        continue
    raise AssertionError(bad)
try:
    tool.build("x", {"a": str(source)}, [0x2328])  # too many contours
except SystemExit as error:
    assert "U+2328" in str(error)
else:
    raise AssertionError("An oversized glyph was accepted")
