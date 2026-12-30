"""Places of Hebrew and Arabic marks, worked out with HarfBuzz from source/Hebrew-*.ttf and Arabic-*.ttf.

These are Noto Sans Hebrew and Noto Sans Arabic with their GPOS tables. FreeInkExtension has the same outlines
without the tables. The places are stored for each letter, and for the joined Arabic forms that have a codepoint.
"""
import unicodedata

from common import SOURCE, array, header, structs

WEIGHTS = ("Regular", "Bold")
STEP = 8  # Font units in one step of a stored point
NONE = -128
ZWJ, ALEF, BEH = "\u200d", "\u0627", "\u0628"
ISOLATED_AFTER_ALEF = (0xFEE9,)  # On its own, a heh has a wider glyph
SHIN, SHIN_DOT, HOLAM = 0x05E9, 0x05C1, 0x05B9
HEBREW = range(0x05D0, 0x05F3)
# Letters and joined forms. Compatibility ligatures are left out, except lam-alef.
ARABIC = [
    *range(0x0620, 0x0675), *range(0x0679, 0x0700), *range(0xFB50, 0xFBB2),
    *range(0xFBD3, 0xFBEA), *range(0xFBFC, 0xFC00), *range(0xFE80, 0xFEFD),
]


def check_outlines(path, weight, codepoints):
    """The places are only right for glyphs with the same outlines."""
    from fontTools.ttLib import TTFont
    shapes = []
    for font in (TTFont(path), TTFont(SOURCE / f"FreeInkExtension-{weight}.ttf")):
        cmap, glyf, widths = font.getBestCmap(), font["glyf"], font["hmtx"]
        # A contour can start at another point, so the order does not count.
        shapes.append({
            cp: (widths[cmap[cp]], sorted(glyf[cmap[cp]].getCoordinates(glyf)[0])) for cp in codepoints if cp in cmap
        })
    changed = [f"U+{cp:04X}" for cp, shape in shapes[1].items() if shape != shapes[0].get(cp)]
    assert not changed, f"FreeInkExtension-{weight} differs from {path.name}: {' '.join(changed)}"


class Script:
    def __init__(self, name, tag, letters, marks, probes):
        import uharfbuzz
        from fontTools.ttLib import TTFont
        paths = [SOURCE / f"{name}-{weight}.ttf" for weight in WEIGHTS]
        self.hb = uharfbuzz
        self.fonts = [uharfbuzz.Font(uharfbuzz.Face(path.read_bytes())) for path in paths]
        self.sources = [TTFont(path) for path in paths]
        for path, weight in zip(paths, WEIGHTS):
            check_outlines(path, weight, [*letters, *marks])
        cmap = self.sources[0].getBestCmap()
        self.tag, self.probes = tag, probes
        self.letters = [cp for cp in letters if cp in cmap and unicodedata.category(chr(cp)) in ("Lo", "Lm")]
        self.marks = [cp for cp in marks if cp in cmap and unicodedata.category(chr(cp)) == "Mn"]

    def shape(self, weight, text, kern=False):
        buffer = self.hb.Buffer()
        buffer.add_str(text)
        buffer.direction, buffer.script = "rtl", self.tag
        self.hb.shape(self.fonts[weight], buffer, {"kern": kern})
        return list(zip(buffer.glyph_infos, buffer.glyph_positions))

    def place(self, weight, text, mark):
        """Position of the last `mark` in `text` from the left edge of the word, or None."""
        glyph, pen, found = self.fonts[weight].get_nominal_glyph(mark), 0, None
        for info, position in self.shape(weight, text):
            if info.codepoint == glyph and found is None:
                found = (pen + position.x_offset, position.y_offset)
            pen += position.x_advance
        return found if found != (0, 0) else None

    def width_change(self, weight, letter, text, before):
        """How much wider the glyph of `letter` is than the one Noto uses for `text` after `before`."""
        font = self.sources[weight]
        shaped = sum(p.x_advance for i, p in self.shape(weight, before + text) if i.cluster >= len(before))
        return font["hmtx"][font.getBestCmap()[letter]][0] - shaped

    def points(self, weight, letter):
        """The place of every probe on a letter. A lam-alef has the lam's first, then the alef's."""
        kind, text = "", chr(letter)
        decomposition = unicodedata.decomposition(text).split()
        if decomposition and decomposition[0].startswith("<"):
            kind, text = decomposition[0], "".join(chr(int(cp, 16)) for cp in decomposition[1:])
        before = ZWJ if kind in ("<final>", "<medial>") else ""
        after = ZWJ if kind in ("<initial>", "<medial>") else ""
        if letter in ISOLATED_AFTER_ALEF:
            before = ALEF
        # Noto also has narrow and wide forms of some joined letters. The extra width is left of the dots.
        change = self.width_change(weight, letter, text + after, before)
        assert abs(change) < 50, f"U+{letter:04X} has another glyph in this context"
        places = [
            self.place(weight, before + text[:end] + chr(probe) + text[end:] + after, probe)
            for end in range(1, len(text) + 1)
            for probe in self.probes
        ]
        return [place and (place[0] + change, place[1]) for place in places]

    def describe(self, mark, points):
        """Slot, shift from the probe of that slot, and height for the next mark. None if it has no anchor."""
        if mark == SHIN_DOT:  # Goes on one letter only, so it can share the slot of holam
            slot, shifts = self.probes.index(HOLAM), []
            for weight in range(2):
                x, y = self.place(weight, chr(SHIN) + chr(mark), mark)
                at = points[weight][SHIN][slot]
                shifts.append((x - at[0], y - at[1]))
            return slot, shifts, (0, 0)
        for slot in range(len(self.probes)):
            shifts = []
            for weight in range(2):
                seen = []
                for letter in self.letters:
                    at = points[weight][letter]
                    placed = self.place(weight, chr(letter) + chr(mark), mark) if letter < 0x0700 else None
                    if at[slot] and placed:
                        seen.append((placed[0] - at[slot][0], placed[1] - at[slot][1]))
                best = max(sorted(set(seen)), key=seen.count) if seen else None
                if not best or seen.count(best) < 0.9 * len(seen):
                    break
                shifts.append(best)
            if len(shifts) == 2:
                return slot, shifts, [self.rise(weight, mark, slot) for weight in range(2)]
        return None

    def rise(self, weight, mark, slot):
        if self.tag != "Arab":
            return 0
        # These two come last in the order of marks, so HarfBuzz keeps them after `mark`.
        last = (0x0670, 0x0656)[slot]
        alone = self.place(weight, BEH + chr(last), last)
        stacked = self.place(weight, BEH + chr(mark) + chr(last), last)
        return abs(stacked[1] - alone[1]) if stacked else 0


def hebrew_pairs(script):
    """Store nonzero pairs in the left-to-right order used by the drawing loop."""
    alphabet = range(0x05D0, 0x05EB)
    values, pairs = {}, []
    for left in alphabet:
        for right in alphabet:
            text = chr(right) + chr(left)
            shifts = []
            for weight, font in enumerate(script.fonts):
                assert font.face.upem == 1000
                plain = script.shape(weight, text)
                kerned = script.shape(weight, text, kern=True)
                assert len(plain) == len(kerned) == 2
                for i, cp in enumerate((left, right)):
                    info, pos = plain[i]
                    glyph, adjusted = kerned[i]
                    assert info.codepoint == glyph.codepoint == font.get_nominal_glyph(cp)
                    assert adjusted.y_offset == pos.y_offset and adjusted.y_advance == pos.y_advance
                    shift = adjusted.x_advance - pos.x_advance
                    assert shift == adjusted.x_offset - pos.x_offset and (i or not shift)
                shifts.append(shift)
            if any(shifts):
                slot = values.setdefault(tuple(shifts), len(values))
                assert slot < 64 and all(-128 <= x < 128 for x in shifts)
                key = (left - alphabet.start) * len(alphabet) + right - alphabet.start
                pairs.append((key << 6) | slot)
    return (array("uint16_t", "hebrewPairs", pairs) +
            array("int8_t", "hebrewShifts", (v for pair in values for v in pair)))


def mark_anchors():
    scripts = [
        Script("Hebrew", "Hebr", HEBREW, range(0x0591, 0x05C8), (0x05B4, 0x05BD, 0x05BC, 0x05BF, HOLAM)),
        Script("Arabic", "Arab", ARABIC, range(0x0610, 0x06EE), (0x064E, 0x0650)),
    ]
    ranges, stored, marks = [], ([], []), []
    for script in scripts:
        points = [{letter: script.points(weight, letter) for letter in script.letters} for weight in range(2)]
        for letter in script.letters:
            slots = len(points[0][letter])
            if ranges and ranges[-1][1] == letter - 1 and ranges[-1][3] == slots:
                ranges[-1][1] = letter
            else:
                ranges.append([letter, letter, len(stored[0]), slots])
            for weight in range(2):
                stored[weight].extend(points[weight][letter])
        for mark in script.marks:
            found = script.describe(mark, points)
            if found:
                slot, ((x, y), (bold_x, bold_y)), rises = found
                rise, bold_rise = (round(v / STEP) for v in rises)
                marks.append((mark, f"{{{x},{bold_x}}}", f"{{{y},{bold_y}}}", slot, f"{{{rise},{bold_rise}}}"))
    rows = [[(round(p[0] / STEP), round(p[1] / STEP)) if p else (NONE, 0) for p in weight] for weight in stored]
    body = (f"constexpr int step = {STEP};  // Font units in one step of a point\n"
            f"constexpr int none = {NONE};  // x of a slot without an anchor\n"
            "// Letters with the same number of slots. The points of the first one start at index. Hebrew letters have\n"
            "// five slots, Arabic ones two, above and below, and a lam-alef has two for the lam, then two for the alef.\n"
            "struct Letters { uint16_t first, last, index, slots; };\n"
            "// A mark goes to its slot's point plus x and y, in font units, for regular and bold. The next mark in the same\n"
            "// slot goes rise steps farther from the letter.\n"
            "struct Mark { uint16_t codepoint; int16_t x[2]; int8_t y[2]; uint8_t slot, rise[2]; };\n"
            "struct Point { int8_t x, y; };\n" +
            structs("Letters", "letters", ranges) + structs("Mark", "marks", marks) +
            structs("Point", "regular", rows[0]) + structs("Point", "bold", rows[1]) +
            hebrew_pairs(scripts[0]))
    return header("MarkAnchors.h", body, space="anchors")
