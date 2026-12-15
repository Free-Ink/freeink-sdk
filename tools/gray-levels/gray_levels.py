#!/usr/bin/env python3
"""Measure how light a panel's four image gray levels look.

chart    Write a four-band gray chart (black, dark gray, light gray, white) as a
         BMP the size of the screen. Its palette is exactly 0/85/170/255, so
         firmware shows each band at one panel level, without dithering.
measure  Read a photo of the chart, cropped to the screen, and print where dark
         and light gray sit between black (0) and white (1), plus the values
         for PanelDriver::imageGrayLevels().
selftest Check measure() against synthetic photos with known levels.

See docs/measuring-gray-levels.md.
"""
import argparse
import struct
import sys

PALETTE = (0, 85, 170, 255)  # band order on the chart, left to right


def write_chart(path, width, height):
    # 8-bit indexed BMP, bottom-up rows, four palette entries.
    row_size = (width + 3) & ~3
    band_of = [min(3, x * 4 // width) for x in range(width)]
    row = bytes(band_of) + bytes(row_size - width)
    palette = b"".join(bytes((v, v, v, 0)) for v in PALETTE)
    pixels_offset = 14 + 40 + len(palette)
    size = pixels_offset + row_size * height
    header = struct.pack("<2sIHHI", b"BM", size, 0, 0, pixels_offset)
    info = struct.pack("<IiiHHIIiiII", 40, width, height, 1, 8, 0, row_size * height, 2835, 2835, 4, 4)
    with open(path, "wb") as f:
        f.write(header + info + palette + row * height)


def measure(image, strips=12):
    """Return (dark, light) positions from black (0) to white (1), or None.

    `image` is a Pillow image cropped to the screen. The four bands run across
    the longer or the shorter side depending on how the device was held, so the
    band axis is the one along which brightness changes most.
    """
    gray = image.convert("L")
    w, h = gray.size
    px = gray.load()

    def mean(x0, y0, x1, y1):
        total = count = 0
        for y in range(y0, y1, max(1, (y1 - y0) // 40)):
            for x in range(x0, x1, max(1, (x1 - x0) // 40)):
                total += px[x, y]
                count += 1
        return total / count

    def spread(along_x):
        # Brightness range of 16 slices taken along one axis.
        means = [mean(i * w // 16, 0, (i + 1) * w // 16, h) if along_x else mean(0, i * h // 16, w, (i + 1) * h // 16)
                 for i in range(16)]
        return max(means) - min(means)

    bands_along_x = spread(True) >= spread(False)

    results = []
    for s in range(strips):
        values = []
        for b in range(4):
            # Middle 40% of each band, one strip across the other axis.
            lo, hi = (b + 0.3) / 4, (b + 0.7) / 4
            s0, s1 = (s + 0.2) / strips, (s + 0.8) / strips
            if bands_along_x:
                values.append(mean(int(lo * w), int(s0 * h), int(hi * w), int(s1 * h)))
            else:
                values.append(mean(int(s0 * w), int(lo * h), int(s1 * w), int(hi * h)))
        black, dark, light, white = sorted(values)
        # Skip strips where the camera clipped black or glare flattened the range.
        if black < 8 or white - black < 40:
            continue
        results.append(((dark - black) / (white - black), (light - black) / (white - black)))
    if not results:
        return None
    results.sort(key=lambda r: r[0])
    dark = results[len(results) // 2][0]
    results.sort(key=lambda r: r[1])
    light = results[len(results) // 2][1]
    return dark, light


def selftest():
    from PIL import Image

    for dark, light, flip, glare in ((0.34, 0.66, False, 0), (0.24, 0.70, True, 0), (0.17, 0.49, False, 40)):
        black_px, white_px = 20, 200
        levels = [black_px, black_px + dark * (white_px - black_px), black_px + light * (white_px - black_px), white_px]
        if flip:
            levels.reverse()
        img = Image.new("L", (400, 600))
        for x in range(400):
            for y in range(600):
                # Additive glare across the lower half, as a lamp reflection would add.
                extra = glare if y > 300 else 0
                img.putpixel((x, y), int(min(255, levels[x * 4 // 400] + extra)))
        got = measure(img)
        assert got and abs(got[0] - dark) < 0.03 and abs(got[1] - light) < 0.03, (dark, light, got)
    print("selftest passed")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="cmd", required=True)
    c = sub.add_parser("chart", help="write the chart BMP")
    c.add_argument("width", type=int)
    c.add_argument("height", type=int)
    c.add_argument("out", nargs="?", default="gray-chart.bmp")
    m = sub.add_parser("measure", help="measure a photo of the chart")
    m.add_argument("photo", nargs="+", help="photo(s) cropped to the screen")
    sub.add_parser("selftest")
    args = parser.parse_args()

    if args.cmd == "chart":
        write_chart(args.out, args.width, args.height)
        print(f"wrote {args.out} ({args.width}x{args.height})")
        return 0
    if args.cmd == "selftest":
        selftest()
        return 0

    from PIL import Image

    darks, lights = [], []
    for path in args.photo:
        got = measure(Image.open(path))
        if not got:
            print(f"{path}: no usable strip (black clipped or too much glare); retake the photo", file=sys.stderr)
            continue
        print(f"{path}: dark {got[0]:.2f}  light {got[1]:.2f}")
        darks.append(got[0])
        lights.append(got[1])
    if not darks:
        return 1
    dark = sorted(darks)[len(darks) // 2]
    light = sorted(lights)[len(lights) // 2]
    d, l = round(255 * dark), round(255 * light)
    print(f"\nlevels 0 / {d} / {l} / 255   (dark {dark:.2f}, light {light:.2f})")
    print("PanelDriver override:\n"
          "  void imageGrayLevels(uint8_t levels[4]) const override {\n"
          f"    levels[0] = 0;\n    levels[1] = {d};\n    levels[2] = {l};\n    levels[3] = 255;\n  }}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
