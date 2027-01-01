# Adding touch: devices and controllers

Touch support is split between the board headers in
`libs/hardware/BoardConfig/boards/`, which say which controller each device uses,
`BoardConfig.h`, which turns that into the drivers a build compiles, and
`InputManager`, which holds the drivers. A build compiles only the drivers its selected
`FREEINK_DEVICE_*` profiles need, so a new device or controller has to be
registered in several places. This page lists every one.

## A new device that uses an existing controller

Both edits are in the board's own files; see
[`boards/README.md`](../libs/hardware/BoardConfig/boards/README.md).

1. **Board header**: in the build-composition block (inside
   `#if FREEINK_DEVICE_<NAME>`), define `FREEINK_BOARD_TOUCH_<CONTROLLER> 1` for the
   controller the profile names. It compiles that driver and turns on the
   `FREEINK_CAP_TOUCH` default.
2. **`boards/BoardList.h`**: every profile the device can make `ACTIVE` needs a
   `FREEINK_BOARDS` row; every board has these anyway. The touch-driver
   `static_assert` is generated from each row, so touchless profiles are checked
   too and start failing if they gain a controller without step 1.

## A new controller

Do everything in the device section above, plus the following.

`libs/hardware/BoardConfig/`:

3. **`include/BoardConfigTypes.h`, `enum class TouchController`**: append the
   new value at the end. Name it after the controller chip (`Gt911`,
   `Tma525c`), not after the board.
4. **`include/BoardConfig.h`, section 4**: add
   `FREEINK_BOARD_TOUCH_<CHIP>` to the `FREEINK_BOARD_*` defaults
   (`#ifndef ... #define ... 0`), and an `#ifndef FREEINK_TOUCH_<CHIP>` block
   next to the other driver flags, written in the same form:
   `(FREEINK_CAP_TOUCH && (FREEINK_TOUCH_ALL_DRIVERS || FREEINK_BOARD_TOUCH_<CHIP>))`.
   Add the new fact to `FREEINK_BOARD_TOUCH` as well.
5. **`include/BoardConfig.h`, `touchDriverCompiled()`**: add a `case` that
   returns the new flag. The switch has no `default`, so `-Wall` warns when a
   value is missing.

`libs/hardware/InputManager/`:

6. **`include/InputManager.h`**: declare the driver's `begin<Chip>()` /
   `poll<Chip>(unsigned long now)` and any helpers. Declarations are not
   gated; only definitions are.
7. **`src/InputManager.cpp`**:
   - Wrap the driver's definitions and its file-local data in
     `#if FREEINK_TOUCH_<CHIP>` … `#endif  // FREEINK_TOUCH_<CHIP>`. If two
     drivers share helpers, gate the helpers on the OR of both flags. The
     FT5x06 register helpers, used by FT5x06 and CST816S, are an example.
   - Add a gated branch in `beginTouch()` and a gated `case` in
     `serviceTouch()`. A controller with no branch falls through to the
     "no driver" log and touch stays off, so a missing branch never shows up
     as a build error.
   - If the controller needs a sleep command or pin parking before deep
     sleep, add it to `prepareForDeepSleep()`.
   - Check the per-controller special cases for one the new chip also needs:
     the controller-specific multi-contact queries, and CST816S's virtual buttons in
     `serviceTouch()`.
8. **Host test**: add `test/host/run_<device>_touch.sh` and its stubs, using
   `run_picco_touch.sh` or `run_eego.sh` as the template. Then run every
   InputManager suite plus the other suites that compile `BoardConfig.h`
   (AudioManager, HapticManager, BatteryMonitor, Imu). See
   [testing.md](testing.md).

Docs:

9. Update the **Capacitive touch** paragraph and the device's row in the
   **Supported devices** table in the root `README.md`.

## What happens when a step is missed

| Missed | Result |
|---|---|
| 1, `FREEINK_BOARD_TOUCH_<CONTROLLER>` | Build error from a `static_assert` for the profile, unless another selected board compiles the same driver. A second controller that is only probed at runtime is not in the profile, so nothing reports it missing. |
| 4, the `FREEINK_BOARD_TOUCH` list | Build error for a device with the new controller, unless another selected board has touch. |
| 2, `FREEINK_BOARDS` row | Device built alone: build error (no selected device has a row). In a build with other devices: **no build error**, but `selectDevice()` cannot select the profile and returns false. |
| 5, `touchDriverCompiled()` case | `-Wswitch` warning, and the `static_assert`s fail for that controller. |
| 7, dispatch branch | Builds, but touch logs `[touch] no driver for touch controller N` and stays off. |

## Changing the controller at runtime

The driver flags only know about the profiles compiled into the build. Code
that writes a different `ACTIVE.touch.controller` after boot, for example after
probing which digitizer is fitted, must build with
`-DFREEINK_TOUCH_<CHIP>=1` for each controller it may switch to, or with
`-DFREEINK_TOUCH_ALL_DRIVERS=1`.
