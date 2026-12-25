#!/usr/bin/env python3
"""Print the -I flags a host build needs to include BoardConfig headers.

Same directories PlatformIO adds through board_includes.py: include/ and every
boards/<vendor>/<model>/include/. Host test runners call this:

    BOARD_INC=$(python3 <sdk>/libs/hardware/BoardConfig/test/host/include_flags.py)
"""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def flags():
    dirs = [ROOT / "include", *sorted(ROOT.glob("boards/*/*/include"))]
    return [f"-I{d}" for d in dirs]


if __name__ == "__main__":
    print(" ".join(flags()))
