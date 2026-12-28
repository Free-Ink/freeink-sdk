"""Serialize the SDK's source outlines and resolved region table for the host compiler."""

import struct
import sys
from pathlib import Path

from common import Source
from han import FIRST, SOURCES, rows


def source(font, table):
    drawings = Source(font).outlines
    routes = {}
    for glyph, codes, values in rows(table):
        key = glyph - FIRST
        if not 0 <= key < 21531 or key in routes:
            raise ValueError(f"Bad glyph {glyph}")
        if key < 20976 and codes[0] != 0x4E00 + key:
            raise ValueError(f"Invalid Han assignment for glyph {glyph}")
        # The SDK's existing fallback is the first drawing in payload order.
        default = min(v for v in values if v is not None)
        routes[key] = tuple(default if v is None else v for v in values)
    if set(range(len(drawings))) != {v for row in routes.values() for v in row}:
        raise ValueError("Table and font have different drawing sets")
    return drawings, routes


def extend_routes(routes, mapping, offset):
    if routes.keys() & mapping.keys():
        raise ValueError("Duplicate Han key across source groups")
    routes.update({k: tuple(i + offset for i in row) for k, row in mapping.items()})


def sources():
    drawings, routes = [], {}
    for font, table in SOURCES:
        group, mapping = source(font, table)
        extend_routes(routes, mapping, len(drawings))
        drawings.extend(group)
    return drawings, routes


def export(path, drawings, routes):
    keys = {}
    with path.open("wb") as out:
        out.write(struct.pack("<II", len(drawings), len(routes)))
        for k, row in sorted(routes.items()):
            out.write(struct.pack("<4H", k, *row))
            for i in row:
                keys.setdefault(i, k)
        for i, drawing in enumerate(drawings):
            out.write(struct.pack("<HB", keys[i], len(drawing)))
            for curve in drawing:
                begin = next(j for j, p in enumerate(curve) if p[2])
                out.write(struct.pack("<B", len(curve)))
                out.writelines(
                    struct.pack("<hhB", *p) for p in curve[begin:] + curve[:begin]
                )
    return routes


if __name__ == "__main__":
    table = export(Path(sys.argv[1]), *sources())
    print(len(table), "keys,", 3 * len(table), "resolved routes")
