"""Indic and further scripts: outlines, packed metrics, and the OpenType tables for shaping."""
import struct

import shaping
from common import Source, array, bounds, header, inktype, pieces, reference, structs

FIRST = 37000
INDIC = "Devanagari Bengali Gurmukhi Gujarati Oriya Tamil Telugu Kannada Malayalam Sinhala".split()
# Glyph numbers follow the order above. The last glyph of these two came later, after all the others.
LATE = ("Telugu", "Kannada")
LONG_OFFSETS = ("Devanagari", "Bengali", "Sinhala")
# Parts of the World font that share a window of outlines. The second and fourth part are related.
WORLD = (((0, 1163),), ((1163, 1603), (2823, 3123)), ((1603, 2823),))
# The order in the two compressed groups that takes the least flash.
GROUPS = (("Kannada", "Devanagari", "Gurmukhi", "Tamil", "Bengali", "Malayalam"), ("Gujarati", "Sinhala", "Telugu", "Oriya"))


def numbers(fonts):
    """The glyph numbers of each Indic font, counted from FIRST."""
    result, at = {}, 0
    for name in INDIC:
        count = len(fonts[name].names) - (name in LATE)
        result[name] = list(range(at, at + count))
        at += count
    for name in LATE:
        result[name].append(at)
        at += 1
    return result, at


def spans(groups, bits):
    """One list of references for all glyphs, and each glyph's place and count in one number."""
    records, positions = inktype.arrange(groups)
    assert len(records) <= 1 << bits
    return b"".join(records), [len(g) << bits | positions[g] for g in groups]


def lookup(ranges):
    return "".join(f"  if (id >= {FIRST + a} && id < {FIRST + b}) return id - {FIRST + a - at};\n" for a, b, at in ranges)


def outlines(name, codes, parts, ranges, bits):
    """codes are the glyphs in table order. parts are lists of positions in it that share a window."""
    pool, windows, places = inktype.pack_windows([{c for i in part for c, _ in codes[i]} for part in parts])
    bank, groups = [0] * len(codes), [()] * len(codes)
    for k, part in enumerate(parts):
        for i in part:
            bank[i] = windows[k][0]
            groups[i] = tuple(sorted(reference(x, y, places[k][c]) for c, (x, y) in codes[i]))
    refs, where = spans(groups, bits)
    steps = [(i, b) for i, b in enumerate(bank) if i and b != bank[i - 1]]
    body = (f"inline int lookup(unsigned id) {{\n{lookup(ranges)}  return -1;\n}}\n"
            "inline unsigned bank(unsigned local) {\n" + "".join(f"  if (local >= {i}) return {b};\n" for i, b in reversed(steps)) +
            f"  return {bank[0]};\n}}\n" + array("uint8_t", "refs", refs) + array("uint8_t", "geometry", pool))
    return body, where


def palettes(columns, capacity):
    """Shares a palette between blocks whenever their values still fit."""
    tables, chosen = [], [None] * len(columns)
    for i in sorted(range(len(columns)), key=lambda i: -len(set(columns[i]))):
        needed = set(columns[i])
        assert len(needed) <= capacity, f"Block {i} needs {len(needed)} of {capacity} values"
        options = [(len(needed - t), -len(t), k) for k, t in enumerate(tables) if len(needed | t) <= capacity and needed & t]
        if options:
            chosen[i] = min(options)[2]
            tables[chosen[i]] |= needed
        else:
            chosen[i] = len(tables)
            tables.append(needed)
    return tables, chosen


def metrics(rows, cut):
    """Metrics in blocks of 128 glyphs. Scripts.h reads them. rows are (box, advance, span)."""
    if cut:
        # An omitted block must not contribute values to the palettes of the remaining blocks.
        return ("#if FREEINK_NOTO_INDIC\n" + metrics(rows, 0) + "#else\n" +
                metrics(rows[cut:], 0) + "#endif\n")
    fields = []
    for (left, bottom, right, top), width, span in rows:
        # The right side bearing repeats more often than the right edge.
        fields.append((left + 1408, bottom + 768, right - width + 512, top + 512, span >> 16))
    blocks = [list(zip(*fields[i:i + 128])) for i in range(0, len(fields), 128)]
    values, bases, keys, shift = [], [0] * (5 * len(blocks)), [w >> 8 for _, w, _ in rows], 4
    for field, bits in enumerate((7, 6, 7, 6, 2)):
        tables, chosen = palettes([b[field] for b in blocks], 1 << bits)
        starts = []
        for t in tables:
            starts.append((len(values), {v: i for i, v in enumerate(sorted(t))}))
            values += sorted(t)
        for i, block in enumerate(blocks):
            base, index = starts[chosen[i]]
            bases[5 * i + field] = base
            for j, v in enumerate(block[field]):
                keys[128 * i + j] |= index[v] << shift
        shift += bits
    assert all(0 <= v < 65536 for v in values) and all(w < 4096 for _, w, _ in rows)
    return (array("uint16_t", "metricValues", values) + array("uint16_t", "metricBases", bases) +
            array("uint32_t", "metricKeys", keys) +
            array("uint8_t", "advanceBytes", [w & 255 for _, w, _ in rows]) +
            array("uint16_t", "offsetBytes", [s & 65535 for *_, s in rows]))


def script_data():
    fonts = {name: Source("FreeInk" + name) for name in INDIC}
    world = Source("FreeInkWorld")
    ids, count = numbers(fonts)
    rows = [None] * count
    order = [(name, k) for name in reversed(INDIC) for k in range(len(ids[name]))]
    codes = [pieces(fonts[name].outlines[k]) for name, k in order]
    # Scripts share almost nothing, so each has its own window of outlines, or two if one is too small.
    windows, start = [], 0
    for name in reversed(INDIC):
        n = len(ids[name])
        windows += [list(range(start + a, start + b)) for a, b in inktype.split_banks([(0, 0, 0, c) for c in codes[start:start + n]])]
        start += n
    ranges, at = [], 0
    for name in reversed(INDIC):
        n = len(ids[name]) - (name in LATE)
        ranges.append((ids[name][0], ids[name][0] + n, at))
        if name in LATE:
            ranges.append((ids[name][-1], ids[name][-1] + 1, at + n))
        at += len(ids[name])
    local, where = outlines("local", codes, windows, ranges, 14)
    for (name, k), span in zip(order, where):
        rows[ids[name][k]] = bounds(fonts[name].outlines[k]), fonts[name].advances[k], span
    parts = [[i for a, b in part for i in range(a, b)] for part in WORLD]
    assert sorted(i for p in parts for i in p) == list(range(len(world.names))), "WORLD must cover the font"
    others, where = outlines("world", [pieces(c) for c in world.outlines], parts, [(count, count + len(world.names), 0)], 13)
    rows += [(bounds(c), w, s) for c, w, s in zip(world.outlines, world.advances, where)]
    rows.append(((0, 0, 0, 0), 0, 0))  # An empty glyph at the end
    cut = count // 128 * 128
    body = (f"inline constexpr unsigned first={FIRST};\n"
            f"inline constexpr unsigned worldFirst={FIRST + count};  // The Indic glyphs come before\n"
            "// First glyph in the tables below, which are in groups of 128.\n"
            f"inline constexpr unsigned tableFirst=FREEINK_NOTO_INDIC ? first : first+{cut};\n" + metrics(rows, cut) +
            "// Position and contour count of a drawing. Sixteen low bits, then the last bits of the metric key.\n"
            "inline unsigned span(unsigned glyph) {\n  const unsigned i = glyph - tableFirst;\n"
            "  return offsetBytes[i] | unsigned(metricValues[metricBases[5 * (i >> 7) + 4] + (metricKeys[i] >> 30)]) << 16;\n}\n"
            f"#if FREEINK_NOTO_INDIC\nnamespace local {{\n{local}}}  // namespace local\n#endif\nnamespace world {{\n{others}"
            "inline unsigned span(unsigned local) { return scripts::span(local + worldFirst); }\n"
            "inline unsigned start(unsigned local) { return 5 * (span(local) & 8191); }\n"
            "inline unsigned count(unsigned local) { return span(local) >> 13; }\n}  // namespace world\n")
    return header("ScriptData.h", body, ("", '"Config.h"'), "scripts")


# ---- Shaping tables. Each script keeps a small font without outlines, in 4 KB compressed blocks.

def checksum(data):
    data += bytes(-len(data) % 4)
    return sum(struct.unpack(f">{len(data) // 4}I", data)) & 0xFFFFFFFF


def layout_font(name, source):
    """head, maxp, cmap and the shaping tables of a font, as one file."""
    raw = source.font.reader
    tables = {tag: raw[tag] for tag in ("GDEF", "GPOS", "GSUB", "cmap", "head")}
    tables["CPac"] = shaping.metrics_and_filters(tables["GSUB"], tables["GPOS"], source.advances)
    tables["CPpl"] = shaping.compiled_plans(tables["GSUB"], tables["GPOS"], [name.lower()])
    # Two fields that nothing reads. They stay as they were in the first release, so the keys do too.
    tables["head"] = raw["head"][:8] + bytes(4) + raw["head"][12:50] + struct.pack(">HH", name in LONG_OFFSETS, 0)
    tables["maxp"] = struct.pack(">IH", 0x10000 if name in LATE else 0x5000, len(source.names))
    offset, records, body = 12 + 16 * len(tables), b"", b""
    for tag, data in sorted(tables.items()):
        records += tag.encode() + struct.pack(">III", checksum(data), offset + len(body), len(data))
        body += data + bytes(-len(data) % 4)
    power = len(tables).bit_length() - 1
    start = struct.pack(">IHHHH", 0x10000, len(tables), 16 << power, power, 16 * (len(tables) - (1 << power)))
    result = start + records + body
    at = struct.unpack(">I", records[16 * sorted(tables).index("head") + 8:][:4])[0] + 8
    return result[:at] + struct.pack(">I", (0xB1B0AFBA - checksum(result)) & 0xFFFFFFFF) + result[at + 4:]


def fnv(data):
    h = 2166136261
    for b in data:
        h = (h ^ b) * 16777619 & 0xFFFFFFFF
    return h | 1


def layout_data():
    import zopfli.zlib

    fonts = {name: Source("FreeInk" + name) for name in INDIC}
    ids, _ = numbers(fonts)
    faces, bundles, blocks, pos = [], [], "", 1097545  # Only the sizes and keys of the groups matter
    assert sorted(sum(GROUPS, ())) == sorted(INDIC)
    for g, names in enumerate(GROUPS):
        data = b""
        for name in names:
            font = layout_font(name, fonts[name])
            faces.append((INDIC.index(name), (len(data), len(font), fnv(font), ids[name][0], len(ids[name]), g)))
            data += font
        packed, offsets = b"", [0]
        for i in range(0, len(data), 4096):
            block = data[i:i + 4096]
            # The reader inflates each block independently, without the zlib header or checksum.
            packed += zopfli.zlib.compress(block)[2:-4]
            offsets.append(len(packed))
        assert len(packed) < 65536
        bundles.append((pos, len(data), fnv(data)))
        pos += len(data)
        blocks += array("uint8_t", f"data{g}", packed) + array("uint16_t", f"offsets{g}", offsets)
    body = ("struct Face {unsigned pos,size,key,base,count,group;};\n" + structs("Face", "faces", [f for _, f in sorted(faces)], "u") +
            "struct Group{unsigned pos,size,key;};\n" + structs("Group", "bundles", bundles, "u") + blocks)
    return header("LayoutData.h", body, space="layout")
