#!/usr/bin/env python3
"""Compile TTF or OTF fonts into a header for FreeInkType.

    uv run --with fonttools tools/inktype_font.py MyFont.h regular=MyFont.ttf bold=MyFont-Bold.ttf
    uv run --with fonttools tools/inktype_font.py MyFont.h regular=MyFont[wght].ttf@wght=400 bold=MyFont[wght].ttf@wght=700

Each NAME=FILE becomes one face in the header. Faces in one header share repeated outlines, so compile the styles of a
family together. Variable fonts take axis values after an @. Choose characters with --chars, --text or --all.

Outlines are rounded to 1000 units per em. Kerning, ligatures and hinting are not converted.
Check that the font's licence allows embedding, and ship its notice with the firmware.
"""
import argparse
from collections import Counter, defaultdict
from functools import lru_cache
from pathlib import Path
import re
import struct
import sys

LATIN = "20-7E,A0-17F,218-21B,2BB-2BC,300-304,306-30C,323,326-328,1E80-1E85,1E9E,1EA0-1EF9,2010-2015,2018-201E,2020-2022,2026,2030,2032-2033,2039-203A,2044,20AC,2122,2212,FB00-FB04"
UNITS = 1000
CROSSINGS = 24  # MAX_HITS in InkTypeRaster.h
WINDOW = 65535


class Unsupported(ValueError):
    pass


# ---- Edge code. Each edge is relative to the direction of the one before it.

def edge_table():
    source = (Path(__file__).resolve().parents[1] / "include/InkTypeRaster.h").read_text()
    data = bytes(map(int, re.search(r"tileModel\[\]=\{(.*?)\};", source, re.S)[1].split(",")))
    return list(struct.iter_unpack("<hhB", data[:580])), list(struct.iter_unpack("<bbB", data[580:]))


EXACT, TILES = edge_table()
FAST = {edge: i for i, edge in enumerate(EXACT)}
TILE = {tile: i + 116 for i, tile in enumerate(TILES)}


def zigzag(v):
    return abs(v) * 2 - (v < 0)


def unzigzag(v):
    return (v >> 1) ^ -(v & 1)


def write_edge(x, y, on):
    if (x, y, on) in FAST:
        return bytes([FAST[x, y, on]])
    if not x:
        key, rest = (0, y // 256, 2 + on), y & 255
    elif not y:
        key, rest = (x // 256, 0, 4 + on), x & 255
    else:
        key, rest = (x // 16, y // 16, on), (x & 15) * 16 + (y & 15)
    if key in TILE:
        return bytes([TILE[key], rest])
    if -512 <= x < 512 and -512 <= y < 512:
        code = (223 << 16) + (on << 20) + (zigzag(x) << 10) + zigzag(y)
        if not 236 <= code >> 16 <= 238:  # these tags mark short copies
            return code.to_bytes(3, "big")
    return struct.pack("<BHH", 255, zigzag(x) * 2 + on, zigzag(y))


def read_header(data, i):
    return (data[i], i + 1) if data[i] < 128 else (data[i] - 128 + 128 * data[i + 1], i + 2)


def edge_size(tag):
    return 1 if tag < 116 else 2 if tag < 223 else 3 if tag < 255 else 5


def read_edge(edge):
    tag = edge[0]
    if tag < 116:
        return EXACT[tag]
    if tag < 223:
        a, b, kind = TILES[tag - 116]
        rest = edge[1]
        if kind < 2:
            return a * 16 + (rest >> 4), b * 16 + (rest & 15), kind & 1
        return (0, b * 256 + rest, kind & 1) if kind < 4 else (a * 256 + rest, 0, kind & 1)
    if tag < 255:
        code = int.from_bytes(edge, "big") - (223 << 16)
        return unzigzag(code >> 10 & 1023), unzigzag(code & 1023), code >> 20
    x, y = struct.unpack_from("<HH", edge, 1)
    return unzigzag(x >> 1), unzigzag(y), x & 1


def turned(before, step):
    """A step seen from the direction of the one before it."""
    (x, y, on), (a, b, _) = step, before
    if abs(b) > abs(a):
        x, y, a, b = y, x, b, a
    return write_edge(-x if a < 0 else x, -y if b < 0 else y, on)


def write_contour(points):
    """The shortest code over all start points, and the point it starts at."""
    n = len(points)
    controls_only = not any(on for _, _, on in points)
    header = 2 * n + controls_only
    if header >= 1 << 14:
        raise Unsupported(f"contour with {n} points")
    head = bytes([header]) if header < 128 else bytes([128 + (header & 127), header >> 7])
    steps = [(x - points[i - 1][0], y - points[i - 1][1], on) for i, (x, y, on) in enumerate(points)]
    codes = [turned(steps[i - 1], step) for i, step in enumerate(steps)]
    plain = [write_edge(*step) for step in steps]
    cost = lambda i: len(plain[(i + 1) % n]) - len(codes[i]) - len(codes[(i + 1) % n])
    start = min((i for i in range(n) if points[i][2] or controls_only), key=cost)
    return (head, (plain[(start + 1) % n], *(codes + codes)[start + 2:start + n])), points[start][:2]


def read_contour(data, at):
    """Points relative to the first one, following copies exactly as the engine does."""
    header, i = read_header(data, at)
    points, left = [(0, 0, 1 - (header & 1))], (header >> 1) - 1
    a = b = x = y = 0
    swapped = False

    def add(edge):
        nonlocal a, b, x, y, swapped
        u, v, on = read_edge(edge)
        u, v = -u if a < 0 else u, -v if b < 0 else v
        if swapped:
            u, v = v, u
        swapped = abs(v) > abs(u)
        a, b = (v, u) if swapped else (u, v)
        x, y = x + u, y + v
        points.append((x, y, on))

    while left:
        tag, count, source, after = data[i], 1, i, None
        if 236 <= tag <= 238:
            value = (tag - 236 << 16) + data[i + 1] + 256 * data[i + 2]
            count, source, after = 3 + (value >> 14), i - 1 - (value & 16383), i + 3
        elif tag == 255 and data[i + 2] & 128:
            count, source, after = data[i + 2] & 127, i - data[i + 1] - 256 * data[i + 3], i + 4
        if source < 0 or count > left:
            raise ValueError("Bad copy")
        for _ in range(count):
            size = edge_size(data[source])
            add(data[source:source + size])
            source += size
        if after is not None and source > i:
            raise ValueError("Copy runs into itself")
        i = source if after is None else after
        left -= count
    return points


# ---- Contour pool. Later contours copy runs of edges from earlier ones.

def pack_in_order(contours):
    out, offsets, runs = bytearray(), {}, defaultdict(list)
    for contour in contours:
        offsets[contour] = len(out)
        head, edges = contour
        out += head
        n = len(edges)
        prefix, cost, choice = [0], [0] * (n + 1), [None] * n
        for edge in edges:
            prefix.append(prefix[-1] + len(edge))
        for i in reversed(range(n)):
            cost[i] = len(edges[i]) + cost[i + 1]
            for start, other, j, stop in runs.get(edges[i:i + 3], ()):
                count, far = 3, len(out) + prefix[i] - start
                while True:
                    width = 3 if count <= 14 and far <= 16384 else 4
                    if width + cost[i + count] < cost[i]:
                        cost[i], choice[i] = width + cost[i + count], (start, count)
                    if count == 127 or i + count == n or j + count == stop or edges[i + count] != other[j + count]:
                        break
                    count += 1
        i = 0
        while i < n:
            if choice[i]:
                start, count = choice[i]
                far = len(out) - start
                if count <= 14 and far <= 16384:
                    value = count - 3 << 14 | far - 1
                    out += bytes([236 + (value >> 16), value & 255, value >> 8 & 255])
                else:
                    out += bytes([255, far & 255, 128 + count, far >> 8])
                i += count
                continue
            stop = i + 1
            while stop < n and not choice[stop]:
                stop += 1
            while i < stop:
                if i + 3 <= stop:
                    runs[edges[i:i + 3]].append((len(out), edges, i, stop))
                out += edges[i]
                i += 1
    return bytes(out), offsets


def orders(contours, owners, gains):
    """Orders that place contours near the ones they share edges with."""
    links = [Counter() for _ in contours]
    score, anchor = [0] * len(contours), [(-1, 0)] * len(contours)
    for k, (ids, gain) in enumerate(zip(owners, gains)):
        value = gain * (len(ids) - 1)
        for j, i in enumerate(ids):
            score[i] += value
            anchor[i] = max(anchor[i], (value, k))
            for other in ids[j + 1:j + 9]:
                links[i][other] += gain
                links[other][i] += gain
    ranked = sorted(range(len(contours)), key=lambda i: -score[i])
    size = [len(head) + sum(map(len, edges)) for head, edges in contours]
    yield ranked
    yield sorted(ranked, key=lambda i: -size[i])
    yield sorted(ranked, key=lambda i: anchor[i][1])
    chain, used = [], set()
    for i in ranked:
        while i not in used:
            used.add(i)
            chain.append(i)
            i = max((j for j in links[i] if j not in used), key=lambda j: (links[i][j], score[j], -j), default=i)
    yield chain
    yield chain[::-1]
    yield sorted(range(len(contours)), key=lambda i: -score[i] / size[i])


def pack_pool(contours):
    contours = sorted(contours, key=lambda c: (len(c[0]) + sum(map(len, c[1])), c))
    owners = defaultdict(list)
    for i, (_, edges) in enumerate(contours):
        for key in dict.fromkeys(edges[j:j + 3] for j in range(len(edges) - 2)):
            owners[key].append(i)
    owners = {k: v for k, v in owners.items() if len(v) > 1 and sum(map(len, k)) > 3}
    best = pack_in_order(contours)
    if owners:
        for order in orders(contours, list(owners.values()), [sum(map(len, k)) - 3 for k in owners]):
            best = min(best, pack_in_order([contours[i] for i in order]), key=lambda r: len(r[0]))
    return best


def neighbours(parts):
    """Order banks so that each shares as much as possible with the next."""
    size = lambda contours: sum(len(head) + sum(map(len, edges)) for head, edges in contours)
    if len(parts) > 8:
        path, rest = [0], set(range(1, len(parts)))
        while rest:
            path.append(max(sorted(rest), key=lambda i: size(parts[path[-1]] & parts[i])))
            rest.remove(path[-1])
        return path
    common = {(a, b): parts[a] & parts[b] for a in range(len(parts)) for b in range(len(parts)) if a != b}

    @lru_cache(None)
    def best(before, now, rest):
        if not rest:
            return 0, (now,)
        options = []
        for after in rest:
            tail, path = best(now, after, tuple(v for v in rest if v != after))
            options.append((tail + size(common[now, after] - common.get((before, now), set())), (now,) + path))
        return max(options)

    return list(max(best(None, a, tuple(b for b in range(len(parts)) if b != a)) for a in range(len(parts)))[1])


def pack_windows(parts):
    """One pool. Each bank sees a window of it, and neighbours overlap where they share contours."""
    pool, windows, places = bytearray(), {}, {}
    shared = {}
    path = neighbours(parts)
    for k, i in enumerate(path):
        base = min(shared.values(), default=len(pool))
        where = dict(shared)
        left = parts[i] - shared.keys()
        right = left & parts[path[k + 1]] if k + 1 < len(path) else set()
        data, offsets = pack_pool(left - right)
        where.update({c: len(pool) + at for c, at in offsets.items()})
        pool += data
        shared = {}
        for contour in sorted(right):  # stored whole, so both banks can read them
            where[contour] = shared[contour] = len(pool)
            pool += contour[0] + b"".join(contour[1])
        if len(pool) - base > WINDOW:
            raise ValueError("Bank does not fit its window")
        windows[i] = base, len(pool) - base
        places[i] = {c: at - base for c, at in where.items()}
    return bytes(pool), windows, places


# ---- Contour references. Glyphs that use the same contours share their lists.

def arrange(groups):
    bags = [Counter(g) for g in sorted(set(groups)) if g]
    uses, edges = defaultdict(list), []
    for i, bag in enumerate(bags):
        for j in {j for ref in bag for j in uses[ref]}:
            edges.append((-sum((bag & bags[j]).values()), -sum(bag.values()) - sum(bags[j].values()), i, j))
        for ref in bag:
            uses[ref].append(i)
    links, parent = [{} for _ in bags], list(range(len(bags)))

    def top(i):
        while i != parent[i]:
            i = parent[i]
        return i

    for _, _, i, j in sorted(edges):
        shared = bags[i] & bags[j]
        if shared and len(links[i]) < 2 and len(links[j]) < 2 and top(i) != top(j):
            bags[i] -= shared
            bags[j] -= shared
            links[i][j] = links[j][i] = tuple(shared.elements())
            parent[top(i)] = top(j)
    records = []
    for i in range(len(bags)):
        if len(links[i]) == 2:
            continue
        while True:
            records += bags[i].elements()
            bags[i].clear()
            if not links[i]:
                break
            j, shared = links[i].popitem()
            del links[j][i]
            records += shared
            i = j
    positions = {(): 0}
    wanted = set(groups)
    for size in sorted({len(g) for g in wanted if g}):
        for at in range(len(records) - size + 1):
            window = tuple(sorted(records[at:at + size]))
            if window in wanted:
                positions.setdefault(window, at)
    return records, positions


# ---- Reading fonts

def crossings(contours):
    """The most edges that one horizontal line can meet, sampled finely."""
    spans = Counter()
    for points in contours:
        n = len(points)
        path = []
        for i, (x, y, on) in enumerate(points):
            path.append((y, on))
            if not on and not points[(i + 1) % n][2]:
                path.append(((y + points[(i + 1) % n][1]) / 2, 1))
        first = next(i for i, p in enumerate(path) if p[1])
        path = path[first:] + path[:first + 1]
        ys, i = [path[0][0]], 1
        while i < len(path):
            if path[i][1]:
                ys.append(path[i][0])
                i += 1
            else:
                a, b, c = ys[-1], path[i][0], path[i + 1][0]
                ys += [(1 - t / 8) ** 2 * a + 2 * (1 - t / 8) * t / 8 * b + (t / 8) ** 2 * c for t in range(1, 9)]
                i += 2
        for a, b in zip(ys, ys[1:]):
            if a != b:
                spans[min(a, b)] += 1
                spans[max(a, b)] -= 1
    most = now = 0
    for y in sorted(spans):
        now += spans[y]
        most = max(most, now)
    return most


class Font:
    def __init__(self, spec):
        from fontTools.ttLib import TTFont
        path, _, axes = spec.partition("@")
        self.path = path
        self.font = TTFont(path, fontNumber=0)
        location = {k: float(v) for k, _, v in (a.partition("=") for a in axes.split(",") if a)}
        if location and "fvar" not in self.font:
            raise SystemExit(f"{path} is not a variable font")
        known = {a.axisTag for a in self.font["fvar"].axes} if "fvar" in self.font else set()
        if set(location) - known:
            raise SystemExit(f"{path} has no axis {', '.join(sorted(set(location) - known))}. It has {', '.join(sorted(known))}")
        self.glyphs = self.font.getGlyphSet(location=location or None)
        self.cmap = self.font.getBestCmap()
        self.em = self.font["head"].unitsPerEm
        if "OS/2" in self.font and self.font["OS/2"].fsType & 2:
            print(f"{path}: the font says it may not be embedded without its owner's permission", file=sys.stderr)
        hhea = self.font["hhea"]
        self.metrics = [self.scale(v) for v in (hhea.ascent, hhea.descent, hhea.lineGap)]

    def scale(self, value, units=UNITS):
        return int(value * units / self.em + (0.5 if value >= 0 else -0.5)) if units != self.em else round(value)

    def outline(self, name, units):
        from fontTools.pens.cu2quPen import Cu2QuPen
        from fontTools.pens.ttGlyphPen import TTGlyphPen
        pen = TTGlyphPen(None)
        self.glyphs[name].draw(decompose_pen(self.glyphs, Cu2QuPen(pen, self.em / 2000, reverse_direction=False)))
        glyph = pen.glyph(dropImpliedOnCurves=False)
        contours, start = [], 0
        for end in getattr(glyph, "endPtsOfContours", []):
            points = []
            for (x, y), flag in zip(glyph.coordinates[start:end + 1], glyph.flags[start:end + 1]):
                point = self.scale(x, units), self.scale(y, units), flag & 1
                if not points or point != points[-1]:
                    points.append(point)
            while len(points) > 1 and points[0] == points[-1]:
                points.pop()
            start = end + 1
            if len({p[:2] for p in points}) > 2:
                contours.append(points)
        return contours

    def glyph(self, codepoint):
        """Advance, em halvings, bounds and contours."""
        name = self.cmap[codepoint]
        advance = self.scale(self.glyphs[name].width)
        if not 0 <= advance < 4096:
            raise Unsupported(f"advance {advance}")
        reason = ""
        for units in (0, 1):  # a glyph too large for 1000 units per em is stored at 500
            contours = self.outline(name, UNITS >> units)
            if not contours:
                return advance, 0, (0, 0, 0, 0), []
            xs, ys = ([p[axis] for c in contours for p in c] for axis in (0, 1))
            box = min(xs), min(ys), max(xs), max(ys)
            if len(contours) > 31:
                raise Unsupported(f"{len(contours)} contours, the limit is 31")
            most = crossings(contours)
            if most > CROSSINGS:
                raise Unsupported(f"{most} edges on one line, the limit is {CROSSINGS}")
            if -640 <= box[0] <= 383 and -768 <= box[1] <= 1279 and -512 <= box[2] <= 3583 and -256 <= box[3] <= 1791 \
                    and max(xs) < 2048 and max(ys) < 2048:
                return advance, units, box, contours
            reason = f"bounds {box} at {UNITS >> units} units per em"
        raise Unsupported(reason)


def decompose_pen(glyphs, target):
    from fontTools.pens.basePen import DecomposingPen

    class Pen(DecomposingPen):
        def __getattr__(self, name):
            return getattr(target, name)

        moveTo = lambda self, p: target.moveTo(p)
        lineTo = lambda self, p: target.lineTo(p)
        curveTo = lambda self, *p: target.curveTo(*p)
        qCurveTo = lambda self, *p: target.qCurveTo(*p)
        closePath = lambda self: target.closePath()
        endPath = lambda self: target.endPath()

    return Pen(glyphs)


# ---- Writing the header

def split_banks(glyphs):
    """Greedy runs of glyphs that fit one window and one reference table."""
    banks, start, contours, size, refs = [], 0, set(), 0, 0
    for i, (_, _, _, pieces) in enumerate(glyphs):
        new = {code for code, _ in pieces} - contours
        more = sum(len(head) + sum(map(len, edges)) for head, edges in new)
        if i > start and (size + more > WINDOW or refs + len(pieces) > 4095):
            banks.append((start, i))
            start, contours, size, refs = i, set(), 0, 0
            new = {code for code, _ in pieces}
            more = sum(len(head) + sum(map(len, edges)) for head, edges in new)
        contours |= new
        size += more
        refs += len(pieces)
    return banks + [(start, len(glyphs))]


def compile_face(font, characters, skip):
    glyphs, refused = [], []
    kept = []
    for c in characters:
        try:
            advance, units, box, contours = font.glyph(c)
        except Unsupported as error:
            refused.append((c, str(error)))
            continue
        kept.append(c)
        glyphs.append((advance, units, box, [write_contour(p) for p in contours]))
    if refused:
        lines = "\n".join(f"  U+{c:04X} {chr(c)}: {why}" for c, why in refused)
        message = f"{font.path}: {len(refused)} characters cannot be stored\n{lines}"
        if not skip:
            raise SystemExit(message + "\nLeave them out, or pass --skip-unsupported")
        print(message, file=sys.stderr)
    if not kept:
        raise SystemExit(f"{font.path}: no characters left")
    return kept, glyphs


def ranges(characters):
    rows = []
    for i, c in enumerate(characters):
        if rows and rows[-1][1] + 1 == c:
            rows[-1][1] = c
        else:
            rows.append([c, c, i])
    return tuple(map(tuple, rows))


def advances(glyphs):
    values = [g[0] for g in glyphs] + [0]
    return b"".join(bytes([a & 255, b & 255, a >> 8 | b >> 8 << 4]) for a, b in zip(values[:len(glyphs)][::2], values[1:][::2]))


def array(kind, name, items, width=24):
    items = list(items)
    rows = ",\n".join(",".join(map(str, items[i:i + width])) for i in range(0, len(items), width))
    return f"inline constexpr {kind} {name}[] = {{\n{rows}}};\n"


def verify(glyphs, shapes, refs, window):
    """Read every glyph back from the packed bytes."""
    points = lambda contours: sorted(min(tuple(c[k:] + c[:k]) for k in range(len(c))) for c in contours)
    for (_, _, _, pieces), (_, record) in zip(glyphs, shapes):
        at, count = record >> 12 & 4095, record >> 24 & 31
        found = []
        for k in range(at, at + count):
            r = refs[5 * k:5 * k + 5]
            x, y = r[0] + 256 * (r[1] & 15) - 2048, (r[1] >> 4) + 16 * r[2] - 2048
            found.append([(x + u, y + v, on) for u, v, on in read_contour(window, r[3] + 256 * r[4])])
        wanted = []
        for (head, edges), (x, y) in pieces:
            wanted.append([(x + u, y + v, on) for u, v, on in read_contour(head + b"".join(edges), 0)])
        if points(found) != points(wanted):
            raise ValueError("Packed outline differs")


def build(namespace, faces, characters, skip=False, command=""):
    """Header text for {name: font spec}, and its size in flash."""
    compiled, banks = {}, []
    for name, spec in faces.items():
        font = Font(spec)
        have = [c for c in characters if c in font.cmap] if characters else sorted(font.cmap)
        if not have:
            raise SystemExit(f"{font.path} has none of the chosen characters")
        kept, glyphs = compile_face(font, have, skip)
        compiled[name] = font, kept, glyphs
        banks += [(name, a, b) for a, b in split_banks(glyphs)]
        print(f"{name}: {len(kept)} characters" + (f", {len(characters) - len(have)} not in the font" if characters else ""), file=sys.stderr)
    parts = [{code for g in compiled[name][2][a:b] for code, _ in g[3]} for name, a, b in banks]
    pool, windows, places = pack_windows(parts)

    out = [f"// Written by FreeInkType's inktype_font.py. Do not edit.\n//   {command}\n"
           "// The outlines keep the licence of the fonts they came from:\n"]
    for name, (font, _, _) in compiled.items():
        label = lambda i: re.sub(r"\s+", " ", font.font["name"].getDebugName(i) or "").strip()
        out.append(f"//   {name}: {label(4) or Path(font.path).name}. {label(0)[:160]}\n".rstrip() + "\n")
    out.append(f"#pragma once\n#include <FreeInkType.h>\n\nnamespace {namespace} {{\nnamespace data {{\n")
    size = len(pool)
    out.append(array("uint8_t", "geometry", pool))
    rows = defaultdict(list)
    for i, (name, a, b) in enumerate(banks):
        glyphs = compiled[name][2][a:b]
        base, length = windows[i]
        groups = [tuple(sorted((x + 2048 | y + 2048 << 12 | places[i][code] << 24).to_bytes(5, "little") for code, (x, y) in g[3])) for g in glyphs]
        records, positions = arrange(groups)
        shapes = []
        for (_, units, (x0, y0, x1, y1), pieces), group in zip(glyphs, groups):
            if not pieces:
                x0, y0, x1, y1 = 0, 0, 0, 0
            shapes.append((x0 + 640 | y0 + 768 << 10 | y1 + 256 << 21, x1 + 512 | positions[group] << 12 | len(group) << 24 | units << 29))
        refs = b"".join(records)
        verify(glyphs, shapes, refs, pool[base:base + length])
        out.append(array("freeink::inktype::Shape", f"shapes{i}", (f"{{{v}u,{r}u}}" for v, r in shapes), 8))
        out.append(array("uint8_t", f"refs{i}", refs or [0]))
        rows[name].append(f"{{shapes{i},refs{i},geometry+{base},{length},{len(glyphs)}}}")
        size += 8 * len(shapes) + len(refs)
    named = {}

    def shared(kind, prefix, items, width=24, each=1):
        nonlocal size
        items = tuple(items)
        if (prefix, items) not in named:
            named[prefix, items] = f"{prefix}{sum(k[0] == prefix for k in named)}"
            out.append(array(kind, named[prefix, items], items, width))
            size += each * len(items)
        return named[prefix, items]

    lines = []
    for name, (font, kept, glyphs) in compiled.items():
        found = ranges(kept)
        table = shared("freeink::inktype::Range", "ranges", (f"{{0x{a:X},0x{b:X},{i}}}" for a, b, i in found), 6, 12)
        widths = shared("uint8_t", "advances", advances(glyphs))
        out.append(f"inline constexpr freeink::inktype::Bank {name}Banks[] = {{{','.join(rows[name])}}};\n")
        size += 16 * len(rows[name])
        ascent, descent, gap = font.metrics
        lines.append(f"inline constexpr freeink::inktype::Face {name}{{data::{table},data::{name}Banks,data::{widths},{len(found)},{len(rows[name])},{ascent},{descent},{gap}}};\n")
    out.append("}  // namespace data\n\n" + "".join(lines) + f"}}  // namespace {namespace}\n")
    return "".join(out), size


def parse_characters(text):
    chosen = set()
    for part in text.replace("U+", "").replace("u+", "").split(","):
        first, _, last = part.strip().partition("-")
        chosen.update(range(int(first, 16), int(last or first, 16) + 1))
    return chosen


def main():
    cli = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    cli.add_argument("output", type=Path, help="header to write")
    cli.add_argument("faces", nargs="+", metavar="NAME=FILE[@AXIS=VALUE,...]")
    cli.add_argument("--namespace", help="C++ namespace, by default from the file name")
    cli.add_argument("--chars", action="append", default=[], help="hexadecimal codepoints and ranges, such as 20-7E,400-4FF")
    cli.add_argument("--text", type=Path, action="append", default=[], help="UTF-8 file whose characters are needed")
    cli.add_argument("--latin", action="store_true", help="Western, Central European and Vietnamese letters and punctuation (the default)")
    cli.add_argument("--all", action="store_true", help="every character in each font")
    cli.add_argument("--skip-unsupported", action="store_true", help="leave out characters that the format cannot hold")
    args = cli.parse_args()
    faces = {}
    for item in args.faces:
        name, _, spec = item.partition("=")
        if not re.fullmatch(r"[A-Za-z]\w*", name) or not spec or name in faces or name == "data":
            cli.error(f"expected a new NAME=FILE, not {item}")
        faces[name] = spec
    chosen = set()
    for part in args.chars:
        chosen |= parse_characters(part)
    for path in args.text:
        chosen |= {ord(c) for c in path.read_text(encoding="utf-8") if c.isprintable()}
    if args.latin or not (chosen or args.all):
        chosen |= parse_characters(LATIN)
    namespace = args.namespace or re.sub(r"(?<=[a-z0-9])(?=[A-Z])|\W+", "_", args.output.stem).lower()
    if not re.fullmatch(r"[A-Za-z_]\w*", namespace):
        cli.error("pass --namespace, the file name does not make a C++ name")
    command = " ".join(["inktype_font.py", args.output.name] + [f"{n}={Path(s.partition('@')[0]).name}{''.join(s.partition('@')[1:])}" for n, s in faces.items()])
    text, size = build(namespace, faces, None if args.all else sorted(chosen), args.skip_unsupported, command)
    args.output.write_text(text, encoding="utf-8")
    print(f"{args.output}: {size} bytes of flash", file=sys.stderr)


if __name__ == "__main__":
    main()
