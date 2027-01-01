# Board headers

Each supported board has a header in this directory that declares what the board
needs to be built for and defines its `BoardProfile`. Firmware does not include
these files: it includes `BoardConfig.h`, which pulls them all in through
[`BoardList.h`](BoardList.h).

```
boards/
  BoardList.h                        every board header, and the FREEINK_BOARDS list
  <vendor>/<model>/include/          the board's header: <Vendor><Model>Profile.h,
                                     plus headers only this board uses
  <vendor>/<model>/src/              sources only this board uses (see below)
  <vendor>/common/include/           code and values shared by one vendor's boards
```

File names are unique across all boards (`XteinkX4ProProfile.h`, not
`Profile.h`). Directory names are lowercase (`m5stack/papers3`). `oshw/` holds
open-hardware boards without a vendor; their headers are named after the model only.

## Board-only headers and sources

Chip and bring-up code that only one board (or one vendor) uses lives next to
its profile, for example `PaperMonoBoard.h`, `MetalioAudio.h` and `Axp2101.h`.
Every `boards/<vendor>/<model>/include/` directory is on the include path of
every library that depends on BoardConfig (added by `board_includes.py`, and
by `test/host/include_flags.py` for host tests and the root `CMakeLists.txt` for
ESP-IDF), so these headers are included
by bare name: `#include <PaperMonoBoard.h>`. A new board directory needs no
build change. This is why file names must be unique across boards.

BoardConfig itself compiles no sources (`"srcFilter": ["-<*>"]`). A board whose
code needs sources is its own PlatformIO library: a `library.json` in the board
directory with the usual `src/` and `include/` beside it. Firmware for that board
adds it to `lib_deps`, for example
`BoardPaperS3=symlink://freeink-sdk/libs/hardware/BoardConfig/boards/m5stack/papers3`.
It stays a separate library because PlatformIO's default dependency scan ignores
`#if`: compiling board sources in BoardConfig would pull their dependencies
(InputManager, FreeInkDisplay) into every build.

The `lib_deps` line is required. The library's headers are found without it, so
leaving it out shows up as undefined references at link time, not as a missing
header.

These libraries used to be directly under `libs/hardware/`. Their names and
headers are the same, so firmware that links one only changes its `lib_deps` path:

| Library            | Old path                         | New path                                              |
| ------------------ | -------------------------------- | ----------------------------------------------------- |
| `BoardPaperS3`     | `libs/hardware/BoardPaperS3`     | `libs/hardware/BoardConfig/boards/m5stack/papers3`    |
| `BoardT5S3`        | `libs/hardware/BoardT5S3`        | `libs/hardware/BoardConfig/boards/lilygo/t5s3`        |
| `MetalioPlusBoard` | `libs/hardware/MetalioPlusBoard` | `libs/hardware/BoardConfig/boards/metalio/eink4plus`  |

## What a board header contains

A board header has two parts. [`XteinkX4ProProfile.h`](xteink/x4pro/include/XteinkX4ProProfile.h)
is a typical example.

**1. Build composition.** The header normalizes its own device flag to 0/1. When
the flag is set, it declares the board's MCU family, the panel drivers it may run,
and its board facts:

```c
#ifndef FREEINK_DEVICE_X4PRO
#define FREEINK_DEVICE_X4PRO 0
#endif
#if FREEINK_DEVICE_X4PRO
#define FREEINK_MCU_S3 1
#define FREEINK_DRIVER_SSD1677 1
#define FREEINK_DRIVER_UC8179 1
#define FREEINK_DRIVER_UC8279_X4 1
#define FREEINK_BOARD_TOUCH_GT911 1
#define FREEINK_BOARD_FRONTLIGHT 1
#define FREEINK_BOARD_WARMLIGHT 1
#define FREEINK_BOARD_BATTERY_I2C_GAUGE 1
#define FREEINK_BOARD_RTC 1
#define FREEINK_BOARD_SD_SDMMC 1
#endif
```

Define only what the board has; anything a board leaves out is 0. `BoardConfig.h`
turns the facts of all selected boards into the build's flags, and a build can
still override each flag with `-D`.

| Board fact                                | Sets the default of                                 |
| ----------------------------------------- | --------------------------------------------------- |
| `FREEINK_MCU_C3` / `C61` / `S3` / `S31` / `ESP32` | the MCU family (exactly one per build)              |
| `FREEINK_DRIVER_<DRIVER>`                 | compiles that panel driver in                       |
| `FREEINK_BOARD_TOUCH_<CONTROLLER>`        | `FREEINK_TOUCH_<CONTROLLER>` (the touch driver) and `FREEINK_CAP_TOUCH` |
| `FREEINK_BOARD_FRONTLIGHT`                | `FREEINK_CAP_FRONTLIGHT`                            |
| `FREEINK_BOARD_WARMLIGHT`                 | `FREEINK_CAP_WARMLIGHT`                             |
| `FREEINK_BOARD_AUDIO`                     | `FREEINK_CAP_AUDIO`                                 |
| `FREEINK_BOARD_METALIO_AUDIO_MODULE`      | `FREEINK_METALIO_AUDIO_MODULE`                      |
| `FREEINK_BOARD_MIC`                       | `FREEINK_CAP_MIC`                                   |
| `FREEINK_BOARD_BUZZER`                    | `FREEINK_CAP_BUZZER`                                |
| `FREEINK_BOARD_HAPTIC`                    | `FREEINK_CAP_HAPTIC`                                |
| `FREEINK_BOARD_LED`                       | `FREEINK_CAP_LED`                                   |
| `FREEINK_BOARD_COLOR`                     | `FREEINK_CAP_COLOR`                                 |
| `FREEINK_BOARD_RTC`                       | `FREEINK_CAP_RTC`                                   |
| `FREEINK_BOARD_IMU_<PART>`                | `FREEINK_IMU_<PART>` (the IMU driver) and `FREEINK_CAP_IMU` |
| `FREEINK_BOARD_TEMP_HUMIDITY`             | `FREEINK_CAP_TEMP_HUMIDITY`                         |
| `FREEINK_BOARD_BATTERY_I2C_GAUGE`         | `FREEINK_BATTERY_I2C_GAUGE`                         |
| `FREEINK_BOARD_SD_SDMMC`                  | `FREEINK_SD_SDMMC`                                  |
| `FREEINK_BOARD_FB_PSRAM`                  | `FREEINK_FB_PSRAM` (also on with `BOARD_HAS_PSRAM`) |
| `FREEINK_BOARD_LOG_TRANSPORT`             | `FREEINK_LOG_TRANSPORT` (see below)                 |
| `FREEINK_BOARD_I2C_BUS_LOCK`              | compiles in `freeink::I2cBusLock` (see below)       |
| `FREEINK_BOARD_SERIAL_UART0`              | `serialTransport()` is UART0, not USB CDC           |
| `FREEINK_BOARD_SET_LEVEL_BEFORE_HOLD_RELEASE` | `driveReleasingHold()` sets the level before it drops the GPIO hold |

`BoardConfig.h` documents what each of these flags does, where it derives them. If a
selected board's profile configures a feature and no selected board sets its fact,
the build fails with a message that names the fact. Facts that no profile field
shows are not checked: a second chip that is only probed at runtime, `FB_PSRAM`,
`COLOR`, `I2C_BUS_LOCK` and the boot and serial facts.
`FREEINK_BOARD_LOG_TRANSPORT` carries a value, not 1. Define it inside
`#ifndef FREEINK_BOARD_LOG_TRANSPORT`, so that when two selected boards set it,
the one included first in `BoardList.h` wins.

`FREEINK_BOARD_I2C_BUS_LOCK` alone does not lock anything. The board's code must also
call `freeink::enableI2cBusLock()` before a second task uses I2C, as the Metalio
boards do in `ensureBooted()` and the LilyGo T5S3 does in `BoardT5S3::beginI2C()`.

**2. Profile.** The `BoardProfile` constant(s) in `namespace BoardConfig`. Note
where each pin and value comes from (schematic, vendor source, firmware dump,
hardware test) and how confident it is. The Xteink headers (`xteink/`) are the
reference for the layout:

- **A board namespace** (`xteink_x4pro`) holding everything that is only this
  board's:
  - **Pins**, one named constant each. The prefix says what the pin is: a bus
    signal is `<TYPE>_BUS<N>_<SIGNAL>` (`SPI_BUS0_SCLK`, `I2C_BUS0_SDA`,
    `SDMMC_BUS0_D0`, `I2S_BUS0_DOUT`, `PDM_BUS0_CLK`), named for the bus and not
    for what is on it. Buses of a type are numbered from 0 on every board, also
    when there is only one. `SPI_CS_<DEVICE>` is each chip select (`SPI_CS_EPD`,
    `SPI_CS_SD`), then `ADC_*`, `PWM_*`, and `GPIO_<FUNCTION>` for the rest
    (`GPIO_EPD_BUSY`, `GPIO_TOUCH_INT`, `GPIO_BUTTON_POWER`). Never use the bare
    signal name (`I2C_SDA`, `SPI_MOSI`, `SDMMC_CLK`, `I2S_DOUT`): Arduino variant
    headers define those as macros, and every board header is compiled into
    every build.
  - **An I2C address table**, `I2C_ADDR_<FUNCTION>_<PART>` (`I2C_ADDR_GAUGE_CW2017`),
    one constant for each device the profile uses. Name any others on the bus, with
    their address, in a comment below the table.
  - **One constant per sub-config** (`DISPLAY_PINS`, `SD_PINS`, `BUTTONS`, `TOUCH`,
    `GAUGE`, ...), written with designated initializers that use the names above.
- **The profile** after the namespace, also with designated initializers, made of
  those constants.

Required and default members. A `BoardProfile` member, or a sub-config member,
without a default is required: leaving it out is a compile error (`BoardList.h`
turns on `-Wmissing-field-initializers` for every board header). Defaults exist
only for what a board may not have, and mean "absent" (`PIN_UNASSIGNED`, address
0, `NO_TOUCH` and the other `NO_*` values) or "use the driver's own value" (0).
When the board has the feature, set its values explicitly even where they equal
the default (`.i2cBus = 0`, `.flipX = false`). Requirements that depend on another
member are `static_assert`s in `BoardConfig.h` (a `batteryAdc` needs a
`batteryDividerMultiplier`).

Rules for board headers:

- Include `../../../../include/BoardConfigTypes.h` (and any vendor `common` header)
  with a relative path. A `*Profile.h` never includes `BoardConfig.h`.
- Board headers are read before `BoardConfig.h` derives its flags. Do not test a
  derived flag such as `FREEINK_CAP_*` or `FREEINK_SD_SDMMC` in an `#if` here.
- Profiles are defined whether or not their device is selected, so every profile
  name is visible in every build (tests and `MAX_FRAMEBUFFER_BYTES` use them). An
  unused `constexpr` profile costs no flash.

## Power-up hooks

Code that only one board runs at boot goes in its header as a specialization of
a hook declared in `BoardConfigTypes.h`. `holdPowerRails()` calls the active
board's hook; boards without one get the empty default.

| Hook                            | Called                                        |
| ------------------------------- | --------------------------------------------- |
| `boardPowerUp<Board::X>()`      | first, before the power latches are driven    |
| `boardPowerRailsHeld<Board::X>()` | last, after the latches and charge enable   |

```cpp
template <>
inline void boardPowerRailsHeld<Board::Picco>() { releaseSdRail(); }
```

Wrap a hook that calls a driver in `#if FREEINK_DEVICE_<NAME>` (see
`MetalioEInk4Profile.h`), so builds without the board never reference it.

If the driver header itself needs `BoardConfig.h` (for example through
`I2cBusLock.h`), the two include each other. Then include `BoardConfig.h` first and put
the rest of the driver header in an `#ifndef` guard below it, as `MetalioEInk4Board.h`
does. `#pragma once` would leave the hook's functions undeclared when a file includes
the driver header first. `test/host/run_include_order.sh` checks this. If the driver
header trips the missing-member check, turn that warning off around its `#include` in
the profile.

`BoardConfig.h` also generates `is<Board>()` (for example `isPicco()`) for every
`FREEINK_BOARDS` row. Use these instead of comparing `ACTIVE.board`.

## `BoardList.h`

`BoardList.h` includes every board header and lists each profile once:

```c
#define FREEINK_BOARDS(X) \
  ...
  X(FREEINK_DEVICE_X4PRO, XteinkX4Pro, XTEINK_X4_PRO) \
  ...
```

`BoardConfig.h` generates `DEFAULT_DEVICE`, `selectDevice()`,
`MAX_FRAMEBUFFER_BYTES` and the touch- and IMU-driver checks from these rows. A board with
two profiles under one flag (the X3's UC8253 and UC8279d runs) has two rows. When
a build selects several devices, the first selected row is the boot default, so a
board that should win goes above the boards it shares a binary with.

Every profile needs a row. A device built alone without one fails to build; in a
build with other devices, a missing row only shows at runtime, when
`selectDevice()` returns false for that board.

## Adding a board

1. Copy the header of a similar board to
   `boards/<vendor>/<model>/include/<Vendor><Model>Profile.h`, then set its device
   flag, build composition and profile.
2. Add a `Board` enumerator in [`include/BoardConfigTypes.h`](../include/BoardConfigTypes.h).
3. In [`BoardList.h`](BoardList.h), include the header and add a `FREEINK_BOARDS` row
   for each profile.
4. Add a build env with `-DFREEINK_DEVICE_<NAME>=1` (see `platformio.sample.ini`).
5. Add the device to the **Supported devices** table in the root `README.md`.
6. Run the host suites that compile `BoardConfig.h`; see
   [docs/testing.md](../../../../docs/testing.md).

A board that needs a new panel driver or touch controller has more steps; see
"Adding a new device" in the [root README](../../../../README.md) and
[docs/adding-a-touch-controller.md](../../../../docs/adding-a-touch-controller.md).
