# Measuring a panel's gray levels

A panel's four-gray image waveform does not produce evenly spaced grays. On some
panels dark gray sits almost on black, on others light gray is nearly white.
`PanelDriver::imageGrayLevels()` reports how light each of the four levels
(black, dark gray, light gray, white) actually looks, from 0 (black) to 255
(white). Image dithering uses these values: each threshold sits halfway between
two neighbouring levels, and the dithering error is measured against the real
level. A driver that does not override `imageGrayLevels()` reports even spacing
(0, 85, 170, 255).

The levels are measured with a camera and a gray chart. You need the device, a
phone or camera, a computer with Python 3 and [Pillow](https://pypi.org/project/pillow/)
(`pip install pillow`), and about ten minutes.

## Measured panels

| Device and panel | Levels |
|---|---|
| EEGO A4 (UC8279C) | 0 / 87 / 168 / 255 |
| Xteink X4 Pro, X4 Classic (UC8179) | 0 / 60 / 179 / 255 |
| Xteink X4 Classic and X4 Pro (UC8279 0x68, measured on Classic) | 0 / 111 / 201 / 255 |
| Xteink X4 Classic and X4 Pro (other UC8279 panels) | 0 / 43 / 125 / 255 |
| Xteink X4 Pro (SSD1677) | 0 / 89 / 204 / 255 |
| Onyx Picco (SE0400NQW47) | 0 / 92 / 199 / 255 |

Other panels use even spacing until measured.

## 1. Make the chart

Create the chart at the screen's resolution, in the orientation the firmware
shows full-screen images (portrait for a portrait device):

```sh
python3 tools/gray-levels/gray_levels.py chart 480 800 gray-chart.bmp
```

The chart has four vertical bands: black, dark gray, light gray and white. Its
palette is exactly 0, 85, 170 and 255, so firmware that shows an exactly
screen-sized image through its four-gray path draws each band at one panel
level, without scaling or dithering.

## 2. Show it on the device

Display the chart full-screen through the firmware's four-gray image path, the
same path that draws sleep images and cover art. Many firmwares can show a BMP
from the SD card as a custom full-screen sleep image; that is a good way to do
it. The image must be exactly the screen size, or it will be scaled and
dithered and the bands will no longer be flat.

Check that you see four flat bands. If any band is speckled, the image was
dithered: check its size.

## 3. Photograph it

How the photo is taken matters more than anything else:

- Use soft, even light: daylight from a window or a ceiling light, not a desk
  lamp shining at the screen.
- Hold the camera square to the screen, but slightly off to one side, so the
  screen does not reflect the camera or your phone. A dark reflection makes the
  part of the screen it covers look blacker than the rest.
- Fill most of the frame with the screen. Do not zoom digitally.
- Do not let black clip: if the black band looks pure black in the photo, lower
  the exposure (on most phones, tap the white band, then drag the exposure
  slider down a little).
- Take two or three photos, then redisplay the chart and take one more.

## 4. Crop and measure

Crop each photo to the screen's display area, so only the four bands remain. A
little bezel at the edges does no harm. Any image editor or the phone's own crop
tool works. Then run:

```sh
python3 tools/gray-levels/gray_levels.py measure photo1.jpg photo2.jpg photo3.jpg
```

For each photo the script prints where dark and light gray sit between black (0)
and white (1), then the median across photos as four levels and an
`imageGrayLevels()` override to paste. It skips parts of a photo where the
camera clipped black or glare washed out the contrast, and reports a photo with
no usable part. Photos of the same chart should agree within about 0.03. If
they do not, retake them with softer light.

The bands may run in either direction in the photo; the script finds the band
axis and sorts the bands by brightness.

## 5. Use the values

Add the override to the panel's driver, with a comment saying which device and
panel it was measured on:

```cpp
// Measured on <device> (<panel>) with the gray chart: dark and light gray at
// 0.24 and 0.70 of the way from black to white.
void imageGrayLevels(uint8_t levels[4]) const override {
  levels[0] = 0;
  levels[1] = 60;
  levels[2] = 179;
  levels[3] = 255;
}
```

If a driver serves several panels (different boards, or different glass with
the same controller), report the measured levels only for the panel that was
measured and let the others keep even spacing. Measure again whenever the
driver's four-gray image waveform changes.

`gray_levels.py selftest` checks the measurement against synthetic photos.
