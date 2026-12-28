# Testing FreeInk SDK

Run these commands from the repository root. Host tests use production code
with desktop adapters or hardware stubs; they do not require a device or PlatformIO.
You need a C/C++ compiler with C++17 support, Python 3, and a POSIX shell.

## Running the suites

```sh
python3 tools/test/run.py                             # every suite, in parallel
python3 tools/test/run.py --changed-since origin/main # the suites your change can affect
python3 tools/test/run.py FreeInkDisplay font         # by suite id, library or area
python3 tools/test/run.py --list                      # the suites, their needs, the libraries they build
```

`tools/test/run.py` (Python 3.11 or newer) runs the runners that `tools/test/suites.toml` lists, several at
once, each in its own `TMPDIR`. A suite ends in one of four states:

- **PASS**
- **FAIL**: the runner exited non-zero.
- **ERROR**: it timed out, or exited 0 without the success line the manifest gives it, so it tested nothing.
- **SKIP**: a program, Python module or environment variable in its `needs` is missing. It was not started.

Logs go to `.cache/host-tests/logs/`. Where ccache is installed, every runner's compiler goes through it.

`--changed-since REF` picks a suite when the change, committed since `REF` or in the working tree, touches
its library, a library its runner names (see `--list`), or a file its `watches` patterns match. A change to
`tools/test/` picks every suite.

CI (`.github/workflows/host-tests.yml`) runs every suite on Ubuntu, on every pull request and push to `main`,
with `--require-all`: a skip fails the run unless `ci_allowed_skips` lists it. A run over 5 minutes, or a
suite over one, gives a warning (the limits are in `suites.toml`).

A new runner (`libs/<area>/<Library>/test/host/run*.sh` or `run*.py`) needs an entry in `suites.toml` with
a line it prints on success. `run.py --check`, the first CI step, fails without one.

## Public headers: the build matrix

```sh
python3 tools/test/build_matrix.py                                  # every check, with c++
python3 tools/test/build_matrix.py device cap                       # some kinds
python3 tools/test/build_matrix.py --cxx clang++ --stdlib libc++    # as CI's second pass
python3 tools/test/build_matrix.py --list                           # the compiles, without running them
```

`tools/test/build_matrix.py` compiles the public headers (`libs/*/*/include/**` and BoardConfig's
`boards/*/*/include/**`) with `-fsyntax-only -Wall -Wextra -Werror` in the configurations a consumer can
pick:

- **alone**: each header as the only include of a file, for the X4. A header that uses a class from a header
  it does not include fails here.
- **device**: all headers together, once per `FREEINK_DEVICE_*` flag the board headers define.
- **env**: the configuration-dependent headers with the `-D` flags of each env in `platformio.sample.ini`.
- **cap**: the configuration-dependent headers for the X4 and the X4 Pro, with each `FREEINK_CAP_*` forced
  away from that device's default.

The framework comes from declaration stubs in `tools/test/stubs/`, with the signatures of arduino-esp32 3.3,
ESP-IDF 5.5 and SdFat 2.3. A header that starts using a framework call the stubs do not declare fails until
you add the declaration, copied from the framework's own header. Three lists in the script name the headers
it treats differently, each with its reason: `EXCLUDED`, `DEVICE_ONLY` and `ALONE_ONLY`.

It cannot see link errors, and it does not compile the driver sources under `src/`.

It runs as the `tools:build-matrix` suite. CI runs it again with clang and libc++.

## Serial transport

```sh
python3 libs/hardware/BoardConfig/test/host/run_serial.py
```

Checks that native USB Serial/JTAG output is serviced without a blocking flush,
and that UART, TinyUSB, Sticky's UART bridge, and simulator builds remain no-ops.
Device tests must also verify timely acknowledgements and intact transfer data.

## Paper Mono bring-up

```sh
python3 libs/hardware/BoardConfig/test/host/run_papermono_boot.py
```

Runs `PaperMonoBoard.h` against a model PMIC and IO expander. An expander that
misses its first probes after a PMIC restart must still come up within the boot
wait, whichever manager starts first. A failed setup must stay cached, so no rail
in use is switched off later, and the power button must keep working. A failed
expander read or mode write must not leave the touch controller in reset.

## UI, books, credentials, and input

```sh
sh libs/ui/FreeInkUI/test/host/run.sh  # runs twice: without and with FREEINK_UI_GRAY16
sh libs/book/FreeInkBook/test/host/run.sh
sh libs/book/ContentProtection/test/host/run.sh
sh libs/hardware/InputManager/test/host/run.sh
sh libs/hardware/InputManager/test/host/run_metalio.sh
sh libs/hardware/InputManager/test/host/run_metalioplus_touch.sh
sh libs/hardware/InputManager/test/host/run_buffered_touch.sh
sh libs/hardware/InputManager/test/host/run_papermono.sh
sh libs/hardware/InputManager/test/host/run_chsc6x_touch.sh
sh libs/hardware/HapticManager/test/host/run.sh
```

The Paper Mono input suite disables touch and models PMIC click reports. It checks
that delayed polling does not lengthen clicks and that two-button Power chords
retain their hold duration, including clicks that overlap a chord.

The book suite also needs `zip`. It uses `sips` or ImageMagick's `convert` for
JPEG fixtures and optionally Pillow for progressive JPEG fixtures; the related
checks skip when those converters are unavailable. It builds layout tests for
the default, SMALL, and LARGE memory profiles. Build outputs go under the system
temporary directory.

## Progressive JPEG

```sh
python3 libs/assets/ProgressiveJpeg/test/host/run.py
```

Needs Pillow, `cjpeg` and `djpeg`. Decodes generated progressive JPEGs (4:2:0,
4:2:2, 4:4:4, grayscale, restart intervals, odd sizes) and compares the luma
with `djpeg -grayscale`; also checks that baseline files are refused and that
a truncated stream decodes without failing. Set `PJ_EXTRA_JPEGS` to a
colon-separated list of files to check real-world images too.

## Battery gauge

```sh
sh libs/hardware/BatteryMonitor/test/host/run.sh
```

Compiles `BatteryMonitor` and the real X3 board profile against a model BQ27220
that holds the Design Capacity load to TRM SLUUBD4A 6.1: key timing, CONFIG
UPDATE, checksummed Data Memory writes, and the X3's block re-select. Every
refused I2C transaction must still leave the gauge out of CONFIG UPDATE and
sealed, and the next start must finish the load. It also compiles the EEGO A4
profile against a model CW2015: the battery-profile check and upload sequence,
the voltage and percentage conversion, and the ADC fallback when no gauge
answers.

The battery suite also covers Picco's SGM41562 status as a single register
snapshot, three-conversion ADC median, charging endpoint and completion state,
and the allocation-free `BatteryEstimate` presentation filter. The estimator
checks include unplug settling, low-voltage correction, failed samples, sleep
reconciliation and retained-state validation.
The flash-at-near-full regression covers a 4.340 V cell still reporting active
charging: its stock voltage estimate can reach 100% without inventing charger
completion. Lower voltage held on USB alone does not become full over time.
These are model checks; actual voltage calibration, charge termination and power
usage still need a Picco.

## Motion sensors

```sh
sh libs/hardware/Imu/test/host/run.sh
```

Compiles `Imu` with the Metalio EInk4 profile and every driver
(`FREEINK_IMU_ALL_DRIVERS`) against a model SC7A20H (and the QMI8658 and LSM6DS3
scaling), once more with `FREEINK_CAP_IMU=0`, with the Metalio's own driver
alone (a QMI8658, LSM6DS3 or BMI270 that answers must be refused and get no
register write), and with
the Paper Mono profile against a model BMI270: `begin()` must only identify
the part, the first `wake()` or `read()` must stream the whole configuration
file through the INIT window in order with a longer bus timeout, a warm part
must skip the upload, and the board's axis flips apply. The model does not run
the configuration file, so the sensor's data path still needs a device.

## Fonts

```sh
sh libs/font/FreeInkFont/test/host/run.sh
sh libs/font/FreeInkFont/test/host/run_ligature.sh
sh libs/font/FreeInkFont/test/host/run_gpos.sh
sh libs/font/FreeInkType/test/host/run.sh
sh libs/font/FreeInkNoto/test/host/run.sh
```

Covers `FtFont::RenderOptions` (every `HintingMode` plus monochrome) against a
real bundled font, plus a minimal build with none of the three
`FREEINK_FONT_ENABLE_*` flags set to confirm existing consumers see no change
in output and unsupported requests are reported rather than silently degraded.

The FreeInkType suite needs fontTools, through `uv` or `PYTHON=/path/to/python`.
It compiles DejaVu Sans from TrueType and CFF outlines and compares every glyph with
stb_truetype at six sizes. It also checks tiles, buffer limits and refused glyphs, and
draws from damaged data under ASan/UBSan.

Covers `FtFont::ligature()`/`ligatureGlyphId()` (GSUB-based) against a real
bundled font: exact-value assertions for the five standard Latin ligatures,
the codepoint-vs-glyph-ID contract boundary, deinit()/re-init cache
invalidation, and a null-pointer safety check on `Gsub::LigatureGlyphId`.

The GPOS suite covers pair formats and extension lookups, kern lookups adding up
in LookupList order, GDEF-based LookupFlag filtering (glyph classes, mark
attachment classes, and mark filtering sets), and truncated/corrupt tables under
ASan/UBSan. It checks resident and streamed kerning,
the combined GPOS/GDEF stream budget, and cache release/reinitialization.

## BLE HID host

```sh
sh libs/network/BleKeyboardHost/test/host/run.sh
```

Compiles `BleKeyboardHost` with `FREEINK_CAP_BLE_HID_HOST=1` against a fake
NimBLE and FreeRTOS layer, with the connection task on a real thread. Covers
report decode into key events, auto-reconnect, scanning and teardown order.
The fake has no radio, so pairing, link timing and memory use still need a
device.

## Frontlight driver

```sh
sh libs/hardware/FrontlightManager/test/host/run.sh
```

Compiles the Picco frontlight backend and real board profile against a register
model with a wake-settling interval. Covers the first nonzero brightness write,
off/on level restoration, warm/cool channels, slider updates without repeated
wake delays, and retry after a failed wake transaction. Sweeps brightness in both
directions at all 101 warmth settings, checking fine PWM steps, minimum and maximum
output, disabled channels at zero PWM, and restoration after off/on. The Metalio
E-INK 4 Plus suite checks the 10% duty cap, the vendor warm/cool mix, and that
every brightness from 1% to 100% gives a higher duty than the one before. Physical
light output and the actual controller settling time still require a device check.

## Display drivers

```sh
python3 libs/display/FreeInkDisplay/test/host/run_bus.py
python3 libs/display/FreeInkDisplay/test/host/run_pro.py
python3 libs/display/FreeInkDisplay/test/host/run_uc8279.py
python3 libs/display/FreeInkDisplay/test/host/run_uc8279c_a4.py
python3 libs/display/FreeInkDisplay/test/host/run_uc8253_power.py
python3 libs/display/FreeInkDisplay/test/host/run_picco.py
python3 libs/display/FreeInkDisplay/test/host/run_e1001.py
```

These compile production drivers against recording buses. The Pro suite also
compiles the facade in single- and dual-buffer modes, checks every concrete driver
header against the shared interface, and verifies selected controller identity
independently of board metadata. The Picco suite builds the
SSD1677/SSD2677 drivers as a Picco and as a Sticky, including each board's
bit-banged panel probe. The checks cover transfer
sequences, grayscale uploads, refresh lifecycle, and power-state behavior for
the drivers included in each harness.

For the board-profile and display-probe regression test, follow the
[XteinkDetect host instructions](../libs/hardware/XteinkDetect/test/host/README.md).

## Validation limits

Host suites cover only the code and configurations each harness compiles. Run
consumer firmware builds for affected device and capability combinations, then
validate relevant refresh quality, peripheral behavior, and sleep/wake on hardware.
This SDK supplies sample PlatformIO configurations; firmware entry points belong
to the consumer project.

When checking dead code, distinguish private implementation details from public
SDK APIs. A public method, board profile, compatibility wrapper, or capability-gated
driver can have no in-repository callers and still be used by downstream firmware.
Check references across all configurations before removing internal symbols, and
exclude vendored dependencies and generated assets from routine source cleanup.

## SecureNet bulk transfers

```sh
sh libs/network/SecureNet/test/host/run.sh
WOLFSSL_INTERNAL_SOURCE=/path/to/Arduino-wolfSSL/src/src/internal.c \
  python3 libs/network/SecureNet/test/host/test_record_reservation.py
```

The shell suite exercises HTTP control flow with scripted transports, including
reservation timing after the request, cancellation, and resumed transfers. The
Python harness compiles the production reservation/stop methods and the
consumer's pinned wolfSSL buffer functions with a bounded allocator, sanitizers,
and competing clients. It requires the consumer's verified input-retention and
empty-buffer-release patches. It covers both allocation failure before the fix
and retained medium/full records afterward; it does not perform TLS handshakes
or measure device heap. Consumers without `FREEINK_WOLFSSL_RETAIN_INPUT_BUFFER`
use ordinary on-demand record growth without proactive reservation. Reservations
use wolfSSL's own connection-owned buffer and allocator, with no global allocator
replacement or cross-client loan.

## Streaming JSON previews

```sh
sh libs/network/JsonSax/test/host/run.sh
```

Checks optional bounded string prefixes, unchanged default overflow handling,
continued parsing after long strings, and rejection of oversized keys under ASan/UBSan.

## Buffered Metalio touch

`run_buffered_touch.sh` compiles both Metalio profiles with ASan/UBSan. It
captures controller samples independently of UI updates and checks 1.2-second
UI stalls, ordered taps, original gesture timestamps, swipes/holds, single-sample
taps, bezel keys, overflow cancellation, screen-transition discard,
internal/PSRAM allocation failure, allocation placement, cleanup, and sampler
start/stop. The desktop task/queue adapters
cannot prove ESP32 scheduling, I2C contention or stack headroom.

## OPDS authentication

```sh
sh libs/network/Opds/test/host/run.sh
```

Requires host Expat headers and library. Runs the production OPDS client and
parsers with a scripted transport under ASan/UBSan. Covers guest-view catalogs
that need the login sent first, protected acquisitions, Basic challenge headers
and OPDS documents, rejected credentials, OAuth login/refresh (including after
a rejected first Basic), and cross-origin challenge rejection. Device
tests must still verify the consumer's download retry, cancellation, and heap.

## SD save recovery and USB Drive

```sh
sh libs/hardware/SDCardManager/test/host/run.sh
sh libs/hardware/UsbMassStorage/test/host/run.sh
```

The SD suite interrupts every save mutation and injects short writes, failed
sync/close, failed publication and failed recovery. It checks the previous
contents, unrelated files and successful retry. Its in-memory filesystem models
individual operations, so power interruption inside FAT sector updates still
requires device validation.

The USB suite runs production callbacks with a model card and USB stack. It
checks partial-sector writes and one multi-sector device call plus one checked
sync for each aligned write buffer. Invalid ranges and read/write/sync failures
latch `IoError` and reject subsequent I/O until a successful end/begin cycle.
It also checks failed-eject and shutdown retry, host suspend, teardown concurrent
with an active write, and rejection of a changed card capacity with restart
guidance followed by successful matching-capacity retry. Late callbacks must be
rejected before touching the card.

The checked write sync is retained because Arduino USBMSC exposes no
SYNCHRONIZE CACHE callback. Current SDCardManager transports use shared SPI
(which already stops each multi-sector write) or synchronous SDMMC, making this
sync a no-op. A future dedicated-SPI or buffered block device must finish each
USB write buffer before acknowledging it; deferring sync until eject would
weaken the write-through contract. Eject and teardown also check sync before
releasing storage ownership.

Real-device checks must include host sleep/resume, clean eject, slow writes and
SPI/SDMMC card flush failures.

## Firmware builds

```sh
tools/build-test/build_boards.py sdk --ref HEAD
tools/build-test/build_boards.py crosspoint --project ../crosspoint-reader --ref HEAD
```

Needs PlatformIO (or the pioarduino IDE extension). `sdk` builds every env in
`platformio.sample.ini` the way an external project would; `crosspoint` builds
one env per board of a CrossPoint checkout, which is copied and not modified.
The SDK is copied from this checkout, including uncommitted files. With
`--ref`, each env is also built from that git ref and the firmware is compared
section by section: a change that should not alter behaviour must report
`identical`. An env that builds only with this checkout is reported as
`NOT COMPARED` and the run fails. `sdk` builds the ref from the ref's own sample
ini, so moved libraries compare; for `crosspoint`, pass a CrossPoint checkout that
matches the ref with `--ref-project`. `__DATE__` and `__TIME__` are pinned so unchanged code produces
identical bytes. Builds go to `--work-dir` (default: the system temporary
directory), which needs several GB.
