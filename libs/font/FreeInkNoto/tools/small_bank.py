"""Writes a header with one bank of outlines, for make_ipa.py and make_symbols.py."""
import re
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT.parent / "FreeInkType/tools"))
import inktype_font


def write(output, space, source, tool, font, characters, slots=None):
    codes = characters if slots is None else list(slots)
    with tempfile.TemporaryDirectory() as folder:
        path = Path(folder) / f"{space}.ttf"
        font.save(path)
        text, _ = inktype_font.build(space, {"face": str(path)}, codes, False, tool)
    ordered = sorted(codes) == codes and len(codes) == len(characters)
    if not ordered or len(re.findall(r"shapes\d+\[\]", text)) != 1:
        sys.exit("The letters must be one bank, in order")

    def table(name):
        return re.search(r"inline constexpr [\w:]+ " + name + r"0\[\] ?= ?\{.*?\};\n", text, re.S).group().replace(
            f"{name}0[]", f"{name}[]", 1).replace("freeink::inktype::", "inktype::")

    geometry = re.search(r"inline constexpr uint8_t geometry\[\] ?= ?\{.*?\};\n", text, re.S).group()
    bank = re.search(r"faceBanks\[\] = \{\{shapes0,refs0,geometry\+0,(\d+),(\d+)\}\}", text)
    rows, line = [], "   "
    for item in sorted(inktype_font.ranges(characters)):
        cell = f" {{0x{item[0]:X},0x{item[1]:X},{item[2]}}},"
        if len(line + cell) > 118:
            rows.append(line)
            line = "   "
        line += cell
    rows.append(line)
    output.write_text(
        f"#pragma once\n// Written by tools/{tool} from {source}. Do not edit.\n"
        "// Font data: SIL Open Font License 1.1, see licenses.\n// clang-format off\n#include <FreeInkType.h>\n\n"
        f"namespace freeink {{\nnamespace noto {{\nnamespace {space} {{\n"
        f"// Codepoints first..last are glyphs {space}::first + index, ...\n"
        "inline constexpr inktype::Range ranges[]={\n" + "\n".join(rows) + "\n};\n"
        + geometry + table("shapes") + table("refs") + table("advances")
        + f"inline constexpr inktype::Bank bank={{shapes,refs,geometry,{bank[1]},{bank[2]}}};\n"
        f"}}  // namespace {space}\n}}  // namespace noto\n}}  // namespace freeink\n", encoding="utf-8")
    print(f"{output.name}: {len(characters)} letters")
