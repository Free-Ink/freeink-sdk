#!/usr/bin/env python3
"""Writes include/noto/ReadyData.h: the commonest letters, drawn by the engine itself.

Run it after changing how letters are drawn. test/host/run.sh checks that the result is current.
Needs a C++ compiler and nothing else.
"""
import collections
import pathlib
import re
import subprocess
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
OUTPUT = ROOT / "include/noto/ReadyData.h"
# number, serif, style, pixels per em, menu, first glyph, count
SETS = [(3, 0, 0, 25, 0, 3, 95), (7, 0, 0, 29, 0, 68, 26), (11, 0, 0, 33, 0, 68, 26), (15, 0, 0, 38, 0, 68, 26),
        (16, 0, 1, 21, 1, 3, 95), (17, 0, 0, 21, 1, 3, 95), (18, 0, 1, 25, 1, 3, 95), (19, 0, 0, 25, 1, 3, 95),
        (20, 0, 0, 17, 1, 3, 95), (103, 1, 0, 25, 0, 3, 95), (107, 1, 0, 29, 0, 68, 26), (111, 1, 0, 33, 0, 68, 26),
        (115, 1, 0, 38, 0, 68, 26)]
PLAIN = (7, 107)  # 14 pt, stored as they are

DRAW = r"""
#include <FreeInkNoto.h>
#include <cstdio>
namespace noto = freeink::noto;
int main() {
  static freeink::inktype::BandWorkspace<12> work;
  static uint8_t pixels[4096];
  unsigned serif, style, size, menu, glyph, crop;
  while (std::scanf("%u %u %u %u %u %u", &serif, &style, &size, &menu, &glyph, &crop) == 6) {
    const auto font = noto::font(serif, noto::Style(style), size, nullptr, noto::Use(menu));
    noto::Glyph box{};
    noto::metrics(font, glyph, box);
    if (box.bytes && noto::draw(font, glyph, box, noto::HanRegion::Simplified, work, pixels, sizeof pixels) != box.bytes) return 1;
    std::printf("%d %d %d %d ", box.width, box.height, box.left, box.top);
    for (int i = 0; i < box.width * box.height; ++i) std::putchar('0' + (pixels[i / 4] >> (6 - 2 * (i & 3)) & 3));
    std::puts("");
  }
}
"""


def draw(jobs):
    with tempfile.TemporaryDirectory() as folder:
        folder = pathlib.Path(folder)
        (folder / "draw.cpp").write_text(DRAW)
        subprocess.run(["c++", "-std=c++20", "-O1", "-w", f"-I{ROOT / 'include'}", f"-I{ROOT.parent / 'FreeInkType/include'}",
                        str(folder / "draw.cpp"), "-o", str(folder / "draw")], check=True)
        text = "".join("%d %d %d %d %d %d\n" % job for job in jobs)
        lines = subprocess.run([folder / "draw"], input=text, text=True, capture_output=True, check=True).stdout.splitlines()
    result = []
    for job, line in zip(jobs, lines, strict=True):
        width, height, left, top, pixels = line.split(" ")
        width, height, left, top = int(width), int(height), int(left), int(top)
        rows = [pixels[i * width:(i + 1) * width] for i in range(height)]
        if job[-1]:  # Leave out blank borders
            while rows and not rows[0].strip("0"):
                rows.pop(0)
                top -= 1
            while rows and not rows[-1].strip("0"):
                rows.pop()
            while rows and all(r[0] == "0" for r in rows):
                rows = [r[1:] for r in rows]
                left += 1
            while rows and all(r[-1] == "0" for r in rows):
                rows = [r[:-1] for r in rows]
        width = len(rows[0]) if rows else 0
        flat = "".join(rows)
        flat += "0" * (-len(flat) % 4)
        data = bytes(int(flat[i:i + 4], 4) for i in range(0, len(flat), 4))
        result.append(((width, len(rows), left if width else 0, top if width else 0), data))
    return result


def parse(data, words):
    """Cheapest token list for one glyph: words, copies and literals."""
    n = len(data)
    cost, step = [0] * (n + 1), [None] * n
    for i in range(n - 1, -1, -1):
        best = (cost[i + 1] + 2, ("literal", 1))
        for size in range(1, 5):
            if i + size <= n and data[i:i + size] in words:
                best = min(best, (cost[i + size] + 1, ("word", size)))
        for distance in range(1, min(i, 16) + 1):
            size = 0
            while size < 18 and i + size < n and data[i + size] == data[i + size - distance]:
                size += 1
            for used in range(3, size + 1):
                best = min(best, (cost[i + used] + 2, ("copy", used, distance)))
        cost[i], step[i] = best
    tokens, i = [], 0
    while i < n:
        tokens.append((i, step[i]))
        i += step[i][1]
    return tokens


def dictionary(glyphs):
    counts = collections.Counter(g[i:i + size] for g in glyphs for size in range(1, 5) for i in range(len(g) - size + 1))
    singles = {w for w in counts if len(w) == 1}
    words, best = set(sorted(counts, key=lambda w: (-counts[w] * len(w), w))[:254]), None
    for _ in range(12):
        used, literal, total = collections.Counter(), collections.Counter(), 0
        for g in glyphs:
            for i, token in parse(g, words):
                total += 1 if token[0] == "word" else 2
                if token[0] != "copy":
                    (used if token[0] == "word" else literal)[g[i:i + token[1]]] += 1
        if best is None or total < best[0]:
            best = (total, words)
        score = {w: used[w] * max(1, len(w) - 0.5) for w in words}
        for w in singles - words:
            score[w] = literal[w]
        for w, c in counts.items():
            if len(w) > 1 and w not in words:
                score[w] = c * (len(w) - 1) / 6
        words = set(sorted(score, key=lambda w: (-score[w], w))[:254])
    return sorted(best[1], key=lambda w: (len(w), w))


def encode(data, index):
    out = bytearray()
    for i, token in parse(data, index):
        if token[0] == "word":
            out.append(index[data[i:i + token[1]]])
        elif token[0] == "copy":
            out += bytes((254, (token[1] - 3) << 4 | (token[2] - 1)))
        else:
            out += bytes((255, data[i]))
    return bytes(out)


def array(kind, name, values):
    lines, line = [], ""
    for v in values:
        if len(line) + len(v) > 118:
            lines.append(line)
            line = ""
        line += v + ","
    return f"inline constexpr {kind} {name}[]={{" + "\n".join(lines + [line[:-1]]) + "};\n"


def main():
    old = OUTPUT.read_text()
    ids = [int(v) for v in re.search(r"frequentIds\[\]=\{(.*?)\};", old, re.S)[1].split(",")]
    jobs = [(serif, style, size, menu, first + i, 1) for _, serif, style, size, menu, first, count in SETS for i in range(count)]
    # These keep the measured box, which metrics() returns for them.
    jobs += [(serif, 0, 29, 0, glyph, 0) for serif in (0, 1) for glyph in ids]
    drawn = draw(jobs)
    packed, at = [], 0
    for number, *_, count in SETS:
        if number not in PLAIN:
            packed += [d for _, d in drawn[at:at + count]]
        at += count
    frequent = [d for _, d in drawn[at:]]
    words = dictionary([g for g in packed + frequent if g])
    index = {w: i for i, w in enumerate(words)}
    ends = [sum(len(w) <= size for w in words) for size in (1, 2, 3)]

    body = array("uint32_t", "hotWords", [f"{int.from_bytes(w, 'little')}u" for w in words])
    body += "".join(f"inline constexpr unsigned hotEnd{i + 1}={end};\n" for i, end in enumerate(ends))
    at = 0
    for number, *_, first, count in SETS:
        entries, stream = [], bytearray()
        for box, data in drawn[at:at + count]:
            entries.append("{%d,%d,%d,%d,%d}" % (*box, len(stream)))
            stream += data if number in PLAIN else encode(data, index)
        at += count
        name = f"other{number - 100}" if number > 100 else f"set{number}"
        body += array("Entry", f"metrics{number}", entries) + array("uint8_t", f"pixels{number}", [str(b) for b in stream])
        body += f"inline constexpr Set {name}={{metrics{number},pixels{number},{first}}};\n"
    offsets, stream = [], bytearray()
    for data in frequent:
        offsets.append(str(len(stream)))
        stream += encode(data, index)
    body += array("uint16_t", "frequentIds", [str(i) for i in ids]) + array("uint16_t", "frequentOffsets", offsets)
    body += array("uint8_t", "frequentData", [str(b) for b in stream])

    start, tail = old.index("inline constexpr uint32_t hotWords"), old.rindex("}  // namespace ready")
    OUTPUT.write_text(old[:start] + body + old[tail:])


if __name__ == "__main__":
    main()
