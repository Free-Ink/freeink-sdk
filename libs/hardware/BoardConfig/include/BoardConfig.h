#pragma once

// FreeInk SDK — board hardware profiles + build composition.
//
// A BoardProfile describes a device's pinout, screen, and capabilities. The
// runtime-active profile is BoardConfig::ACTIVE; drivers (display / input /
// power) read from it so the same code adapts to any board.
//
// A build is composed along two axes:
//   * DEVICES   (-DFREEINK_DEVICE_<NAME>) — which hardware the binary supports.
//   * CAPABILITIES (-DFREEINK_CAP_<NAME>) — which feature code is compiled in.
//
// Devices that share a binary must share an MCU and (to be runtime-selected)
// supply their own detection in the consumer. X3 and X4 are two profiles in one
// ESP32-C3 binary, picked at runtime via EInkDisplay::setDisplayX3() (which calls
// selectDevice); ACTIVE defaults to a compile-time default until then.

#include <Arduino.h>
#include <driver/gpio.h>  // gpio_hold_dis in releaseSdRail()
#include <esp_rom_sys.h>  // esp_rom_printf in holdPowerRails()

// ============================================================================
// Build composition — devices x capabilities
// ============================================================================

// --- 1) Devices are selected explicitly --------------------------------------
// A build declares its hardware with one or more -DFREEINK_DEVICE_<NAME> in its
// platformio env (see platformio.sample.ini). There is no default and no
// inference from board macros — pick your device(s) by setting the flag(s). The
// coherence check below errors if none (or an incompatible mix) is selected.

// Normalize device flags to 0/1.
#ifndef FREEINK_DEVICE_X4
#define FREEINK_DEVICE_X4 0
#endif
#ifndef FREEINK_DEVICE_X3
#define FREEINK_DEVICE_X3 0
#endif
#ifndef FREEINK_DEVICE_X4PRO
#define FREEINK_DEVICE_X4PRO 0
#endif
#ifndef FREEINK_DEVICE_X4CLASSIC
#define FREEINK_DEVICE_X4CLASSIC 0
#endif
#ifndef FREEINK_DEVICE_M5
#define FREEINK_DEVICE_M5 0
#endif
#ifndef FREEINK_DEVICE_MURPHY
#define FREEINK_DEVICE_MURPHY 0
#endif
// Silkscreen was called "de-link" before; the old flag still selects it.
#if !defined(FREEINK_DEVICE_SILKSCREEN) && defined(FREEINK_DEVICE_DELINK) && FREEINK_DEVICE_DELINK
#define FREEINK_DEVICE_SILKSCREEN 1
#endif
#ifndef FREEINK_DEVICE_SILKSCREEN
#define FREEINK_DEVICE_SILKSCREEN 0
#endif
#ifndef FREEINK_DEVICE_LILYGO
#define FREEINK_DEVICE_LILYGO 0
#endif
#ifndef FREEINK_DEVICE_M5PAPER
#define FREEINK_DEVICE_M5PAPER 0
#endif
#ifndef FREEINK_DEVICE_STICKY
#define FREEINK_DEVICE_STICKY 0
#endif
#ifndef FREEINK_DEVICE_PAPERMONO
#define FREEINK_DEVICE_PAPERMONO 0
#endif
#ifndef FREEINK_DEVICE_PAPERS3
#define FREEINK_DEVICE_PAPERS3 0
#endif
#ifndef FREEINK_DEVICE_MURPHY_M4
#define FREEINK_DEVICE_MURPHY_M4 0
#endif
// Experimental four-level gray on the Murphy M3 panel. See Uc8253MurphyDriver.h.
#ifndef FREEINK_MURPHY_GRAY
#define FREEINK_MURPHY_GRAY 0
#endif
#ifndef FREEINK_DEVICE_EEGO_A4
#define FREEINK_DEVICE_EEGO_A4 0
#endif
#ifndef FREEINK_DEVICE_ONEPAGE
#define FREEINK_DEVICE_ONEPAGE 0
#endif
#ifndef FREEINK_DEVICE_WS397
#define FREEINK_DEVICE_WS397 0
#endif
#ifndef FREEINK_DEVICE_PICCO
#define FREEINK_DEVICE_PICCO 0
#endif

#ifndef FREEINK_DEVICE_METALIO_EINK4
#define FREEINK_DEVICE_METALIO_EINK4 0
#endif
#if FREEINK_DEVICE_METALIO_EINK4
#include "MetalioEInk4Board.h"
#endif
#ifndef FREEINK_DEVICE_METALIO_EINK4_PLUS
#define FREEINK_DEVICE_METALIO_EINK4_PLUS 0
#endif
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
#include "MetalioEInk4PlusBoard.h"
#endif
#ifndef FREEINK_DEVICE_E1001
#define FREEINK_DEVICE_E1001 0
#endif

// --- 2) Coherence: exactly one MCU family, at least one device ---------------
#if !(FREEINK_DEVICE_X4 || FREEINK_DEVICE_X3 || FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_X4CLASSIC || FREEINK_DEVICE_M5 || \
      FREEINK_DEVICE_MURPHY || FREEINK_DEVICE_SILKSCREEN || FREEINK_DEVICE_LILYGO || FREEINK_DEVICE_M5PAPER ||               \
      FREEINK_DEVICE_STICKY || FREEINK_DEVICE_PAPERMONO || FREEINK_DEVICE_PAPERS3 || FREEINK_DEVICE_MURPHY_M4 ||         \
      FREEINK_DEVICE_EEGO_A4 || FREEINK_DEVICE_ONEPAGE || FREEINK_DEVICE_WS397 || FREEINK_DEVICE_METALIO_EINK4 || \
      FREEINK_DEVICE_PICCO || FREEINK_DEVICE_METALIO_EINK4_PLUS || FREEINK_DEVICE_E1001)
#error \
    "FreeInk: no device selected. Pass at least one -DFREEINK_DEVICE_<NAME> (X4, X3, X4PRO, X4CLASSIC, M5, MURPHY, SILKSCREEN, LILYGO, M5PAPER, STICKY, PAPERMONO, PAPERS3, MURPHY_M4, EEGO_A4, ONEPAGE, WS397, METALIO_EINK4, PICCO, METALIO_EINK4_PLUS, E1001) in your build env — see platformio.sample.ini."
#endif
// Each device belongs to one MCU family; a binary targets exactly one. X3/X4 are
// ESP32-C3; M5 PaperColor/Murphy/Silkscreen/LilyGo are ESP32-S3; M5Paper v1.1 is the
// classic ESP32 (ESP32-D0WDQ6); OnePage is ESP32-C61; Metalio E-Ink4-Plus is
// ESP32-S31. The families differ in deep-sleep wakeup, SPI peripheral count, and
// toolchain, so they never share a binary.
#define FREEINK_MCU_C3 (FREEINK_DEVICE_X3 || FREEINK_DEVICE_X4)
#define FREEINK_MCU_C61 (FREEINK_DEVICE_ONEPAGE)
#define FREEINK_MCU_S3                                                                                    \
  (FREEINK_DEVICE_M5 || FREEINK_DEVICE_MURPHY || FREEINK_DEVICE_SILKSCREEN || FREEINK_DEVICE_LILYGO ||        \
   FREEINK_DEVICE_STICKY || FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_X4CLASSIC || FREEINK_DEVICE_PAPERMONO ||  \
   FREEINK_DEVICE_PAPERS3 || FREEINK_DEVICE_MURPHY_M4 || FREEINK_DEVICE_EEGO_A4 || FREEINK_DEVICE_WS397 || FREEINK_DEVICE_METALIO_EINK4 || \
   FREEINK_DEVICE_PICCO || FREEINK_DEVICE_E1001)
#define FREEINK_MCU_ESP32 (FREEINK_DEVICE_M5PAPER)
#define FREEINK_MCU_S31 (FREEINK_DEVICE_METALIO_EINK4_PLUS)
#if (FREEINK_MCU_C3 + FREEINK_MCU_C61 + FREEINK_MCU_S3 + FREEINK_MCU_ESP32 + FREEINK_MCU_S31) != 1
#error \
    "FreeInk: all selected devices must share one MCU family — ESP32-C3 (X3/X4), ESP32-C61 (OnePage), ESP32-S3 (M5/Murphy/Silkscreen/LilyGo/Sticky/X4Pro), ESP32 (M5Paper), or ESP32-S31 (Metalio E-Ink4-Plus). Build one binary per family."
#endif

// --- 3) Derive panel drivers from the device set -----------------------------
// Sticky reuses SSD1677: its 800x480 panel rides a 24-pin FPC whose GDR/RESE/BS1
// + dual VSH1/VSH2 + external VGH/VGL/VSL/VCOM charge pump is the SSD1677
// application circuit (same controller + resolution as X4 / Silkscreen / OnePage).
// X4 Pro is a distinct ESP32-S3 device (NOT the C3 X4): its 800x480 panel may
// use SSD1677, UC8179, or UC8279, recovered from OEM firmware and hardware
// references — see docs/xteink-x4pro-support.md.
#if FREEINK_DEVICE_X4 || FREEINK_DEVICE_SILKSCREEN || FREEINK_DEVICE_STICKY || FREEINK_DEVICE_X4PRO || \
    FREEINK_DEVICE_X4CLASSIC || FREEINK_DEVICE_MURPHY_M4 || FREEINK_DEVICE_ONEPAGE || FREEINK_DEVICE_WS397 || FREEINK_DEVICE_METALIO_EINK4 || \
    FREEINK_DEVICE_PICCO
#define FREEINK_DRIVER_SSD1677 1
#else
#define FREEINK_DRIVER_SSD1677 0
#endif
#if FREEINK_DEVICE_X3
#define FREEINK_DRIVER_UC8253_X3 1
#else
#define FREEINK_DRIVER_UC8253_X3 0
#endif
// UltraChip controller variants. Newer batches of several Xteink panels ship an
// UltraChip controller in place of the original. Both are in the UC81xx KW
// command family but are separate drivers (different power/LUT bring-up):
//   * UC8279d — X3 (792x528), replaces the UC8253. Runs pure OTP waveforms.
//   * UC8179  — X4 / X4 Pro (800x480), replaces the SSD1677. Needs an explicit
//     PLL/booster/VCOM bring-up.
//   * UC8279 (800x480) — a second UltraChip variant of the X4 Pro panel
//     (LUT_VER 0x02/0x68); its own driver (different PSR/PLL init, 1-byte CDI,
//     gate offset, inverted AA planes).
// Which controller a given unit runs is resolved at boot by the display-bus
// probe (0x70 VER readback; NVS hw_calib/screenType is diagnostics-only) and the
// matching driver is selected before display begin(). Link each driver wherever
// a batch might carry it.
#if FREEINK_DEVICE_X3
#define FREEINK_DRIVER_UC8279 1
#else
#define FREEINK_DRIVER_UC8279 0
#endif
#if FREEINK_DEVICE_X4 || FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_X4CLASSIC
#define FREEINK_DRIVER_UC8179 1
#define FREEINK_DRIVER_UC8279_X4 1
#else
#define FREEINK_DRIVER_UC8179 0
#define FREEINK_DRIVER_UC8279_X4 0
#endif
// M5 PaperColor has two interchangeable display backends: the fast hand-rolled
// ED2208 driver (default), or M5's official M5GFX/M5Unified path (opt in with
// -DFREEINK_M5_OFFICIAL=1, which pulls the M5 libraries — see platformio.sample).
#if FREEINK_DEVICE_M5 && defined(FREEINK_M5_OFFICIAL) && FREEINK_M5_OFFICIAL
#define FREEINK_DRIVER_M5_OFFICIAL 1
#define FREEINK_DRIVER_ED2208 0
#elif FREEINK_DEVICE_M5
#define FREEINK_DRIVER_ED2208 1
#define FREEINK_DRIVER_M5_OFFICIAL 0
#else
#define FREEINK_DRIVER_ED2208 0
#define FREEINK_DRIVER_M5_OFFICIAL 0
#endif
#if FREEINK_DEVICE_MURPHY
#define FREEINK_DRIVER_UC8253_MURPHY 1
#else
#define FREEINK_DRIVER_UC8253_MURPHY 0
#endif
// LilyGo T5 S3 and M5Stack PaperS3: raw-parallel ED047TC1 via LovyanGFX (M5GFX).
// External-bus driver; each board injects its own bus pins/power in an
// LgfxEpdConfig (PaperS3's rails are plain GPIOs, LilyGo's ride a PMIC+expander).
#if FREEINK_DEVICE_LILYGO || FREEINK_DEVICE_PAPERS3
#define FREEINK_DRIVER_LGFX_EPD 1
#else
#define FREEINK_DRIVER_LGFX_EPD 0
#endif
// M5Paper v1.1: ED047TC1 behind an IT8951E timing controller (its own framebuffer
// SRAM, 16-bit-word SPI with MISO reads). The driver owns its SPI end to end.
#if FREEINK_DEVICE_M5PAPER
#define FREEINK_DRIVER_IT8951 1
#else
#define FREEINK_DRIVER_IT8951 0
#endif
#if FREEINK_DEVICE_PAPERMONO
#define FREEINK_DRIVER_PAPER_MONO 1
#else
#define FREEINK_DRIVER_PAPER_MONO 0
#endif
// EEGO Reader A4: UC8279C (768x552), UC81xx KW-family sibling of the UC8279 X4 driver.
// Seeed reTerminal E1001: 7.5" 800x480 UC8179, own compact driver (not the X4-family one).
#if FREEINK_DEVICE_E1001
#define FREEINK_DRIVER_UC8179_E1001 1
#else
#define FREEINK_DRIVER_UC8179_E1001 0
#endif
#if FREEINK_DEVICE_EEGO_A4
#define FREEINK_DRIVER_UC8279C 1
#else
#define FREEINK_DRIVER_UC8279C 0
#endif
// Metalio E-Ink4-Plus: raw-parallel E0470A14-AF (1216x684) driven by the EPDiy
// core (libs/display/epdiy submodule, LGPL-3.0) on the S31 LCD peripheral. External bus.
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
#define FREEINK_DRIVER_EPDIY 1
#else
#define FREEINK_DRIVER_EPDIY 0
#endif

// --- 4) Derive default capabilities (override with -DFREEINK_CAP_*=0/1) -------
// Every device whose profile has a touch controller. Adding a touch device or
// controller: follow the checklist in docs/adding-a-touch-controller.md.
#define FREEINK_TOUCH_DEVICE_SELECTED                                                                   \
  (FREEINK_DEVICE_MURPHY || FREEINK_DEVICE_LILYGO || FREEINK_DEVICE_M5PAPER || FREEINK_DEVICE_STICKY || \
   FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_PAPERMONO || FREEINK_DEVICE_PAPERS3 || FREEINK_DEVICE_MURPHY_M4 || \
   FREEINK_DEVICE_EEGO_A4 || FREEINK_DEVICE_METALIO_EINK4 || FREEINK_DEVICE_PICCO || FREEINK_DEVICE_METALIO_EINK4_PLUS)
#ifndef FREEINK_CAP_TOUCH
#define FREEINK_CAP_TOUCH FREEINK_TOUCH_DEVICE_SELECTED
#endif
// Touch-controller drivers, one flag per BoardConfig::TouchController. InputManager
// dispatches on ACTIVE.touch.controller at runtime and selectDevice() can switch
// ACTIVE, so without these a touch build carries every driver. Each flag is 1 when
// a selected device's profile names that controller; a multi-device binary gets
// the union over its devices. Override any with -DFREEINK_TOUCH_<CONTROLLER>=0/1:
// switching off a driver a selected profile needs fails the static_asserts after
// DEFAULT_DEVICE, so it is a build error rather than a touchscreen that never
// answers. A touch build whose selected profiles name no controller (CAP_TOUCH
// forced on for touchless devices, or a device not classified here yet) keeps
// every driver, as before; -DFREEINK_TOUCH_ALL_DRIVERS=1 forces that anywhere.
#ifndef FREEINK_TOUCH_ALL_DRIVERS
#define FREEINK_TOUCH_ALL_DRIVERS (!FREEINK_TOUCH_DEVICE_SELECTED)
#endif
#ifndef FREEINK_TOUCH_CHSC6X  // Murphy M3
#define FREEINK_TOUCH_CHSC6X (FREEINK_CAP_TOUCH && (FREEINK_TOUCH_ALL_DRIVERS || FREEINK_DEVICE_MURPHY))
#endif
#ifndef FREEINK_TOUCH_GT911  // LilyGo T5 S3, M5Paper v1.1, PaperS3, Sticky, X4 Pro
#define FREEINK_TOUCH_GT911                                                                              \
  (FREEINK_CAP_TOUCH && (FREEINK_TOUCH_ALL_DRIVERS || FREEINK_DEVICE_LILYGO || FREEINK_DEVICE_M5PAPER || \
                         FREEINK_DEVICE_PAPERS3 || FREEINK_DEVICE_STICKY || FREEINK_DEVICE_X4PRO))
#endif
#ifndef FREEINK_TOUCH_FT5X06  // Paper Mono (its FT6336 on the FT5x06 register set)
#define FREEINK_TOUCH_FT5X06 (FREEINK_CAP_TOUCH && (FREEINK_TOUCH_ALL_DRIVERS || FREEINK_DEVICE_PAPERMONO))
#endif
#ifndef FREEINK_TOUCH_FT6336U  // Murphy M4
// The Metalio E-Ink4-Plus profile names its FT6336U, but InputManager runs it
// on the CST816S poll path (same 0x02 frame, plus its bezel keys and second
// contact), so the Plus also enables FREEINK_TOUCH_CST816S below.
#define FREEINK_TOUCH_FT6336U \
  (FREEINK_CAP_TOUCH && (FREEINK_TOUCH_ALL_DRIVERS || FREEINK_DEVICE_MURPHY_M4 || FREEINK_DEVICE_METALIO_EINK4_PLUS))
#endif
#ifndef FREEINK_TOUCH_GSLX680  // EEGO A4
#define FREEINK_TOUCH_GSLX680 (FREEINK_CAP_TOUCH && (FREEINK_TOUCH_ALL_DRIVERS || FREEINK_DEVICE_EEGO_A4))
#endif
// The Plus's FT6336U sends the same 0x02 point frame and uses this path's cover keys.
#ifndef FREEINK_TOUCH_CST816S  // Metalio E-Ink 4 (and the Plus's poll path)
#define FREEINK_TOUCH_CST816S \
  (FREEINK_CAP_TOUCH && (FREEINK_TOUCH_ALL_DRIVERS || FREEINK_DEVICE_METALIO_EINK4 || FREEINK_DEVICE_METALIO_EINK4_PLUS))
#endif
#ifndef FREEINK_TOUCH_TMA525C  // Onyx Picco
#define FREEINK_TOUCH_TMA525C (FREEINK_CAP_TOUCH && (FREEINK_TOUCH_ALL_DRIVERS || FREEINK_DEVICE_PICCO))
#endif
// GT911 INT as a light-sleep wake source (InputManager::touchWakeIrqPin). OPT-IN
// (default off), not board-derived. Inert unless FREEINK_TOUCH_GT911 is also set:
// a build without the GT911 driver compiles none of it and the accessor reports -1.
#ifndef FREEINK_GT911_INT_WAKE
#define FREEINK_GT911_INT_WAKE 0
#endif
#ifndef FREEINK_CAP_FRONTLIGHT
// EEGO A4's frontlight is an I2C LED driver (viaI2cLed), not LEDC PWM — the
// FrontlightManager I2C backend drives it.
#define FREEINK_CAP_FRONTLIGHT                                                                        \
  (FREEINK_DEVICE_SILKSCREEN || FREEINK_DEVICE_MURPHY || FREEINK_DEVICE_LILYGO || FREEINK_DEVICE_X4PRO || \
   FREEINK_DEVICE_PAPERMONO || FREEINK_DEVICE_MURPHY_M4 || FREEINK_DEVICE_EEGO_A4 || FREEINK_DEVICE_PICCO || \
   FREEINK_DEVICE_METALIO_EINK4_PLUS)
#endif
// Warm/cool color-temperature frontlight: a second warm PWM channel on top of
// the brightness one (FrontlightConfig::gpioWarm). Sub-capability of
// FREEINK_CAP_FRONTLIGHT — gates the warmth UI/settings out of single-channel
// builds (Paper Mono, Silkscreen, Murphy, LilyGo). Within a multi-device build
// the profile's gpioWarm stays the runtime truth (hasColorTemperature()).
#ifndef FREEINK_CAP_WARMLIGHT
#define FREEINK_CAP_WARMLIGHT \
  (FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_MURPHY_M4 || FREEINK_DEVICE_EEGO_A4 || FREEINK_DEVICE_PICCO || \
   FREEINK_DEVICE_METALIO_EINK4_PLUS)
#endif
// USB Mass Storage ("USB Transfer" mode): exposes the SD card to a host over
// USB-MSC. OPT-IN (default off), NOT board-derived, so a board enables it in
// its OWN env (e.g. -DFREEINK_CAP_USB_MSC=1). Native-USB (ESP32-S3/C3 OTG)
// targets only. When 0, UsbMassStorage links stub bodies and pulls in no
// TinyUSB/MSC code.
//
// ARDUINO_USB_MODE=0 is one way to reach the OTG PHY, not a requirement of this
// library. A firmware can equally keep ARDUINO_USB_MODE=1 — so USB Serial/JTAG
// stays the board's normal USB personality for monitoring and flashing — and
// switch the shared PHY to OTG at runtime for the duration of a transfer,
// handing it back before it reboots out of the mode. X4 Pro and LilyGo T5 S3
// both ship that way in CrossPoint.
//
// What this DOES require is the platform's prebuilt Arduino core, whose TinyUSB
// component is built with CONFIG_TINYUSB_MSC_ENABLED: an env that rebuilds the
// core from source (custom_sdkconfig / custom_component_remove) drops that
// component and USBMSC will not link.
//
// Storage must expose a 512-byte-sector block device. Both SDCardManager
// backends do — SDMMC natively, and SPI through SdFat's own SdCard — so this is
// no longer an SDMMC-only capability.
#ifndef FREEINK_CAP_USB_MSC
#define FREEINK_CAP_USB_MSC 0
#endif
// BLE HID host. The BleKeyboardHost lib pairs/connects to Bluetooth Low Energy
// HID peripherals such as keyboards and page turners and emits translated key
// events; it compiles its NimBLE central code only when this is set, otherwise
// it links stub bodies and pulls in no BLE code at all. Default off: it's an
// opt-in feature, not board-derived. ESP32-C3/S3 targets only (BLE required).
#ifndef FREEINK_CAP_BLE_HID_HOST
#ifdef FREEINK_CAP_BLE_KEYBOARD
#define FREEINK_CAP_BLE_HID_HOST FREEINK_CAP_BLE_KEYBOARD
#else
#define FREEINK_CAP_BLE_HID_HOST 0
#endif
#endif
#ifndef FREEINK_CAP_BLE_KEYBOARD
#define FREEINK_CAP_BLE_KEYBOARD FREEINK_CAP_BLE_HID_HOST
#endif
// Scan-list policy for the BLE HID host. Default hides anonymous non-HID
// advertisers so firmware pairing UIs are not filled with random beacon
// addresses. Set -DFREEINK_BLE_HID_SHOW_UNNAMED_DEVICES=1 during bring-up to
// include connectable unnamed devices as probe candidates. Devices advertising
// HID are always kept, even without a name.
#ifndef FREEINK_BLE_HID_SHOW_UNNAMED_DEVICES
#define FREEINK_BLE_HID_SHOW_UNNAMED_DEVICES 0
#endif
// Security policy for BLE HID host pairing. Default to Just Works bonding
// because many page-turner remotes have no input/display capability and reject
// mandatory MITM/passkey pairing. Firmware that specifically wants keyboard
// passkey pairing can opt in with -DFREEINK_BLE_HID_REQUIRE_MITM=1.
#ifndef FREEINK_BLE_HID_REQUIRE_MITM
#define FREEINK_BLE_HID_REQUIRE_MITM 0
#endif

// I2C fuel-gauge battery backend. Compiled in when a build contains a gauge
// device (X3's BQ27220, or LilyGo's BQ27220+BQ25896). Selection is then *runtime*
// per active profile (BatteryMonitor uses the gauge only when
// ACTIVE.batteryGauge.gaugeAddr != 0) — required because X3 (gauge) and X4 (ADC)
// share one C3 binary.
#ifndef FREEINK_BATTERY_I2C_GAUGE
#define FREEINK_BATTERY_I2C_GAUGE                                                            \
  (FREEINK_DEVICE_X3 || FREEINK_DEVICE_LILYGO || FREEINK_DEVICE_STICKY || FREEINK_DEVICE_X4PRO || \
   FREEINK_DEVICE_X4CLASSIC || FREEINK_DEVICE_WS397 || FREEINK_DEVICE_METALIO_EINK4 || FREEINK_DEVICE_PICCO || \
   FREEINK_DEVICE_EEGO_A4 || FREEINK_DEVICE_METALIO_EINK4_PLUS)
#endif
#ifndef FREEINK_CAP_COLOR
#define FREEINK_CAP_COLOR (FREEINK_DEVICE_M5)
#endif
#ifndef FREEINK_CAP_AUDIO
#define FREEINK_CAP_AUDIO (FREEINK_DEVICE_MURPHY || FREEINK_DEVICE_M5 || FREEINK_DEVICE_METALIO_EINK4)
#endif
// Microphone capture (PDM or module I2S). Separate from FREEINK_CAP_AUDIO (output): the
// Sticky has a PDM mic but no output codec. The Microphone lib compiles its
// capture path only when this is set; otherwise it links stub bodies.
#ifndef FREEINK_CAP_MIC
#define FREEINK_CAP_MIC (FREEINK_DEVICE_STICKY || FREEINK_DEVICE_PAPERMONO || FREEINK_DEVICE_METALIO_EINK4)
#endif
// On-board I2C sensors. Each lib (Rtc / EnvironmentSensor / Imu) compiles its
// I2C driver only when its flag is set; otherwise it links stub bodies.
#ifndef FREEINK_CAP_RTC
#define FREEINK_CAP_RTC                                                                             \
  (FREEINK_DEVICE_X3 || FREEINK_DEVICE_STICKY || FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_X4CLASSIC || \
   FREEINK_DEVICE_PAPERMONO || FREEINK_DEVICE_PAPERS3 || FREEINK_DEVICE_LILYGO || FREEINK_DEVICE_EEGO_A4 || \
   FREEINK_DEVICE_WS397 || FREEINK_DEVICE_METALIO_EINK4 || FREEINK_DEVICE_PICCO || FREEINK_DEVICE_METALIO_EINK4_PLUS || \
   FREEINK_DEVICE_E1001)
#endif
#ifndef FREEINK_CAP_TEMP_HUMIDITY
#define FREEINK_CAP_TEMP_HUMIDITY (FREEINK_DEVICE_STICKY)
#endif
#ifndef FREEINK_CAP_IMU
#define FREEINK_CAP_IMU \
  (FREEINK_DEVICE_X3 || FREEINK_DEVICE_STICKY || FREEINK_DEVICE_X4CLASSIC || FREEINK_DEVICE_WS397 || FREEINK_DEVICE_METALIO_EINK4 || \
   FREEINK_DEVICE_PICCO || FREEINK_DEVICE_PAPERMONO || FREEINK_DEVICE_METALIO_EINK4_PLUS)
#endif
// Consumer-triggered vibration output; independent of audio and input events.
#ifndef FREEINK_CAP_HAPTIC
#define FREEINK_CAP_HAPTIC (FREEINK_DEVICE_METALIO_EINK4 || FREEINK_DEVICE_METALIO_EINK4_PLUS)
#endif
// LEDC PWM buzzer (tone beeper). The Buzzer lib drives the AudioConfig.buzzer
// pin; on for boards that wire one (Sticky GPIO48, Murphy GPIO46, PaperS3
// GPIO21). Separate from FREEINK_CAP_AUDIO — a buzzer is a tone device, not a
// WAV/codec output.
#ifndef FREEINK_CAP_BUZZER
#define FREEINK_CAP_BUZZER \
  (FREEINK_DEVICE_STICKY || FREEINK_DEVICE_MURPHY || FREEINK_DEVICE_PAPERMONO || FREEINK_DEVICE_PAPERS3)
#endif
#ifndef FREEINK_CAP_LED
#define FREEINK_CAP_LED (FREEINK_DEVICE_M5 || FREEINK_DEVICE_PAPERMONO)
#endif
#ifndef FREEINK_CAP_NET_TLS13
#if defined(FREEINK_NET_WOLFSSL)
#define FREEINK_CAP_NET_TLS13 1
#else
#define FREEINK_CAP_NET_TLS13 0
#endif
#endif

// Place the facade framebuffer(s) in PSRAM (heap, MALLOC_CAP_SPIRAM) instead of
// internal DRAM on every build with PSRAM (BOARD_HAS_PSRAM). M5Paper v1.1, Paper
// Mono and Picco always have it: M5Paper's 63KB 540x960 framebuffer does not fit
// in the classic ESP32's internal DRAM alongside the firmware. Allocation falls
// back to internal DRAM when PSRAM is unavailable. Every bus reads the
// framebuffer with the CPU, so no transfer DMAs from PSRAM.
// (The prebuilt Arduino-ESP32 libs disable BSS-in-PSRAM, so this is a runtime
// heap allocation, not EXT_RAM_BSS_ATTR.)
#ifndef FREEINK_FB_PSRAM
#if defined(BOARD_HAS_PSRAM) || FREEINK_DEVICE_M5PAPER || FREEINK_DEVICE_PAPERMONO || FREEINK_DEVICE_PICCO
#define FREEINK_FB_PSRAM 1
#else
#define FREEINK_FB_PSRAM 0
#endif
#endif

// SD transport. Silkscreen (4-bit) and X4 Pro (1-bit) are wired for SDMMC; SdFat
// can't drive SDIO, so they get a native esp-idf SDMMC block device behind
// SDCardManager. Every other board stays on SdFat-over-SPI. The consumer's build
// must define USE_BLOCK_DEVICE_INTERFACE=1 for the SdFat FsVolume these mount on.
// Override with -DFREEINK_SD_SDMMC=0/1.
#ifndef FREEINK_SD_SDMMC
#define FREEINK_SD_SDMMC                                                                            \
  (FREEINK_DEVICE_SILKSCREEN || FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_X4CLASSIC || FREEINK_DEVICE_PAPERMONO || \
   FREEINK_DEVICE_MURPHY_M4 || FREEINK_DEVICE_WS397 || FREEINK_DEVICE_METALIO_EINK4 || FREEINK_DEVICE_PICCO || \
   FREEINK_DEVICE_METALIO_EINK4_PLUS)
#endif

// Serial log transport hint for consumer firmware. Boards can share the same MCU
// but expose logs differently: LilyGo T5 S3 is monitored over native USB CDC,
// while Sticky bring-up is more reliable through the IDF/ROM console path.
#define FREEINK_LOG_TRANSPORT_SERIAL 0
#define FREEINK_LOG_TRANSPORT_USB_CDC_WRITE 1
#define FREEINK_LOG_TRANSPORT_ROM_PRINTF 2
#ifndef FREEINK_LOG_TRANSPORT
#if FREEINK_DEVICE_LILYGO
#define FREEINK_LOG_TRANSPORT FREEINK_LOG_TRANSPORT_USB_CDC_WRITE
#elif FREEINK_DEVICE_STICKY
#define FREEINK_LOG_TRANSPORT FREEINK_LOG_TRANSPORT_ROM_PRINTF
#else
#define FREEINK_LOG_TRANSPORT FREEINK_LOG_TRANSPORT_SERIAL
#endif
#endif

// Bidirectional serial transport exposed by the board's physical USB-C port.
// Most boards route it through Arduino's selected Serial implementation, while
// Sticky's on-board WCH bridge is wired to UART0 instead of native USB CDC.
#if FREEINK_DEVICE_STICKY
#define FREEINK_SERIAL_HAS_TX_TIMEOUT 0
#else
#define FREEINK_SERIAL_HAS_TX_TIMEOUT (ARDUINO_USB_CDC_ON_BOOT)
#endif

// Board, BoardProfile, the pin/config structs and the NO_* defaults.
#include "BoardConfigTypes.h"

namespace BoardConfig {

#if FREEINK_DEVICE_STICKY
inline HardwareSerial& serialTransport() { return Serial0; }
#else
inline auto& serialTransport() { return Serial; }
#endif

}  // namespace BoardConfig

// --- Board profiles ------------------------------------------------------------
// One directory per board: boards/<vendor>/<model>/include/*Profile.h defines
// that board's profile(s) and its board-only constants in namespace BoardConfig.
// All are included unconditionally, so every profile name is visible to every
// build (MAX_FRAMEBUFFER_BYTES and host tests name unselected boards). Adding a
// board: add its include here, then the per-device lists in this file. See
// boards/README.md.
#include "../boards/boox/picco/include/BooxPiccoProfile.h"
#include "../boards/eego/a4/include/EegoA4Profile.h"
#include "../boards/lilygo/t5s3/include/LilygoT5S3Profile.h"
#include "../boards/m5stack/Paper/include/M5StackPaperProfile.h"
#include "../boards/m5stack/PaperColor/include/M5StackPaperColorProfile.h"
#include "../boards/m5stack/PaperMono/include/M5StackPaperMonoProfile.h"
#include "../boards/m5stack/PaperS3/include/M5StackPaperS3Profile.h"
#include "../boards/metalio/eink4/include/MetalioEink4Profile.h"
#include "../boards/metalio/eink4plus/include/MetalioEink4PlusProfile.h"
#include "../boards/murphy/M3/include/MurphyM3Profile.h"
#include "../boards/murphy/M4/include/MurphyM4Profile.h"
#include "../boards/oshw/onepagereader/include/OnepageReaderProfile.h"
#include "../boards/oshw/silkscreen/include/SilkscreenReaderProfile.h"
#include "../boards/seeed/reTerminalE1001/include/SeeedReTerminalE1001Profile.h"
#include "../boards/seeed/sticky/include/SeeedStickyProfile.h"
#include "../boards/waveshare/epaper_397/include/WaveshareEpaper397Profile.h"
#include "../boards/xteink/x3/include/XteinkX3Profile.h"
#include "../boards/xteink/x4/include/XteinkX4Profile.h"
#include "../boards/xteink/x4classic/include/XteinkX4ClassicProfile.h"
#include "../boards/xteink/x4pro/include/XteinkX4ProProfile.h"

namespace BoardConfig {

// Largest framebuffer (bytes) over the devices compiled into this build, derived
// from the profiles above. The display facade sizes its static framebuffer to
// this so one binary holds whichever panel is runtime-selected; a single-device
// build gets exactly that panel's size. Adding a device adds one term here — no
// device names leak into the display code.
constexpr uint32_t cmax(uint32_t a, uint32_t b) { return a > b ? a : b; }
constexpr uint32_t panelBytes(const BoardProfile& p) {
  return static_cast<uint32_t>(p.displayWidth / 8) * p.displayHeight;
}
constexpr uint32_t MAX_FRAMEBUFFER_BYTES = cmax(
    cmax(cmax(FREEINK_DEVICE_X4 ? panelBytes(XTEINK_X4) : 0u, FREEINK_DEVICE_X3 ? panelBytes(XTEINK_X3) : 0u),
         cmax(FREEINK_DEVICE_M5 ? panelBytes(M5STACK_PAPER_COLOR) : 0u,
              FREEINK_DEVICE_MURPHY ? panelBytes(MURPHY_M3) : 0u)),
    cmax(cmax(cmax(FREEINK_DEVICE_SILKSCREEN ? panelBytes(SILKSCREEN) : 0u,
                   FREEINK_DEVICE_LILYGO ? panelBytes(LILYGO_T5S3) : 0u),
              cmax(FREEINK_DEVICE_M5PAPER ? panelBytes(M5PAPER_V11) : 0u,
                   cmax(FREEINK_DEVICE_X4PRO ? panelBytes(XTEINK_X4_PRO) : 0u,
                        FREEINK_DEVICE_X4CLASSIC ? panelBytes(XTEINK_X4_CLASSIC) : 0u))),
         cmax(cmax(FREEINK_DEVICE_STICKY ? panelBytes(STICKY) : 0u,
                   FREEINK_DEVICE_PAPERMONO ? panelBytes(PAPER_MONO) : 0u),
              cmax(cmax(FREEINK_DEVICE_PAPERS3 ? panelBytes(M5PAPER_S3) : 0u,
                        FREEINK_DEVICE_MURPHY_M4 ? panelBytes(MURPHY_M4) : 0u),
                   cmax(cmax(FREEINK_DEVICE_EEGO_A4 ? panelBytes(EEGO_A4) : 0u,
                             FREEINK_DEVICE_ONEPAGE ? panelBytes(ONEPAGE) : 0u),
                        cmax(FREEINK_DEVICE_WS397 ? panelBytes(WS_EPAPER_397) : 0u,
                             cmax(FREEINK_DEVICE_METALIO_EINK4 ? panelBytes(METALIO_EINK4) : 0u,
                                  cmax(FREEINK_DEVICE_PICCO ? panelBytes(PICCO) : 0u,
                                       cmax(FREEINK_DEVICE_METALIO_EINK4_PLUS ? panelBytes(METALIO_EINK4_PLUS) : 0u,
                                            FREEINK_DEVICE_E1001 ? panelBytes(SEEED_E1001) : 0u)))))))));

// Compile-time default device — the profile ACTIVE starts as. With a single
// device in the build this is the only device; with several same-MCU devices it
// is the boot default until the consumer calls selectDevice().
#if FREEINK_DEVICE_METALIO_EINK4
constexpr BoardProfile DEFAULT_DEVICE = METALIO_EINK4;
#elif FREEINK_DEVICE_METALIO_EINK4_PLUS
constexpr BoardProfile DEFAULT_DEVICE = METALIO_EINK4_PLUS;
#elif FREEINK_DEVICE_E1001
constexpr BoardProfile DEFAULT_DEVICE = SEEED_E1001;
#elif FREEINK_DEVICE_WS397
constexpr BoardProfile DEFAULT_DEVICE = WS_EPAPER_397;
#elif FREEINK_DEVICE_PICCO
constexpr BoardProfile DEFAULT_DEVICE = PICCO;
#elif FREEINK_DEVICE_ONEPAGE
constexpr BoardProfile DEFAULT_DEVICE = ONEPAGE;
#elif FREEINK_DEVICE_PAPERMONO
constexpr BoardProfile DEFAULT_DEVICE = PAPER_MONO;
#elif FREEINK_DEVICE_EEGO_A4
constexpr BoardProfile DEFAULT_DEVICE = EEGO_A4;
#elif FREEINK_DEVICE_M5
constexpr BoardProfile DEFAULT_DEVICE = M5STACK_PAPER_COLOR;
#elif FREEINK_DEVICE_MURPHY_M4
constexpr BoardProfile DEFAULT_DEVICE = MURPHY_M4;
#elif FREEINK_DEVICE_MURPHY
constexpr BoardProfile DEFAULT_DEVICE = MURPHY_M3;
#elif FREEINK_DEVICE_SILKSCREEN
constexpr BoardProfile DEFAULT_DEVICE = SILKSCREEN;
#elif FREEINK_DEVICE_LILYGO
constexpr BoardProfile DEFAULT_DEVICE = LILYGO_T5S3;
#elif FREEINK_DEVICE_M5PAPER
constexpr BoardProfile DEFAULT_DEVICE = M5PAPER_V11;
#elif FREEINK_DEVICE_PAPERS3
constexpr BoardProfile DEFAULT_DEVICE = M5PAPER_S3;
#elif FREEINK_DEVICE_STICKY
constexpr BoardProfile DEFAULT_DEVICE = STICKY;
#elif FREEINK_DEVICE_X4PRO
constexpr BoardProfile DEFAULT_DEVICE = XTEINK_X4_PRO;
#elif FREEINK_DEVICE_X4CLASSIC
constexpr BoardProfile DEFAULT_DEVICE = XTEINK_X4_CLASSIC;
#elif FREEINK_DEVICE_X3 && !FREEINK_DEVICE_X4
constexpr BoardProfile DEFAULT_DEVICE = XTEINK_X3;  // X3-only binary
#else
// X4-only or the dual X3+X4 C3 binary: boot as X4, runtime-swap to X3 on detect.
constexpr BoardProfile DEFAULT_DEVICE = XTEINK_X4;
#endif

// True when this build compiles InputManager's driver for `c` (FREEINK_TOUCH_*).
constexpr bool touchDriverCompiled(TouchController c) {
  switch (c) {
    case TouchController::None:
      return true;
    case TouchController::Chsc6x:
      return FREEINK_TOUCH_CHSC6X;
    case TouchController::Gt911:
      return FREEINK_TOUCH_GT911;
    case TouchController::Ft5x06:
      return FREEINK_TOUCH_FT5X06;
    case TouchController::Ft6336u:
      return FREEINK_TOUCH_FT6336U;
    case TouchController::Gslx680:
      return FREEINK_TOUCH_GSLX680;
    case TouchController::Cst816s:
      return FREEINK_TOUCH_CST816S;
    case TouchController::Tma525c:
      return FREEINK_TOUCH_TMA525C;
  }
  return false;
}

// Every profile selectDevice() can make ACTIVE in this build must find its touch
// driver compiled in. A device listed here with a touchless profile still gets
// its line, so a profile that later gains a controller is checked too. Builds
// with FREEINK_CAP_TOUCH=0 drop touch outright (InputManager::hasTouch() is false).
#if FREEINK_CAP_TOUCH
#define FREEINK_CHECK_TOUCH_DRIVER(device, profile)                         \
  static_assert(!(device) || touchDriverCompiled(profile.touch.controller), \
                #profile ".touch.controller has no InputManager driver in this build (see FREEINK_TOUCH_*)")
FREEINK_CHECK_TOUCH_DRIVER(FREEINK_DEVICE_X4, XTEINK_X4);
FREEINK_CHECK_TOUCH_DRIVER(FREEINK_DEVICE_X3, XTEINK_X3);
FREEINK_CHECK_TOUCH_DRIVER(FREEINK_DEVICE_X3, XTEINK_X3_UC8279);
FREEINK_CHECK_TOUCH_DRIVER(FREEINK_DEVICE_M5, M5STACK_PAPER_COLOR);
FREEINK_CHECK_TOUCH_DRIVER(FREEINK_DEVICE_MURPHY, MURPHY_M3);
FREEINK_CHECK_TOUCH_DRIVER(FREEINK_DEVICE_MURPHY_M4, MURPHY_M4);
FREEINK_CHECK_TOUCH_DRIVER(FREEINK_DEVICE_SILKSCREEN, SILKSCREEN);
FREEINK_CHECK_TOUCH_DRIVER(FREEINK_DEVICE_LILYGO, LILYGO_T5S3);
FREEINK_CHECK_TOUCH_DRIVER(FREEINK_DEVICE_M5PAPER, M5PAPER_V11);
FREEINK_CHECK_TOUCH_DRIVER(FREEINK_DEVICE_STICKY, STICKY);
FREEINK_CHECK_TOUCH_DRIVER(FREEINK_DEVICE_X4PRO, XTEINK_X4_PRO);
FREEINK_CHECK_TOUCH_DRIVER(FREEINK_DEVICE_X4CLASSIC, XTEINK_X4_CLASSIC);
FREEINK_CHECK_TOUCH_DRIVER(FREEINK_DEVICE_PAPERMONO, PAPER_MONO);
FREEINK_CHECK_TOUCH_DRIVER(FREEINK_DEVICE_PAPERS3, M5PAPER_S3);
FREEINK_CHECK_TOUCH_DRIVER(FREEINK_DEVICE_EEGO_A4, EEGO_A4);
FREEINK_CHECK_TOUCH_DRIVER(FREEINK_DEVICE_ONEPAGE, ONEPAGE);
FREEINK_CHECK_TOUCH_DRIVER(FREEINK_DEVICE_METALIO_EINK4, METALIO_EINK4);
FREEINK_CHECK_TOUCH_DRIVER(FREEINK_DEVICE_WS397, WS_EPAPER_397);
FREEINK_CHECK_TOUCH_DRIVER(FREEINK_DEVICE_PICCO, PICCO);
FREEINK_CHECK_TOUCH_DRIVER(FREEINK_DEVICE_METALIO_EINK4_PLUS, METALIO_EINK4_PLUS);
FREEINK_CHECK_TOUCH_DRIVER(1, DEFAULT_DEVICE);  // a device missing above still boots as this
#undef FREEINK_CHECK_TOUCH_DRIVER
#endif

// Runtime-active profile. Defaults to DEFAULT_DEVICE — identical to the old
// compile-time behavior when only one device is in the build. A consumer that
// ships multiple same-MCU devices in one binary calls selectDevice() after its
// own hardware detection, before any pin is used.
inline BoardProfile ACTIVE = DEFAULT_DEVICE;

inline void holdPowerRails();  // defined below; used by selectDevice()
inline void releaseSdRail();   // defined below; used by holdPowerRails()

// Set ACTIVE to one of the devices compiled into this build. Returns false (and
// leaves ACTIVE unchanged) if `which` was not included via -DFREEINK_DEVICE_*.
inline bool selectDevice(Board which) {
  switch (which) {
#if FREEINK_DEVICE_X4
    case Board::XteinkX4:
      ACTIVE = XTEINK_X4;
      break;
#endif
#if FREEINK_DEVICE_X3
    case Board::XteinkX3:
      ACTIVE = XTEINK_X3;
      break;
    case Board::XteinkX3Uc8279:
      ACTIVE = XTEINK_X3_UC8279;
      break;
#endif
#if FREEINK_DEVICE_M5
    case Board::M5StackPaperColor:
      ACTIVE = M5STACK_PAPER_COLOR;
      break;
#endif
#if FREEINK_DEVICE_MURPHY
    case Board::MurphyM3:
      ACTIVE = MURPHY_M3;
      break;
#endif
#if FREEINK_DEVICE_MURPHY_M4
    case Board::MurphyM4:
      ACTIVE = MURPHY_M4;
      break;
#endif
#if FREEINK_DEVICE_SILKSCREEN
    case Board::Silkscreen:
      ACTIVE = SILKSCREEN;
      break;
#endif
#if FREEINK_DEVICE_LILYGO
    case Board::LilyGoT5S3:
      ACTIVE = LILYGO_T5S3;
      break;
#endif
#if FREEINK_DEVICE_M5PAPER
    case Board::M5PaperV11:
      ACTIVE = M5PAPER_V11;
      break;
#endif
#if FREEINK_DEVICE_STICKY
    case Board::Sticky:
      ACTIVE = STICKY;
      break;
#endif
#if FREEINK_DEVICE_X4PRO
    case Board::XteinkX4Pro:
      ACTIVE = XTEINK_X4_PRO;
      break;
#endif
#if FREEINK_DEVICE_X4CLASSIC
    case Board::XteinkX4Classic:
      ACTIVE = XTEINK_X4_CLASSIC;
      break;
#endif
#if FREEINK_DEVICE_PAPERMONO
    case Board::PaperMono:
      ACTIVE = PAPER_MONO;
      return true;
#endif
#if FREEINK_DEVICE_PAPERS3
    case Board::M5PaperS3:
      ACTIVE = M5PAPER_S3;
      break;
#endif
#if FREEINK_DEVICE_EEGO_A4
    case Board::EegoA4:
      ACTIVE = EEGO_A4;
      break;
#endif
#if FREEINK_DEVICE_ONEPAGE
    case Board::OnePage:
      ACTIVE = ONEPAGE;
      break;
#endif
#if FREEINK_DEVICE_METALIO_EINK4
    case Board::MetalioEInk4:
      ACTIVE = METALIO_EINK4;
      break;
#endif
#if FREEINK_DEVICE_WS397
    case Board::WsEpaper397:
      ACTIVE = WS_EPAPER_397;
      break;
#endif
#if FREEINK_DEVICE_PICCO
    case Board::Picco:
      ACTIVE = PICCO;
      break;
#endif
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    case Board::MetalioEInk4Plus:
      ACTIVE = METALIO_EINK4_PLUS;
      break;
#endif
#if FREEINK_DEVICE_E1001
    case Board::SeeedE1001:
      ACTIVE = SEEED_E1001;
      break;
#endif
    default:
      return false;
  }
  // Runtime-selected boards resolve after the consumer's first-thing-in-setup()
  // holdPowerRails() call (the dual X3+X4 binary boots with the X4 profile and
  // detects the real board here), so re-assert the selected board's latch pins
  // now that they are known.
  holdPowerRails();
  return true;
}

inline bool isM5StackPaperColor() { return ACTIVE.board == Board::M5StackPaperColor; }
inline bool isMurphyM3() { return ACTIVE.board == Board::MurphyM3; }
inline bool isSilkscreen() { return ACTIVE.board == Board::Silkscreen; }
[[deprecated("renamed to isSilkscreen()")]] inline bool isDeLink() { return isSilkscreen(); }
inline bool isM5PaperV11() { return ACTIVE.board == Board::M5PaperV11; }
inline bool isM5PaperS3() { return ACTIVE.board == Board::M5PaperS3; }
inline bool isSticky() { return ACTIVE.board == Board::Sticky; }
inline bool isX4Pro() { return ACTIVE.board == Board::XteinkX4Pro; }
inline bool isX4Classic() { return ACTIVE.board == Board::XteinkX4Classic; }
inline bool isPaperMono() { return ACTIVE.board == Board::PaperMono; }
inline bool isEegoA4() { return ACTIVE.board == Board::EegoA4; }
inline bool isMetalioEInk4() { return ACTIVE.board == Board::MetalioEInk4; }
inline bool isMetalioEInk4Plus() { return ACTIVE.board == Board::MetalioEInk4Plus; }
inline bool isOnePage() { return ACTIVE.board == Board::OnePage; }
inline bool isWsEpaper397() { return ACTIVE.board == Board::WsEpaper397; }
inline bool isPicco() { return ACTIVE.board == Board::Picco; }
inline bool isSeeedE1001() { return ACTIVE.board == Board::SeeedE1001; }
inline bool hasTouch() { return ACTIVE.touch.controller != TouchController::None; }
inline bool hasHomeKey() { return ACTIVE.touch.hasHomeKey; }
// Front Left/Right keys. Their absence means a side rocker (three side keys +
// BOOT, e.g. the Waveshare 3.97) rather than a row of keys under the screen, so
// there is no second axis for a key grid and no front-button row to label.
// A single-pin ADC ladder (OnePage) carries Left/Right without per-key pins.
inline bool hasHorizontalKeys() {
  return ACTIVE.input.left != PIN_UNASSIGNED || ACTIVE.input.right != PIN_UNASSIGNED ||
         ACTIVE.input.adcLadderPin != PIN_UNASSIGNED;
}
inline bool hasPwmFrontlight() { return ACTIVE.frontlight.gpio != PIN_UNASSIGNED || ACTIVE.frontlight.viaPm1Pwm; }
inline bool hasI2cFrontlight() { return ACTIVE.i2cFrontlight.controller != I2cFrontlightController::None; }
inline bool hasColorTemperatureFrontlight() {
  return (ACTIVE.frontlight.gpio != PIN_UNASSIGNED && ACTIVE.frontlight.gpioWarm != PIN_UNASSIGNED) ||
         ACTIVE.i2cFrontlight.controller == I2cFrontlightController::Lm3630a ||
         ACTIVE.i2cFrontlight.controller == I2cFrontlightController::PiccoDualLed;
}
inline bool hasAudio() { return ACTIVE.audio.output != AudioOutput::None; }

// Safety guard: a power-latch pin must never coincide with a display or SDMMC
// bus pin. A latch is driven hard HIGH (asserted) or LOW (power-off) and held
// across sleep — if that pin is really, say, the display CS (GPIO13 on the X4
// Pro) or an SDMMC line, asserting the "latch" would clobber the bus. This
// catches a mis-set profile or an X4-vs-X4Pro config mixup before it drives the
// wrong pin. (The GPIO13 battery latch is correct on the C3 X4, where 13 is not
// a bus pin; on the X4 Pro 13 is the display CS, so a latch there is rejected.)
inline bool latchConflictsWithBus(int8_t pin) {
  if (pin < 0) return false;
  const DisplayPins& d = ACTIVE.display;
  if (pin == d.sclk || pin == d.mosi || pin == d.cs || pin == d.dc || pin == d.rst || pin == d.busy) return true;
  const SdmmcPins& s = ACTIVE.sdmmc;
  if (s.busWidth != 0 && (pin == s.clk || pin == s.cmd || pin == s.d0 || pin == s.d1 || pin == s.d2 || pin == s.d3)) {
    return true;
  }
  return false;
}

// Release any pad hold left by deep sleep and drive `pin` to `level` as an output.
// Picco: the level and mode are set while the hold still freezes the pad, so a
// held pin goes straight to `level`. Releasing first lets it float and dip LOW
// before reaching `level`, which drops the keep-alive latch and cuts power on wake.
inline void driveReleasingHold(int8_t pin, uint8_t level) {
  if (pin < 0) return;
  const auto g = static_cast<gpio_num_t>(pin);
#if FREEINK_DEVICE_PICCO
  gpio_set_level(g, level);
  pinMode(pin, OUTPUT);
  digitalWrite(pin, level);
  gpio_hold_dis(g);
#else
  gpio_hold_dis(g);
  pinMode(pin, OUTPUT);
  digitalWrite(pin, level);
#endif
}

// Assert the board's power-rail latch pins. Battery-latched boards (e.g. the
// Sticky) must call this first thing in setup() or the board powers off when
// the user releases the power button. Releasing the pins (driving them LOW)
// is a software power-off. No-op on boards without a latch.
inline void holdPowerRails() {
#if FREEINK_DEVICE_METALIO_EINK4
  if (isMetalioEInk4()) freeink::metalio::ensureBooted();
#endif
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (isMetalioEInk4Plus()) freeink::metalioplus::ensureBooted();
#endif
  for (const int8_t pin : {ACTIVE.power.latch0, ACTIVE.power.latch1}) {
    if (pin < 0) continue;
    if (latchConflictsWithBus(pin)) {
      // Refuse to drive a bus pin as a latch — see latchConflictsWithBus().
#if defined(ENABLE_SERIAL_LOG)
      // esp_rom_printf, not Serial: this runs first thing in setup(), before
      // USB CDC enumerates, and consumers deprecate Serial.printf in headers.
      esp_rom_printf("[BOARD] power latch pin %d collides with a display/SD bus pin; skipping\n", pin);
#endif
      continue;
    }
    // A sleep or power-off hold survives a reset and a USB-powered deep-sleep
    // wake; a latch held HIGH must not dip while that hold is released.
    driveReleasingHold(pin, HIGH);
  }
  // Charger enable (see PowerConfig::chargeEnable). Held with gpio_hold_en so the
  // level survives esp_sleep_config_gpio_isolate() and deep sleep (PowerManager
  // calls gpio_deep_sleep_hold_en() before sleeping) — the charger must stay
  // enabled whether the firmware is awake or asleep.
  if (const int8_t ce = ACTIVE.power.chargeEnable; ce >= 0 && !latchConflictsWithBus(ce)) {
    driveReleasingHold(ce, ACTIVE.power.chargeEnableActiveHigh ? HIGH : LOW);
    gpio_hold_en(static_cast<gpio_num_t>(ce));
  }
#if FREEINK_DEVICE_PICCO
  // Picco: the GPIO0 enable carried as sd.powerEnable also feeds peripherals the
  // sensor bus needs. Stock turns it on in its power-manager begin, before the
  // RTC/IMU init (FUN_42011a00 -> FUN_420094f4); waiting for the SD mount left
  // the RTC unpowered (NACK) at probe time.
  if (isPicco()) releaseSdRail();
#endif
}

// Rescue the SD power rail before first display use. A previous firmware's
// sleep path may have latched the rail off with gpio_hold_en — a state that
// survives reset and reflashing — and on boards where SD shares the display's
// SPI bus an unpowered card clamps SCLK/MOSI so the panel never hears a
// command. Releases the hold, powers the card, and deselects its CS.
// SDCardManager::begin() does this itself; apps that skip SD should call this
// once before display.begin(). No-op on boards without a switched SD rail.
inline void releaseSdRail() {
  // ON level: HIGH for active-high rails, LOW for the active-low ones (X4 Pro's
  // GPIO5 powers the card while held LOW).
  driveReleasingHold(ACTIVE.sd.powerEnable, ACTIVE.sd.powerActiveHigh ? HIGH : LOW);
  if (ACTIVE.sd.cs >= 0) {
    pinMode(ACTIVE.sd.cs, OUTPUT);
    digitalWrite(ACTIVE.sd.cs, HIGH);
  }
}
inline bool hasMic() { return ACTIVE.mic.input != MicInput::None; }
inline bool hasHaptics() { return ACTIVE.haptic.gpio != PIN_UNASSIGNED; }
inline bool hasBuzzer() { return ACTIVE.audio.buzzer != PIN_UNASSIGNED; }
inline bool hasRtc() { return ACTIVE.sensors.rtcAddr != 0; }
inline bool hasTempHumidity() { return ACTIVE.sensors.tempHumidityAddr != 0; }
inline bool hasImu() { return ACTIVE.sensors.imuAddr != 0; }
inline bool hasLeds() { return ACTIVE.leds.data != PIN_UNASSIGNED && ACTIVE.leds.count > 0; }

}  // namespace BoardConfig
