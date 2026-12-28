"""Write a version 4 .inkfont with the SDK's regional component bank.

A blank family gives the Han-only file. Optional ordinary CardFace data can
come from a family already compiled by inkfont.py, without changing its
glyphs, advances, kerning or layout tables. No v3 loader is needed at runtime.
"""

import argparse
import re
import struct
from itertools import pairwise
from pathlib import Path

HERE = Path(__file__).resolve().parent
DATA = HERE.parent / "include/noto/HanData.h"
SLOT = 128 * 1024
MAGIC = b"INKFONT\4"
HEADER = 144
BLOCKS = (21531 + 31) // 32


def fnv(data):
    h = 2166136261
    for v in data:
        h = ((h ^ v) * 16777619) & 0xFFFFFFFF
    return h | 1


def bank(header, *, mapped=False):
    """Serialize the generated, integer-only tables in little endian order."""
    text = header.read_text()

    def numbers(name):
        body = text.split(name + "[]={", 1)[1].split("};", 1)[0]
        return [int(x) for x in re.findall(r"\d+", body)]

    def constant(name):
        return int(re.search(r"\b" + name + r"=(\d+)", text)[1])

    shapes = bytes(numbers("shapes"))
    parts = bytes(numbers("components"))
    payload = bytes(numbers("payload"))
    directory = bytes(numbers("pages"))
    size = 40
    if len(directory) != 3 * BLOCKS or len(payload) >= 1 << 24:
        raise ValueError("Bad page directory")
    directory += (len(payload) - 4).to_bytes(3, "little")
    starts = [
        int.from_bytes(directory[i : i + 3], "little")
        for i in range(0, len(directory), 3)
    ]
    if any(b - a < 5 or b - a > 2040 for a, b in pairwise(starts)):
        raise ValueError("Page exceeds the card read buffer")
    index = bytearray(size)
    for name, kind in (
        ("spans", "I"),
        ("prefix", "H"),
        ("limits", "H"),
        ("offsets", "H"),
        ("shapeOffsets", "I" if len(shapes) >= 65536 else "H"),
    ):
        v = numbers(name)
        index += struct.pack(f"<{len(v)}{kind}", *v)
    index += bytes(numbers("symbols")) + parts + shapes + directory
    # Keep the presence mask in the index as well, so layout never needs a data read.
    for a in starts[:-1]:
        index += payload[a : a + 4]
    struct.pack_into(
        "<4s9I",
        index,
        0,
        b"HNW1" if mapped else b"HNC1",
        len(index),
        constant("grid"),
        constant("symbolCount"),
        constant("componentCount"),
        constant("shapeCount"),
        constant("directShapes"),
        len(parts),
        len(shapes),
        len(payload),
    )
    if (len(shapes) >= 65536) != mapped:
        raise ValueError("Choose the index format matching the shape offset width")
    if (
        len(index) > (8 * 1024 * 1024 if mapped else SLOT)
        or constant("maxPoints") > (512 if mapped else 256)
        or constant("maxStrokes") > 36
    ):
        raise ValueError("Unsupported dimensions for the component bank")
    return bytes(index), payload


def share_records(index, body, start, seen):
    """Keep slot IDs and widths local to a face. Share identical record bytes globally."""
    if len(index) < 64 or index[:4] != b"IKC1" or start % 8:
        raise ValueError("Invalid ordinary face")
    out = bytearray(index)
    offsets, _, lengths = struct.unpack_from("<3I", index, 12)
    (count,) = struct.unpack_from("<I", index, 56)
    if lengths + count > len(index) or offsets + 4 * ((count + 15) // 16) > len(index):
        raise ValueError("Incomplete glyph index")
    records = bytearray()
    cursor = 0
    for slot in range(count):
        if slot % 16 == 0:
            at = offsets + 4 * (slot // 16)
            if struct.unpack_from("<I", index, at)[0] != cursor:
                raise ValueError("Invalid record group")
            struct.pack_into("<I", out, at, len(records))
        size = index[lengths + slot] * 8
        if not size:
            continue
        if size < 16 or cursor + size > len(body):
            raise ValueError("Invalid record size")
        data = bytes(body[cursor : cursor + size])
        cursor += size
        pos = start + len(records)
        distance = pos - seen.setdefault(data, pos)
        if 0 < distance < 1 << 27:
            # One unit denotes a direct reference to the first full record.
            out[lengths + slot] = 1
            records += struct.pack("<4sI", b"REF1", (distance // 8 << 8) | (size // 8))
        else:
            records += data
    if cursor != len(body):
        raise ValueError("Trailing ordinary records")
    return bytes(out), bytes(records)


def from_family(data, seen):
    """Move index and layouts first, then rewrite the four style offsets."""
    if len(data) < 120 or data[:8] != b"INKFONT\3":
        raise ValueError("Expected a compiled version 3 source family")
    pos, size, key = struct.unpack_from("<3I", data, 8)
    if (
        pos < 120
        or not 0 < size <= SLOT
        or pos + size > len(data)
        or fnv(data[pos : pos + size]) != key
    ):
        raise ValueError("Invalid source index")
    result = bytearray(data[:116] + bytes(HEADER - 116) + data[120:])
    for slot in (8, 20, 32, 44, 56, 100, 104, 108, 112):
        (off,) = struct.unpack_from("<I", data, slot)
        if off:
            if off < 120 or off > len(data):
                raise ValueError("Invalid source offset")
            struct.pack_into("<I", result, slot, off + HEADER - 120)
    first = pos + HEADER - 120
    styles = [
        (i, at) for i, at in enumerate(struct.unpack_from("<4I", result, 100)) if at
    ]
    if not styles or styles[0][0] != 0 or styles[0][1] < first + size:
        raise ValueError("Invalid style directory")
    # Sharing rewrites each face index in place. Overlap would silently corrupt an earlier face.
    previous = 0
    layout_end = first + size
    for i in range(4):
        off, n = struct.unpack_from("<2I", result, 68 + 8 * i)
        record = struct.unpack_from("<I", result, 100 + 4 * i)[0]
        at, length, digest = struct.unpack_from("<3I", result, 20 + 12 * i)
        if bool(record) != bool(n) or (n and (off < previous or off + n > size or record % 8)):
            raise ValueError("Invalid style index")
        if n:
            previous = off + n
        if length:
            if not n or at < layout_end or at + length > styles[0][1] or fnv(result[at:at + length]) != digest:
                raise ValueError("Invalid layout tables")
            layout_end = at + length
    out = result[: styles[0][1]]
    for k, (i, start) in enumerate(styles):
        end = styles[k + 1][1] if k + 1 < len(styles) else len(result)
        off, n = struct.unpack_from("<2I", result, 68 + 8 * i)
        if off + n > size or end < start:
            raise ValueError("Invalid style offset")
        face = first + off
        idx, body = share_records(
            result[face : face + n], result[start:end], len(out), seen
        )
        out[face : face + n] = idx
        struct.pack_into("<I", out, 100 + 4 * i, len(out))
        out += body
    struct.pack_into("<I", out, 16, fnv(out[first : first + size]))
    return out


def assemble(tables, family=None, region=0, companions=()):
    """Write the bank and optional collection. A mapped bank requires a display host."""
    if region not in range(3):
        raise ValueError("Unrecognized Han region")
    seen = {}
    out = from_family(family, seen) if family else bytearray(HEADER)
    out[:8] = b"INKFONT\x84" if family else MAGIC
    for at, block in zip((116, 128), tables, strict=True):
        out += bytes(-len(out) % 8)
        struct.pack_into("<3I", out, at, len(out), len(block), fnv(block))
        out += block
    if companions:
        if len(companions) > 32:
            raise ValueError("Up to 32 companion faces per collection")
        region |= 256
        out += bytes(-len(out) % 8)
        at = len(out)
        out += bytes(16 + 40 * len(companions))
        for i, (kind, (index, records, layout)) in enumerate(companions):
            if (
                not index
                or kind not in range(5)
                or len(index) > (8 * 1024 * 1024 if kind == 1 else SLOT)
            ):
                raise ValueError("Bad companion or index size")
            if kind != 1:
                record_start = ((len(out) + 7) & ~7) + ((len(index) + 7) & ~7)
                index, records = share_records(index, records, record_start, seen)
            struct.pack_into("<I", out, at + 16 + 40 * i + 36, kind)
            for j, block in enumerate((index, records, layout)):
                if block:
                    out += bytes(-len(out) % 8)
                    struct.pack_into(
                        "<3I",
                        out,
                        at + 16 + 40 * i + 12 * j,
                        len(out),
                        len(block),
                        fnv(block),
                    )
                    out += block
        entries = out[at + 16 : at + 16 + 40 * len(companions)]
        struct.pack_into(
            "<4sIII", out, at, b"IKX1", len(entries), len(companions), fnv(entries)
        )
    struct.pack_into("<I", out, 140, region)
    return bytes(out)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("output", type=Path)
    cli.add_argument("--family", type=Path)
    cli.add_argument("--region", choices=["sc", "tc", "jp"], default="sc")
    cli.add_argument("--header", type=Path, default=DATA)
    args = cli.parse_args()
    tables = bank(args.header)
    data = assemble(
        tables,
        args.family.read_bytes() if args.family else None,
        ["sc", "tc", "jp"].index(args.region),
    )
    args.output.write_bytes(data)
    print(
        f"{args.output.name} {len(data)} bytes, regional index {len(tables[0])}, payload {len(tables[1])}"
    )
