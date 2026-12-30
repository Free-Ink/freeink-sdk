#!/usr/bin/env python3
"""Compile TTF or OTF fonts into a header for FreeInkType.

    uv run --with fonttools tools/inktype_font.py MyFont.h regular=MyFont.ttf bold=MyFont-Bold.ttf
    uv run --with fonttools tools/inktype_font.py MyFont.h regular=MyFont[wght].ttf@wght=400 bold=MyFont[wght].ttf@wght=700

Each NAME=FILE becomes one face in the header. Faces in one header share repeated outlines, so compile the styles of a
family together. Variable fonts take axis values after an @. Choose characters with --chars, --text or --all.

Outlines are rounded to 1000 units per em. Kerning is kept to within 2 units. Ligatures are
converted. The hints in the font are not: the letters are measured for the automatic hinter in InkTypeHint.h instead.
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
        self.location = dict(self.glyphs.location or {})
        self.cmap = self.font.getBestCmap()
        self.em = self.font["head"].unitsPerEm
        if "OS/2" in self.font and self.font["OS/2"].fsType & 2:
            print(f"{path}: the font says it may not be embedded without its owner's permission", file=sys.stderr)
        hhea = self.font["hhea"]
        self.scripts = {}  # Of letters without a codepoint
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
            # A full-width opening quote can sit entirely to the right of the last encodable left edge.
            # At half resolution, pad the box inside the em without moving the contour.
            if units and box[0] > 383 and box[2] <= UNITS // 2:
                box = (383, *box[1:])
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


# ---- Layout rules

SPECIAL = 0x110000  # Letters without a codepoint, such as most ligatures, are numbered from here


def script_of(codepoint):
    """Four-letter script, or "" for characters that every script uses."""
    from fontTools import unicodedata
    found = unicodedata.script(chr(codepoint))
    return "" if found in ("Zyyy", "Zinh", "Zzzz") else found


class Rules:
    """The lookups of some features in GPOS or GSUB, for each script."""

    def __init__(self, font, table, features, location):
        self.scripts, self.lookups = {}, []
        rules = font[table].table if table in font else None
        if not (rules and rules.ScriptList and rules.FeatureList and rules.LookupList):
            return
        records = rules.FeatureList.FeatureRecord
        chosen = [r.Feature for r in records]
        if getattr(rules, "FeatureVariations", None) and "fvar" in font:
            axes = font["fvar"].axes
            for record in rules.FeatureVariations.FeatureVariationRecord:
                if all(c.FilterRangeMinValue <= location.get(axes[c.AxisIndex].axisTag, 0) <= c.FilterRangeMaxValue
                       for c in (record.ConditionSet.ConditionTable if record.ConditionSet else [])):
                    for s in record.FeatureTableSubstitution.SubstitutionRecord:
                        chosen[s.FeatureIndex] = s.Feature
                    break
        self.lookups = rules.LookupList.Lookup
        for record in rules.ScriptList.ScriptRecord:
            system = record.Script.DefaultLangSys
            if system:
                self.scripts[record.ScriptTag] = tuple(sorted({
                    i for f in system.FeatureIndex if records[f].FeatureTag in features for i in chosen[f].LookupListIndex}))

    def active(self, script):
        from fontTools import unicodedata
        tags = unicodedata.ot_tags_from_script(script) if script else ["latn"]
        for tag in [*tags, "DFLT", "dflt", "latn"]:
            if tag in self.scripts:
                return self.scripts[tag]
        return ()

    def tables(self, index, kind):
        for table in self.lookups[index].SubTable:
            table = getattr(table, "ExtSubTable", table)
            if table.LookupType == kind:
                yield table


# Ligatures with a codepoint, which many fonts leave out of their character map.
NAMED = {(0x66, 0x66): 0xFB00, (0x66, 0x69): 0xFB01, (0x66, 0x6C): 0xFB02, (0x66, 0x66, 0x69): 0xFB03, (0x66, 0x66, 0x6C): 0xFB04, (0x73, 0x74): 0xFB06}


def find_ligatures(font, characters):
    """{sequence of codepoints: glyph name} for the ligatures that the font uses by default."""
    from itertools import product
    rules = Rules(font.font, "GSUB", ("liga", "clig", "rlig"), font.location)
    users = defaultdict(list)
    for c in characters:
        if c not in INVISIBLE:
            users[font.cmap[c]].append(c)

    def shape(names, script):
        for index in rules.active(script):
            at = 0
            while at < len(names):
                for table in rules.tables(index, 4):
                    match = next((l for l in table.ligatures.get(names[at], ()) if names[at + 1:at + 1 + len(l.Component)] == list(l.Component)), None)
                    if match:
                        names[at:at + 1 + len(match.Component)] = [match.LigGlyph]
                        break
                at += 1
        return names

    spelled = {name: {(c,) for c in found} for name, found in users.items()}
    out = {}
    for index in sorted({i for found in rules.scripts.values() for i in found}):
        for table in rules.tables(index, 4):
            for first, options in table.ligatures.items():
                for option in options:
                    parts = [spelled.get(name, ()) for name in (first, *option.Component)]
                    for pieces in product(*parts):
                        text = sum(pieces, ())
                        scripts = {script_of(c) for c in text} - {""}
                        if len(text) < 2 or len(text) > 16 or len(scripts) > 1:
                            continue
                        made = shape([font.cmap[c] for c in text], *(scripts or {""}))
                        if len(made) == 1:  # as the font would do it, with all its lookups
                            out[text] = made[0]
                            spelled.setdefault(made[0], set()).add(text)
    return out


# ---- Kerning

class Kerning:
    """Pair adjustments between characters, from GPOS or the older kern table."""

    def __init__(self, font, cmap, location, scripts={}):
        self.cmap, self.known = cmap, scripts
        self.rows = {}
        self.rules = Rules(font, "GPOS", ("kern",), location)
        self.lookups = self.rules.lookups
        self.pairs, self.covered = {}, {}
        self.classes = self.marks = {}
        self.mark_sets = []
        self.delta = lambda index: 0
        gdef = font["GDEF"].table if "GDEF" in font else None
        if gdef:
            self.classes = gdef.GlyphClassDef.classDefs if gdef.GlyphClassDef else {}
            self.marks = gdef.MarkAttachClassDef.classDefs if gdef.MarkAttachClassDef else {}
            if getattr(gdef, "MarkGlyphSetsDef", None):
                self.mark_sets = [set(c.glyphs) if c else set() for c in gdef.MarkGlyphSetsDef.Coverage]
            if getattr(gdef, "VarStore", None) and "fvar" in font:
                from fontTools.varLib.varStore import VarStoreInstancer
                self.delta = VarStoreInstancer(gdef.VarStore, font["fvar"].axes, location).__getitem__
        if not any(self.rules.scripts.values()) and "kern" in font:
            for table in font["kern"].kernTables:
                if hasattr(table, "kernTable") and table.coverage & 0xE7 == (0 if table.apple else 1):  # plain horizontal pairs
                    for pair, value in table.kernTable.items():
                        self.pairs[pair] = self.pairs.get(pair, 0) + value

    def advance(self, value):
        if value is None:
            return 0
        device = getattr(value, "XAdvDevice", None)
        varies = device is not None and device.DeltaFormat == 0x8000
        return getattr(value, "XAdvance", 0) + (self.delta((device.StartSize << 16) + device.EndSize) if varies else 0)

    def skips(self, lookup, name):
        """Whether a lookup looks past this glyph."""
        flag, kind = lookup.LookupFlag, self.classes.get(name, 0)
        if kind in (1, 2, 3) and flag & 1 << kind:
            return True
        if kind != 3:
            return False
        if flag & 16:
            return name not in self.mark_sets[lookup.MarkFilteringSet]
        return bool(flag >> 8) and self.marks.get(name, 0) != flag >> 8

    def row(self, index, left, rights):
        """Nonzero adjustments after one glyph from one lookup. The first subtable that matches a pair decides."""
        lookup = self.lookups[index]
        if self.skips(lookup, left):
            return {}
        steps = []
        for at, table in enumerate(lookup.SubTable):
            table = getattr(table, "ExtSubTable", table)
            if table.LookupType != 2:
                continue
            place = self.places(index, at, table).get(left)
            if place is None:
                continue
            if table.Format == 2:
                steps.append((at, table, table.ClassDef1.classDefs.get(left, 0)))
                break
            steps.append((at, table, place))
        key = index, tuple((at, place) for at, _, place in steps)
        if key not in self.rows:
            found = {}
            for _, table, place in steps:
                if table.Format == 1:
                    for record in table.PairSet[place].PairValueRecord:
                        found.setdefault(record.SecondGlyph, self.advance(record.Value1))
                else:
                    values = [self.advance(r.Value1) for r in table.Class1Record[place].Class2Record]
                    for name in rights:
                        found.setdefault(name, values[table.ClassDef2.classDefs.get(name, 0)])
            self.rows[key] = {n: v for n, v in found.items() if v and n in rights and not self.skips(lookup, n)}
        return self.rows[key]

    def places(self, index, at, table):
        if (index, at) not in self.covered:
            self.covered[index, at] = {name: i for i, name in enumerate(table.Coverage.glyphs)}
        return self.covered[index, at]

    def table(self, characters):
        """{left: {right: font units}} for every pair with an adjustment."""
        users, script = {}, {c: self.known[c] if c in self.known else script_of(c) for c in characters}
        for c in characters:
            users.setdefault(self.cmap[c], []).append(c)
        active = {s: self.rules.active(s) for s in set(script.values())}
        every = {i for found in active.values() for i in found}
        after = {}
        for (a, b), value in self.pairs.items():
            after.setdefault(a, {})[b] = value
        out = {}
        for left in characters:
            row, name = {}, self.cmap[left]
            rows = {i: self.row(i, name, users) for i in every}
            rows[None] = after.get(name, {})
            for i, values in rows.items():
                for other, value in values.items():
                    for right in users.get(other, ()):
                        a, b = script[left], script[right]
                        if a and b and a != b or i is not None and i not in active[a or b]:
                            continue
                        row[right] = row.get(right, 0) + value
            out[left] = {c: v for c, v in row.items() if v}
        return out


INVISIBLE = {0xAD, 0x34F, 0x61C, 0xFEFF, *range(0x200B, 0x2010), *range(0x202A, 0x202F), *range(0x2060, 0x2070), *range(0xFE00, 0xFE10)}
LOOSE = 2  # The most that a stored adjustment may be off, in units


def merge(rows):
    """Give rows of {key: (low, high)} that agree within LOOSE the same number. A missing key means no adjustment."""
    none, groups, numbers, known = (-LOOSE, LOOSE), [], {}, {}
    for name in sorted(rows, key=lambda n: (-len(rows[n]), n)):
        row = rows[name]
        if all(low <= 0 <= high for low, high in row.values()):
            numbers[name] = 0
            continue
        key = tuple(sorted(row.items()))
        if key not in known:
            for at, group in enumerate(groups):
                both = {k: (max(a[0], b[0]), min(a[1], b[1])) for k in row.keys() | group.keys()
                        for a, b in [(row.get(k, none), group.get(k, none))]}
                if all(low <= high for low, high in both.values()):
                    groups[at] = both
                    break
            else:
                at = len(groups)
                groups.append(row)
            known[key] = at + 1
        numbers[name] = known[key]
    return groups, numbers


def pack_kerning(pairs, characters, em):
    """Byte tables for Kerning in FreeInkType.h, or None if no pair needs an adjustment."""
    from math import ceil, floor
    wanted = {left: {right: v * UNITS / em for right, v in row.items()} for left, row in pairs.items()}
    rows, lefts = merge({left: {right: (ceil(v - LOOSE), floor(v + LOOSE)) for right, v in row.items()} for left, row in wanted.items()})
    if not rows:
        return None
    columns = defaultdict(dict)
    for i, row in enumerate(rows):
        for right, limits in row.items():
            columns[right][i] = limits
    columns, rights = merge(columns)
    if max(len(rows), len(columns)) > 4095:
        raise Unsupported("too many different kerning rows")
    grid = [[(0, 0)] * len(columns) for _ in rows]
    for j, column in enumerate(columns):
        for i, (low, high) in column.items():
            if low > 0 or high < 0:
                grid[i][j] = low, high
    values = []
    for low, high in sorted({v for row in grid for v in row if v != (0, 0)}, key=lambda v: v[1]):
        if not values or values[-1] < low:
            values.append(high)
    if len(values) > 256:
        raise Unsupported("too many different kerning values")
    starts, used, cells, stride = [], bytearray(), bytearray(), (len(columns) + 7) // 8
    for row in grid:
        starts.append(len(cells))
        bits = bytearray(stride)
        for j, (low, high) in enumerate(row):
            if (low, high) != (0, 0):
                bits[j // 8] |= 1 << j % 8
                cells.append(next(i for i, v in enumerate(values) if low <= v <= high))
        used += bits
    classes = b"".join((lefts.get(c, 0) | rights.get(c, 0) << 12).to_bytes(3, "little") for c in characters)
    members = defaultdict(list)
    for right, column in rights.items():
        members[column].append(right)
    for left in characters:  # read every pair back
        row, found = lefts.get(left, 0) - 1, {}
        if row >= 0:
            cell = starts[row]
            for column in range(len(columns)):
                if used[row * stride + column // 8] >> column % 8 & 1:
                    found.update(dict.fromkeys(members[column + 1], values[cells[cell]]))
                    cell += 1
        row = wanted.get(left, {})
        if any(abs(found.get(right, 0) - row.get(right, 0)) > LOOSE for right in found.keys() | row.keys()):
            raise ValueError("Packed kerning differs")
    return classes, starts, used, cells, values, stride


# ---- Hinting

def crossing(contours, at, axis):
    """Where ink starts and ends on the line x = at (axis 0) or y = at (axis 1), as sorted pairs."""
    hits = []
    for points in contours:
        path = []
        for i, (x, y, on) in enumerate(points):
            after = points[(i + 1) % len(points)]
            path.append((x, y, on))
            if not on and not after[2]:
                path.append(((x + after[0]) / 2, (y + after[1]) / 2, 1))
        first = next(i for i, p in enumerate(path) if p[2])
        path = path[first:] + path[:first + 1]
        line, i = [path[0]], 1
        while i < len(path):
            if path[i][2]:
                line.append(path[i])
                i += 1
            else:
                a, b, c = line[-1], path[i], path[i + 1]
                line += [tuple((1 - t / 32) ** 2 * a[k] + 2 * (1 - t / 32) * t / 32 * b[k] + (t / 32) ** 2 * c[k] for k in (0, 1)) for t in range(1, 33)]
                i += 2
        for a, b in zip(line, line[1:]):
            low, high = a[axis], b[axis]
            if (low <= at) != (high <= at):
                hits.append((a[1 - axis] + (b[1 - axis] - a[1 - axis]) * (at - low) / (high - low), 1 if high > low else -1))
    spans, winding = [], 0
    for value, turn in sorted(hits):
        if not winding:
            start = value
        winding += turn
        if not winding:
            spans.append((start, value))
    return spans


def measure_hints(font):
    """Zones and usual stem widths for HintStyle, or None if the face has no letters to measure."""
    def letter(options):
        for c in options:
            if ord(c) in font.cmap:
                contours = font.outline(font.cmap[ord(c)], UNITS)
                if contours:
                    ys = [y for points in contours for _, y, _ in points]
                    return contours, min(ys), max(ys)
        return None

    x, o, H, O, d, f, p, l, e = map(letter, ("x\u0445\u03c7", "o\u043e\u03bf", "H\u041d\u0397", "O\u041e\u039f", "dhkb\u03b4", "f\u0444", "p\u0440\u03c1", "lI\u0406\u0399", "e\u0435"))
    if not (x and o and l and e):
        return None
    H, O = H or O or x, O or H or o
    d = d or H
    f, p = f or d, p or x
    middle = lambda spans: spans[len(spans) // 2][1] - spans[len(spans) // 2][0] if spans else 0
    across = middle(crossing(l[0], (l[1] + l[2]) // 2, 1))
    xs = [v for points in e[0] for v, _, _ in points]
    down = middle(crossing(e[0], (min(xs) + max(xs)) // 2 + 0.5, 0))
    if not (across and down):
        return None
    small, capital = "aceosubdpqgmnrtyz\u0430\u0435\u043e\u0441\u044d\u03b1\u03b5\u03bf\u03c3", "BCDGJOQSU\u041e\u0421\u042d\u0398\u039f\u03a9"

    def curved(flat, letters, side, usual):
        """The overshoot that brings most round letters within reach of the hinter, which allows 5 units."""
        beyond = [abs(v - flat) for v in (found[side] for found in map(letter, letters) if found) if 5 < (v - flat) * (1 if side == 2 else -1) <= 30]
        if not beyond:
            return usual
        best = max(range(6, 31), key=lambda r: (sum(abs(v - r) <= 5 for v in beyond), -abs(r - abs(usual - flat))))
        return flat + best if side == 2 else flat - best

    zones = [(0, curved(0, small + capital, 1, o[1])), (x[2], curved(x[2], small, 2, o[2])), (H[2], curved(H[2], capital, 2, O[2])), (d[2], f[2] if abs(f[2] - d[2]) < 40 else d[2]), (p[1], p[1])]
    return zones, min(round(across), 255), min(round(down), 255)


def hintable(codepoint, contours):
    """Latin, Greek and Cyrillic letters, digits and punctuation that fit Outline in InkTypeHint.h."""
    known = codepoint >= SPECIAL or script_of(codepoint) in ("Latn", "Grek", "Cyrl") or codepoint < 0x2190 and not script_of(codepoint)
    return known and 0 < len(contours) <= 24 and sum(map(len, contours)) <= 176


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
        glyphs.append((advance, units | hintable(c, contours) << 2, box, [write_contour(p) for p in contours]))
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


def compile_faces(faces, characters, skip=False, ligatures=True, extra_glyphs=None):
    """{name: (font, codepoints, glyphs, ligatures)} and the banks as (name, first glyph, end)."""
    compiled, banks = {}, []
    for name, spec in faces.items():
        font = Font(spec)
        have = [c for c in characters if c in font.cmap] if characters else sorted(font.cmap)
        if not have:
            raise SystemExit(f"{font.path} has none of the chosen characters")
        joined = find_ligatures(font, have) if ligatures else {}
        extra = {}
        if extra_glyphs:
            font.cmap.update(extra_glyphs)
            have = sorted({*have, *extra_glyphs})
        for text, made in sorted(joined.items()):
            if any(font.cmap[c] == made for c in have) or made in extra:
                continue
            key = NAMED.get(text, 0)
            if not key or key in font.cmap:
                key = SPECIAL + len(extra)
            font.cmap[key] = made
            try:
                font.glyph(key)
            except Unsupported as error:
                print(f"{font.path}: leaving out the ligature {''.join(map(chr, text))}: {error}", file=sys.stderr)
                del font.cmap[key]
                continue
            extra[made] = key
            font.scripts[key] = next((s for s in map(script_of, text) if s), "")
        kept, glyphs = compile_face(font, sorted(have + list(extra.values())), skip)
        compiled[name] = font, kept, glyphs, joined
        banks += [(name, a, b) for a, b in split_banks(glyphs)]
        print(f"{name}: {len(kept) - len(extra)} characters" + (f", {len(characters) - len(have)} not in the font" if characters else ""), file=sys.stderr)
    return compiled, banks


def pack_banks(compiled, banks):
    """The shared outline bytes, and for each bank (name, base, length, shapes, refs)."""
    parts = [{code for g in compiled[name][2][a:b] for code, _ in g[3]} for name, a, b in banks]
    pool, windows, places = pack_windows(parts)
    out = []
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
        out.append((name, base, length, shapes, refs))
    return pool, out


def face_kerning(font, kept, without=()):
    try:
        return pack_kerning(Kerning(font.font, font.cmap, font.location, font.scripts).table([c for c in kept if c not in INVISIBLE and c not in without]), kept, font.em)
    except Unsupported as error:
        raise SystemExit(f"{font.path}: {error}. Pass --no-kerning")


def ligature_words(font, kept, joined):
    """Words for Ligatures in FreeInkType.h, longest first for each letter, and the number of ligatures."""
    place = {c: i for i, c in enumerate(kept)}
    drawn = {font.cmap[c]: i for i, c in reversed(list(enumerate(kept))) if c in font.cmap}
    entries = [(place[text[0]], -len(text), *(place[c] for c in text[1:]), drawn[made]) for text, made in joined.items()
               if made in drawn and all(c in place for c in text) and max(drawn[made], *(place[c] for c in text)) < 65536]
    words = [abs(v) for entry in sorted(entries) for v in entry]
    if len(words) > 65535:
        raise SystemExit(f"{font.path}: too many ligatures. Pass --no-ligatures")
    return words, len(entries)


def face_file(spec, characters, skip=False, kerning=True, ligatures=True, hinting=True, extra_glyphs=None):
    """One face as the bytes that FaceFile in InkTypeFile.h opens.

    extra_glyphs adds glyphs that have no codepoint, for text shaped elsewhere: {private-use codepoint: glyph name}.
    """
    compiled, banks = compile_faces({"face": spec}, characters, skip, ligatures, extra_glyphs)
    font, kept, glyphs, joined = compiled["face"]
    pool, packed = pack_banks(compiled, banks)
    if len(packed) > 8:
        raise SystemExit(f"{font.path}: too many characters for one file")
    out = bytearray(88)

    def add(data, align=4):
        out.extend(bytes(-len(out) % align))
        at = len(out)
        out.extend(data)
        return at

    numbers = lambda kind, values: struct.pack(f"<{len(values)}{kind}", *values)
    found = ranges([c for c in kept if c < SPECIAL])
    ranges_at = add(numbers("I", [v for row in found for v in row]))
    records = [(add(numbers("I", [v for shape in shapes for v in shape])), add(refs, 1), base, length, len(refs), len(shapes))
               for _, base, length, shapes, refs in packed]
    geometry = add(pool, 1)
    banks_at = add(b"".join(struct.pack("<4I2H", shapes, refs, geometry + base, size, length, count) for shapes, refs, base, length, size, count in records))
    advances_at = add(advances(glyphs), 1)
    kern = face_kerning(font, kept, extra_glyphs or ()) if kerning else None
    places, counts = [0] * 5, [0] * 4
    if kern:
        classes, starts, used, cells, values, stride = kern
        places = [add(classes, 1), add(numbers("I", starts)), add(used, 1), add(cells, 1), add(numbers("h", values))]
        counts = len(cells), len(starts), stride, len(values)
    words, _ = ligature_words(font, kept, joined)
    words_at = add(numbers("H", words)) if words else 0
    zones, across, down = (measure_hints(font) if hinting else None) or ([(0, 0)] * 5, 0, 0)
    out.extend(bytes(-len(out) % 4))
    struct.pack_into("<12I6H3h10h2B", out, 0, 0x31544B49, len(out), ranges_at, banks_at, advances_at, *places, counts[0], words_at,
                     len(found), len(records), *counts[1:], len(words), *font.metrics, *(v for zone in zones for v in zone), across, down)
    return bytes(out)


CARD_BLOCK, CARD_UNIT = 16, 8


def card_record(box, units, contours):
    """One glyph as CardGlyph in InkTypeCard.h opens it."""
    pieces = [write_contour(p) for p in contours]
    geometry, places = pack_pool({code for code, _ in pieces})
    refs = b"".join(sorted((x + 2048 | y + 2048 << 12 | places[code] << 24).to_bytes(5, "little") for code, (x, y) in pieces))
    x0, y0, x1, y1 = box
    shape = x0 + 640 | y0 + 768 << 10 | y1 + 256 << 21, x1 + 512 | len(pieces) << 24 | units << 29
    verify([(0, 0, 0, pieces)], [shape], refs, geometry)
    record = struct.pack("<2I", *shape) + refs + geometry
    record += bytes(-len(record) % CARD_UNIT)
    if len(record) > 255 * CARD_UNIT:
        raise Unsupported(f"{len(record)} bytes, the limit is {255 * CARD_UNIT}")
    return record


def card_face(spec, characters, fallback=None, kerning=True, ligatures=True, hinting=True, extra_glyphs=None):
    """(index, records, left out) for CardFace in InkTypeCard.h.

    fallback is a second font for characters that the first lacks or that cannot be stored from it.
    extra_glyphs is as for face_file(). left out is {codepoint: reason}.
    """
    font = Font(spec)
    second = Font(fallback) if fallback else None
    have = [c for c in characters if c in font.cmap] if characters else sorted(font.cmap)
    joined = find_ligatures(font, have) if ligatures else {}
    names = {c: font.cmap[c] for c in have}
    names.update(extra_glyphs or {})
    made_from, free = {}, (c for c in range(0xE000, 0xF900) if c not in font.cmap)
    for text, made in sorted(joined.items()):  # ligatures without a codepoint get one for private use
        if made in names.values() or made in made_from.values():
            continue
        key = NAMED.get(text, 0)
        key = key if key and key not in font.cmap else next(free)
        names[key] = made_from[key] = made
        font.scripts[key] = next((s for s in map(script_of, text) if s), "")
    font.cmap.update(names)
    own_hints = measure_hints(font) if hinting else None
    hints = own_hints or (measure_hints(second) if hinting and second else None)
    glyphs, refused = {}, {}
    for c in sorted({*names, *(c for c in characters or () if second and c in second.cmap)}):
        for source in (font, second):
            if not source or c not in source.cmap or (source is second and c in (extra_glyphs or ())):
                continue
            try:
                advance, units, box, contours = source.glyph(c)
                suits = hintable(SPECIAL if c in made_from else c, contours) and (source is font) == bool(own_hints)
                record = card_record(box, units | suits << 2, contours) if contours else b""
            except Unsupported as error:
                refused[c] = str(error)
                continue
            glyphs[c] = source, advance, record
            refused.pop(c, None)
            break
    if not glyphs:
        raise SystemExit(f"{font.path}: no characters left")
    if len(glyphs) > 65535:
        raise SystemExit(f"{font.path}: {len(glyphs)} characters, the limit is 65535")

    kern = None
    own = sorted(c for c in glyphs if glyphs[c][0] is font and c not in (extra_glyphs or ()))
    rows = {}
    if kerning:
        rows = Kerning(font.font, font.cmap, font.location, font.scripts).table([c for c in own if c not in INVISIBLE])
    kerned = {c for left, row in rows.items() if row for c in (left, *row)}
    runs = ranges(sorted(glyphs))
    first = [r for r in runs if any(a in kerned for a in range(r[0], r[1] + 1))]
    found, order = {}, []
    for a, b, _ in first + [r for r in runs if r not in first]:
        found[a] = a, b, len(order)
        order += range(a, b + 1)
    count = sum(b - a + 1 for a, b, _ in first)
    if kerned:
        try:
            kern = pack_kerning(rows, order[:count], font.em)
        except Unsupported as error:
            raise SystemExit(f"{font.path}: {error}. Pass --no-kerning")

    records, offsets, widths, mixed = bytearray(), [], [], []
    for at in range(0, len(order), CARD_BLOCK):
        block = [glyphs[c] for c in order[at:at + CARD_BLOCK]]
        offsets.append(len(records))
        for _, _, record in block:
            records += record
        advance = [a for _, a, _ in block]
        if len(set(advance)) == 1:
            widths.append(advance[0])
        else:
            widths.append(0x8000 | len(mixed) // CARD_BLOCK)
            mixed += advance + [0] * (CARD_BLOCK - len(advance))
    out = bytearray(104)

    def add(kind, values):
        data = bytes(values) if kind == "B" else struct.pack(f"<{len(values)}{kind}", *values)
        out.extend(bytes(-len(out) % 4))
        at = len(out)
        out.extend(data)
        return at

    places = [add("I", [v for a in sorted(found) for v in found[a]]), add("I", offsets), add("H", widths),
              add("B", [len(glyphs[c][2]) // CARD_UNIT for c in order]), add("H", mixed)]
    kern_places, counts = [0] * 5, [0] * 4
    if kern:
        classes, starts, used, cells, values, stride = kern
        kern_places = [add("B", classes), add("I", starts), add("B", used), add("B", cells), add("h", values)]
        counts = len(cells), len(starts), stride, len(values)
    words, _ = ligature_words(font, order, {t: m for t, m in joined.items() if all(c in glyphs for c in t)})
    words_at = add("H", words)
    zones, across, down = hints or ([(0, 0)] * 5, 0, 0)
    out.extend(bytes(-len(out) % 4))
    struct.pack_into("<15I7H3h10h2BH", out, 0, 0x31434B49, len(out), *places, *kern_places, counts[0], words_at, len(order),
                     len(found), len(mixed) // CARD_BLOCK, count, *counts[1:], len(words), *font.metrics,
                     *(v for zone in zones for v in zone), across, down, 0)
    return bytes(out), bytes(records), refused


def build(namespace, faces, characters, skip=False, command="", kerning=True, ligatures=True, hinting=True):
    """Header text for {name: font spec}, and its size in flash."""
    compiled, banks = compile_faces(faces, characters, skip, ligatures)
    pool, packed = pack_banks(compiled, banks)

    out = [f"// Written by FreeInkType's inktype_font.py. Do not edit.\n//   {command}\n"
           "// The outlines keep the licence of the fonts they came from:\n"]
    for name, (font, *_) in compiled.items():
        label = lambda i: re.sub(r"\s+", " ", font.font["name"].getDebugName(i) or "").strip()
        out.append(f"//   {name}: {label(4) or Path(font.path).name}. {label(0)[:160]}\n".rstrip() + "\n")
    out.append(f"#pragma once\n#include <FreeInkType.h>\n#include <InkTypeHint.h>\n\nnamespace {namespace} {{\nnamespace data {{\n")
    size = len(pool)
    out.append(array("uint8_t", "geometry", pool))
    rows = defaultdict(list)
    for i, (name, base, length, shapes, refs) in enumerate(packed):
        out.append(array("freeink::inktype::Shape", f"shapes{i}", (f"{{{v}u,{r}u}}" for v, r in shapes), 8))
        out.append(array("uint8_t", f"refs{i}", refs or [0]))
        rows[name].append(f"{{shapes{i},refs{i},geometry+{base},{length},{len(shapes)}}}")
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
    for name, (font, kept, glyphs, joined) in compiled.items():
        found = ranges([c for c in kept if c < SPECIAL])
        table = shared("freeink::inktype::Range", "ranges", (f"{{0x{a:X},0x{b:X},{i}}}" for a, b, i in found), 6, 12)
        widths = shared("uint8_t", "advances", advances(glyphs))
        out.append(f"inline constexpr freeink::inktype::Bank {name}Banks[] = {{{','.join(rows[name])}}};\n")
        size += 16 * len(rows[name])
        ascent, descent, gap = font.metrics
        kern = "nullptr"
        if kerning:
            packed = face_kerning(font, kept)
            if packed:
                before = size
                classes, starts, used, cells, values, stride = packed
                parts = [shared("uint8_t", "kernClasses", classes), shared("uint32_t", "kernRows", starts, each=4), shared("uint8_t", "kernUsed", used),
                         shared("uint8_t", "kernCells", cells), shared("int16_t", "kernValues", values, each=2)]
                out.append(f"inline constexpr freeink::inktype::Kerning {name}Kerning{{{','.join(parts)},{stride}}};\n")
                size += 24
                kern = f"&data::{name}Kerning"
                print(f"{name}: {size - before} bytes of kerning", file=sys.stderr)
        join = hints = "nullptr"
        words, count = ligature_words(font, kept, joined)
        if words:
            out.append(f"inline constexpr freeink::inktype::Ligatures {name}Ligatures{{{shared('uint16_t', 'ligatures', words, each=2)},{len(words)}}};\n")
            size += 8
            join = f"&data::{name}Ligatures"
            print(f"{name}: {count} ligatures", file=sys.stderr)
        measured = measure_hints(font) if hinting else None
        if measured:
            zones, across, down = measured
            out.append(f"inline constexpr freeink::inktype::HintStyle {name}Hints{{{{{','.join(f'{{{a},{b}}}' for a, b in zones)}}},{across},{down}}};\n")
            size += 22
            hints = f"&data::{name}Hints"
        elif hinting:
            print(f"{name}: no hinting, the font lacks the letters x, o, l and e", file=sys.stderr)
        lines.append(f"inline constexpr freeink::inktype::Face {name}{{data::{table},data::{name}Banks,data::{widths},{len(found)},{len(rows[name])},{ascent},{descent},{gap},{kern},{join},{hints}}};\n")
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
    cli.add_argument("output", type=Path, help="header to write, or one face as a file if it does not end in .h")
    cli.add_argument("faces", nargs="+", metavar="NAME=FILE[@AXIS=VALUE,...]")
    cli.add_argument("--namespace", help="C++ namespace, by default from the file name")
    cli.add_argument("--chars", action="append", default=[], help="hexadecimal codepoints and ranges, such as 20-7E,400-4FF")
    cli.add_argument("--text", type=Path, action="append", default=[], help="UTF-8 file whose characters are needed")
    cli.add_argument("--latin", action="store_true", help="Western, Central European and Vietnamese letters and punctuation (the default)")
    cli.add_argument("--all", action="store_true", help="every character in each font")
    cli.add_argument("--skip-unsupported", action="store_true", help="leave out characters that the format cannot hold")
    cli.add_argument("--no-kerning", action="store_true", help="leave out kerning, to save flash")
    cli.add_argument("--no-ligatures", action="store_true", help="leave out ligatures")
    cli.add_argument("--no-hinting", action="store_true", help="draw the face without automatic hinting")
    cli.add_argument("--card", action="store_true", help="write an index and a .glyphs file for InkTypeCard.h, for fonts too large for memory")
    cli.add_argument("--fallback", help="with --card, a font for characters that the face lacks")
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
    options = dict(kerning=not args.no_kerning, ligatures=not args.no_ligatures, hinting=not args.no_hinting)
    characters = None if args.all else sorted(chosen)
    if args.card:
        if len(faces) != 1:
            cli.error("a card font holds one face")
        index, records, refused = card_face(*faces.values(), characters, args.fallback, **options)
        for c, why in refused.items():
            print(f"left out U+{c:04X}: {why}", file=sys.stderr)
        args.output.write_bytes(index)
        args.output.with_suffix(".glyphs").write_bytes(records)
        print(f"{args.output}: {len(index)} bytes, and {len(records)} bytes of glyphs", file=sys.stderr)
        return
    if args.output.suffix != ".h":
        if len(faces) != 1:
            cli.error("a file holds one face")
        data = face_file(*faces.values(), characters, args.skip_unsupported, **options)
        args.output.write_bytes(data)
        print(f"{args.output}: {len(data)} bytes", file=sys.stderr)
        return
    namespace = args.namespace or re.sub(r"(?<=[a-z0-9])(?=[A-Z])|\W+", "_", args.output.stem).lower()
    if not re.fullmatch(r"[A-Za-z_]\w*", namespace):
        cli.error("pass --namespace, the file name does not make a C++ name")
    command = " ".join(["inktype_font.py", args.output.name] + [f"{n}={Path(s.partition('@')[0]).name}{''.join(s.partition('@')[1:])}" for n, s in faces.items()])
    text, size = build(namespace, faces, characters, args.skip_unsupported, command, **options)
    args.output.write_text(text, encoding="utf-8")
    print(f"{args.output}: {size} bytes of flash", file=sys.stderr)


if __name__ == "__main__":
    main()
