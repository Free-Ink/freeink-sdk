#!/usr/bin/env python3
"""Write the Han source fonts and regional maps from Noto Sans SC, TC and JP.

    uv run --with fonttools tools/make_han_source.py FOLDER

FOLDER holds the variable NotoSansSC.ttf, NotoSansTC.ttf and NotoSansJP.ttf from github.com/google/fonts. Those
keep overlapping strokes apart, which the packer needs. A region marked - in a source map stays without a drawing. To add
one, put any number there. Glyph numbers are fixed: 4096 and up, in the order of the callers' character tables.
Run build_data.py han afterwards.
"""
import sys
from hashlib import sha256
from multiprocessing import Pool
from pathlib import Path

from fontTools import subset
from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPointPen
from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont

import han
from common import SOURCE

FONTS = (("NotoSansSC.ttf", "a3041811a78c361b1de50f953c805e0244951c21c5bd412f7232ef0d899af0da"),
         ("NotoSansTC.ttf", "864727d210d54f2537bbe23b3a839436c3992af72de9322af5270897246bd44f"),
         ("NotoSansJP.ttf", "c2f3b4d463500a2ddcd3849cded1fceeb9fd6d1c32e6cbecd568453ba50fc68f"))


def outlines(job):
    """{codepoint: contours} at weight 400."""
    path, digest, characters = job
    if sha256(path.read_bytes()).hexdigest() != digest:
        print(f"Note: {path.name} is another version than the one used before, so drawings may change.")
    font, options = TTFont(path), subset.Options()
    options.layout_features, options.notdef_outline = [], False
    keep = subset.Subsetter(options)
    keep.populate(unicodes=characters)
    keep.subset(font)
    font = instantiateVariableFont(font, {"wght": 400})
    names, table, result = font.getBestCmap(), font["glyf"], {}
    for c in sorted(characters & set(names)):
        points, ends, flags = table[names[c]].getCoordinates(table)
        starts = [0] + [e + 1 for e in ends]
        result[c] = tuple(tuple((round(x), round(y), f & 1) for (x, y), f in zip(points[a:b], flags[a:b]))
                          for a, b in zip(starts, starts[1:]))
    return result


def glyph(contours):
    pen = TTGlyphPointPen(None)
    for contour in contours:
        pen.beginPath()
        for i, (x, y, on) in enumerate(contour):
            pen.addPoint((x, y), "qcurve" if on and not contour[i - 1][2] else "line" if on else None)
        pen.endPath()
    return pen.glyph()


def generate(folder, name, table):
    rows = list(han.rows(table))
    characters = {c[0] for _, c, _ in rows}
    with Pool(3) as pool:
        fonts = pool.map(outlines, [(folder / file, digest, characters) for file, digest in FONTS])
    before = [d for _, _, drawings in rows for d in drawings]
    chosen = []
    for number, (c, *_), wanted in rows:
        own = [f.get(c) for f in fonts]
        # A font can lack a character that its region still needs. Then it keeps sharing the drawing it shared.
        chosen.append([None if d is None else own[r] or next(o for o, w in zip(own, wanted) if o and w == d)
                       for r, d in enumerate(wanted)])
    drawings = sorted({d for row in chosen for d in row if d}, key=lambda d: (len(d), sum(map(len, d)), d))
    index = {d: i for i, d in enumerate(drawings)}
    names = [f"d{i:04d}" for i in range(len(drawings))]
    lines = [line for line in (SOURCE / table).read_text().splitlines() if line.startswith("#")]
    cmap = {}
    for (number, codes, _), row in zip(rows, chosen):
        numbers = [None if d is None else index[d] for d in row]
        lines.append(f"{number}\t{'+'.join(f'{c:X}' for c in codes)}\t" + "\t".join("-" if n is None else str(n) for n in numbers))
        cmap[codes[0]] = names[next(n for n in numbers if n is not None)]
    (SOURCE / table).write_text("\n".join(lines) + "\n")
    build = FontBuilder(font=TTFont(SOURCE / "FreeInkHan.ttf", recalcTimestamp=False))
    for tag in ("glyf", "loca", "hmtx", "cmap", "post"):
        del build.font[tag]
    build.setupGlyphOrder(names)
    build.setupCharacterMap(cmap)
    build.setupGlyf({n: glyph(d) for n, d in zip(names, drawings)})
    build.setupHorizontalMetrics({n: (1000, build.font["glyf"][n].xMin) for n in names})
    build.setupPost()
    build.font.save(SOURCE / (name + ".ttf"))
    after = [d and index[d] for row in chosen for d in row]
    print(f"{len(rows)} characters, {len(drawings)} drawings; {sum(a != b for a, b in zip(before, after))} of the table's numbers changed")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    for font, table in han.SOURCES:
        generate(Path(sys.argv[1]), font, table)
