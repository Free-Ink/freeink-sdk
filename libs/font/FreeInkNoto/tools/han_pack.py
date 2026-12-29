"""Compile SDK Han outlines into independent, randomly addressable regional drawings."""

import heapq
import math
import struct
import subprocess
from collections import Counter
from pathlib import Path

from common import ROOT, array, header
from han import SOURCES
import input_han

COUNT, SIZE, LITERALS, LEAF, POSITION = range(5)
MOVE = POSITION + 3 * 4
GAP = MOVE + 2
KNOT = GAP + 3
DELTA = KNOT + 1
FIELDS = range(DELTA + 1)
FAST = 96
KEY_COUNT = 21531
BLOCK = 32
ID = (1 << 18) - 1


def huffman(counts, limit=14):
    """Code lengths of at most limit bits."""
    counts = dict(counts)
    if len(counts) == 1:
        return {next(iter(counts)): 1}
    while True:
        heap = [(n, i, (s,)) for i, (s, n) in enumerate(sorted(counts.items()))]
        heapq.heapify(heap)
        length, tag = Counter(), len(heap)
        while len(heap) > 1:
            a, b = heapq.heappop(heap), heapq.heappop(heap)
            for s in a[2] + b[2]:
                length[s] += 1
            heapq.heappush(heap, (a[0] + b[0], tag, a[2] + b[2]))
            tag += 1
        if max(length.values()) <= limit:
            return dict(length)
        counts = {s: n // 2 + 1 for s, n in counts.items()}


def code_tables(lengths, fields):
    """Canonical codes. A 64-entry table finishes codes of up to six bits. The rest scan lengths 7 to 14."""
    prefix, limits, offsets, symbols = [], [], [], []
    for field in fields:
        table = sorted(lengths.get(field, []), key=lambda q: (q[1], q[0]))
        code, last, first = 0, 0, {}
        quick, ends = [0] * 64, {}
        for value, n in table:
            code <<= n - last
            last = n
            if n <= 6:
                for q in range(1 << (6 - n)):
                    quick[(code << (6 - n)) + q] = value << 4 | n
            first.setdefault(n, (len(symbols), code))
            if n > 6:
                symbols.append(value)
            code += 1
            ends[n] = code << (14 - n)
        prefix += quick
        end = 0
        for n in range(1, 15):
            end = ends.get(n, end)
            if n >= 7:
                limits.append(end)
                offsets.append((first[n][0] - first[n][1]) & 65535 if n in first else 0)
    return {"prefix": prefix, "limits": limits, "offsets": offsets, "symbols": symbols}


def read(path):
    data = path.read_bytes()
    off = 0

    def series(k):
        nonlocal off
        val = struct.unpack_from(k, data, off)
        off += struct.calcsize(k)
        return val

    def n():
        return series("<i")[0]

    grid = n()
    shapes = [tuple(series("<BBB") for _ in range(n())) for _ in range(n())]
    parts = [tuple(series("<5i") for _ in range(n())) for _ in range(n())]
    glyphs = [series(f"<{n()}i") for _ in range(n())]
    assert off == len(data)
    links = list(struct.iter_unpack("<ii", Path(str(path) + ".link").read_bytes()))
    return grid, shapes, parts, glyphs, links


def join_models(model, supplements):
    """Share the packed dictionaries without refitting earlier contours."""
    grid, shapes, parts, glyphs, links = read(model)
    for path in supplements:
        step, curves, blocks, programs, references = read(path)
        if step != grid or len(parts) + len(blocks) > ID + 1:
            raise ValueError(f"Incompatible Han model {path}")
        # Shapes 0..3 are built-in strokes. A program packs its part ID in the low 18 bits.
        shape_base = len(shapes) - 4
        part_base = len(parts)
        program_base = len(glyphs)
        shapes.extend(curves[4:])
        for block in blocks:
            parts.append(tuple((i if i < 4 else i + shape_base, *box) for i, *box in block))
        glyphs.extend(tuple(ref + part_base for ref in row) for row in programs)
        links.extend((a + program_base, b + program_base if b >= 0 else b) for a, b in references)
    return grid, shapes, parts, glyphs, links


def ranked(counter):
    return sorted(counter, key=lambda x: (-counter[x], x))


def by_rank(field, offset, rank):
    k = (rank + 1).bit_length() - 1
    assert k <= 15
    yield field, offset + k
    if k:
        yield -k, rank + 1 - (1 << k)


def literal(field, term, ranks):
    tag, x, y, w, h = term
    if tag < 4:
        yield field, tag
    else:
        yield from by_rank(field, 4, ranks[tag])
    assert min(x, y + 64, w, h) >= 0 and min(w, h) > 0
    for j, v in enumerate((x, y + 64, w, h)):
        # Descenders and high marks together span slightly more than 256 grid steps.
        field = POSITION + min(2, tag) * 4 + j
        if j == 1 and v >= 255:
            if v > 286:
                raise ValueError("Vertical position outside the contour grid")
            yield field, 255
            yield -5, v - 255
        else:
            yield field, v


def part(items, ranks):
    yield SIZE, len(items)
    for term in items:
        yield from literal(LEAF, term, ranks)


def displacement(code):
    return ((code >> 18) + 64) % 128 - 64, ((code >> 25) + 64) % 128 - 64


def recenter(parts, glyphs):
    """Choose each definition's origin to favor short or implicit moves.

    Compensate by the opposite shift at every use, preserving exact coordinates.
    """
    sites = [Counter() for _ in parts]
    for row in glyphs:
        for code in row:
            sites[code & ID][displacement(code)] += 1
    offsets = []
    for i, freq in enumerate(sites):

        def cost(move, i=i, freq=freq):
            x, y = move
            if min(t[1] + x for t in parts[i]) < 0:
                return math.inf
            total = 0
            for (u, v), n in freq.items():
                a, b = abs(u - x), abs(v - y)
                if max(a, b) > 63:
                    return math.inf
                if a or b:
                    total += n * (
                        2
                        + (2 + math.log2(a) if a else 0)
                        + (2 + math.log2(b) if b else 0)
                    )
            return total

        x, y = min([(0, 0), *freq], key=cost)
        offsets.append((x, y))
        parts[i] = tuple((t, u + x, v + y, w, h) for t, u, v, w, h in parts[i])

    def adjust(code):
        i = code & ID
        u, v = displacement(code)
        x, y = offsets[i]
        return i | (((u - x) & 127) << 18) | (((v - y) & 127) << 25)

    return [tuple(map(adjust, row)) for row in glyphs]


def sorted_items(items, references):
    # Stroke order has no effect on the nonzero winding fill. Store references
    # in increasing order, then the contours used only by this drawing.
    ids = sorted((references[v & ID], v) for v in items if (v & ID) in references)
    single = [v for v in items if (v & ID) not in references]
    return ids, single


def glyph(row, parts, ranks, mode=0, back=0):
    ids, single = row
    assert len(ids) < 64 and len(single) < 64
    yield COUNT, mode + len(ids)
    if mode == 64:
        assert 0 < back < 160
        yield -5, min(31, back - 1)
        if back > 31:
            yield -7, back - 32
    yield LITERALS, len(single)
    previous = 0
    for i, (rank, v) in enumerate(ids):
        field = GAP + min(2, len(ids) - 1 - i)
        dx, dy = displacement(v)
        yield from by_rank(field, 16 * bool(dx) + 32 * bool(dy), rank - previous)
        if dx:
            yield MOVE, dx & 127
        if dy:
            yield MOVE + 1, dy & 127
        previous = rank
    for v in single:
        (term,) = parts[v & ID]
        tag, x, y, w, h = term
        dx, dy = displacement(v)
        yield from literal(LEAF, (tag, x + dx, y + dy, w, h), ranks)


def coding(streams):
    freq = [Counter() for _ in FIELDS]
    for stream in streams:
        for f, v in stream:
            if f >= 0:
                freq[f][v] += 1
    lengths = {i: list(huffman(freq[i] or {0: 1}).items()) for i in FIELDS}
    codes = {}
    for f, table in lengths.items():
        value, prev = 0, 0
        for symbol, bits in sorted(table, key=lambda v: (v[1], v[0])):
            value <<= bits - prev
            codes[f, symbol] = f"{value:0{bits}b}"
            prev = bits
            value += 1
    return codes, code_tables(lengths, FIELDS)


def bits(items, code):
    return "".join(code[f, v] if f >= 0 else f"{v:0{-f}b}" for f, v in items)


def binary(s):
    s += "0" * (-len(s) % 8)
    return int(s, 2).to_bytes(len(s) // 8, "big")


def join_bits(strings, alignment):
    """Share matching ends and beginnings. Logical IDs and every used bit stay fixed."""
    n = len(strings)
    after, before = {}, set()
    first = list(range(n))
    last = list(range(n))
    # At each length join two paths, preserving a start and an end for later matches.
    # Cap the search at six bytes to bound the cost on the large Serif bank.
    for size in range(48, 0, -1):
        starts = {}
        for i, s in enumerate(strings):
            if i not in before and len(s) > size:
                starts.setdefault(s[:size], []).append(i)
        for i, s in enumerate(strings):
            if i in after or size >= len(s) or (len(s) - size) % alignment:
                continue
            choices = starts.get(s[-size:])
            if not choices:
                continue
            if choices[-1] == first[i]:
                if len(choices) == 1:
                    continue
                choices[-1], choices[-2] = choices[-2], choices[-1]
            j = choices.pop()
            before.add(j)
            after[i] = (j, size)
            last[first[i]] = last[j]
            first[last[j]] = first[i]
    addresses = [None] * n
    pieces, position = [], 0
    for head in range(n):
        if head in before:
            continue
        i = head
        while i is not None:
            assert position % alignment == 0
            addresses[i] = position
            s = strings[i]
            if i in after:
                i, size = after[i]
                piece = s[:-size]
            else:
                piece = s + "0" * (-len(s) % alignment)
                i = None
            pieces.append(piece)
            position += len(piece)
    data = "".join(pieces)
    assert all(data[p : p + len(s)] == s for p, s in zip(addresses, strings, strict=True))
    return binary(data) if data else bytes(1), addresses


def dictionary(entries, refs, codes):
    """Ranks in one length class cost the same. Sort them by bit length inside
    the class. Then eight adjacent records can share a stride and an offset."""
    data = {i: bits(entries[i], codes) for i in refs}
    order = []
    while len(order) < len(refs):
        group = refs[len(order) : 2 * len(order) + 1]
        order.extend(sorted(group, key=lambda i: len(data[i])))
    groups, strides = [], []
    for a in range(0, len(order), 8):
        group = [data[i] for i in order[a : a + 8]]
        stride = max(map(len, group))
        strides.append(stride)
        groups.append("".join(s.ljust(stride, "0") for s in group[:-1]) + group[-1])
    bank, positions = join_bits(groups, 1)
    assert all(k < 2048 for k in strides) and len(bank) * 8 < 1 << 21
    spans = [p | k << 21 for p, k in zip(positions, strides, strict=True)]
    return order, bank, spans or [0]


def curve(points):
    x = y = 0
    for u, v, on in points:
        yield KNOT, (u != x) + 2 * (v != y) + 4 * on
        if u != x:
            yield DELTA, (u - x) & 255
        if v != y:
            yield DELTA, (v - y) & 255
        x, y = u, v


def shape_bank(shapes, order, codes, paged):
    # Keep hot outlines direct. Tail curves can share their final partial byte.
    records = []
    for rank, idx in enumerate(order):
        item = shapes[idx]
        assert 3 <= len(item) <= 254 and item[0][2]
        n = f"{len(item):08b}"
        if rank >= FAST:
            body = bits(curve(item), codes)
        else:
            flags = [sum(q[2] << j for j, q in enumerate(item[i : i + 8])) for i in range(0, len(item), 8)]
            body = "".join(f"{v:08b}" for v in flags)
            body += "".join(f"{v:08b}" for x, y, _ in item for v in (x, y))
        records.append(n + body)
    if paged:
        # A card reader can fetch a cold contour with one seek if consecutive IDs delimit it.
        data, addresses = bytearray(), []
        for item in records:
            addresses.append(len(data))
            data.extend(binary(item))
        return data, addresses
    data, addresses = join_bits(records, 8)
    return data, [p // 8 for p in addresses]


def outline(term, grid, shapes, shift):
    k, x, y, w, h = term
    x += ((shift >> 18) + 64) % 128 - 64
    y += ((shift >> 25) + 64) % 128 - 64
    x, y = x * grid, y * grid
    w, h = w * grid, h * grid
    if k == 0:
        y -= h // 2
    if k == 1:
        x -= w // 2
    if k < 4:
        return int(k == 3), ((x, y, 1), (x + w, y + h, 1))
    points = [
        (x + ((w * 257 * u + 32768) >> 16), y + ((h * 257 * v + 32768) >> 16), on)
        for u, v, on in shapes[k]
    ]
    return len(points) + 1, points


def pack(records, routes):
    """32 consecutive keys share an offset, a presence mask and a length table."""
    pages, data, addresses = bytearray(), bytearray(), {}
    for base in range(0, KEY_COUNT, BLOCK):
        pages.extend(len(data).to_bytes(3, "little"))
        mask = bits = table = 0
        local = []
        body = bytearray()
        for key in range(base, base + BLOCK):
            if key not in routes:
                continue
            mask |= 1 << (key - base)
            row = routes[key]
            order = list(dict.fromkeys(row))
            variant = (
                (row[1] != row[0]) + 2 * (row[2] != row[0]) if len(order) == 2 else 0
            )
            for i, g in enumerate(order):
                value = records[key, g]
                length = len(value)
                assert 0 < length <= 255
                mode = (len(order) > 1, variant, 0)[i]
                table |= (mode * 32 + (length if length < 32 else 0)) << bits
                bits += (6, 7, 5)[i]
                if length >= 32:
                    table |= length << bits
                    bits += 8
                local.append((key, g, len(body)))
                body.extend(value)
        n = (bits + 7) // 8
        data.extend(struct.pack("<IB", mask, n))
        data.extend(table.to_bytes(n, "little"))
        for key, g, at in local:
            addresses[key, g] = len(data) + at
        data.extend(body)
    data.extend(bytes(4))
    return pages, data, addresses


def expected(drawings, routes, mapping):
    address = {i: addr for (_, i), addr in mapping.items()}
    data = bytearray(struct.pack("<I", len(drawings)))
    for i, drawing in enumerate(drawings):
        data.extend(struct.pack("<IB", address[i], len(drawing)))
        for kind, points in drawing:
            data.append(kind)
            for p in points:
                data.extend(struct.pack("<hhB", *p))
    # Compare every lookup to the input routes, including holes and fallback forms.
    for key in range(KEY_COUNT):
        if key not in routes:
            data.extend(b"\xff" * 12)
            continue
        for drawing in routes[key]:
            data.extend(struct.pack("<I", mapping[key, drawing]))
    return data


def encode(model, routes, supplements=(), *, paged=False):
    grid, shapes, parts, glyphs, links = join_models(model, supplements)
    owners = {}
    for key, row in sorted(routes.items()):
        for g in row:
            _, b = links[g]
            if b >= 0:
                owners.setdefault((key, b), g)

    def stream(key, g, offset=1):
        a, b = links[g]
        if b < 0:
            yield from glyph(rows[a], parts, ranks)
        elif g == owners[key, b]:
            yield from glyph(rows[b], parts, ranks, 128)
            yield from glyph(rows[a], parts, ranks)
        else:
            yield from glyph(rows[a], parts, ranks, 64, offset)

    glyphs = recenter(parts, glyphs)
    uses = Counter(v & ID for row in glyphs for v in row)
    refs = [i for i in ranked(uses) if uses[i] > 1 + (len(parts[i]) == 1)]
    order = ranked(Counter(term[0] for p in parts for term in p if term[0] >= 4))
    ranks = {k: i for i, k in enumerate(order)}
    cold = [list(curve(shapes[i])) for i in order[FAST:]]
    entries = {i: list(part(parts[i], ranks)) for i in refs}
    # Only the gap fields change after dictionary entries are ordered by size.
    keys = [(key, g) for key, row in sorted(routes.items()) for g in dict.fromkeys(row)]
    for phase in range(2):
        refids = {v: i for i, v in enumerate(refs)}
        rows = [sorted_items(row, refids) for row in glyphs]
        streams = [list(stream(key, g)) for key, g in keys]
        codes, tables = coding([*entries.values(), *streams, *cold])
        if not phase:
            refs, bank, spans = dictionary(entries, refs, codes)
    # A length gives the distance to the next start. The decoder stops by contour count.
    records = {}
    previous, tail, minimum = None, "", 1
    for key, row in sorted(routes.items()):
        offsets = {}
        start = 0
        for g in dict.fromkeys(row):
            b = links[g][1]
            sibling = b in offsets
            back = start - offsets[b] if sibling else 1
            raw = bits(stream(key, g, back), codes)
            if (previous and previous[0] // BLOCK == key // BLOCK and len(records[previous]) > minimum):
                # Recompute the backward distance before testing a shared byte.
                shorter = bits(stream(key, g, back - 1), codes) if sibling else raw
                if shorter.startswith(tail):
                    records[previous] = records[previous][:-1]
                    if previous[0] == key:
                        start -= 1
                    raw = shorter
            minimum = 1
            if b >= 0 and not sibling:
                offsets[b] = start
                # A sibling decodes the common prefix up to its own starting byte.
                common = bits(glyph(rows[b], parts, ranks, 128), codes)
                minimum = (len(common) + 7) // 8
            previous = key, g
            records[previous] = binary(raw)
            tail = raw[-(1 + (len(raw) - 1) % 8) :]
            start += len(records[previous])
    pages, payload, mapping = pack(records, routes)
    data, offsets = shape_bank(shapes, order, codes, paged)
    drawings = []
    for ids, single in rows:
        items = [v for _, v in ids] + single
        drawings.append(
            [outline(term, grid, shapes, v) for v in items for term in parts[v & ID]]
        )
    drawings = [(drawings[b] if b >= 0 else []) + drawings[a] for a, b in links]
    points = max(sum(len(p) for k, p in d) for d in drawings)
    strokes = max(map(len, drawings))
    arrays = {f: ("uint16_t", v) for f, v in tables.items()}
    if max(tables["symbols"]) > 255:
        raise ValueError("Huffman symbol exceeds eight bits")
    arrays["symbols"] = ("uint8_t", tables["symbols"])
    arrays.update(
        pages=("uint8_t", pages),
        payload=("uint8_t", payload),
        components=("uint8_t", bank),
        spans=("uint32_t", spans),
        shapes=("uint8_t", data),
        shapeOffsets=("uint16_t" if len(data) < 65536 else "uint32_t", offsets),
    )
    body = "".join(array(kind, name, values) for name, (kind, values) in arrays.items())
    body += f"""inline constexpr unsigned maxPoints={points}, maxStrokes={strokes}, symbolCount={len(tables["symbols"])};
inline constexpr unsigned componentCount={len(refs)}, shapeCount={len(order)}, directShapes={FAST};
inline constexpr int grid={grid};
"""
    sizes = {
        name: len(a) * {"uint8_t": 1, "uint16_t": 2, "uint32_t": 4}[t]
        for name, (t, a) in arrays.items()
    }
    sizes["drawings"] = sum(map(len, records.values()))
    sizes["directory"] = sizes.pop("pages") + sizes.pop("payload") - sizes["drawings"]
    sizes["total"] = sum(sizes.values())
    ref = expected(drawings, routes, mapping)
    return header("HanData.h", body, space="han"), ref, mapping, sizes


def compile_models(folder):
    tools = Path(__file__).resolve().parent
    source, compiler = folder / "source.bin", folder / "compiler"
    subprocess.run(
        [
            "c++",
            "-std=c++20",
            "-pthread",
            "-O3",
            "-ffp-contract=off",
            f"-I{ROOT / 'include'}",
            f"-I{ROOT.parent / 'FreeInkType/include'}",
            str(tools / "han_components" / "compile.cpp"),
            "-o",
            str(compiler),
        ],
        check=True,
    )
    models, routes = [], {}
    offset = 0
    for name, table in SOURCES:
        model = folder / name
        drawings, mapping = input_han.source(name, table)
        input_han.export(source, drawings, mapping)
        input_han.extend_routes(routes, mapping, offset)
        offset += len(drawings)
        subprocess.run([compiler, source, model], check=True)
        models.append(model)
    return models, routes
