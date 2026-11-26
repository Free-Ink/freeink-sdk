# MindReset Read Pico (RDP-G01-W)

Build with `FREEINK_DEVICE_READPICO=1` for the ESP32-S3 N16R8. The panel scans
1216 × 684 pixels, with a 684 × 1216 portrait reading surface.

The port to the shared EPDiy driver builds and passes the host tests. It has not
been validated on hardware yet.

## Display

The E0470A01 has no controller. The shared `EpdiyDriver` and the
`libs/display/epdiy` submodule (LGPL-3.0) drive it, as on the
[Metalio E-Ink4-Plus](metalio-eink4-plus-support.md#display), with the same
refresh modes and waveforms. `ReadPicoEpdBoard.cpp` in `BoardReadPico` holds what
differs:

- **16-bit source bus** at 20 MHz. This gives the 17 µs line that the shared
  waveforms run at on the Metalio. The gate stays open for the vendor's 13.4 µs.
- **1K lookup table**, read by the ESP32-S3 vector code.
- **VCOM is read-only.** Each panel has its own factory value in the PMU. A wrong
  value damages the panel permanently, so nothing measures it or writes it to the
  PMU; the board code copies it to the SY7636A at power-on.
  If the PMU cannot supply a valid value, the rails stay off and nothing is drawn.
- **SY7636A power-off takes 500 ms.** The driver's worker task does it, 30 s after
  the last frame.

16-level images are off until this panel's levels have been measured (see
`AGENTS.md`). Pictures use the two overlay greys.

Set `CONFIG_ESP32S3_DATA_CACHE_LINE_64B=y`. EPDiy halves the pixel clock with a
smaller cache line, so the board library refuses to build without it.

Fetch the submodule before building: `git submodule update --init
libs/display/epdiy`.

## Board

Call `BoardReadPico::begin()` before starting InputManager, BatteryMonitor,
the RTC or the display. The board enables the shared I²C lock and configures the
FCA9555 expander before the CST836U reset or panel rail sequence.

The CST836U provides two touch contacts and three separate key zones. The
SC7A20H is an accelerometer. The microSD slot uses 1-bit SDMMC on CLK38, CMD42
and DAT0 44. Select USB Serial/JTAG for the console because UART0 shares
GPIO43 with the touch IRQ and GPIO44 with DAT0.

Release storage and sleep the display and touch before handing off to
`BoardReadPico::pmuSoftSleep()`. The CW32L010 controls the host power rail and
owns wake. The ESP32 has no power-key GPIO to use as a deep-sleep wake source.

The board implementation comes from [CrossMux's FreeInk SDK port](https://github.com/0x1abin/freeink-sdk/pull/35).
Hardware references come from [MindReset's reference firmware](https://github.com/MindReset/read_pico_firmware/tree/6a247cc94420b85c650b32a6b2c063a360070eee).
See [NOTICE](../NOTICE) for the license terms.
