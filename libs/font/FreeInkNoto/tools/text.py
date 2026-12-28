"""Character and kerning tables, from the character maps of all sources and the kerning of FreeInkSans."""
import re

from common import OUTPUT, Source, array, header, structs
from scripts import FIRST as INDIC_FIRST
from scripts import INDIC, numbers

# Glyphs that come from no font file: (first codepoint, last, first glyph). Han includes characters without a
# drawing, which still have metrics. The two spaces are empty and come after Hangul.
HAN = ((0x3001, 0x3029, 25072), (0x302E, 0x3030, 25113), (0x3033, 0x303F, 25116), (0x3041, 0x3096, 25129),
       (0x309B, 0x30FF, 25215), (0x3105, 0x312F, 25316), (0x3131, 0x3163, 25359), (0x3165, 0x318E, 25410),
       (0x31F0, 0x31FF, 25452), (0x4E00, 0x9FEF, 4096), (0xFF01, 0xFF9F, 25468))
HANGUL = ((0xAC00, 0xD7A3, 25627), (0x3000, 0x3000, 36799), (0x3164, 0x3164, 36800))
# Private codepoints for glyphs that only shaping gives: all Indic ones, then marks and Arabic forms.
PRIVATE = ((0xF0000, None, INDIC_FIRST), (0xF2002, 0xF21DC, 2510), (0xF2200, 0xF2209, 2500))
# Font: its first glyph and that glyph's character. A font file cannot map a character to glyph 0.
FONTS = {"Sans-Regular": (0, 0x0), "Extension-Regular": (1197, 0x370), "Marks": (2510, 0xE01), "World": (42071, 0x531)}
UNKERNED = (0x2BB, 0x2BC)  # They share the drawings of quotes, but are letters.
STYLES = ("Regular", "Bold", "Italic", "BoldItalic")


def font_map(source, first):
    index = {n: i for i, n in enumerate(source.names)}
    return {c: first + index[n] for c, n in source.font.getBestCmap().items()}


def header_ranges(name, first):
    """The ranges of IpaData.h and SymbolData.h."""
    text = (OUTPUT / name).read_text(encoding="utf-8")
    body = re.search(r"Range ranges\[\] ?= ?\{(.*?)\n?\};", text, re.S)[1]
    rows = [[int(v, 0) for v in re.findall(r"0x[0-9A-Fa-f]+|\d+", row)] for row in re.findall(r"\{([^{}]*)\}", body)]
    return {c: first + i + c - a for a, b, i in rows for c in range(a, b + 1)}


def characters():
    """{codepoint: (glyph, condition)}. Where fonts share a character, the first one listed here wins."""
    result = {}

    def add(found, condition=None):
        for c, glyph in found.items():
            cjk_symbol = glyph >= 46500 and (0x2474 <= c <= 0x2487 or 0x3000 <= c < 0xA000 or c >= 0x20000)
            inside = condition or ("FREEINK_NOTO_CJK" if cjk_symbol else None)
            result.setdefault(c, (glyph, inside))

    def ranges(rows, condition):
        add({c: g + c - a for a, b, g in rows for c in range(a, b + 1)}, condition)

    for name, (first, character) in FONTS.items():
        add({character: first, **font_map(Source("FreeInk" + name), first)})
    add(header_ranges("IpaData.h", 46000), "FREEINK_NOTO_IPA")
    # Callers ask han::find or their own table whether a sign can be drawn, so most stay in every build.
    add(header_ranges("SymbolData.h", 46500))
    ranges(HAN + HANGUL, "FREEINK_NOTO_CJK")
    fonts = {name: Source("FreeInk" + name) for name in INDIC}
    ids, count = numbers(fonts)
    for name, font in fonts.items():
        add({c: INDIC_FIRST + ids[name][g] for c, g in font_map(font, 0).items()}, "FREEINK_NOTO_INDIC")
    (first, _, glyph), *others = PRIVATE
    ranges([(first, first + count - 1, glyph)], "FREEINK_NOTO_INDIC")
    ranges(others, None)
    return result


def character_ranges(found):
    rows = []
    for c, (glyph, condition) in sorted(found.items()):
        if rows and rows[-1][1] == c - 1 and rows[-1][2] + c - rows[-1][0] == glyph and rows[-1][3] == condition:
            rows[-1][1] = c
        else:
            rows.append([c, c, glyph, condition])
    lines, last = ["inline constexpr inktype::Range characters[]={"], None
    for first, end, glyph, condition in rows:
        if condition != last:
            lines += (["#endif"] if last else []) + ([f"#if {condition}"] if condition else []) + [""]
            last = condition
        lines[-1] += f"{{0x{first:X},0x{end:X},{glyph}}},"
    return "\n".join(line for line in lines + (["#endif"] if last else []) + ["};"] if line) + "\n"


def pair_kerning(source):
    """The class table of the kern feature: ({glyph: class} for both sides, rows of values). Class 0 has no kerning."""
    gpos = source.font["GPOS"].table
    lookups = {i for f in gpos.FeatureList.FeatureRecord if f.FeatureTag == "kern" for i in f.Feature.LookupListIndex}
    tables = [t for i in lookups for t in gpos.LookupList.Lookup[i].SubTable]
    assert len(tables) == 1 and tables[0].LookupType == 2 and tables[0].Format == 2, "Kerning must be one table of classes"
    table, index = tables[0], {n: i for i, n in enumerate(source.names)}
    left = {index[n]: table.ClassDef1.classDefs.get(n, 0) for n in table.Coverage.glyphs}
    right = {index[n]: c for n, c in table.ClassDef2.classDefs.items()}
    rows = [[(r.Value1.XAdvance if r.Value1 else 0) or 0 for r in record.Class2Record] for record in table.Class1Record]
    assert not any(rows[0]) and not any(row[0] for row in rows), "Kerning with class 0 is not supported"
    return left, right, rows


def kerning(codepoints):
    faces = [pair_kerning(Source("FreeInkSans-" + s)) for s in STYLES]
    units = sorted({v for *_, rows in faces for row in rows for v in row if v})
    assert len(units) <= 128
    body = "// Every value that occurs, in 1000 units per em\n" + array("int16_t", "units", units)
    seen, records = {}, []

    def shared(kind, name, values):
        key = kind, tuple(values)
        if key not in seen:
            seen[key] = name
            nonlocal body
            body += array(kind, name, values)
        return seen[key]

    for style, (left, right, rows) in zip(STYLES, faces):
        name, fields, counts = style[0].lower() + style[1:], [], []
        for side, classes in (("Left", left), ("Right", right)):
            pairs = [(c, classes[g]) for c, g in codepoints if classes.get(g) and c not in UNKERNED]
            fields += [shared("uint16_t", f"{name}{side}", [c for c, _ in pairs]),
                       shared("uint8_t", f"{name}{side}Classes", [k for _, k in pairs])]
            counts.append(len(pairs))
        starts, columns, values = [0], [], []
        for row in rows[1:]:
            columns += [i for i, v in enumerate(row[1:]) if v]
            values += [units.index(v) for v in row[1:] if v]
            starts.append(len(values))
        fields += [shared("uint16_t", name + "Rows", starts), shared("uint8_t", name + "Columns", columns),
                   shared("int8_t", name + "Values", values)]
        records.append((*fields, *counts, len(rows) - 1, len(rows[0]) - 1))
    return body + ("""// Kerning by classes, which count from 1. Row r of the left class r + 1 is columns[rows[r]] to columns[rows[r + 1]]:
// right classes minus 1, in order, with an index into units for each.
struct Face {
  const uint16_t* left;  // Codepoints in order
  const uint8_t* leftClasses;
  const uint16_t* right;
  const uint8_t* rightClasses;
  const uint16_t* rows;
  const uint8_t* columns;
  const int8_t* values;
  uint16_t leftCount, rightCount;
  uint8_t leftClassCount, rightClassCount;
};
// Regular, bold, italic, bold italic. Sans and Serif share them.
""" + structs("Face", "faces", records))


def text_data():
    found = characters()
    latin = sorted((c, g) for c, (g, _) in found.items() if g < 1197)
    names = {"ff": 0xFB00, "fi": 0xFB01, "fl": 0xFB02, "ffi": 0xFB03, "ffl": 0xFB04}
    pairs = [(names.get(n[:-1], ord(n[0])), ord(n[-1]), c) for n, c in names.items() if c in found]
    body = ("// The glyph of every character\n" + character_ranges(found) +
            "// Left and right character, and the ligature that replaces them\nstruct Ligature { uint16_t left, right, ligature; };\n" +
            structs("Ligature", "ligatures", pairs) + "namespace kerning {\n" + kerning(latin) + "}  // namespace kerning\n")
    return header("TextData.h", body, ("<FreeInkType.h>", "", '"Config.h"'))
