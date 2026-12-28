"""Chinese and Japanese: packs source/FreeInkHan.ttf with the table source/han.tsv.

The font has one glyph for each distinct drawing. The table tells which drawing each region uses.
"""
import struct
import subprocess
import tempfile
from collections import defaultdict
from pathlib import Path

import han_pack
from common import OUTPUT, ROOT, SOURCE, array, header

FIRST = 4096
FIELDS = ["item", "part", "move x", "move y", "grow x", "grow y", "fix", "stroke", "step x", "step y", "bar length", "bar width"] + \
         [f"point {i}" for i in range(19)]


def code_tables(lengths):
    """Canonical codes. A 64-entry table finishes codes of up to six bits. The rest scan lengths 7 to 14."""
    prefix, limits, offsets, symbols = [], [], [], []
    for field in FIELDS:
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
    return dict(prefix=prefix, limits=limits, offsets=offsets, symbols=symbols)


def rows():
    """(glyph number, characters, drawing for each region or None) from han.tsv."""
    for line in (SOURCE / "han.tsv").read_text().splitlines():
        if line and not line.startswith("#"):
            glyph, characters, *drawings = line.split("\t")
            yield (int(glyph), [int(c, 16) for c in characters.split("+")], [None if d == "-" else int(d) for d in drawings])


def write(packed, hints):
    """HanData.h, and where each drawing starts. A hint is how many edges the busiest row of a drawing has."""
    bits = "".join(f"{b:08b}" for b in packed["body"])
    starts = packed["drawing_at"] + [len(bits)]
    payload, at = bytearray(), []
    for a, b, hint in zip(starts, starts[1:], hints):
        at.append(len(payload))
        code = f"{(min(22, max(8, (hint + 1) // 2 * 2)) - 8) // 2:03b}" + bits[a:b]
        code += "0" * (-len(code) % 8)
        payload += int(code, 2).to_bytes(len(code) // 8, "big")
    masks = defaultdict(int)
    for glyph, _, drawings in rows():
        for region, drawing in enumerate(drawings):
            if drawing is not None:
                masks[glyph - FIRST, at[drawing]] |= 32 << region
    entries = sorted(masks.items())
    assert len(payload) < 1 << 21 and max(packed["part_at"]) < 1 << 21 and len(packed["runs"]) < 8191
    pointer = b"".join((offset | mask << 16).to_bytes(3, "little") for (_, offset), mask in entries)
    part = b"".join((a | (n - 1) << 21).to_bytes(3, "little") for a, n in zip(packed["part_at"], packed["runs"]))
    tables = code_tables({field: list(t.items()) for field, t in packed["lengths"].items()})
    body = "".join(array("uint16_t", name, values) for name, values in tables.items())
    body += (array("uint16_t", "keys", [glyph for (glyph, _), _ in entries]) + array("uint8_t", "pointer", pointer) +
             array("uint8_t", "part", part) + array("uint8_t", "library", packed["shelf"]) + array("uint8_t", "payload", payload))
    points = max(sum(han_pack.span(k) for k, _, _ in b) for b in packed["built"])
    body += (f"inline constexpr unsigned symbolCount={len(tables['symbols'])}, partCount={len(packed['runs'])}, "
             f"maxPoints={points}, maxStrokes={max(map(len, packed['built']))};\n"
             f"inline constexpr int tolerance={packed['tolerance']};\n")
    return header("HanData.h", body, space="han"), at


def expected(packed, at):
    """What the decoder must give for every drawing, for han_check.cpp."""
    data = [struct.pack("<I", len(at))]
    for offset, drawing in zip(at, packed["built"]):
        data.append(struct.pack("<IB", offset, len(drawing)))
        for kind, x, y in drawing:
            on = "11" if kind in ("bar", "gap") else kind
            data.append(struct.pack("<B", 0 if kind == "bar" else 1 if kind == "gap" else len(kind) + 1))
            data += [struct.pack("<hhB", int(u), int(v), int(o)) for u, v, o in zip(x, y, on)]
    return b"".join(data)


def check(text, packed, at):
    """Draws everything with the reader's code. Returns the edges of the busiest row of each drawing, and a report."""
    with tempfile.TemporaryDirectory() as folder:
        folder = Path(folder)
        (folder / "noto").mkdir()
        for name in ("Han.h", "Config.h"):
            (folder / "noto" / name).write_text((OUTPUT / name).read_text())
        (folder / "noto/HanData.h").write_text(text)
        (folder / "expected").write_bytes(expected(packed, at))
        subprocess.run(["c++", "-std=c++20", "-O2", f"-I{folder}", f"-I{ROOT.parent / 'FreeInkType/include'}",
                        str(Path(__file__).with_name("han_check.cpp")), "-o", str(folder / "check")], check=True)
        run = subprocess.run([folder / "check", folder / "expected", folder / "hints"], stdout=subprocess.PIPE, text=True, check=True)
        return (folder / "hints").read_bytes(), run.stdout


def han_data():
    packed = han_pack.pack()
    (_, text), at = write(packed, [22] * len(packed["built"]))
    hints, _ = check(text, packed, at)
    (name, text), at = write(packed, hints)
    _, report = check(text, packed, at)
    print("  " + report.strip().replace("\n", "\n  "))
    return name, text
