"""Latin, extension and mark letters: banks of outlines in the format of FreeInkType."""
from common import Source, array, bounds, header, inktype, pieces, structs

STYLES = ("Regular", "Bold", "Italic", "BoldItalic")


def compile_banks(faces):
    compiled, spans = {}, []
    for name, source in faces.items():
        glyphs = [(w, 0, bounds(c), pieces(c)) for w, c in zip(source.advances, source.outlines)]
        compiled[name] = (None, None, glyphs, None)
        banks = inktype.split_banks(glyphs)
        assert len(banks) == 1, f"{name} needs more than one bank"
        spans.append((name, *banks[0]))
    return inktype.pack_banks(compiled, spans)


def pack(faces, pool):
    """faces is {C++ name: Source}. Returns the pool and, for each face, its tables and bank."""
    geometry, packed = compile_banks(faces)
    result = {}
    for name, base, length, shapes, refs in packed:
        result[name] = (structs("inktype::Shape", name + "Shapes", shapes, "u") + array("uint8_t", name + "Refs", refs) +
                        f"inline constexpr inktype::Bank {name}={{{name}Shapes,{name}Refs,{pool}+{base},{length},{len(shapes)}}};\n")
    return array("uint8_t", pool, geometry), result


def advances(name, source):
    return array("uint8_t", name, inktype.advances([(w,) for w in source.advances]))


def latin():
    fonts = {(f, s): Source(f"FreeInk{f}-{s}") for f in ("Sans", "Serif") for s in STYLES}
    for style in STYLES:
        assert fonts["Sans", style].advances == fonts["Serif", style].advances, "Sans and Serif must have the same advances"
    body = ("// Two 12-bit advances in every three bytes, 1000 units per em. Glyphs 0 to 1196 are in every face,\n"
            "// 1197 to 2509 are the extension: Arabic, Hebrew, Ethiopic and more Latin, in two weights.\n")
    body += "".join(advances("advances" + s, fonts["Sans", s]) for s in STYLES)
    for family in ("Sans", "Serif"):
        pool, faces = pack({family.lower() + s: fonts[family, s] for s in STYLES}, family.lower() + "Geometry")
        text = pool + "".join(faces.values())
        body += f"#if FREEINK_NOTO_SERIF\n{text}#endif\n" if family == "Serif" else text
    extra = {"extension" + s: Source("FreeInkExtension-" + s) for s in STYLES[:2]}
    pool, faces = pack(extra, "extensionGeometry")
    body += pool + "".join(advances(n + "Advances", s) + faces[n] for n, s in extra.items())
    return header("LatinData.h", body, ("<FreeInkType.h>", "", '"Config.h"'))


def marks():
    pool, faces = pack({"markStyle": Source("FreeInkMarks")}, "markGeometry")
    return header("MarkData.h", pool + faces["markStyle"], ("<FreeInkType.h>",))
