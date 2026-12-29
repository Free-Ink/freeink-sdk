"""Shared by the tools that write include/noto: reads source fonts and formats the headers."""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "source"
OUTPUT = ROOT / "include/noto"
sys.path.insert(0, str(ROOT.parent / "FreeInkType/tools"))
import inktype_font as inktype  # noqa: E402

NOTE = "// Generated font data. Licensed under the SIL Open Font License 1.1, see ../../licenses. Do not edit.\n"


class Source:
    """A font file whose glyph order is the glyph numbering."""

    def __init__(self, name):
        from fontTools.ttLib import TTFont
        self.font = TTFont(SOURCE / (name + ".ttf"), recalcBBoxes=False)
        self.names = self.font.getGlyphOrder()
        table = self.font["glyf"]
        self.advances = [self.font["hmtx"][n][0] for n in self.names]
        self.outlines = []
        for n in self.names:
            points, ends, flags = table[n].getCoordinates(table)
            starts = [0] + [e + 1 for e in ends]
            self.outlines.append([[(int(x), int(y), f & 1) for (x, y), f in zip(points[a:b], flags[a:b])]
                                  for a, b in zip(starts, starts[1:])])


def bounds(contours):
    if not contours:
        return 0, 0, 0, 0
    xs, ys = [p[0] for c in contours for p in c], [p[1] for c in contours for p in c]
    return min(xs), min(ys), max(xs), max(ys)


def pieces(contours):
    return [inktype.write_contour(c) for c in contours]


def reference(x, y, offset):
    assert -2048 <= x < 2048 and -2048 <= y < 2048 and offset < 65536
    return (x + 2048 | y + 2048 << 12 | offset << 24).to_bytes(5, "little")


def wrap(text):
    lines = []
    for line in text.splitlines():
        while len(line) > 118 and not line.startswith("//"):
            cut = line.rfind(",", 0, 118) + 1
            if not cut:
                break
            lines.append(line[:cut])
            line = line[cut:].lstrip()
        lines.append(line)
    return "\n".join(lines) + "\n"


def array(kind, name, values, sections=()):
    """An array definition. sections are (start, end, condition) for parts that a build can leave out."""
    values, out, at = list(map(str, values)), f"inline constexpr {kind} {name}[]={{", 0
    for start, end, condition in sections:
        out += "".join(v + "," for v in values[at:start]) + f"\n#if {condition}\n" + "".join(v + "," for v in values[start:end]) + "\n#endif\n"
        at = end
    return out + ",".join(values[at:]) + "};\n"


def structs(kind, name, rows, suffix=""):
    return array(kind, name, ("{" + ",".join(f"{v}{suffix}" for v in row) + "}" for row in rows))


def header(name, body, includes=(), space=None):
    if space:
        body = f"namespace {space} {{\n{body}}}  // namespace {space}\n"
    lines = "".join(f"#include {i}\n" if i else "\n" for i in ("<stdint.h>", *includes))
    return name, wrap(f"#pragma once\n{NOTE}{lines}\nnamespace freeink {{\nnamespace noto {{\n{body}"
                      "}  // namespace noto\n}  // namespace freeink\n")


def flash(text):
    """Bytes of data in a header, for the size report."""
    sizes, total = {"uint8_t": 1, "int8_t": 1, "uint32_t": 4, "uint16_t": 2, "int16_t": 2, "inktype::Shape": 8, "inktype::Range": 12,
                    "Letters": 8, "Point": 2, "Mark": 12 // 4}, 0  # A mark has four braces
    for kind, body in re.findall(r"constexpr ([\w:]+) \w+\[\]=\{(.*?)\};", text, re.S):
        body = re.sub(r"^#.*$", "", body, flags=re.M)
        total += sizes.get(kind, 0) * (body.count("{") if "{" in body else len(re.findall(r"\d+", body)))
    return total
