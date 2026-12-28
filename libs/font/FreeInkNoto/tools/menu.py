"""Optical kerning for monochrome menus. One set of distances per family, shared by all sizes and both weights."""
from collections import defaultdict
from pathlib import Path
import subprocess
import tempfile
import unicodedata

import numpy as np
from scipy.cluster.hierarchy import cut_tree, linkage

from common import ROOT, Source, array, header
from compact import serif_ids
from text import pair_kerning

# One nibble per class pair. Units are 1/64 em. Ties prefer the smallest movement.
UNITS = np.array([0, 1, -1, 2, -2, 3, -3, 4, -4, 5, -5, 6, -8, 8, 12, 20])
ROWS, COLUMNS = 40, 32
RANGES = ((0x30, 0x259), (0x1E00, 0x1EF9), (0xFB00, 0xFB06))


def letters():
    source = Source("FreeInkSans-Regular")
    selected = set(serif_ids(source))
    return [cp for cp, name in sorted(source.font.getBestCmap().items())
            if source.names.index(name) in selected and unicodedata.category(chr(cp)) in ("Lu", "Ll", "Lt", "Nd")]


def measure(codes):
    with tempfile.TemporaryDirectory() as folder:
        exe = Path(folder) / "menu"
        subprocess.run(["c++", "-std=c++20", "-O2", f"-I{ROOT / 'include'}", f"-I{ROOT.parent / 'FreeInkType/include'}",
                        str(Path(__file__).with_name("menu_masks.cpp")), "-o", exe], check=True)
        lines = subprocess.check_output([exe, *map(str, codes)], text=True)
    data = defaultdict(list)
    for line in lines.splitlines():
        serif, size, bold, advance, top, *edges = map(int, line.split())
        data[serif, size, bold].append((advance, top, edges))
    assert len(data) == 10 and all(len(rows) == len(codes) for rows in data.values())
    return data


def original(codes, bold):
    source = Source("FreeInkSans-" + ("Bold" if bold else "Regular"))
    left, right, kern = pair_kerning(source)
    names = source.font.getBestCmap()
    glyphs = [source.names.index(names[cp]) for cp in codes]
    return np.array(kern)[np.ix_([left.get(g, 0) for g in glyphs], [right.get(g, 0) for g in glyphs])]


def distances(rows):
    """Closest horizontal gap, and how much white is between the facing strokes."""
    above = 3 + max(top for _, top, _ in rows)
    height = above + 3 + max(len(edges) // 2 - top for _, top, edges in rows)
    left = np.full((len(rows), height), 100, dtype=np.int16)
    right = -left
    for i, (_, top, edges) in enumerate(rows):
        span = slice(above - top, above - top + len(edges) // 2)
        left[i, span], right[i, span] = edges[::2], edges[1::2]

    # A nearby diagonal still contributes to the apparent gap. Allow one pixel per row.
    near_left, near_right = left.copy(), right.copy()
    for _ in range(3):
        a, b = near_left, near_right
        near_left = np.minimum(a, np.minimum(np.roll(a, 1, axis=1), np.roll(a, -1, axis=1)) + 1)
        near_right = np.maximum(b, np.maximum(np.roll(b, 1, axis=1), np.roll(b, -1, axis=1)) - 1)
    gap = (left[None, :, :] - right[:, None, :]).min(axis=2)
    visible = (right[:, None, :] > -100) & (left[None, :, :] < 100)
    white = np.minimum(near_left[None, :, :] - right[:, None, :], left[None, :, :] - near_right[:, None, :])
    closest = np.where(visible, white, 100).min(axis=2)
    # Limit the influence of deep spaces inside an open letter.
    total = np.where(visible, np.minimum(white, closest[:, :, None] + 3), 0).sum(axis=2)
    return gap, .45 * closest + .55 * total / visible.sum(axis=2).clip(min=1)


def fit(codes, data, kern, serif):
    n = len(codes)
    scores = np.zeros((n, n, len(UNITS)))
    minimum = np.full((n, n), UNITS.min())
    for (face, px, bold), rows in data.items():
        if face != serif:
            continue
        advances = np.array([a for a, _, _ in rows])[:, None]
        normal = np.rint(kern[bold] * px * 16 / 1000).astype(int)
        original_step = (advances + normal + 8) // 16
        change = np.sign(UNITS) * ((np.abs(UNITS) * px + 2) // 4)
        step = (advances[:, :, None] + change + 8) // 16
        gap, optical = distances(rows)
        target = px * (0.105 if serif else 0.122)
        desired = np.where(gap < 50, target - optical, original_step)
        touching = step + gap[:, :, None] < 1
        minimum = np.maximum(minimum, np.where(touching, 99, UNITS).min(axis=2))
        scores += ((step - desired[:, :, None]) ** 2 + .7 * (step - original_step[:, :, None]) ** 2
                   + .2 * ((normal[:, :, None] - UNITS * px / 4) / 16) ** 2 + 40 * touching)
    if minimum.max() > UNITS.max():
        i, j = np.unravel_index(minimum.argmax(), minimum.shape)
        raise ValueError(f"No safe spacing for {chr(codes[i])}{chr(codes[j])}")

    # Cluster letters that want similar adjustments. Keep accented variants from outvoting their base.
    weight = np.array([1.0 if cp < 128 else .3 for cp in codes])
    wanted = UNITS[scores.argmin(axis=2)]

    def classes(best, bound, count):
        features = np.hstack([best * weight, bound.clip(min=-4) * weight * .6])
        # Tabular figures keep the same position in a clock or a page count.
        digits = [i for i, cp in enumerate(codes) if 0x30 <= cp <= 0x39]
        features[digits] = features[digits].mean(axis=0)
        return cut_tree(linkage(features, method="ward"), n_clusters=count)[:, 0]

    left = classes(wanted, minimum, ROWS)
    right = classes(wanted.T, minimum.T, COLUMNS)
    pair = left[:, None] * COLUMNS + right[None, :]
    totals = np.zeros((ROWS * COLUMNS, len(UNITS)))
    np.add.at(totals, pair, scores * weight[:, None, None] * weight[None, :, None])
    # Each class pair must leave at least one empty pixel on every shared ink row.
    bound = np.full(ROWS * COLUMNS, UNITS.min())
    np.maximum.at(bound, pair, minimum)
    choices = np.where(UNITS < bound[:, None], np.inf, totals).argmin(axis=1)
    assert np.all(UNITS[choices[pair]] >= minimum)
    return left * COLUMNS + right, choices[::2] | (choices[1::2] << 4)


def menu_data():
    codes = letters()
    data = measure(codes)
    kern = [original(codes, bold) for bold in (False, True)]
    sans, plain = fit(codes, data, kern, False)
    serif, roman = fit(codes, data, kern, True)
    # Most accents share both classes with the base letter.
    classes = sorted(set(zip(sans, serif)))
    indices = {cp: classes.index(pair) + 1 for cp, pair in zip(codes, zip(sans, serif))}
    slots = [indices.get(i, 0) for lo, hi in RANGES for i in range(lo, hi + 1)]
    assert len(classes) <= 255 and sum(bool(i) for i in slots) == len(codes)
    body = array("int8_t", "units", UNITS) + array("uint8_t", "slots", slots)
    for i, (name, pairs) in enumerate((("sans", plain), ("serif", roman))):
        body += array("uint16_t", name + "Classes", (key[i] for key in classes))
        body += array("uint8_t", name + "Pairs", pairs)
    return header("MenuData.h", body, space="menu")
