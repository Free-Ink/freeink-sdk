"""Placement of Thai and Lao marks, worked out with HarfBuzz from source/Thai.ttf and Lao.ttf.

Every letter with every pair of marks is shaped once. The table keeps the differences as short shared columns,
and corrects the sizes from 17 to 47 pixels where rounding the parts apart would move a mark by a pixel.
"""
import itertools
import unicodedata

from common import SOURCE, Source, array, header, structs

SIZES = range(17, 48)
MARKS_FIRST = 2510


class Script:
    def __init__(self, name):
        import uharfbuzz
        from fontTools.ttLib import TTFont
        path = SOURCE / (name + ".ttf")
        self.hb, self.name, self.origin = uharfbuzz, name, {"Thai": 0xE00, "Lao": 0xE80}[name]
        self.face = uharfbuzz.Font(uharfbuzz.Face(path.read_bytes()))
        font = TTFont(path)
        self.nominal = {chr(c): font.getGlyphID(g) for c, g in font.getBestCmap().items() if 0 <= c - self.origin < 128}
        self.widths = [font["hmtx"][g][0] for g in font.getGlyphOrder()]
        marks = [c for c in self.nominal if unicodedata.category(c).startswith("M")]
        am = chr(self.origin + 0x33)
        self.bases = [c for c in self.nominal if c not in marks and c != am]
        first = [c for c in marks if ord(c) - self.origin not in range(0x48, 0x4D)]
        second = [c for c in marks if c not in first]
        found = marks + [am] + [x + y for x in first for y in second] + [x + am for x in second]
        if name == "Lao":
            low = "\u0EBC"
            found += [low + c for c in first] + [low + x + y for x in first for y in second] + [low + y + am for y in second] + [low + am]
        self.sequences = sorted(set(found), key=lambda s: (len(s), s))

    def shape(self, text, scale=1000):
        self.face.scale = scale, scale
        buffer = self.hb.Buffer()
        buffer.add_str(text)
        buffer.guess_segment_properties()
        self.hb.shape(self.face, buffer)
        return tuple((i.codepoint, p.x_advance, p.x_offset, p.y_offset) for i, p in zip(buffer.glyph_infos, buffer.glyph_positions))


class Columns:
    """Glyphs, horizontal and vertical places are separate columns, shared by all rules."""

    def __init__(self):
        self.selectors, self.columns, self.slots = {}, {}, {(0, 0, 0): 0}
        self.indices, self.values, self.rows, self.exceptions, self.kerned = [], [], [], {}, {}

    def intern(self, vector):
        if not any(vector):
            return 0
        if vector not in self.columns:
            table = {}
            ids = tuple(table.setdefault(v, len(table)) for v in vector)
            if ids not in self.selectors:
                bits = max(ids).bit_length()
                assert bits <= 6 and len(self.indices) < 8192
                self.selectors[ids] = len(self.indices) | bits << 13
                stream = sum(v << i * bits for i, v in enumerate(ids))
                self.indices += stream.to_bytes((bits * len(ids) + 7) // 8, "little")
            self.rows.append((self.selectors[ids], len(self.values)))
            self.values += table
            self.columns[vector] = len(self.columns) + 1
        return self.columns[vector]

    def recipe(self, rows):
        return [self.slots.setdefault(tuple(self.intern(axis) for axis in zip(*slot)), len(self.slots)) for slot in zip(*rows)]

    def coordinate(self, raw, positions):
        assert -1024 <= raw < 1024
        fixes = []
        for px, actual in zip(SIZES, positions):
            off = pixels(actual) - pixels(raw * ((px << 22) // 1000) + 32768 >> 16)
            if off:
                assert abs(off) == 1
                fixes.append(px | (64 if off < 0 else 0))
        if not fixes:
            return raw & 2047
        assert len(fixes) <= 3
        key = raw & 2047 | sum(v << 11 + 7 * i for i, v in enumerate(fixes))
        return 2048 + self.exceptions.setdefault(key, len(self.exceptions))

    def horizontal(self, raw, positions, kerned):
        plain = self.coordinate(raw, positions)
        if not kerned:
            return plain
        return 32768 + self.kerned.setdefault((plain, self.coordinate(raw + 30, kerned)), len(self.kerned))


def pixels(value):
    return (1 if value >= 0 else -1) * ((abs(value) + 32) // 64)


def mark_rules():
    font = Source("FreeInkMarks")
    # The first letters are named after their font and glyph, such as thai.17.
    number = {}
    for i, name in enumerate(font.names):
        script, _, glyph = name.partition(".")
        if script in ("thai", "lao"):
            number[script.capitalize(), int(glyph)] = i
    assert sorted(number.values()) == list(range(len(number)))
    shared, tables, rules, pairs = Columns(), [], {}, {}
    for name in ("Thai", "Lao"):
        script = Script(name)
        shape, bases = script.shape, script.bases
        for (owner, glyph), i in number.items():
            assert owner != name or font.advances[i] == script.widths[glyph], f"{name} glyph {glyph}: different width"

        def pack(record, scaled, kerned):
            glyph, width, x, y = record
            i = number[name, glyph]
            assert width in (font.advances[i], font.advances[i] - 30)
            return (i + 1 + 256 * (width != font.advances[i]), shared.horizontal(x, [v[2] for v in scaled], kerned),
                    shared.coordinate(y, [v[3] for v in scaled]))

        group = {c: i for i, c in enumerate(bases)}
        for c in map(chr, range(script.origin, script.origin + 128)):
            tables.append((group.get(c, 255), number[name, script.nominal[c]] + 1 if c in script.nominal and unicodedata.name(c, "") else 0))
        contexts = [("", s, "") for s in script.sequences]
        if name == "Lao":
            contexts += [("\u0EC0", s, "") for s in script.sequences if "\u0EB1" in s or "\u0EBB" in s]
            contexts += [("", s, "\u0EC2") for s in script.sequences if "\u0ECE" in s]
        for before, marks, after in contexts:
            key = 1 if name == "Thai" else 2
            for c in marks:
                key = key * 128 + (ord(c) & 127)
            key += (1 << 26) * bool(before) + (1 << 25) * bool(after)
            stream = []
            for base in bases:
                text = before + base + marks + after
                found = shape(text)[len(before):-1 if after else None]
                assert len(found) <= 5
                scaled = [shape(text, 64 * px) for px in SIZES]
                kerned = []
                # In Lao the kern before aa changes the advance of the base before the marks are rounded.
                if base in "\u0E88\u0E89\u0EA7\u0EAD" and not after and not any(c in marks for c in "\u0ECD\u0EB3\u0EBA"):
                    other = shape(text + "\u0EB2")[len(before):-1]
                    assert len(found) == len(other) and other[0][1] == found[0][1] - 30
                    assert all(a[2] == b[2] + 30 for a, b in zip(other[1:], found[1:]))
                    kerned = [shape(text + "\u0EB2", 64 * px) for px in SIZES]
                row = [(0, 0, 0)] * 5
                for slot, record in enumerate(found):
                    if slot or record != shape(base)[0]:
                        j = slot + len(before)
                        row[slot] = pack(record, [r[j] for r in scaled], [r[j][2] for r in kerned] if slot else [])
                stream.append(row)
            rules[key] = shared.recipe(stream)
        for a, b in itertools.product(bases, bases):
            found = shape(a + b)
            if found == shape(a) + shape(b):
                continue
            key = (ord(a) - 0xE00) * 128 + (ord(b) & 127)
            if len(found) == 1:
                pairs[key] = 256 + number[name, found[0][0]]
            else:
                assert found[1] == shape(b)[0] and found[0][0] == script.nominal[a]
                pairs[key] = found[0][1] - shape(a)[0][1] + 128
                assert 0 <= pairs[key] < 256
    assert len(shared.columns) < 256 and len(shared.slots) <= 256 and max(shared.values) < 65536
    keys = sorted(rules)
    body = ("struct Column { uint16_t selector, offset; };\n" +
            array("uint8_t", "group", [g for g, _ in tables]) + array("uint8_t", "nominal", [n for _, n in tables]) +
            array("uint16_t", "widths", font.advances) +
            array("uint16_t", "pairKeys", sorted(pairs)) + array("uint16_t", "pairValues", [pairs[k] for k in sorted(pairs)]) +
            array("uint32_t", "suffix", keys) + array("uint8_t", "recipe", [i for k in keys for i in rules[k]]) +
            array("uint8_t", "selectBase", shared.indices + [0]) + array("uint16_t", "values", shared.values) +
            array("uint16_t", "kerned", [v for pair in shared.kerned for v in pair]) + structs("Column", "cols", shared.rows) +
            array("uint8_t", "axes", [v for slot in shared.slots for v in slot]) +
            array("uint32_t", "exceptions", [f"{v}u" for v in shared.exceptions]))
    return header("MarkRules.h", body, space="marks")
