"""Hangul: packs source/hangul.json, which fit_hangul.py makes from Noto Sans KR."""
import json

from common import SOURCE, array, header, structs

data = json.loads((SOURCE / "hangul.json").read_text())
shapes = data["shapes"]
letters = [(0, i) for i in range(19)] + [(1, i) for i in range(21)] + [(2, i) for i in range(1, 28)]


def drawings():
    """Contours of each drawing as (x, y, on), and the first drawing of each letter."""
    result, first = [], {}
    for shape in shapes:
        first.setdefault((shape["slot"], shape["letter"]), len(result))
        for coefs in shape["coefs"]:
            row = [m + ((sum(c * s * b[i] for c, s, b in zip(coefs, shape["scale"], shape["basis"])) + 32768) >> 16)
                   for i, m in enumerate(shape["mean"])]
            contours, at = [], 0
            for on in shape["contours"]:
                if on:
                    contours.append([(row[at+2*i], row[at+2*i+1], int(b)) for i, b in enumerate(on)])
                    at += 2 * len(on)
                else:
                    l, t, r, b = row[at:at+4]
                    contours.append([(l, t, 1), (r, t, 1), (r, b, 1), (l, b, 1)])
                    at += 4
            assert at == len(row)
            result.append(contours)
    return result, first


outlines, base = drawings()


class Bits:
    def __init__(self):
        self.fields, self.size = [], 0

    def add(self, value, width):
        assert 0 <= value < 1 << width
        self.fields.append((value, self.size))
        self.size += width

    def bytes(self):
        result = bytearray((self.size + 7) // 8 + 3)
        for value, at in self.fields:
            value <<= at % 8
            for i in range(at // 8, at // 8 + 3):
                result[i] |= value >> 8 * (i - at // 8) & 255
        return result


def hangul_data():
    numbers, middles, points, families, index, picks = Bits(), Bits(), Bits(), [], [], Bits()
    for slot, letter in letters:
        group = [s for s in shapes if (s["slot"], s["letter"]) == (slot, letter)]
        count = sum(len(s["coefs"]) for s in group)
        width = max(1, (count - 1).bit_length())
        index.append((len(families), width, picks.size))
        ranks = [r for r in range(11172) if (r // 588, r // 28 % 21, r % 28)[slot] == letter]
        for r in ranks:
            picks.add(data["choice"][slot][r], width)
        for s in group:
            families.append((numbers.size, middles.size // 10, points.size, len(s["coefs"]), len(s["scale"]), len(s["contours"]), len(s["mean"])))
            for m in s["mean"]:
                middles.add(m + 100, 10)
            for on in s["contours"]:
                points.add(len(on), 5)
                for b in on:
                    points.add(int(b), 1)
            for scale, bits in zip(s["scale"], s["bits"]):
                numbers.add(scale, 16)
                numbers.add(bits, 4)
            for row, bits in zip(s["basis"], s["bits"]):
                for v in row:
                    numbers.add(v + (1 << bits - 1), bits)
            for row in s["coefs"]:
                for v, bits in zip(row, s["bits"]):
                    numbers.add(v + (1 << bits - 1), bits)
    index.append((len(families), 0, picks.size))
    used = [[len(shape) for shape in outlines[i]] for i in range(len(outlines))]
    most = [max(sum(used[i]) for i in range(*span)) for span in spans()]
    contours = [max(len(used[i]) for i in range(*span)) for span in spans()]
    # Points take up to four bytes, and a contour starts with a count.
    room = 4 * sum(most) + sum(contours)
    for drawn in outlines:
        for c in drawn:
            assert all(-128 <= y < 896 and 0 <= x < 1024 for x, y, _ in c)
    for shape, drawn in zip([s for s in shapes for _ in s["coefs"]], outlines):
        for on, c in zip(shape["contours"], drawn):
            (l, t, _), (r, b, _) = c[0], c[2]
            assert on and c[0][2] or not on and 0 < min(r - l, t - b)
    assert all(f[3] < 256 and f[4] <= 32 and f[6] < 256 for f in families) and points.size < 1 << 16
    number, middle, point, pick = numbers.bytes(), middles.bytes(), points.bytes(), picks.bytes()
    body = ("struct Family { uint32_t numbers; uint16_t middle, points; uint8_t drawings, rank, contours, values; };\n"
            "struct Letter { uint32_t choices; uint16_t family; uint8_t bits; };\n" +
            array("uint8_t", "numbers", number) + array("uint8_t", "middles", middle) + array("uint8_t", "points", point) +
            array("uint8_t", "picks", pick) + structs("Family", "families", families) +
            structs("Letter", "letters", [(c, f, b) for f, b, c in index]) +
            f"inline constexpr unsigned maxValues={max(f[6] for f in families)}, maxContours={sum(contours)}, room={room};\n")
    return header("HangulData.h", body, space="hangul")


def spans():
    """Drawing ranges of the initials, vowels and finals."""
    starts = [min(v for k, v in base.items() if k[0] == s) for s in range(3)] + [len(outlines)]
    return list(zip(starts, starts[1:]))
