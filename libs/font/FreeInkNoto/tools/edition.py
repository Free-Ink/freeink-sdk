"""Build the offline, multiscript reading edition from local, licensed sources."""

import argparse
import json
import os
import struct
import sys
import tempfile
import zlib
from pathlib import Path

NOTO = Path(__file__).resolve().parents[1]
SDK = NOTO.parents[2]
sys.path.insert(0, str(NOTO.parent / "FreeInkType/tools"))
import han_file  # noqa: E402
import inktype_font  # noqa: E402
import serif  # noqa: E402

INDIC = [
    "Devanagari",
    "Bengali",
    "Gurmukhi",
    "Gujarati",
    "Oriya",
    "Tamil",
    "Telugu",
    "Kannada",
    "Malayalam",
    "Sinhala",
]
EXTRA = [
    "FreeInkWorld",
    "FreeInkExtension-Regular",
    "FreeInkMarks",
    "Thai",
    "Lao",
    "FreeInkSans-Regular",
    "FreeInkCantonese",
]


def face(data, style=0):
    pos, n, check = struct.unpack_from("<3I", data, 8)
    if han_file.fnv(data[pos : pos + n]) != check:
        raise ValueError("Invalid source face")
    i, size = struct.unpack_from("<2I", data, 68 + style * 8)
    (start,) = struct.unpack_from("<I", data, 100 + style * 4)
    index = data[pos + i : pos + i + size]
    (lengths,) = struct.unpack_from("<I", index, 20)
    (count,) = struct.unpack_from("<I", index, 56)
    stop = start + 8 * sum(index[lengths : lengths + count])
    if stop > len(data):
        raise ValueError("Incomplete source records")
    at, n, key = struct.unpack_from("<3I", data, 20 + style * 12)
    layout = data[at : at + n]
    if n and han_file.fnv(layout) != key:
        raise ValueError("Bad source layout")
    return index, data[start:stop], layout


def codes(index):
    (offset,) = struct.unpack_from("<I", index, 8)
    (count,) = struct.unpack_from("<H", index, 60)
    return {
        cp
        for a, b, _ in struct.iter_unpack("<3I", index[offset : offset + 12 * count])
        for cp in range(a, b + 1)
    }


def bank_chars(header):
    index, payload = han_file.bank(header)
    masks = index[-4 * han_file.BLOCKS :]
    ranges = (
        (0x3001, 0x3029, 25072),
        (0x302E, 0x3030, 25113),
        (0x3033, 0x303F, 25116),
        (0x3041, 0x3096, 25129),
        (0x309B, 0x30FF, 25215),
        (0x3105, 0x312F, 25316),
        (0x3131, 0x3163, 25359),
        (0x3165, 0x318E, 25410),
        (0x31F0, 0x31FF, 25452),
        (0x4E00, 0x9FEF, 4096),
        (0xFF01, 0xFF9F, 25468),
    )
    result = set()
    for a, b, first in ranges:
        for cp in range(a, b + 1):
            key = first + cp - a - 4096
            if masks[key // 8] & (1 << (key % 8)):
                result.add(cp)
    return (index, payload), result


def edition(dest, header, catalog):
    families = json.loads((catalog / "fonts.json").read_text())["families"]
    checks = {
        item["name"]: item["crc32"] for group in families for item in group["files"]
    }

    def family(name):
        file = name + ".inkfont"
        data = (catalog / file).read_bytes()
        if data[:8] != b"INKFONT\3" or zlib.crc32(data) != checks[file]:
            raise ValueError("Source family changed: " + name)
        return data

    dest.mkdir(exist_ok=True, parents=True)
    tables, regional = bank_chars(header)
    assert len(regional) == 10891
    main = family("NotoSerifExtended")
    forms = [serif.extract(face(family(name))) for name in serif.REGIONS]
    korean = serif.extract(face(family("RIDIBatang")))
    # This one drawing exceeds the regular Serif catalog's record limit.
    substitute = serif.extract(face(family("NotoSansSC")))[0x9FE1]
    for form in forms:
        form.setdefault(0x9FE1, substitute)
    # Ship only the font files and their notices. The fit program and its intermediate tables stay local.
    with tempfile.TemporaryDirectory(prefix="inkfont-") as temp:
        (large, han), (syllables, hangul) = serif.generate(Path(temp), NOTO, forms, korean)
    assert len(hangul) == 11172 and len(han) == 20964
    coverage = codes(face(main)[0]) | han | hangul
    companions = []
    used = [
        "NotoSerifExtended",
        "NotoSerifExtendedItalic",
        "NotoSans and NotoSansExtended",
        "NotoSerifJP",
        "NotoSerifSC and NotoSerifTC",
        "NotoSansSC and NotoSansTC",
        "RIDIBatang",
    ]
    companions.append((1, (*syllables, b"")))

    def add(name, parts):
        available = codes(parts[0])
        new = available - coverage
        print(
            name,
            len(available),
            "encoded",
            len(new),
            "new",
            list(map(len, parts)),
            "bytes",
        )
        if new:
            companions.append((0, parts))
            coverage.update(new)

    for name in ("NotoSerif" + s for s in INDIC):
        add(name, face(family(name)))
        used.append(name)
    # Rare ideographs, kana and punctuation can use ordinary records. Store
    # alternate forms only for the characters that actually differ.
    shared = {}
    other = [{} for _ in forms]
    for cp in sorted(set.union(*(set(f) for f in forms)) - coverage):
        default = next(f[cp] for f in forms if cp in f)
        row = [f.get(cp, default) for f in forms]
        if len(set(row)) == 1:
            shared[cp] = default
        else:
            for extra, item in zip(other, row, strict=True):
                extra[cp] = item
    for region, rows in enumerate(other):
        companions.append((2 + region, serif.pack(rows)))
    print(len(other[0]), "regional exceptions")
    coverage.update(other[0])
    add("CJK signs", serif.pack(shared))
    additional = {cp: v for cp, v in korean.items() if cp not in coverage}
    if additional:
        add("Korean signs", serif.pack(additional))
    assert set(range(0x4E00, 0xA000)) <= coverage
    if regional - coverage:
        missing = sorted(regional - coverage)
        assert all(0x3105 <= cp <= 0x312F for cp in missing)
        idx, rec, refused = inktype_font.card_face(
            str(NOTO / "source/FreeInkHan.ttf"),
            missing,
            kerning=False,
            ligatures=False,
            hinting=False,
        )
        assert not refused, refused
        add("Bopomofo", (idx, rec, b""))
    from fontTools.ttLib import TTFont

    first = {
        "FreeInkWorld": 0x531,
        "FreeInkExtension-Regular": 0x370,
        "FreeInkMarks": 0xE01,
    }
    for name in EXTRA:
        path = str(NOTO / "source" / (name + ".ttf"))
        wanted = sorted(set(inktype_font.Font(path).cmap) - coverage)
        if not wanted:
            continue
        extra = (
            {first[name]: TTFont(path).getGlyphName(0)}
            if name in first and first[name] not in coverage
            else {}
        )
        index, records, refused = inktype_font.card_face(
            path,
            wanted,
            kerning=False,
            ligatures=False,
            hinting=False,
            extra_glyphs=extra,
        )
        if refused:
            print("not representable:", name, len(refused), list(refused.items())[:3])
        add(name, (index, records, b""))
    assert set(range(0xAC00, 0xD7A4)) <= coverage
    assert regional <= coverage
    for name, base, extra in [
        ("FreeInkHan", None, []),
        ("FreeInkSans", family("NotoSansExtended"), []),
        ("FreeInkSerif", main, companions),
    ]:
        data = han_file.assemble(large if extra else tables, base, companions=extra)
        (dest / (name + ".inkfont")).write_bytes(data)
        print(name, len(data))
    print("total", len(coverage))
    notices = [
        "FreeInk reading edition. Modified fonts under the SIL Open Font License 1.1.\nThe names below identify the source fonts."
    ]
    license_text = (catalog / "LICENSE").read_text()
    sep = "=" * 72
    for name in used:
        notices.append(
            name
            + license_text.split(sep + "\n" + name + "\n")[1].split(sep)[1].rstrip()
        )
    for p in sorted((NOTO / "licenses").glob("*.txt")):
        data = p.read_text()
        if p.stem in {"Unicode", "Andika"}:
            continue
        notices.append(p.stem + "\n" + data.split("This Font Software")[0].strip())
    notices += [
        license_text.split("Shared OFL 1.1 terms")[-1],
        (SDK / "LICENSE").read_text(),
    ]
    (dest / "Edition-LICENSE.txt").write_text("\n\n".join(notices))


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("dest", type=Path)
    cli.add_argument("--catalog", type=Path, default=os.environ.get("INK_CATALOG"),
                     help="Folder containing the version 3 source families, fonts.json and LICENSE")
    cli.add_argument("--header", type=Path, default=NOTO / "include/noto/HanData.h")
    args = cli.parse_args()
    if not args.catalog:
        cli.error("provide --catalog or set INK_CATALOG")
    edition(args.dest, args.header, args.catalog)
