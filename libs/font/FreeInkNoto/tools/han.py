"""Resolve the regional source map and check the generated Han data with the SDK renderer."""

import subprocess
import tempfile
from pathlib import Path

from common import OUTPUT, ROOT, SOURCE

FIRST = 4096
# Fit each source independently so adding a group cannot change older drawings.
SOURCES = (("FreeInkHan", "han.tsv"), ("FreeInkHanSupplement", "han-supplement.tsv"))


def rows(table):
    """(glyph number, characters, drawing for each region or None) from one source map."""
    for line in (SOURCE / table).read_text().splitlines():
        if line and not line.startswith("#"):
            glyph, characters, *drawings = line.split("\t")
            yield (
                int(glyph),
                [int(c, 16) for c in characters.split("+")],
                [None if d == "-" else int(d) for d in drawings],
            )


def check_data(text, expected_bytes):
    """Check regional lookup, points and rendering with the reader's decoder."""
    with tempfile.TemporaryDirectory() as folder:
        folder = Path(folder)
        (folder / "noto").mkdir()
        for name in ("Han.h", "HanCodec.h", "HanRaster.h", "Config.h"):
            (folder / "noto" / name).write_text((OUTPUT / name).read_text())
        (folder / "noto/HanData.h").write_text(text)
        (folder / "expected").write_bytes(expected_bytes)
        subprocess.run(
            [
                "c++",
                "-std=c++20",
                "-O2",
                f"-I{folder}",
                f"-I{ROOT.parent / 'FreeInkType/include'}",
                str(Path(__file__).with_name("han_check.cpp")),
                "-o",
                str(folder / "check"),
            ],
            check=True,
        )
        run = subprocess.run(
            [folder / "check", folder / "expected"],
            stdout=subprocess.PIPE,
            text=True,
            check=True,
        )
        return run.stdout


def han_data():
    from han_pack import compile_models, encode

    with tempfile.TemporaryDirectory() as temp:
        models, routes = compile_models(Path(temp))
        (name, text), expected_bytes, _, sizes = encode(models[0], routes, models[1:])
        report = check_data(text, expected_bytes)
        print("  " + report.strip().replace("\n", "\n  "))
        print("  " + ", ".join(f"{k} {v}" for k, v in sizes.items()))
        return name, text
