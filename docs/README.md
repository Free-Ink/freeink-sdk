# FreeInk SDK documentation

Start with the [SDK overview and PlatformIO setup](../README.md#using-freeink-from-platformio).
Device build flags and dependencies are in [platformio.sample.ini](../platformio.sample.ini).

## Integration guides

| Guide | Covers |
|---|---|
| [ESP-IDF](esp-idf.md) | Building the display and FreeInkUI as an ESP-IDF component, without arduino-esp32 |
| [FreeInkUI](freeink-ui.md) | UI runtime, components, themes, input adapters, and adoption |
| [FreeInkBook](freeink-book.md) | EPUB parsing, layout, fonts, rendering, and caches |
| [Compact outline fonts](../libs/font/FreeInkType/README.md) | Compiling a TTF or OTF into firmware and drawing it at any size |
| [Noto outline fonts](../libs/font/FreeInkNoto/README.md) | Built-in Noto Sans and Serif and optional `.inkfont` outline files |
| [FreeInkType reader model](https://github.com/Free-Ink/FreeInkType/blob/main/docs/reader.md) | Embed a pretrained C11 model and optionally train `.inkpack` families |
| [FreeInkType watch model](https://github.com/Free-Ink/FreeInkType/blob/main/docs/watch.md) | Compress fixed-size system fonts and optional menu translations into board-specific resources |
| [Grayscale capabilities](grayscale-capabilities.md) | Overlay and absolute encodings, uploads, and recovery |
| [Measuring gray levels](measuring-gray-levels.md) | Gray chart and photo measurement of a panel's four image gray levels |
| [Deferred refresh migration](deferred-refresh-migration.md) | Split refresh interface and consumer migration |
| [MCU portability](consumer-mcu-portability.md) | Runtime profiles, GPIO wakeup, and C3/S3 differences |
| [BLE keyboard host](ble-keyboard-host.md) | Enabling and using BLE HID input |
| [Haptic feedback](haptics.md) | Consumer-triggered vibration, PWM intensity and asynchronous patterns |
| [Adding touch](adding-a-touch-controller.md) | Every place to register a new touch device or controller |
| [Testing](testing.md) | Local host regression suites and validation limits |

## Board support

These notes distinguish implemented support, firmware-derived findings, and
hardware validation. See the [supported-device table](../README.md#supported-devices)
for the full device list.

- [Xteink X3 UC8279 variant](xteink-x3-uc8279-support.md)
- [Xteink X4 Pro](xteink-x4pro-support.md)
- [Xteink X4 Classic](xteink-x4c-support.md)
- [EEGO A4](eego-a4-support.md)
- [LilyGo T5 S3](lilygo-t5s3-support.md)
- [M5Stack PaperS3](m5stack-papers3-support.md)
- [Metalio E-Ink 4](metalio-eink4-support.md)
- [Metalio E-Ink4-Plus](metalio-eink4-plus-support.md)
- [OnePage ESP32-C61](onepage-c61-support.md)
- [Waveshare ESP32-S3-ePaper-3.97](waveshare-epaper-397-support.md)

## Driver provenance

- [Display driver reference coverage](display-driver-references.md): source hierarchy and change policy.
- [X4 Pro Licorice firmware audit](xteink-x4pro-licorice-analysis.md): findings tied to specific OEM firmware images.
- [Attribution](../NOTICE) and [license](../LICENSE).
