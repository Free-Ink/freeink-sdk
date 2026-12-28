"""Packs Chinese and Japanese drawings as stretched parts from one shared library.

The library holds runs of one to eight strokes. They are averages, not copies of any one character. A drawing
lists parts, each with a box and corrections, and strokes of its own. Nothing refers to another drawing, so
the decoder never goes more than one level down. Every coordinate ends within the tolerance.
"""
from collections import Counter, defaultdict
import heapq
from multiprocessing import get_context
import time

import numpy as np
from scipy.spatial import cKDTree

from common import Source

grid, longest, neighbors, most = 4, 8, 12, 7
END, CLEAN, FIXED, BAR, GAP = range(5)  # Item symbols. Larger ones are 5 + the points of an own curve.


def strokes(contours):
    result = []
    for c in contours:
        if len(c) == 4 and all(p[2] for p in c) and len({p[0] for p in c}) == 2 == len({p[1] for p in c}):
            xs, ys = [p[0] for p in c], [p[1] for p in c]
            area = sum(a[0] * b[1] - b[0] * a[1] for a, b in zip(c, c[1:] + c[:1]))
            result.append(("bar" if area < 0 else "gap", np.array([min(xs), max(xs)]), np.array([min(ys), max(ys)])))
        else:
            on = "".join(str(p[2]) for p in c)
            k = min((i for i in range(len(c)) if c[i][2]), key=lambda i: on[i:] + on[:i])
            c = c[k:] + c[:k]
            result.append((on[k:] + on[:k], np.array([p[0] for p in c]), np.array([p[1] for p in c])))
    return result


def load():
    drawings = Source("FreeInkHan").outlines
    source = [strokes(d) for d in drawings]
    places = defaultdict(list)
    for g, s in enumerate(source):
        for i in range(len(s)):
            for n in range(1, min(longest, len(s) - i) + 1):
                places[tuple(k for k, _, _ in s[i:i+n])].append((g, i))
    keys = [k for k, v in places.items() if len(v) >= 3 and k not in (("bar",), ("gap",))]
    return source, places, keys


def size_class(v):
    return int(abs(v)).bit_length()


def number(v):
    """Symbol for a signed number. size_class - 1 raw bits follow it."""
    return size_class(v) * 2 + (v < 0)


def span(k):
    return 2 if k in ("bar", "gap") else len(k)


def normal(a):
    return (a - a.mean(1, keepdims=True)) / np.maximum(a.std(1, keepdims=True), 25)


def place(shape, start, size):
    """The decoder does exactly this: one division for each axis of a run, then a multiply for each point."""
    low = shape.min(1, keepdims=True)
    width = np.maximum(np.ptp(shape, axis=1), 1)
    scale = ((size << 16) + width // 2) // width
    return start[:, None] + (((shape - low) * scale[:, None] + 32768) >> 16)


def fits(shape, target):
    low, width = shape.min(1), np.ptp(shape, axis=1)
    a, b = shape - shape.mean(1, keepdims=True), target - target.mean(1, keepdims=True)
    best = np.where(width == 0, 0, np.clip((a * b).sum(1) / np.maximum((a * a).sum(1), 1), .25, 4) * width)
    for size in (width + np.round((best - width) / grid).astype(int) * grid, width):
        size = np.maximum(size, 0)
        rest = target - place(shape, np.zeros(len(shape), int), size)
        start = np.round((rest.max(1) + rest.min(1)) / 2 / grid).astype(int) * grid
        yield start, size, (size - width) // grid, place(shape, start, size)


def setup(tolerance):
    global data, T
    T = tolerance
    source, places, keys = load()
    data = {}
    for j, key in enumerate(keys):
        spots, n = places[key], len(key)
        data[j] = (key, np.array([np.concatenate([source[g][i+q][1] for q in range(n)]) for g, i in spots]),
                   np.array([np.concatenate([source[g][i+q][2] for q in range(n)]) for g, i in spots]),
                   np.array([(source[g][i-1][1].min(), source[g][i-1][2].min()) if i else (0, 0) for g, i in spots]))


def assign(job):
    """The two cheapest parts for every place where this run of strokes occurs."""
    j, px, py, index, prices = job
    key, tx, ty, before = data[j]
    many = len(tx)
    k = min(neighbors, len(px))
    near = cKDTree(np.concatenate([normal(px), normal(py)], 1)).query(np.concatenate([normal(tx), normal(ty)], 1), k=k)[1].reshape(many, k)
    ends = np.cumsum([0] + [span(s) for s in key])
    top = lambda t, v: t[np.clip(v, -len(t) // 2 + 1, len(t) // 2 - 1)]
    result = np.full((many, 2, 6), 1e9)
    for c in range(k):
        which = near[:, c]
        sides = [list(fits(p[which], t)) for p, t in ((px, tx), (py, ty))]
        for x in sides[0]:
            fx = tx - x[3]
            fx = np.where(np.abs(fx) <= T, 0, np.round(fx / (2 * T))).astype(int)
            for y in sides[1]:
                fy = ty - y[3]
                fy = np.where(np.abs(fy) <= T, 0, np.round(fy / (2 * T))).astype(int)
                cost = index[which] + top(prices["move x"], (x[0] - before[:, 0]) // grid) + top(prices["move y"], (y[0] - before[:, 1]) // grid) \
                    + top(prices["grow x"], x[2]) + top(prices["grow y"], y[2])
                price = prices["fix"][np.clip(fx, -most, most) + most, np.clip(fy, -most, most) + most]
                dirty = (fx != 0) | (fy != 0)
                hard = (np.maximum(np.abs(fx), np.abs(fy)) > most).any(1)
                cost = cost + np.where(dirty.any(1), prices["fixed"] + (len(key) if len(key) > 1 else 0), prices["clean"]) + 1e8 * hard
                for a, b in zip(ends, ends[1:]):
                    cost = cost + np.where(dirty[:, a:b].any(1), price[:, a:b].sum(1), 0)
                row = np.stack([cost, which, x[0], x[1], y[0], y[1]], 1)
                same = result[:, 0, 1] == which
                better = cost < result[:, 0, 0]
                move = better & ~same
                result[move, 1] = result[move, 0]
                result[better, 0] = row[better]
                second = ~better & ~same & (cost < result[:, 1, 0])
                result[second, 1] = row[second]
    return j, result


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


class Stream:
    """Collects (field, symbol) and raw bits, so that codes can be made before writing."""
    def __init__(self):
        self.items = []

    def symbol(self, field, value):
        self.items.append((field, int(value)))

    def raw(self, value, bits):
        if bits:
            self.items.append((bits, int(value)))

    def number(self, field, value):
        value = int(value)
        self.symbol(field, number(value))
        self.raw(abs(value) & ((1 << max(0, size_class(value) - 1)) - 1), size_class(value) - 1 if value else 0)

    def points(self, on, x, y):
        """Deltas on the grid. The context is whether the last point was on the curve and how far it moved."""
        near = 0
        for a in range(len(x) - 1):
            u, v = int(x[a+1] - x[a]) // grid, int(y[a+1] - y[a]) // grid
            p, q = size_class(u), size_class(v)
            assert p < 9 and q < 9, (u, v)
            self.symbol(f"point {near}", p | q << 4 | (on[a+1] == "1") << 8 | (u < 0) << 9 | (v < 0) << 10)
            self.raw(abs(u) & ((1 << max(0, p - 1)) - 1), max(0, p - 1))
            self.raw(abs(v) & ((1 << max(0, q - 1)) - 1), max(0, q - 1))
            near = 1 + (on[a+1] == "1") * 9 + min(p // 2, 2) * 3 + min(q // 2, 2)

    def bar(self, x, y):
        w, h = int(x[1] - x[0]) // grid, int(y[1] - y[0]) // grid
        self.raw(w > h, 1)
        self.number("bar length", max(w, h))
        self.symbol("bar width", min(w, h))


def snap(a):
    return np.round(np.asarray(a) / grid).astype(int) * grid


def write_part(key, x, y):
    s, px, py, at = Stream(), 0, 0, 0
    for q, k in enumerate(key):
        a, at = at, at + span(k)
        s.symbol("stroke", 0 if k == "bar" else 1 if k == "gap" else 1 + len(k))
        if q:
            s.number("step x", (x[a] - px) // grid)
            s.number("step y", (y[a] - py) // grid)
        px, py = x[a], y[a]
        s.bar(x[a:at], y[a:at]) if k in ("bar", "gap") else s.points(k, x[a:at], y[a:at])
    return s


def index_symbol(r):
    return size_class(r + 1)


def pack(tolerance=5, passes=16, drop=.3):
    """The packed streams and tables, and the expected points of every drawing for the decoder check."""
    began, rng = time.time(), np.random.default_rng(4)
    source, places, keys = load()
    setup(tolerance)
    ordinal = {k: j for j, k in enumerate(keys)}
    spot = [{p: q for q, p in enumerate(places[k])} for k in keys]
    guess = np.concatenate([[2.], 3 + 2 * np.log2(np.arange(1, 256)), 3 + 2 * np.log2(np.arange(256, 0, -1))])
    f = np.abs(np.arange(-most, most + 1))
    prices = {**{k: guess for k in ("move x", "move y", "grow x", "grow y")}, "fixed": 1.5, "clean": 1.5,
              "fix": 1 + 2.5 * (f[:, None] > 0) + 2.5 * (f[None] > 0) + f[:, None] + f[None], "bar": 34., "curve": 26., "point": 10.}
    # Begin with a sample of what occurs.
    parts = {}
    for j, k in enumerate(keys):
        x, y = data[j][1:3]
        pick = rng.permutation(len(x))[:max(1, min(1500, len(x) // (4 if len(k) == 1 else 5)))]
        parts[j] = [snap(x[pick]), snap(y[pick]), np.full(len(pick), 12.)]
    with get_context("spawn").Pool(8, setup, (tolerance,)) as pool:
        for turn in range(passes):
            last = turn == passes - 1
            jobs = [(j, *parts[j], prices) for j in parts]
            jobs.sort(key=lambda q: -len(data[q[0]][1]) * len(q[1][0]))
            options = dict(pool.imap_unordered(assign, jobs, chunksize=4))
            plans, users, bits = [], defaultdict(list), 0
            for g, s in enumerate(source):
                n = len(s)
                own = [prices["bar"] if k in ("bar", "gap") else prices["curve"] + prices["point"] * (len(k) - 1) for k, _, _ in s]
                best, how = [0.] + [1e9] * n, [None] * (n + 1)
                for i in range(n):
                    if best[i] + own[i] < best[i+1]:
                        best[i+1], how[i+1] = best[i] + own[i], (i, None)
                    for m in range(1, min(longest, n - i) + 1):
                        j = ordinal.get(tuple(k for k, _, _ in s[i:i+m]))
                        if j in options:
                            o = options[j][spot[j][g, i]]
                            if best[i] + o[0, 0] < best[i+m]:
                                best[i+m], how[i+m] = best[i] + o[0, 0], (i, (j, o, min(o[1, 0], sum(own[i:i+m]))))
                items, i = [], n
                while i:
                    i, o = how[i]
                    items.append((i, o))
                    if o:
                        users[o[0], int(o[1][0, 1])].append((g, i, o[1][0], o[2]))
                plans.append(items[::-1])
                bits += best[n]
            library = {q: write_part(keys[q[0]], parts[q[0]][0][q[1]], parts[q[0]][1][q[1]]) for q in users}
            if last:
                break
            coder = encode(source, plans, parts, keys, users, library, tolerance)
            shelf = sum(coder["cost"](s) + 24 for s in library.values())
            print(f"  pass {turn+1} of {passes}: {len(users)} parts {shelf/8000:.1f} KB, drawings {coder['drawings']/8000:.1f} KB, {time.time()-began:.0f} s", flush=True)
            prices = coder["prices"]
            # Move each part to the middle of its users. Drop parts that cost more than they save.
            fresh = defaultdict(lambda: [[], [], []])
            for (j, p), uses in users.items():
                worth = sum(min(second - o[0], 400) for _, _, o, second in uses)
                price = coder["cost"](library[j, p]) + 24
                # Dropping one part makes its neighbors more useful, so only some go in each pass.
                if len(uses) < 2 and turn > 1 or worth < price * min(1, .2 + turn / (passes - 4)) and rng.random() < drop:
                    continue
                old = parts[j][0][p], parts[j][1][p]
                rows = [spot[j][g, i] for g, i, _, _ in uses]
                for axis in (0, 1):
                    shape, target = old[axis], data[j][1 + axis][rows].astype(float)
                    start, size = np.array([o[2 + 2*axis] for _, _, o, _ in uses]), np.array([o[3 + 2*axis] for _, _, o, _ in uses])
                    width = max(1, np.ptp(shape))
                    good = size > width / 4
                    if good.any() and np.ptp(shape):
                        back = shape.min() + (target[good] - start[good, None]) * width / size[good, None]
                        # The middle of the range needs the fewest corrections when there are few users.
                        middle = np.median(back, 0) if good.sum() > 4 else (back.min(0) + back.max(0)) / 2
                        shape = snap(middle)
                        for a, b in zip(np.cumsum([0] + [span(k) for k in keys[j]]), np.cumsum([span(k) for k in keys[j]])):
                            if b - a == 2 and keys[j][0] in ("bar", "gap") and shape[b-1] <= shape[a]:
                                shape[b-1] = shape[a] + grid
                    fresh[j][axis].append(shape)
                fresh[j][2].append(coder["index"][j, p])
            parts = {j: [np.array(a), np.array(b), np.array(c)] for j, (a, b, c) in fresh.items()}
    # Parts used once go back into their drawing.
    for g, items in enumerate(plans):
        plans[g] = [q for i, o in items for q in ([(i, o)] if o and len(users[o[0], int(o[1][0, 1])]) > 1 else
                                                 [(i + e, None) for e in range(len(keys[o[0]]) if o else 1)])]
    users = {q: u for q, u in users.items() if len(u) > 1}
    final = encode(source, plans, parts, keys, users, {q: library[q] for q in users}, tolerance)
    return finish(final, source, tolerance)


def encode(source, plans, parts, keys, users, library, tolerance):
    order = sorted(users, key=lambda q: (-len(users[q]), q))
    rank = {q: r for r, q in enumerate(order)}
    streams, built = [], []
    for g, items in enumerate(plans):
        s, px, py, points = Stream(), 0, 0, []
        for i, o in items:
            if o is None:
                k, x, y = source[g][i]
                x, y = snap(x), snap(y)
                s.symbol("item", BAR if k == "bar" else GAP if k == "gap" else 5 + len(k))
                s.number("move x", (x[0] - px) // grid)
                s.number("move y", (y[0] - py) // grid)
                s.bar(x, y) if k in ("bar", "gap") else s.points(k, x, y)
                px, py = x[0], y[0]
                points.append((k, x, y))
                continue
            j, rows, _ = o
            _, p, sx, w, sy, h = (int(v) for v in rows[0])
            key, shape = keys[j], (parts[j][0][p], parts[j][1][p])
            drawn, fix = [], []
            for axis, (start, size) in enumerate(((sx, w), (sy, h))):
                at = place(shape[axis][None], np.array([start]), np.array([size]))[0]
                away = np.concatenate([source[g][i+q][1 + axis] for q in range(len(key))]) - at
                c = np.where(np.abs(away) <= tolerance, 0, np.round(away / (2 * tolerance))).astype(int)
                drawn.append(at + 2 * tolerance * c)
                fix.append(c)
            dirty = bool(fix[0].any() or fix[1].any())
            s.symbol("item", FIXED if dirty else CLEAN)
            r = rank[j, p]
            s.symbol("part", index_symbol(r))
            s.raw(r + 1 - (1 << (size_class(r + 1) - 1)), size_class(r + 1) - 1)
            s.number("move x", (sx - px) // grid)
            s.number("move y", (sy - py) // grid)
            s.number("grow x", (w - np.ptp(shape[0])) // grid)
            s.number("grow y", (h - np.ptp(shape[1])) // grid)
            px, py, b = sx, sy, 0
            for k in key:
                a, b = b, b + span(k)
                any_fix = bool(fix[0][a:b].any() or fix[1][a:b].any())
                if dirty and len(key) > 1:
                    s.raw(any_fix, 1)
                if any_fix:
                    for u, v in zip(fix[0][a:b], fix[1][a:b]):
                        s.symbol("fix", (u + most) * 16 + v + most)
                points.append((k, drawn[0][a:b], drawn[1][a:b]))
        s.symbol("item", END)
        streams.append(s)
        built.append(points)
    shelf = [library[q] for q in order]
    counts, raw = defaultdict(Counter), 0
    for s in streams + shelf:
        for f, v in s.items:
            if isinstance(f, str):
                counts[f][v] += 1
    lengths = {f: huffman(c) for f, c in counts.items()}
    cost = lambda s: sum(lengths[f][v] if isinstance(f, str) else f for f, v in s.items)
    spent = Counter()
    for s in streams:
        name = None
        for f, v in s.items:
            name = f if isinstance(f, str) else name
            spent[name] += lengths[f][v] if isinstance(f, str) else f
    def table(field):
        known, rare = lengths[field], max(lengths[field].values()) + 2
        values = [v if v < 256 else v - 511 for v in range(511)]
        return np.array([known.get(number(v), rare) + max(0, size_class(v) - 1) for v in values], float)
    fix = np.array([[lengths["fix"].get((u + most) * 16 + v + most, 16) for v in range(-most, most+1)] for u in range(-most, most+1)], float)
    total = [0, 0]
    for s in streams + shelf:
        inside = False
        for f, v in s.items:
            inside = f.startswith("point") if isinstance(f, str) else inside
            if inside:
                total[0] += lengths[f][v] if isinstance(f, str) else f
                total[1] += isinstance(f, str)
    place_cost = (spent["move x"] + spent["move y"]) / sum(counts["move x"].values())
    index = {q: lengths["part"][index_symbol(r)] + size_class(r + 1) - 1. for q, r in rank.items()}
    return dict(prices={**{f: table(f) for f in ("move x", "move y", "grow x", "grow y")}, "fix": fix, "fixed": lengths["item"].get(FIXED, 9),
                        "clean": lengths["item"].get(CLEAN, 9), "bar": place_cost + 14, "curve": place_cost + 6, "point": total[0] / max(1, total[1])},
                cost=cost, index=index, drawings=sum(map(cost, streams)), streams=streams, shelf=shelf, lengths=lengths, built=built,
                order=order, keys=keys, spent=spent)


def finish(final, source, tolerance):
    lengths = final["lengths"]
    codes = {}
    for f, table in lengths.items():
        code, last = 0, 0
        for v, n in sorted(table.items(), key=lambda q: (q[1], q[0])):
            code <<= n - last
            last = n
            codes[f, v] = code, n
            code += 1

    def join(streams):
        bits, starts, at = [], [], 0
        for s in streams:
            starts.append(at)
            for f, v in s.items:
                code, n = codes[f, v] if isinstance(f, str) else (v, f)
                bits.append(format(code, f"0{n}b"))
                at += n
        text = "".join(bits)
        assert len(text) == at
        text += "0" * (-len(text) % 8)
        return int(text, 2).to_bytes(len(text) // 8, "big"), starts
    shelf, part_at = join(final["shelf"])
    body, drawing_at = join(final["streams"])
    worst = max(max(np.abs(a[1] - b[1]).max(), np.abs(a[2] - b[2]).max()) for s, d in zip(source, final["built"]) for a, b in zip(s, d))
    assert worst <= tolerance, worst
    runs = [len(final["keys"][j]) for j, _ in final["order"]]
    return dict(built=final["built"], lengths=lengths, shelf=shelf, part_at=part_at, runs=runs, body=body,
                drawing_at=drawing_at, tolerance=tolerance)
