#!/usr/bin/env python3
"""Writes source/hangul.json: the 11,172 Korean syllables of Noto Sans KR, fitted into compact letter shapes.

    curl -L -o NotoSansKR.ttf 'https://raw.githubusercontent.com/google/fonts/main/ofl/notosanskr/NotoSansKR%5Bwght%5D.ttf'
    uv run --with fonttools --with numpy --with scipy --with pillow python tools/fit_hangul.py NotoSansKR.ttf

Each syllable is an initial, a vowel and sometimes a final. The font redraws each letter to suit
its neighbors. Every letter keeps a set of those drawings, stored as an average plus a few weighted changes.
The 2,350 syllables of KS X 1001 decide which drawings to keep. Other syllables use the closest ones.
"""
from collections import defaultdict
from hashlib import sha256
import json
from multiprocessing import Pool
from pathlib import Path
import sys

import numpy as np
from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont
from PIL import Image, ImageDraw
from scipy.optimize import linear_sum_assignment

digest = "194018e6b2b293a7964f037b25c0249ce1418bc9ab3c971060a03aa57861e252"
total = 11172
tolerance, residual, far = 8, 4, 24  # In 1/1000 em.
places = ("ㅏㅑ", "ㅣ", "ㅐㅒ", "ㅓㅕ", "ㅔㅖ", "ㅗㅛ", "ㅜㅠ", "ㅡ", "ㅘㅙㅚ", "ㅝㅞㅟ", "ㅢ")
medial = "ㅏㅐㅑㅒㅓㅔㅕㅖㅗㅘㅙㅚㅛㅜㅝㅞㅟㅠㅡㅢㅣ"
place = [next(i for i, s in enumerate(places) if v in s) for v in medial]
modern = np.array([len(chr(0xAC00 + a).encode("euc_kr", "ignore")) == 2 for a in range(total)])


def load(path):
    assert sha256(Path(path).read_bytes()).hexdigest() == digest
    font = instantiateVariableFont(TTFont(path), {"wght": 400})
    cmap, glyf, result = font.getBestCmap(), font["glyf"], []
    for a in range(total):
        name = cmap[0xAC00 + a]
        assert font["hmtx"][name][0] == 920
        points, ends, flags = glyf[name].getCoordinates(glyf)
        start, contours = 0, []
        for end in ends:
            contours.append([(round(x), round(y), f & 1) for (x, y), f in zip(points[start:end+1], flags[start:end+1])])
            start = end + 1
        result.append(contours)
    return result


def segment(data):
    """Assign each contour to a letter, in the same order for every drawing of that letter."""
    most = max(map(len, data))
    box, size = np.full((total, most, 4), 1e6), np.zeros((total, most), int)
    for a, contours in enumerate(data):
        for j, c in enumerate(contours):
            xs, ys = [p[0] for p in c], [p[1] for p in c]
            box[a, j], size[a, j] = (min(xs), min(ys), max(xs), max(ys)), len(c)
    index = np.arange(total).reshape(19, 21, 28)
    n = (size > 0).sum(1).reshape(19, 21, 28)
    counts = (n[:, 0, 0] - 2, n[0, :, 0] - (n[0, 0, 0] - 2), n[0, 0] - n[0, 0, 0])
    counts = [c.tolist() for c in counts]  # ㅏ has two contours.

    def stay(a, others):
        d = np.abs(box[a][:, None, None] - box[others][None]).max(-1).min(-1)
        return np.exp(-(d / 45) ** 2).mean(1)

    def keys(a):
        i, v, f = a // 588, a // 28 % 21, a % 28
        return [(0, i, place[v], f > 0), (1, v, f > 0)] + ([(2, f, place[v])] if f else [])
    need = lambda k: counts[k[0]][k[1]]
    good = [a for a in range(total) if len(data[a]) == sum(map(need, keys(a)))]
    feature = np.concatenate([box, size[..., None] * 3.], -1)
    votes = defaultdict(list)
    for a in good:
        i, v, f = a // 588, a // 28 % 21, a % 28
        score = [stay(a, np.delete(index[:, v, f], i)), stay(a, np.delete(index[i, :, f], v))]
        score += [stay(a, np.delete(index[i, v, 1:], f-1))] if f else []
        slot = np.argmin(score, 0)[:len(data[a])]
        for s, k in enumerate(keys(a)):
            j = np.where(slot == s)[0]
            if len(j) == need(k):
                votes[k].append(feature[a][j])
    model = {}
    for k, pieces in votes.items():
        ref = pieces[len(pieces) // 2]
        for _ in range(4):
            ref = np.median([p[linear_sum_assignment(np.abs(ref[:, None] - p[None]).sum(-1))[1]] for p in pieces], 0)
        model[k] = ref
    for k in {k for a in good for k in keys(a)} - set(model):
        model[k] = min((q for q in model if q[:2] == k[:2]), key=lambda q: sum(abs(x-y) for x, y in zip(q[2:], k[2:])))
        model[k] = model[model[k]]
    for _ in range(4):
        seen, result = defaultdict(list), {}
        for a in good:
            ks = keys(a)
            want = np.concatenate([model[k] for k in ks])
            j = linear_sum_assignment(np.abs(want[:, None] - feature[a][:len(data[a])][None]).sum(-1))[1]
            result[a], at = [], 0
            for k in ks:
                part = j[at:at+need(k)]
                at += need(k)
                seen[k].append(feature[a][part])
                result[a].append(part.tolist())
        model = {k: np.median(v, 0) for k, v in seen.items()}
    return result


def families(data, parts):
    """Rows of numbers for drawings that share a letter and the same kinds of points."""
    found = defaultdict(list)
    for a, split in parts.items():
        for s, (letter, part) in enumerate(zip((a // 588, a // 28 % 21, a % 28), split)):
            kind = tuple(tuple(p[2] for p in data[a][x]) for x in part)
            found[s, letter, kind].append((a, [np.array([p[:2] for p in data[a][x]], float) for x in part]))
    result = []
    for (s, letter, kind), items in sorted(found.items()):
        columns, contours = [], []
        for c, on in enumerate(kind):
            ref, rows = items[0][1][c], []
            for _, pieces in items:
                turns = [np.roll(pieces[c], -t, 0) for t in range(len(on)) if on[t:] + on[:t] == on]
                rows.append(min(turns, key=lambda p: np.abs(p - p.mean(0) - ref + ref.mean(0)).sum()))
            rows = np.array(rows)
            step = np.roll(rows, -1, 1) - rows
            area = (rows[..., 0] * np.roll(rows[..., 1], -1, 1) - np.roll(rows[..., 0], -1, 1) * rows[..., 1]).sum(1)
            if on == (1,) * 4 and np.abs(step).min(2).max() <= 2 and (area < 0).all():
                low, high = rows.min(1), rows.max(1)
                columns.append(np.stack([low[:, 0], high[:, 1], high[:, 0], low[:, 1]], 1))
                contours.append("")
            else:
                columns.append(rows.reshape(len(rows), -1))
                contours.append("".join(map(str, on)))
        result.append((s, letter, contours, np.array([a for a, _ in items]), np.concatenate(columns, 1)))
    return result


def cover(rows, limit):
    """Centers that keep every row within the limit."""
    left, centers = rows, []
    while len(left):
        best = None
        for center in left[::max(1, len(left) // 60)]:
            for _ in range(3):
                near = np.abs(left - center).max(1) <= limit
                if not near.any():
                    break
                center = (left[near].min(0) + left[near].max(0)) / 2
            near = np.abs(left - center).max(1) <= limit
            if best is None or near.sum() > best[0].sum():
                best = near, center
        if not best[0].any():
            best = np.arange(len(left)) == 0, left[0]
        centers.append(best[1])
        left = left[~best[0]]
    return np.array(centers)


def rebuild(mean, scale, basis, coefs):
    """The integer arithmetic of include/noto/Hangul.h."""
    mean, scale, basis, coefs = (np.array(v, dtype=np.int64) for v in (mean, scale, basis, coefs))
    if not len(scale):
        return np.repeat(mean[None], len(coefs), 0)
    return mean + (((coefs * scale) @ basis + 32768) >> 16)


def fit(family):
    s, letter, contours, members, rows = family
    known = modern[members]
    if not known.any():
        known = ~known
    centers = cover(rows[known], tolerance)
    rare = rows[~known]
    if len(rare):
        away = np.abs(rare[:, None] - centers[None]).max(2).min(1) if len(rare) < 700 else np.zeros(len(rare))
        if (away > far).sum() >= 6:
            centers = np.concatenate([centers, cover(rare[away > far], far)])
    mean = np.round(centers.mean(0))
    u, d, v = np.linalg.svd(centers - mean, full_matrices=False)
    for rank in range(min(len(d), 30) + 1):
        weights, shapes = u[:, :rank] * d[:rank], v[:rank]
        top, wide = np.abs(weights).max(0, initial=1e-9), np.abs(shapes).max(1, initial=1e-9)
        # Small changes need fewer bits to stay within about a unit.
        bits = np.clip(np.ceil(np.log2(top * wide * .7 + 1)) + 1, 3, 8).astype(int)
        limit = 2 ** (bits - 1) - 1
        scale = np.maximum(1, np.round(top * wide / limit / limit * 65536)).astype(int)
        coefs = np.round(weights / top * limit).astype(int)
        basis = np.round(shapes / wide[:, None] * limit[:, None]).astype(int)
        drawn = rebuild(mean, scale, basis, coefs)
        if np.abs(drawn - centers).max() <= residual + 1:
            break
    distance = np.abs(rows[:, None] - drawn[None]).max(2)
    return dict(slot=s, letter=letter, contours=contours, mean=mean.astype(int).tolist(), scale=scale.tolist(), bits=bits.tolist(),
                basis=basis.tolist(), coefs=coefs.tolist()), members, distance.argmin(1), distance.min(1), drawn


def outlines(contours, row):
    result, at = [], 0
    for on in contours:
        if on:
            row_points = [(int(row[at+2*i]), int(row[at+2*i+1]), int(b)) for i, b in enumerate(on)]
            at += 2 * len(on)
        else:
            l, t, r, b = map(int, row[at:at+4])
            row_points = [(l, t, 1), (r, t, 1), (r, b, 1), (l, b, 1)]
            at += 4
        result.append(row_points)
    return result


def winding(contours, size=92):
    """Winding number of each pixel, at one pixel for ten units."""
    total_ = np.zeros((size + 8, size), np.int8)
    for c in contours:
        flat = []
        for i, (x, y, on) in enumerate(c):
            px, py, pon = c[i-1]
            nx, ny, non = c[(i+1) % len(c)]
            if on:
                flat.append((x, y))
                continue
            ax, ay = (px, py) if pon else ((px+x)/2, (py+y)/2)
            bx, by = (nx, ny) if non else ((nx+x)/2, (ny+y)/2)
            flat += [((1-t)**2*ax + 2*t*(1-t)*x + t*t*bx, (1-t)**2*ay + 2*t*(1-t)*y + t*t*by) for t in (0, .25, .5, .75, 1)]
        image = Image.new("1", (size, size + 8))
        ImageDraw.Draw(image).polygon([(x / 10, (880 - y) / 10) for x, y in flat], fill=1)
        area = sum(a[0]*b[1] - b[0]*a[1] for a, b in zip(flat, flat[1:] + flat[:1]))
        total_ += np.array(image, np.int8) * (1 if area < 0 else -1)
    return total_


def select(pool, data, kept, target):
    """Fit the kept families and pick a drawing for each letter of each syllable."""
    letters = defaultdict(list)
    for f in pool.map(fit, kept, chunksize=2):
        letters[f[0]["slot"], f[0]["letter"]].append(f)
    choice, error = np.full((total, 3), -1), np.full((total, 3), 1e6)
    drawings = {}
    for key, group in letters.items():
        first, drawings[key] = 0, []
        for record, members, best, distance, drawn in group:
            choice[members, key[0]], error[members, key[0]] = first + best, distance
            drawings[key] += [outlines(record["contours"], row) for row in drawn]
            first += len(drawn)
    ink = {k: np.array(m) for k, m in zip(drawings, pool.map(masks, drawings.values(), chunksize=1))}
    split = lambda a: [(s, j) for s, j in enumerate((a // 588, a // 28 % 21, a % 28)) if s < 2 or j]
    # Compare ink where the font has unusual points or no close match.
    todo = [a for a in range(total) if (error[a, :len(split(a))] > (12 if modern[a] else 30)).any()]
    jobs = [(target[a], [ink[k] for k in split(a)], choice[a].tolist(), (error[a] <= 12).tolist()) for a in todo]
    for a, picked in zip(todo, pool.starmap(match, jobs, chunksize=16)):
        choice[a, :len(picked)] = picked
    drawn = np.array([sum(ink[k][choice[a, k[0]]] for k in split(a)) > 0 for a in range(total)])
    changed = (drawn != target).sum((1, 2)) / target.sum((1, 2))
    return letters, choice, changed


def main():
    data = load(sys.argv[1])
    with Pool(8) as pool:
        target = np.array(pool.map(masks, [[c] for c in data], chunksize=64))[:, 0] > 0
        found = defaultdict(list)
        for f in families(data, segment(data)):
            found[f[:2]].append(f)
        # Drop kinds of drawings that few modern syllables use, but keep one for every letter.
        uses = lambda f: (int(modern[f[3]].sum()), len(f[3]))
        kept = [f for group in found.values() for f in group if uses(f)[0] >= 6 or f is max(group, key=uses)]
        spare = [f for group in found.values() for f in group if not any(f is k for k in kept)]
        for limit in (.12, .12):
            _, _, changed = select(pool, data, kept, target)
            poor = np.flatnonzero(modern & (changed > limit))
            back = [f for f in spare if np.isin(f[3], poor).any()]
            print("restore", len(back), "families for", len(poor), "modern syllables")
            kept += back
            spare = [f for f in spare if not any(f is b for b in back)]
        letters, choice, changed = select(pool, data, kept, target)
    order = np.argsort(-changed)
    for name, mask in (("modern", modern), ("other", ~modern)):
        print(name, "changed ink, percent: median %.1f, 99th %.1f, most %.1f" % tuple(100 * np.percentile(changed[mask], (50, 99, 100))),
              "".join(chr(0xAC00 + a) for a in order if mask[a])[:24])
    records = [dict(f[0]) for group in sorted(letters) for f in letters[group]]
    text = ",\n".join(json.dumps(r, separators=(",", ":")) for r in records)
    picks = json.dumps([choice[:, s].tolist() for s in range(3)], separators=(",", ":"))
    (Path(__file__).resolve().parents[1] / "source/hangul.json").write_text('{"shapes":[\n' + text + '\n],\n"choice":' + picks + "}\n")
    dims = lambda r: len(r["mean"])
    print(len(records), "families,", sum(len(r["coefs"]) for r in records), "drawings;",
          "bytes: averages", sum(dims(r) for r in records) * 10 // 8, "basis", sum(dims(r)*sum(r["bits"]) for r in records) // 8,
          "weights", sum(len(r["coefs"])*sum(r["bits"]) for r in records) // 8)


def masks(drawings):
    return [winding(d) for d in drawings]


def match(target, options, start, fixed):
    pick = [max(0, p) for p in start[:len(options)]]
    known = [ok and p >= 0 for ok, p in zip(fixed, start)][:len(options)]
    if start[0] < 0 or start[1] < 0:  # Begin with the pair that covers the most.
        known = [False] * len(options)
    for turn in range(4):
        before = list(pick)
        for s, option in enumerate(options):
            if known[s]:
                continue
            rest = sum(options[q][pick[q]] for q in range(len(options)) if q != s)
            pick[s] = int((((option + rest) > 0) != target).sum((1, 2)).argmin())
        if pick == before:
            break
    return pick


if __name__ == "__main__":
    main()
