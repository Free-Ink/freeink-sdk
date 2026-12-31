#!/usr/bin/env python3
"""Writes the font data in include/noto from the fonts in source.

    uv run --with fonttools --with uharfbuzz --with numpy --with scipy --with zopfli==0.4.3 tools/build_data.py [NAME...]

NAME is one or more of latin, marks, compact, rules, anchors, scripts, layout, hangul, han, text and menu. The default is all of them, which
takes about a minute. Han and menu also need a C++ compiler. ReadyData.h, IpaData.h and SymbolData.h have tools of their
own: make_ready.py, make_ipa.py and make_symbols.py.
"""
import importlib
import sys

from common import OUTPUT, flash

# Name: module, function. The modules load only when used, so that latin needs fontTools alone.
TABLES = {"latin": ("banks", "latin"), "marks": ("banks", "marks"), "compact": ("compact", "compact"),
          "rules": ("mark_rules", "mark_rules"), "anchors": ("mark_anchors", "mark_anchors"),
          "scripts": ("scripts", "script_data"), "layout": ("scripts", "layout_data"),
          "hangul": ("hangul", "hangul_data"), "han": ("han", "han_data"), "text": ("text", "text_data"),
          "menu": ("menu", "menu_data")}


def main():
    names = sys.argv[1:] or list(TABLES)
    if any(n not in TABLES for n in names):
        sys.exit(__doc__)
    if set(names) & {"latin", "marks"} and "compact" not in names:
        names.append("compact")
    for name in names:
        module, function = TABLES[name]
        file, text = getattr(importlib.import_module(module), function)()
        path = OUTPUT / file
        before = path.read_text(encoding="utf-8") if path.exists() else ""
        path.write_text(text, encoding="utf-8")
        size = flash(text)
        status = "unchanged" if text == before else f"written, {size - flash(before):+} bytes"
        print(f"{file}: {status}, {size} array bytes in header (all configurations)")


if __name__ == "__main__":
    main()
