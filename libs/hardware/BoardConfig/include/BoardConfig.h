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

// Each board header in boards/ (listed in boards/BoardList.h) normalizes its own
// FREEINK_DEVICE_<NAME> flag to 0/1 and, when that flag is set, states what the
// board needs: its MCU family, its panel drivers, and FREEINK_BOARD_* facts
// (touch controller, frontlight, RTC, ...). The sections below turn those into
// this build's flags; a build overrides any default with -D.
#include "../boards/BoardList.h"

// --- 2) Coherence: exactly one MCU family, at least one device ---------------
// Each device belongs to one MCU family; a binary targets exactly one. X3/X4 are
// ESP32-C3; M5 PaperColor/Murphy/Silkscreen/LilyGo are ESP32-S3; M5Paper v1.1 is the
// classic ESP32 (ESP32-D0WDQ6); OnePage is ESP32-C61; Metalio E-Ink4-Plus is
// ESP32-S31. The families differ in deep-sleep wakeup, SPI peripheral count, and
// toolchain, so they never share a binary.
#ifndef FREEINK_MCU_C3
#define FREEINK_MCU_C3 0
#endif
#ifndef FREEINK_MCU_C61
#define FREEINK_MCU_C61 0
#endif
#ifndef FREEINK_MCU_S3
#define FREEINK_MCU_S3 0
#endif
#ifndef FREEINK_MCU_ESP32
#define FREEINK_MCU_ESP32 0
#endif
#ifndef FREEINK_MCU_S31
#define FREEINK_MCU_S31 0
#endif
#if (FREEINK_MCU_C3 + FREEINK_MCU_C61 + FREEINK_MCU_S3 + FREEINK_MCU_ESP32 + FREEINK_MCU_S31) == 0
#error \
    "FreeInk: no device selected. Pass at least one -DFREEINK_DEVICE_<NAME> in your build env — the boards are listed in boards/BoardList.h; see platformio.sample.ini."
#endif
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
#ifndef FREEINK_DRIVER_SSD1677
#define FREEINK_DRIVER_SSD1677 0
#endif
#ifndef FREEINK_DRIVER_UC8253_X3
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
#ifndef FREEINK_DRIVER_UC8279
#define FREEINK_DRIVER_UC8279 0
#endif
#ifndef FREEINK_DRIVER_UC8179
#define FREEINK_DRIVER_UC8179 0
#endif
#ifndef FREEINK_DRIVER_UC8279_X4
#define FREEINK_DRIVER_UC8279_X4 0
#endif
// M5 PaperColor has two interchangeable display backends: the fast hand-rolled
// ED2208 driver (default), or M5's official M5GFX/M5Unified path (opt in with
// -DFREEINK_M5_OFFICIAL=1, which pulls the M5 libraries — see platformio.sample).
#ifndef FREEINK_DRIVER_ED2208
#define FREEINK_DRIVER_ED2208 0
#endif
#ifndef FREEINK_DRIVER_M5_OFFICIAL
#define FREEINK_DRIVER_M5_OFFICIAL 0
#endif
#ifndef FREEINK_DRIVER_UC8253_MURPHY
#define FREEINK_DRIVER_UC8253_MURPHY 0
#endif
// LilyGo T5 S3 and M5Stack PaperS3: raw-parallel ED047TC1 via LovyanGFX (M5GFX).
// External-bus driver; each board injects its own bus pins/power in an
// LgfxEpdConfig (PaperS3's rails are plain GPIOs, LilyGo's ride a PMIC+expander).
#ifndef FREEINK_DRIVER_LGFX_EPD
#define FREEINK_DRIVER_LGFX_EPD 0
#endif
// M5Paper v1.1: ED047TC1 behind an IT8951E timing controller (its own framebuffer
// SRAM, 16-bit-word SPI with MISO reads). The driver owns its SPI end to end.
#ifndef FREEINK_DRIVER_IT8951
#define FREEINK_DRIVER_IT8951 0
#endif
#ifndef FREEINK_DRIVER_PAPER_MONO
#define FREEINK_DRIVER_PAPER_MONO 0
#endif
// EEGO Reader A4: UC8279C (768x552), UC81xx KW-family sibling of the UC8279 X4 driver.
// Seeed reTerminal E1001: 7.5" 800x480 UC8179, own compact driver (not the X4-family one).
#ifndef FREEINK_DRIVER_UC8179_E1001
#define FREEINK_DRIVER_UC8179_E1001 0
#endif
#ifndef FREEINK_DRIVER_UC8279C
#define FREEINK_DRIVER_UC8279C 0
#endif
// Metalio E-Ink4-Plus: raw-parallel E0470A14-AF (1216x684) driven by the EPDiy
// core (libs/display/epdiy submodule, LGPL-3.0) on the S31 LCD peripheral. External bus.
#ifndef FREEINK_DRIVER_EPDIY
#define FREEINK_DRIVER_EPDIY 0
#endif

// --- 4) Derive default capabilities (override with -DFREEINK_CAP_*=0/1) -------
// FREEINK_BOARD_* facts no selected board set are 0.
#ifndef FREEINK_BOARD_AUDIO
#define FREEINK_BOARD_AUDIO 0
#endif
#ifndef FREEINK_BOARD_BATTERY_I2C_GAUGE
#define FREEINK_BOARD_BATTERY_I2C_GAUGE 0
#endif
#ifndef FREEINK_BOARD_BUZZER
#define FREEINK_BOARD_BUZZER 0
#endif
#ifndef FREEINK_BOARD_COLOR
#define FREEINK_BOARD_COLOR 0
#endif
#ifndef FREEINK_BOARD_FB_PSRAM
#define FREEINK_BOARD_FB_PSRAM 0
#endif
#ifndef FREEINK_BOARD_FRONTLIGHT
#define FREEINK_BOARD_FRONTLIGHT 0
#endif
#ifndef FREEINK_BOARD_HAPTIC
#define FREEINK_BOARD_HAPTIC 0
#endif
#ifndef FREEINK_BOARD_IMU_BMI270
#define FREEINK_BOARD_IMU_BMI270 0
#endif
#ifndef FREEINK_BOARD_IMU_LSM6DS3
#define FREEINK_BOARD_IMU_LSM6DS3 0
#endif
#ifndef FREEINK_BOARD_IMU_QMI8658
#define FREEINK_BOARD_IMU_QMI8658 0
#endif
#ifndef FREEINK_BOARD_IMU_SC7A20H
#define FREEINK_BOARD_IMU_SC7A20H 0
#endif
// A selected board names any IMU.
#define FREEINK_BOARD_IMU                                                                      \
  (FREEINK_BOARD_IMU_BMI270 || FREEINK_BOARD_IMU_LSM6DS3 || FREEINK_BOARD_IMU_QMI8658 || \
   FREEINK_BOARD_IMU_SC7A20H)
#ifndef FREEINK_BOARD_LED
#define FREEINK_BOARD_LED 0
#endif
#ifndef FREEINK_BOARD_METALIO_AUDIO_MODULE
#define FREEINK_BOARD_METALIO_AUDIO_MODULE 0
#endif
#ifndef FREEINK_BOARD_MIC
#define FREEINK_BOARD_MIC 0
#endif
#ifndef FREEINK_BOARD_RTC
#define FREEINK_BOARD_RTC 0
#endif
// Compile in the lock that serializes I2C transfers across tasks (I2cBusLock.h). It
// starts working only when the board's code also calls freeink::enableI2cBusLock().
// Off by default: boards turn it on once their background-task I2C use has been tested.
#ifndef FREEINK_BOARD_I2C_BUS_LOCK
#define FREEINK_BOARD_I2C_BUS_LOCK 0
#endif
#ifndef FREEINK_BOARD_SD_SDMMC
#define FREEINK_BOARD_SD_SDMMC 0
#endif
#ifndef FREEINK_BOARD_TEMP_HUMIDITY
#define FREEINK_BOARD_TEMP_HUMIDITY 0
#endif
#ifndef FREEINK_BOARD_TOUCH_CHSC6X
#define FREEINK_BOARD_TOUCH_CHSC6X 0
#endif
#ifndef FREEINK_BOARD_TOUCH_CST816S
#define FREEINK_BOARD_TOUCH_CST816S 0
#endif
#ifndef FREEINK_BOARD_TOUCH_FT5X06
#define FREEINK_BOARD_TOUCH_FT5X06 0
#endif
#ifndef FREEINK_BOARD_TOUCH_FT6336U
#define FREEINK_BOARD_TOUCH_FT6336U 0
#endif
#ifndef FREEINK_BOARD_TOUCH_GSLX680
#define FREEINK_BOARD_TOUCH_GSLX680 0
#endif
#ifndef FREEINK_BOARD_TOUCH_GT911
#define FREEINK_BOARD_TOUCH_GT911 0
#endif
#ifndef FREEINK_BOARD_TOUCH_TMA525C
#define FREEINK_BOARD_TOUCH_TMA525C 0
#endif
// A selected board names any touch controller.
#define FREEINK_BOARD_TOUCH                                                                 \
  (FREEINK_BOARD_TOUCH_CHSC6X || FREEINK_BOARD_TOUCH_CST816S || FREEINK_BOARD_TOUCH_FT5X06 || \
   FREEINK_BOARD_TOUCH_FT6336U || FREEINK_BOARD_TOUCH_GSLX680 || FREEINK_BOARD_TOUCH_GT911 || \
   FREEINK_BOARD_TOUCH_TMA525C)
#ifndef FREEINK_BOARD_WARMLIGHT
#define FREEINK_BOARD_WARMLIGHT 0
#endif
// Every device whose profile has a touch controller. Adding a touch device or
// controller: follow the checklist in docs/adding-a-touch-controller.md.
#define FREEINK_TOUCH_DEVICE_SELECTED FREEINK_BOARD_TOUCH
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
#ifndef FREEINK_TOUCH_CHSC6X
#define FREEINK_TOUCH_CHSC6X (FREEINK_CAP_TOUCH && (FREEINK_TOUCH_ALL_DRIVERS || FREEINK_BOARD_TOUCH_CHSC6X))
#endif
#ifndef FREEINK_TOUCH_GT911
#define FREEINK_TOUCH_GT911 (FREEINK_CAP_TOUCH && (FREEINK_TOUCH_ALL_DRIVERS || FREEINK_BOARD_TOUCH_GT911))
#endif
#ifndef FREEINK_TOUCH_FT5X06
#define FREEINK_TOUCH_FT5X06 (FREEINK_CAP_TOUCH && (FREEINK_TOUCH_ALL_DRIVERS || FREEINK_BOARD_TOUCH_FT5X06))
#endif
#ifndef FREEINK_TOUCH_FT6336U
#define FREEINK_TOUCH_FT6336U (FREEINK_CAP_TOUCH && (FREEINK_TOUCH_ALL_DRIVERS || FREEINK_BOARD_TOUCH_FT6336U))
#endif
#ifndef FREEINK_TOUCH_GSLX680
#define FREEINK_TOUCH_GSLX680 (FREEINK_CAP_TOUCH && (FREEINK_TOUCH_ALL_DRIVERS || FREEINK_BOARD_TOUCH_GSLX680))
#endif
#ifndef FREEINK_TOUCH_CST816S
#define FREEINK_TOUCH_CST816S (FREEINK_CAP_TOUCH && (FREEINK_TOUCH_ALL_DRIVERS || FREEINK_BOARD_TOUCH_CST816S))
#endif
#ifndef FREEINK_TOUCH_TMA525C
#define FREEINK_TOUCH_TMA525C (FREEINK_CAP_TOUCH && (FREEINK_TOUCH_ALL_DRIVERS || FREEINK_BOARD_TOUCH_TMA525C))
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
#define FREEINK_CAP_FRONTLIGHT FREEINK_BOARD_FRONTLIGHT
#endif
// Warm/cool color-temperature frontlight: a second warm PWM channel on top of
// the brightness one (FrontlightConfig::gpioWarm). Sub-capability of
// FREEINK_CAP_FRONTLIGHT — gates the warmth UI/settings out of single-channel
// builds (Paper Mono, Silkscreen, Murphy, LilyGo). Within a multi-device build
// the profile's gpioWarm stays the runtime truth (hasColorTemperature()).
#ifndef FREEINK_CAP_WARMLIGHT
#define FREEINK_CAP_WARMLIGHT FREEINK_BOARD_WARMLIGHT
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
#define FREEINK_BATTERY_I2C_GAUGE FREEINK_BOARD_BATTERY_I2C_GAUGE
#endif
#ifndef FREEINK_CAP_COLOR
#define FREEINK_CAP_COLOR FREEINK_BOARD_COLOR
#endif
#ifndef FREEINK_CAP_AUDIO
#define FREEINK_CAP_AUDIO FREEINK_BOARD_AUDIO
#endif
// The UART-controlled external audio module (BH1098G). Both Metalio boards use
// it and share one driver; they differ only in pins, UART instance and which
// board helper owns the amplifier. Guard the module paths with this, never with
// a single board, or the other board silently compiles the generic I2S master
// path and fights the module for BCLK and WS.
#ifndef FREEINK_METALIO_AUDIO_MODULE
#define FREEINK_METALIO_AUDIO_MODULE FREEINK_BOARD_METALIO_AUDIO_MODULE
#endif
// Microphone capture (PDM or module I2S). Separate from FREEINK_CAP_AUDIO (output): the
// Sticky has a PDM mic but no output codec. The Microphone lib compiles its
// capture path only when this is set; otherwise it links stub bodies.
#ifndef FREEINK_CAP_MIC
#define FREEINK_CAP_MIC FREEINK_BOARD_MIC
#endif
// On-board I2C sensors. Each lib (Rtc / EnvironmentSensor / Imu) compiles its
// I2C driver only when its flag is set; otherwise it links stub bodies.
#ifndef FREEINK_CAP_RTC
#define FREEINK_CAP_RTC FREEINK_BOARD_RTC
#endif
#ifndef FREEINK_CAP_TEMP_HUMIDITY
#define FREEINK_CAP_TEMP_HUMIDITY FREEINK_BOARD_TEMP_HUMIDITY
#endif
#ifndef FREEINK_CAP_IMU
#define FREEINK_CAP_IMU FREEINK_BOARD_IMU
#endif
// IMU drivers, one flag per BoardConfig::ImuType, as FREEINK_TOUCH_* does for touch. Imu
// dispatches on ACTIVE.sensors.imuType at runtime, so without these an IMU build carries every
// part's driver, the BMI270's 8 KiB configuration file among them. Each flag is 1 when a selected
// device's profile names that part. Override any with -DFREEINK_IMU_<PART>=0/1: switching off a
// part a selected profile needs fails the static_asserts after DEFAULT_DEVICE. An IMU build whose
// selected profiles name no part (CAP_IMU forced on) keeps every driver;
// -DFREEINK_IMU_ALL_DRIVERS=1 forces that anywhere.
#ifndef FREEINK_IMU_ALL_DRIVERS
#define FREEINK_IMU_ALL_DRIVERS (!FREEINK_BOARD_IMU)
#endif
#ifndef FREEINK_IMU_QMI8658
#define FREEINK_IMU_QMI8658 (FREEINK_CAP_IMU && (FREEINK_IMU_ALL_DRIVERS || FREEINK_BOARD_IMU_QMI8658))
#endif
#ifndef FREEINK_IMU_LSM6DS3
#define FREEINK_IMU_LSM6DS3 (FREEINK_CAP_IMU && (FREEINK_IMU_ALL_DRIVERS || FREEINK_BOARD_IMU_LSM6DS3))
#endif
#ifndef FREEINK_IMU_BMI270
#define FREEINK_IMU_BMI270 (FREEINK_CAP_IMU && (FREEINK_IMU_ALL_DRIVERS || FREEINK_BOARD_IMU_BMI270))
#endif
#ifndef FREEINK_IMU_SC7A20H
#define FREEINK_IMU_SC7A20H (FREEINK_CAP_IMU && (FREEINK_IMU_ALL_DRIVERS || FREEINK_BOARD_IMU_SC7A20H))
#endif
// Consumer-triggered vibration output; independent of audio and input events.
#ifndef FREEINK_CAP_HAPTIC
#define FREEINK_CAP_HAPTIC FREEINK_BOARD_HAPTIC
#endif
// LEDC PWM buzzer (tone beeper). The Buzzer lib drives the AudioConfig.buzzer
// pin; on for boards that wire one (Sticky GPIO48, Murphy GPIO46, PaperS3
// GPIO21). Separate from FREEINK_CAP_AUDIO — a buzzer is a tone device, not a
// WAV/codec output.
#ifndef FREEINK_CAP_BUZZER
#define FREEINK_CAP_BUZZER FREEINK_BOARD_BUZZER
#endif
#ifndef FREEINK_CAP_LED
#define FREEINK_CAP_LED FREEINK_BOARD_LED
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
#if defined(BOARD_HAS_PSRAM) || FREEINK_BOARD_FB_PSRAM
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
#define FREEINK_SD_SDMMC FREEINK_BOARD_SD_SDMMC
#endif

// Serial log transport hint for consumer firmware. Boards can share the same MCU
// but expose logs differently: LilyGo T5 S3 is monitored over native USB CDC,
// while Sticky bring-up is more reliable through the IDF/ROM console path.
#define FREEINK_LOG_TRANSPORT_SERIAL 0
#define FREEINK_LOG_TRANSPORT_USB_CDC_WRITE 1
#define FREEINK_LOG_TRANSPORT_ROM_PRINTF 2
#ifndef FREEINK_LOG_TRANSPORT
#ifdef FREEINK_BOARD_LOG_TRANSPORT
#define FREEINK_LOG_TRANSPORT FREEINK_BOARD_LOG_TRANSPORT
#else
#define FREEINK_LOG_TRANSPORT FREEINK_LOG_TRANSPORT_SERIAL
#endif
#endif

// Bidirectional serial transport exposed by the board's physical USB-C port.
// Most boards route it through Arduino's selected Serial implementation; a board
// whose USB-C port reaches UART0 through an on-board USB-UART bridge (Sticky's
// WCH bridge) sets FREEINK_BOARD_SERIAL_UART0 instead.
#ifndef FREEINK_BOARD_SERIAL_UART0
#define FREEINK_BOARD_SERIAL_UART0 0
#endif
#if FREEINK_BOARD_SERIAL_UART0
#define FREEINK_SERIAL_HAS_TX_TIMEOUT 0
#else
#define FREEINK_SERIAL_HAS_TX_TIMEOUT (ARDUINO_USB_CDC_ON_BOOT)
#endif

// Board, BoardProfile, the pin/config structs and the NO_* defaults.
#include "BoardConfigTypes.h"

namespace BoardConfig {

#if FREEINK_BOARD_SERIAL_UART0
inline HardwareSerial& serialTransport() { return Serial0; }
#else
inline auto& serialTransport() { return Serial; }
#endif


// Largest framebuffer (bytes) over the devices compiled into this build, derived
// from the profiles above. The display facade sizes its static framebuffer to
// this so one binary holds whichever panel is runtime-selected; a single-device
// build gets exactly that panel's size. Every row of FREEINK_BOARDS is a term, so
// no device names leak into the display code.
constexpr uint32_t cmax(uint32_t a, uint32_t b) { return a > b ? a : b; }
constexpr uint32_t panelBytes(const BoardProfile& p) {
  return static_cast<uint32_t>(p.displayWidth / 8) * p.displayHeight;
}
constexpr uint32_t maxOf(std::initializer_list<uint32_t> values) {
  uint32_t m = 0;
  for (const uint32_t v : values) m = cmax(m, v);
  return m;
}
#define FREEINK_PANEL_BYTES_IF_SELECTED(selected, board, profile) (selected) ? panelBytes(profile) : 0u,
constexpr uint32_t MAX_FRAMEBUFFER_BYTES = maxOf({FREEINK_BOARDS(FREEINK_PANEL_BYTES_IF_SELECTED) 0u});
#undef FREEINK_PANEL_BYTES_IF_SELECTED

// Compile-time default device — the profile ACTIVE starts as. With a single
// device in the build this is the only device; with several same-MCU devices it
// is the boot default until the consumer calls selectDevice().
// It is the first selected row of FREEINK_BOARDS (boards/BoardList.h): the
// dual X3+X4 binary boots as X4, an X3-only binary as X3.
// A selected board without a row would otherwise boot as the XTEINK_X4 fallback
// below. This catches a single-device build; in a multi-device build a board
// without a row cannot be picked by selectDevice() (it returns false).
#define FREEINK_ROW_SELECTED(selected, board, profile) (selected) ||
static_assert(FREEINK_BOARDS(FREEINK_ROW_SELECTED) false,
              "FreeInk: no selected FREEINK_DEVICE_* has a FREEINK_BOARDS row in boards/BoardList.h");
#undef FREEINK_ROW_SELECTED
#define FREEINK_DEFAULT_IF_SELECTED(selected, board, profile) (selected) ? profile:
constexpr BoardProfile DEFAULT_DEVICE = FREEINK_BOARDS(FREEINK_DEFAULT_IF_SELECTED) XTEINK_X4;
#undef FREEINK_DEFAULT_IF_SELECTED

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
// driver compiled in. Every row of FREEINK_BOARDS is checked, touchless profiles
// too, so a profile that later gains a controller is checked as well. Builds
// with FREEINK_CAP_TOUCH=0 drop touch outright (InputManager::hasTouch() is false).
#if FREEINK_CAP_TOUCH
#define FREEINK_CHECK_TOUCH_DRIVER(device, board, profile)                \
  static_assert(!(device) || touchDriverCompiled(profile.touch.controller), \
                #profile ".touch.controller has no InputManager driver in this build (see FREEINK_TOUCH_*)");
FREEINK_BOARDS(FREEINK_CHECK_TOUCH_DRIVER)
FREEINK_CHECK_TOUCH_DRIVER(1, -, DEFAULT_DEVICE)  // a device missing above still boots as this
#undef FREEINK_CHECK_TOUCH_DRIVER
#endif

// True when this build compiles Imu's driver for `t` (FREEINK_IMU_*).
constexpr bool imuDriverCompiled(ImuType t) {
  switch (t) {
    case ImuType::None:
      return true;
    case ImuType::Lsm6ds3:
      return FREEINK_IMU_LSM6DS3;
    case ImuType::Qmi8658:
      return FREEINK_IMU_QMI8658;
    case ImuType::Sc7a20h:
      return FREEINK_IMU_SC7A20H;
    case ImuType::Bmi270:
      return FREEINK_IMU_BMI270;
  }
  return false;
}

// Every profile selectDevice() can make ACTIVE in this build must find its IMU driver compiled
// in, as for touch above. Builds with FREEINK_CAP_IMU=0 drop the IMU outright (Imu::begin() is
// false).
#if FREEINK_CAP_IMU
#define FREEINK_CHECK_IMU_DRIVER(device, board, profile)                 \
  static_assert(!(device) || imuDriverCompiled(profile.sensors.imuType), \
                #profile ".sensors.imuType has no Imu driver in this build (see FREEINK_IMU_*)");
FREEINK_BOARDS(FREEINK_CHECK_IMU_DRIVER)
FREEINK_CHECK_IMU_DRIVER(1, -, DEFAULT_DEVICE)  // a device missing above still boots as this
#undef FREEINK_CHECK_IMU_DRIVER
#endif

// Profile members whose requirement depends on another member, which the
// compiler's missing-member check (boards/BoardList.h) cannot see. Every row is
// checked, selected or not.
#define FREEINK_CHECK_PROFILE(device, board, profile)                                         \
  static_assert(profile.batteryAdc == PIN_UNASSIGNED || profile.batteryDividerMultiplier > 0.0f, \
                #profile ".batteryAdc is set, so batteryDividerMultiplier is required");
FREEINK_BOARDS(FREEINK_CHECK_PROFILE)
#undef FREEINK_CHECK_PROFILE

// A selected board states each feature twice: as a FREEINK_BOARD_* fact, which compiles
// the driver in, and in its profile, which configures it. A profile with a feature whose
// fact no selected board sets would build and then do nothing. The facts are checked, not
// FREEINK_CAP_*, so a build can still turn a capability off with -D.
#define FREEINK_CHECK_FACT(device, profile, has, fact) \
  static_assert(!(device) || !(has) || (fact), #profile " needs " #fact " in its board header");
#define FREEINK_CHECK_FACTS(device, board, p)                                                               \
  FREEINK_CHECK_FACT(device, p, p.touch.controller != TouchController::None, FREEINK_BOARD_TOUCH)           \
  FREEINK_CHECK_FACT(device, p, p.frontlight.gpio != PIN_UNASSIGNED || p.frontlight.viaPm1Pwm ||            \
                         p.i2cFrontlight.controller != I2cFrontlightController::None,                       \
                     FREEINK_BOARD_FRONTLIGHT)                                                              \
  FREEINK_CHECK_FACT(device, p, p.frontlight.gpioWarm != PIN_UNASSIGNED ||                                  \
                         p.i2cFrontlight.controller != I2cFrontlightController::None,                       \
                     FREEINK_BOARD_WARMLIGHT)                                                               \
  FREEINK_CHECK_FACT(device, p, p.audio.output != AudioOutput::None && p.audio.output != AudioOutput::PwmBuzzer, \
                     FREEINK_BOARD_AUDIO)                                                                   \
  FREEINK_CHECK_FACT(device, p, p.audio.output == AudioOutput::PwmBuzzer || p.audio.buzzer != PIN_UNASSIGNED, \
                     FREEINK_BOARD_BUZZER)                                                                  \
  FREEINK_CHECK_FACT(device, p, p.audio.output == AudioOutput::MetalioModule ||                             \
                         p.mic.input == MicInput::MetalioModule,                                            \
                     FREEINK_BOARD_METALIO_AUDIO_MODULE)                                                    \
  FREEINK_CHECK_FACT(device, p, p.mic.input != MicInput::None, FREEINK_BOARD_MIC)                           \
  FREEINK_CHECK_FACT(device, p, p.haptic.gpio != PIN_UNASSIGNED || p.haptic.viaExpander, FREEINK_BOARD_HAPTIC) \
  FREEINK_CHECK_FACT(device, p, p.leds.count != 0 || p.leds.paperMonoDiscrete, FREEINK_BOARD_LED)           \
  FREEINK_CHECK_FACT(device, p, p.sensors.rtcAddr != 0, FREEINK_BOARD_RTC)                                  \
  FREEINK_CHECK_FACT(device, p, p.sensors.imuAddr != 0, FREEINK_BOARD_IMU)                                  \
  FREEINK_CHECK_FACT(device, p, p.sensors.tempHumidityAddr != 0, FREEINK_BOARD_TEMP_HUMIDITY)               \
  FREEINK_CHECK_FACT(device, p, p.batteryGauge.gaugeAddr != 0, FREEINK_BOARD_BATTERY_I2C_GAUGE)             \
  FREEINK_CHECK_FACT(device, p, p.sdmmc.busWidth != 0, FREEINK_BOARD_SD_SDMMC)
FREEINK_BOARDS(FREEINK_CHECK_FACTS)
#undef FREEINK_CHECK_FACTS
#undef FREEINK_CHECK_FACT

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
#define FREEINK_SELECT_CASE(selected, board, profile) \
  case Board::board:                                 \
    if constexpr (selected) {                        \
      ACTIVE = profile;                              \
      break;                                         \
    } else {                                         \
      return false;                                  \
    }
    FREEINK_BOARDS(FREEINK_SELECT_CASE)
#undef FREEINK_SELECT_CASE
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

// is<Board>() for every FREEINK_BOARDS row, e.g. isPicco(), isSticky(), isXteinkX4Pro().
#define FREEINK_IS_BOARD(selected, id, profile) \
  inline bool is##id() { return ACTIVE.board == Board::id; }
FREEINK_BOARDS(FREEINK_IS_BOARD)
#undef FREEINK_IS_BOARD
// Short names kept for existing callers.
inline bool isX4Pro() { return isXteinkX4Pro(); }
inline bool isX4Classic() { return isXteinkX4Classic(); }
[[deprecated("renamed to isSilkscreen()")]] inline bool isDeLink() { return isSilkscreen(); }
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
// With FREEINK_BOARD_SET_LEVEL_BEFORE_HOLD_RELEASE (Picco) the level and mode are
// set while the hold still freezes the pad, so a held pin goes straight to
// `level`; releasing first lets it float and dip LOW before reaching `level`.
#ifndef FREEINK_BOARD_SET_LEVEL_BEFORE_HOLD_RELEASE
#define FREEINK_BOARD_SET_LEVEL_BEFORE_HOLD_RELEASE 0
#endif
inline void driveReleasingHold(int8_t pin, uint8_t level) {
  if (pin < 0) return;
  const auto g = static_cast<gpio_num_t>(pin);
#if FREEINK_BOARD_SET_LEVEL_BEFORE_HOLD_RELEASE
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
// Calls `hook<Board::X>()` for the active board, when its device is selected.
#define FREEINK_CALL_BOARD_HOOK(selected, id, profile) \
  if constexpr (selected) {                         \
    if (ACTIVE.board == Board::id) FREEINK_HOOK<Board::id>(); \
  }
inline void holdPowerRails() {
#define FREEINK_HOOK boardPowerUp
  FREEINK_BOARDS(FREEINK_CALL_BOARD_HOOK)
#undef FREEINK_HOOK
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
#define FREEINK_HOOK boardPowerRailsHeld
  FREEINK_BOARDS(FREEINK_CALL_BOARD_HOOK)
#undef FREEINK_HOOK
}
#undef FREEINK_CALL_BOARD_HOOK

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
    // The sleep path may have latched CS; a held pad swallows the write below.
    gpio_hold_dis(static_cast<gpio_num_t>(ACTIVE.sd.cs));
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
