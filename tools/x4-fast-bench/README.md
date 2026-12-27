# X4 Pro UC8179 UI bench

Standalone PlatformIO app for a spare X4 Pro. Flashing the application image
replaces the reader app. Restore reader firmware to use the device for reading.
No SDK library or production firmware depends on this bench.

Build and check from this directory.

```sh
ui=../../libs/ui/FreeInkUI
c++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined -I"$ui/include" \
  test_motion.cpp "$ui/src/FreeInkUI.cpp" -o /tmp/check-motion
/tmp/check-motion
pio run -e x4pro
```

Use the app image at `.pio/build/x4pro/firmware.bin` on a compatible partition
map. Send STATUS over USB serial at 115200 with LF termination. Look for
UC8179 READY. Send RUN once per boot and capture at least 12 seconds.

FreeInkUI renders seven visible list rows, a text field and the English QWERTY
keyboard. Each boot varies the vertical offset and selected row. The app
prepares frames in PSRAM, paints the keyboard with a normal full refresh and
adds the first list over four partial scans. It then scrolls ten rows and types
`paperwhite`, highlighting each key. Input is scripted. Each update sends two
drive masks cropped to the byte-aligned bounds of active pixels, with
gate order reversed as in Uc8179Driver. The host test reconstructs every frame
from those masks and compares it with an independent full render.

The CSV reports start time relative to the burst, total cached update time
(including BUSY), BUSY time and separate upfront render time in microseconds.
Use the eleventh start time and elapsed_us to split the two ten-update bursts.
Cached throughput excludes rendering, initial setup and final cleanup. It
doesn't measure live typing latency.

The bench adapts the [Core Devices keyboard DEEP profile](https://github.com/coredevices/eink-keyboard/blob/e7a10d0531f88508e1e57f321fe0bc826fe5ceea/components/x4pro_hw/uc8279_fast.c#L85-L92)
to binary FreeInkUI targets on UC8179. It uses the UC8179 42-byte tables and
200 Hz PLL with 4 black / 5 white drive frames per scan. The keyboard
algorithm differs from the separate watchface video mode. No gray targets
are requested, so the dark-to-light-gray bounce is unnecessary.

Each pixel has estimated darkness 0 through 4. Each scan moves it one step.
Whitening from level 2 or above adds two clearing scans after reaching 0.
A new black target immediately cancels pending clears. Settled pixels hold.
Each scripted target gets one scan before the next target arrives. After
the final target the bench allows up to five more scans to settle. These
are excluded from the throughput calculation. The loop checks both BUSY edges and a three-second budget before
each update. Normal completion restores 50 Hz, displays white with a full
refresh and powers off the panel. On a BUSY fault it resets the controller
and stops. A short run and cleanup do not establish long-term panel safety.
