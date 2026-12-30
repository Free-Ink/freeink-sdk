"""Compile the test faces: DejaVu Sans, the same outlines as a CFF font, and every character it has."""
from pathlib import Path
from types import SimpleNamespace
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
import inktype_font as tool
from fontTools.feaLib.builder import addOpenTypeFeaturesFromString
from fontTools.fontBuilder import FontBuilder
from fontTools.ttLib import newTable
from fontTools.pens.t2CharStringPen import T2CharStringPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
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


LETTERS = "ATVofi.\u0301\u0410\u0422"


def blank(features, table=None, weight=None, extra=()):
    """A font whose letters are empty."""
    names = {c: "a%04X" % c for c in map(ord, LETTERS)}
    out = FontBuilder(1000, isTTF=True)
    out.setupGlyphOrder([".notdef", *names.values(), *extra])
    out.setupCharacterMap(names)
    out.setupGlyf({n: tool_glyph() for n in out.font.getGlyphOrder()})
    out.setupHorizontalMetrics({n: (500, 0) for n in out.font.getGlyphOrder()})
    out.setupHorizontalHeader()
    out.setupNameTable({"familyName": "Kern", "styleName": "Regular"})
    if weight is not None:
        out.setupFvar([("wght", 400, 400, 700, "Weight")], [])
    font = out.font
    if features:
        for c in names:
            features = features.replace("<%s>" % chr(c), names[c])
        addOpenTypeFeaturesFromString(font, features)
    if table:
        from fontTools.ttLib.tables._k_e_r_n import KernTable_format_0
        part = KernTable_format_0()
        part.coverage, part.kernTable = 1, {(names[ord(a)], names[ord(b)]): v for (a, b), v in table.items()}
        font["kern"] = newTable("kern")
        font["kern"].version, font["kern"].kernTables = 0, [part]
    return SimpleNamespace(font=font, cmap=names, location={} if weight is None else {"wght": (weight - 400) / 300})


def kerned(*args, **options):
    """Kerning as {pair: font units}."""
    made = blank(*args, **options)
    pairs = tool.Kerning(made.font, made.cmap, made.location).table(sorted(made.cmap))
    return {chr(a) + chr(b): v for a, row in pairs.items() for b, v in row.items()}


def joined(features):
    made = blank(features, extra=("f_f", "f_i", "f_f_i"))
    return {"".join(map(chr, text)): name for text, name in tool.find_ligatures(made, sorted(made.cmap)).items()}


def tool_glyph():
    return TTGlyphPen(None).glyph()


def check_opening_quote():
    face = blank("").font
    name = face.getBestCmap()[ord("A")]
    pen = TTGlyphPen(None)
    pen.moveTo((806, 560))
    pen.lineTo((806, 840))
    pen.lineTo((954, 840))
    pen.closePath()
    face["glyf"][name] = pen.glyph()
    face["hmtx"][name] = (1000, 806)
    path = work / "quote.ttf"
    face.save(path)
    advance, units, box, contours = tool.Font(str(path)).glyph(ord("A"))
    assert (advance, units, box) == (1000, 1, (383, 280, 477, 420))
    assert min(x for x, _, _ in contours[0]) == 403


check_opening_quote()


def expect(found, wanted):
    assert found == wanted, (found, wanted)


# A single pair comes before the classes it is part of, also when it is zero.
expect(kerned("feature kern { pos <A> <V> -80; pos <A> <o> 0; pos [<A> <T>] [<V> <o>] -30; } kern;"), {"AV": -80, "TV": -30, "To": -30})
# The first class subtable that has the first letter decides, and separate lookups add up.
expect(kerned("feature kern { lookup one { pos [<A>] [<V>] -30; subtable; pos [<A> <T>] [<o>] -9; } one; lookup two { pos <A> <V> -5; } two; } kern;"),
       {"AV": -35, "To": -9})
# Marks that a lookup ignores do not kern.
marks = "table GDEF { GlyphClassDef [<A> <T> <V>], , [<\u0301>], ; } GDEF; feature kern { %s pos <A> <\u0301> -10; pos <A> <V> -20; } kern;"
expect(kerned(marks % ""), {"A\u0301": -10, "AV": -20})
expect(kerned(marks % "lookupflag IgnoreMarks;"), {"AV": -20})
# Each script uses its own rules, and punctuation follows the letter beside it.
scripts = "languagesystem DFLT dflt; languagesystem latn dflt; languagesystem cyrl dflt; feature kern { script latn; pos <A> <V> -20; pos <T> <.> -40; script cyrl; pos <\u0422> <.> -50; pos <\u0410> <V> -60; } kern;"
expect(kerned(scripts), {"AV": -20, "T.": -40, "\u0422.": -50})
# The older table counts only when GPOS has no kerning.
expect(kerned("", {"AV": -70}), {"AV": -70})
expect(kerned("feature kern { pos <A> <V> -20; } kern;", {"AV": -70, "To": -5}), {"AV": -20})
varied = "feature kern { pos <A> <V> (wght=400:-20 wght=700:-80); } kern;"
expect(kerned(varied, weight=400), {"AV": -20})
expect(kerned(varied, weight=550), {"AV": -50})
assert tool.pack_kerning({65: {86: 2}}, [65, 86], 1000) is None

f, i = "a0066", "a0069"
plain = {"ff": "f_f", "fi": "f_i", "ffi": "f_f_i"}
expect(joined(f"feature liga {{ sub {f} {f} {i} by f_f_i; sub {f} {f} by f_f; sub {f} {i} by f_i; }} liga;"), plain)
# The same letters in two steps, and a feature that is off by default.
expect(joined(f"feature liga {{ lookup a {{ sub {f} {f} by f_f; }} a; lookup b {{ sub f_f {i} by f_f_i; sub {f} {i} by f_i; }} b; }} liga;"), plain)
expect(joined(f"feature dlig {{ sub {f} {i} by f_i; }} dlig;"), {})
expect(joined(f"languagesystem DFLT dflt; languagesystem latn dflt; feature liga {{ script latn; sub {f} {i} by f_i; script cyrl; sub {f} {f} by f_f; }} liga;"), {"fi": "f_i"})

zones, across, down = tool.measure_hints(tool.Font(str(source)))
assert zones[0][0] == 0 and zones[1][0] == 547 and zones[2][0] == 729 and across == 90, (zones, across, down)

small, size = tool.build("fixture", {"latin": str(source), "cubic": str(work / "cubic.otf")}, latin)
assert "nullptr" in tool.build("x", {"a": str(source)}, latin, kerning=False, ligatures=False, hinting=False)[0]
large, _ = tool.build("fixture_all", {"all": str(source)}, None, skip=True)
again, _ = tool.build("fixture", {"latin": str(source), "cubic": str(work / "cubic.otf")}, latin)
assert small == again, "The same fonts must give the same header"
(work / "Small.h").write_text(small)
(work / "latin.bin").write_bytes(tool.face_file(str(source), latin))
(work / "all.bin").write_bytes(tool.face_file(str(source), None, skip=True))
for name, chosen in ("latin", latin), ("all", None):
    index, records, refused = tool.card_face(str(source), chosen)
    assert (0x2328 in refused) == (chosen is None)
    (work / f"{name}.card").write_bytes(index)
    (work / f"{name}.glyphs").write_bytes(records)
filled, records, _ = tool.card_face(str(work / "cubic.otf"), [65, 0x2654], fallback=str(source))
(work / "filled.card").write_bytes(filled)
(work / "filled.glyphs").write_bytes(records)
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
