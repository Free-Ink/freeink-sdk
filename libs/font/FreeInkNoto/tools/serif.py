"""Fit the regular Noto Serif CJK and RIDIBatang catalog records with the same host compiler."""

import struct
import subprocess

from inktype_font import ranges as get_ranges
from inktype_font import read_contour

REGIONS = ("NotoSerifSC", "NotoSerifTC", "NotoSerifJP")


def extract(parts):
    """Keep self-contained records and the advance from each regular style."""
    index, data, _ = parts
    at, offsets, widths, lengths, mixed = struct.unpack_from("<5I", index, 8)
    (count,) = struct.unpack_from("<H", index, 60)
    glyphs = {}
    for start, end, first in struct.iter_unpack("<3I", index[at : at + count * 12]):
        for cp in range(start, end + 1):
            g = first + cp - start
            block, slot = divmod(g, 16)
            (offset,) = struct.unpack_from("<I", index, offsets + 4 * block)
            offset += 8 * sum(index[lengths + g - slot : lengths + g])
            (width,) = struct.unpack_from("<H", index, widths + 2 * block)
            if width & 0x8000:
                (width,) = struct.unpack_from(
                    "<H", index, mixed + 32 * (width & 0x7FFF) + 2 * slot
                )
            size = 8 * index[lengths + g]
            if offset + size > len(data):
                raise ValueError("Record outside face")
            if size:
                glyphs[cp] = (width, data[offset : offset + size])
    return glyphs


def pack(glyphs):
    # One mixed-width entry per block. Isolated characters need no shaping or kerning.
    index, records = bytearray(104), bytearray()
    codes = sorted(glyphs)
    ranges = get_ranges(codes)
    offsets, lengths, advances = [], [], []
    for i, cp in enumerate(codes):
        if i % 16 == 0:
            offsets.append(len(records))
        width, record = glyphs[cp]
        records += record
        advances.append(width)
        lengths.append(len(record) // 8)
    advances += [0] * (-len(codes) % 16)

    def add(kind, values):
        index.extend(bytes(-len(index) % 4))
        at = len(index)
        index.extend(struct.pack(f"<{len(values)}{kind}", *values))
        return at

    blocks = len(offsets)
    places = [
        add("I", [v for row in ranges for v in row]),
        add("I", offsets),
        add("H", [0x8000 + i for i in range(blocks)]),
        add("B", lengths),
        add("H", advances),
    ]
    struct.pack_into("<4s6I", index, 0, b"IKC1", len(index), *places)
    struct.pack_into("<I3H", index, 56, len(codes), len(ranges), blocks, 0)
    struct.pack_into("<3h", index, 74, 1100, -400, 0)
    return bytes(index), bytes(records), b""


def decode(record):
    _, b = struct.unpack_from("<2I", record)
    n = (b >> 24) & 31
    grid = 1 << ((b >> 29) & 3)
    out = []
    geo = record[8 + 5 * n :]
    for i in range(n):
        code = int.from_bytes(record[8 + 5 * i : 13 + 5 * i], "little")
        x = (code & 4095) - 2048
        y = ((code >> 12) & 4095) - 2048
        pts = read_contour(geo, code >> 24)
        out.append(tuple(((x + u) * grid, (y + v) * grid, on) for u, v, on in pts))
    return tuple(out)


def serialize(pieces):
    out = bytearray(struct.pack("B", len(pieces)))
    for pts in pieces:
        assert pts[0][2] and 3 <= len(pts) <= 254
        out += struct.pack("B", len(pts))
        out += b"".join(struct.pack("<hhB", *q) for q in pts)
    return bytes(out)


def source(file, faces, start, end):
    """Keep oversized contours in ordinary CardGlyph format with all their regions."""
    indices = {}
    keys = []
    routes = {}
    cache = {}
    for cp in range(start, end):
        ids = []
        for face in faces:
            record = face.get(cp, faces[0].get(cp))
            if not record:
                break
            rec = record[1]
            if rec not in cache:
                d = decode(rec)
                if (
                    not d
                    or len(d) > 36
                    or sum(map(len, d)) > 512
                    or any(not c[0][2] or not 3 <= len(c) <= 254 for c in d)
                    or any(not 0 <= x <= 1010 for c in d for x, _, _ in c)
                ):
                    break
                cache[rec] = serialize(d)
            ids.append(cache[rec])
        if len(ids) == 3:
            key = cp - start
            routes[key] = tuple(indices.setdefault(g, len(indices)) for g in ids)
            keys.extend([key] * (len(indices) - len(keys)))
    with file.open("wb") as f:
        f.write(struct.pack("<II", len(indices), len(routes)))
        for key, row in routes.items():
            f.write(struct.pack("<4H", key, *row))
        for key, data in zip(keys, indices, strict=True):
            f.write(struct.pack("<H", key))
            f.write(data)
    return routes


def generate(out, noto, forms, hangul):
    import han_file
    import han_pack

    out.mkdir(parents=True, exist_ok=True)
    compiler = out / "fit"
    subprocess.run(
        [
            "c++",
            "-std=c++20",
            "-ffp-contract=off",
            "-O3",
            "-pthread",
            f"-I{noto}/include",
            f"-I{noto.parent}/FreeInkType/include",
            noto / "tools/han_components/compile.cpp",
            "-o",
            compiler,
        ],
        check=True,
    )
    result = []
    for name, faces, start, end in [
        ("serif", forms, 0x4E00, 0x9FF0),
        ("hangul", [hangul] * 3, 0xAC00, 0xD7A4),
    ]:
        raw = out / (name + ".bin")
        model = out / name
        routes = source(raw, faces, start, end)
        print(name, len(routes), "keys", flush=True)
        result_code = subprocess.run([compiler, raw, model], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if result_code.returncode:
            raise RuntimeError(f"{name} compiler failed\n{result_code.stdout}")
        (_, text), _, _, sizes = han_pack.encode(model, routes, paged=True)
        path = out / (name + ".h")
        path.write_text(text)
        print(name, sizes, flush=True)
        result.append((han_file.bank(path, paged=True), {start + k for k in routes}))
    return result
