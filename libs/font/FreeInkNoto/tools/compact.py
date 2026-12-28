"""Lossless bounds and contour references for the built-in Latin Serif option.

Only the built-in letter banks use these tables. Each address still finds one drawing
directly. The contours, the other scripts and the card file format stay unchanged.
"""
from collections import Counter, defaultdict
from types import SimpleNamespace
import unicodedata

from banks import STYLES, compile_banks
from common import Source, array, header, inktype, reference

# The schwas used in Azerbaijani have no combining marks.
RANGES = ((0x20, 0x7E), (0xA0, 0x17F), (0x18F, 0x18F), (0x259, 0x259), (0x2010, 0x2026), (0xFB00, 0xFB06))


def serif_ids(source):
    """Keep the core alphabet and every accented Latin letter in the source.

    NFKD also recognizes the three DZ digraphs with caron. It selects letters only.
    We compile their real outlines, including any changes to the base.
    """
    cmap = source.font.getBestCmap()
    selected = {c for lo, hi in RANGES for c in range(lo, hi + 1)}
    for cp in cmap:
        char = chr(cp)
        if unicodedata.name(char, "").startswith("LATIN ") and unicodedata.category(char).startswith("L"):
            if any(unicodedata.combining(part) for part in unicodedata.normalize("NFKD", char)):
                selected.add(cp)
    return sorted({source.names.index(cmap[c]) for c in selected})


def slots(ids):
    """Turn consecutive runs into a direct lookup. The ASCII run is first."""
    body = "inline constexpr int serifSlot(unsigned glyph) {\n"
    at = 0
    while at < len(ids):
        end = at + 1
        while end < len(ids) and ids[end] == ids[end - 1] + 1:
            end += 1
        body += f"  if (glyph - {ids[at]} < {end - at}) return int(glyph) - {ids[at] - at};\n"
        at = end
    return body + "  return -1;\n}\n"


def advance_classes(sans):
    """Letters with the same four advances share a row, including their Serif counterparts."""
    rows = list(zip(*(s.advances for s in sans.values()), strict=True))
    ids = {row: i for i, row in enumerate(dict.fromkeys(rows))}
    body = array("uint16_t", "advanceClass", (ids[row] for row in rows))
    for style, widths in zip(STYLES, zip(*ids), strict=True):
        body += array("uint8_t", "widths" + style, inktype.advances([(w,) for w in widths]))
    return body


def serif_banks(faces, ids):
    """Filter the full banks without changing the order in which the hinter sees the contours."""
    pool, records = compile_banks(faces)
    selected = []
    for name, base, length, shapes, data in records:
        window = pool[base:base + length]
        refs = list(read_refs(data))
        used = set()
        for glyph in ids:
            word = shapes[glyph][1]
            start = (word >> 12) & 4095
            used.update(range(start, start + (word >> 24)))

        # Keep shared runs exactly once. Only the geometry addresses change.
        offsets = {old: new for new, old in enumerate(sorted(used))}
        positions = [refs[i] for i in sorted(used)]
        codes = {}
        for at in sorted({z for _, _, z in positions}):
            codes[at], origin = inktype.write_contour(inktype.read_contour(window, at))
            assert origin == (0, 0)
        boxes = []
        for glyph in ids:
            vertical, word = shapes[glyph]
            start = offsets[(word >> 12) & 4095] if word >> 24 else 0
            boxes.append((vertical, (word & 0xFF000FFF) | start << 12))
        selected.append((name, boxes, positions, codes))

    geometry, windows, places = inktype.pack_windows([set(codes.values()) for _, _, _, codes in selected])
    banks = []
    for i, (name, boxes, positions, codes) in enumerate(selected):
        base, length = windows[i]
        refs = b"".join(reference(x - 2048, y - 2048, places[i][codes[at]]) for x, y, at in positions)
        banks.append((name, base, length, boxes, refs))
    return geometry, banks


def prefixes(rows, widths, short_bits, total_bits):
    """Group high bits. Give a short prefix to the groups that replace the most long ones.

    Each record has a fixed length. A short prefix leaves space for more literal bits
    in each field. The high bits of the record distinguish the two lengths.
    """
    def shift(row, places):
        return tuple(x >> n for x, n in zip(row, places, strict=True))

    extra = [a - b for a, b in zip(short_bits, widths, strict=True)]
    group_size = 1 << sum(extra)
    limit = 1 << (total_bits - sum(short_bits))
    fine = {shift(row, widths) for row in rows}
    counts = Counter(shift(key, extra) for key in fine)
    ranked = sorted(counts, key=lambda key: (-counts[key], key))
    remaining = len(fine)
    split = None
    for i in range(min(len(ranked), limit) + 1):
        if remaining <= (limit - i) * group_size:
            split = i
        if i < len(ranked):
            remaining -= counts[ranked[i]]
    if split is None:
        raise ValueError("The prefix table no longer fits")
    short = {key: i for i, key in enumerate(ranked[:split])}
    rest = sorted(key for key in fine if shift(key, extra) not in short)
    long = {key: i + split * group_size for i, key in enumerate(rest)}
    keys = [*short, *rest]

    def encode(row):
        top = shift(row, short_bits)
        if top in short:
            word, sizes = short[top], short_bits
        else:
            word, sizes = long[shift(row, widths)], widths
        for value, bits in reversed(list(zip(row, sizes, strict=True))):
            word = word << bits | (value & ((1 << bits) - 1))
        assert 0 <= word < 1 << total_bits
        return word

    return split, keys, encode


def read_refs(data):
    assert len(data) % 5 == 0
    for i in range(0, len(data), 5):
        word = int.from_bytes(data[i:i + 5], "little")
        yield word & 4095, (word >> 12) & 4095, word >> 24


# Tags below this value address the bank's own table of repeated placements.
PLACEMENTS = 160


def placements(refs):
    """One byte for an exact repeat or two for a copy shifted up to 255 units right."""
    positions = defaultdict(list)
    for x, y, offset in refs:
        positions[y, offset].append(x)
    # Rank candidate origins by the bytes saved over a five-byte reference.
    choices = []
    for (y, offset), xs in positions.items():
        for x in sorted(set(xs)):
            choices.append((4 * xs.count(x) - 5, False, x, y, offset))
            choices.append((3 * sum(x <= v < x + 256 for v in xs) - 5, True, x, y, offset))
    selected, fixed, moved = {}, [], []
    for gain, shift, x, y, offset in sorted(choices, reverse=True):
        if gain <= 0 or len(fixed) + len(moved) == PLACEMENTS:
            break
        matches = [v for v in positions[y, offset] if (v, y, offset) not in selected
                   and (v == x or (shift and x <= v < x + 256))]
        if len(matches) < 2:
            continue
        table = moved if shift else fixed
        for v in matches:
            selected[v, y, offset] = (len(table), v - x if shift else None)
        table.append(reference(x - 2048, y - 2048, offset))
    codes = {key: bytes([i]) if dx is None else bytes([len(fixed) + i, dx])
             for key, (i, dx) in selected.items()}
    return codes, b"".join(fixed + moved), len(fixed)


def literals(rows):
    """Common y positions need only a low x byte. Other positions need both low bytes."""
    counts = Counter((x >> 8, y) for x, y, _ in rows)
    wide = sorted({(x, y >> 8) for x, y in counts})
    if PLACEMENTS + len(wide) > 256:
        raise ValueError("Too many position prefixes")
    common = [key for key, _ in counts.most_common(256 - PLACEMENTS - len(wide))]
    first_wide = PLACEMENTS + len(common)
    narrow = {key: PLACEMENTS + i for i, key in enumerate(common)}
    rest = {key: first_wide + i for i, key in enumerate(wide)}
    table = [x | y << 4 for x, y in common] + [x | y << 12 for x, y in wide]

    def encode(x, y, offset):
        tag = narrow.get((x >> 8, y))
        if tag is None:
            pos = bytes((rest[x >> 8, y >> 8], x & 255, y & 255))
        else:
            pos = bytes((tag, x & 255))
        return pos + offset.to_bytes(2, "little")

    return table, first_wide, encode


def pack_refs(spans, refs):
    """Move long lists to the front, keeping overlapping lists together.

    Few glyphs need many contours. Keeping their offsets small lets all banks share
    one 16-bit address space for pairs of (contour count, byte offset).
    """
    runs = []
    for start, count in sorted(spans):
        if not count:
            continue
        if runs and start < runs[-1][1]:
            lo, hi, longest = runs.pop()
            runs.append((lo, max(hi, start + count), max(longest, count)))
        else:
            runs.append((start, start + count, count))
    offsets = {}
    data = bytearray()
    for start, end, _ in sorted(runs, key=lambda r: -r[2]):
        for i in range(start, end):
            offsets[i] = len(data)
            data.extend(refs[i])
    return data, [(count, offsets[i] if count else 0) for i, count in spans]


def span_codes(banks):
    # Each high byte chooses a contour count and a 256-byte block. The low byte stays literal.
    sizes = Counter()
    for bank in banks.values():
        for count, offset in bank.spans:
            sizes[count] = max(sizes[count], (offset >> 8) + 1)
    bases, table = {}, []
    for count, blocks in sorted(sizes.items()):
        bases[count] = len(table) << 8
        table.extend(count << 8 | i for i in range(blocks))
    if len(table) > 256 or max(sizes) > 255:
        raise ValueError("Too many contour blocks or contours per glyph")
    return table, bases


def compact():
    sans = {"sans" + s: Source("FreeInkSans-" + s) for s in STYLES}
    ids = serif_ids(sans["sansRegular"])
    serif = {"serif" + s: Source("FreeInkSerif-" + s) for s in STYLES}
    for s in STYLES:
        assert serif_ids(serif["serif" + s]) == serif_ids(sans["sans" + s]) == ids
        assert serif["serif" + s].advances == sans["sans" + s].advances
    extra = {"extension" + s: Source("FreeInkExtension-" + s) for s in STYLES[:2]}
    marks = {"markStyle": Source("FreeInkMarks")}
    banks = {}
    body = slots(ids) + advance_classes(sans)
    for group in (sans, extra, marks, serif):
        if group is serif:
            pool, records = serif_banks(group, ids)
            body += array("uint8_t", "serifPool", pool)
        else:
            pool, records = compile_banks(group)
        for name, base, length, shapes, data in records:
            # The existing banks own the Sans, extension and mark contour pools.
            geometry = f"serifPool+{base}" if group is serif else f"noto::{name}.geometry"
            refs = list(read_refs(data))
            boxes, spans = [], []
            advances = group[name].advances
            widths = [advances[i] for i in ids] if group is serif else advances
            for (a, b), width in zip(shapes, widths, strict=True):
                count, first = b >> 24, b >> 12 & 4095
                assert first + count <= len(refs)
                # The right bearing repeats more often than xMax.
                right = (b & 4095) - width + 512
                assert 0 <= right < 4096
                boxes.append((a & 1023, a >> 10 & 2047, a >> 21, right))
                spans.append((first, count))
            codes, origins, fixed = placements(refs)
            banks[name] = SimpleNamespace(boxes=boxes, spans=spans, refs=refs, geometry=geometry, length=length,
                                          codes=codes, origins=origins, fixed=fixed)

    rows = (row for bank in banks.values() for row in bank.boxes)
    split, codes, box = prefixes(rows, (5,) * 4, (6,) * 4, 32)
    table = b"".join((x | y << 5 | t << 11 | r << 17).to_bytes(3, "little") for x, y, t, r in codes)
    body += f"inline constexpr unsigned shortBoxes={split};\n" + array("uint8_t", "boxCodes", table)
    rows = (row for bank in banks.values() for row in bank.refs if row not in bank.codes)
    positions, wide, literal = literals(rows)
    body += f"inline constexpr unsigned literalTag={PLACEMENTS}, wideTag={wide};\n"
    body += array("uint16_t", "positions", positions)
    for bank in banks.values():
        tokens = [bank.codes[r] if r in bank.codes else literal(*r) for r in bank.refs]
        bank.data, bank.spans = pack_refs(bank.spans, tokens)

    blocks, bases = span_codes(banks)
    body += f"inline constexpr unsigned maxContours={max(bases)};\n"
    body += array("uint16_t", "blocks", blocks)
    for name, bank in banks.items():
        body += array("uint32_t", name + "Bounds", (str(box(row)) + "u" for row in bank.boxes))
        body += array("uint16_t", name + "Spans", (bases[n] + at for n, at in bank.spans))
        body += array("uint8_t", name + "Refs", bank.data)
        body += array("uint8_t", name + "Origins", bank.origins)
        fallback = "&sans" + name[5:] if name in serif else "nullptr"
        style = STYLES.index(name[5:]) if name in serif else 0
        body += (f"inline constexpr Bank {name}={{{name}Bounds,{name}Spans,{name}Refs,{name}Origins,"
                 f"{bank.geometry},{fallback},{bank.length},{style},{bank.fixed}}};\n")
    return header("CompactData.h", body, ('"CompactBank.h"', '"LatinData.h"', '"MarkData.h"'), space="compact")
