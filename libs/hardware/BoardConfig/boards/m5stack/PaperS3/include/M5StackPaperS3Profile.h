#pragma once

// FreeInk SDK — M5Stack PaperS3 board profile (ESP32-S3).
// Included through boards/BoardList.h; firmware includes BoardConfig.h.
// See boards/README.md for the layout.

#include "../../../../include/BoardConfigTypes.h"

// --- Build composition --------------------------------------------------------
// Selected with -DFREEINK_DEVICE_PAPERS3=1. When selected, this board states its MCU
// family, panel drivers and FREEINK_BOARD_* facts; BoardConfig.h derives the
// build's FREEINK_CAP_* / FREEINK_TOUCH_* defaults from them.
#ifndef FREEINK_DEVICE_PAPERS3
#define FREEINK_DEVICE_PAPERS3 0
#endif
#if FREEINK_DEVICE_PAPERS3
#define FREEINK_MCU_S3 1
#define FREEINK_DRIVER_LGFX_EPD 1
#define FREEINK_BOARD_TOUCH 1
#define FREEINK_BOARD_TOUCH_GT911 1
#define FREEINK_BOARD_RTC 1
#define FREEINK_BOARD_BUZZER 1
#endif

namespace BoardConfig {

// M5Stack PaperS3 has no output codec — just the LEDC buzzer on GPIO21 (per the
// official pin map and M5Unified's buzzer speaker config). Same shape as Sticky.
constexpr AudioConfig M5_PAPERS3_AUDIO = {AudioOutput::None,    PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED,
                                          PIN_UNASSIGNED,       PIN_UNASSIGNED, true,           PIN_UNASSIGNED,
                                          PIN_UNASSIGNED,       PIN_UNASSIGNED, 0,              21};

// --- M5Stack PaperS3 4.7" (ED047TC1 raw-parallel EPD) — ESP32-S3 ---------------
// The S3 successor to M5Paper v1.1: the same 960x540 16-gray ED047TC1 glass, but
// with NO IT8951 — the S3 drives the panel directly over the 8-bit parallel bus,
// exactly the LilyGo T5 S3 display class, so it shares FREEINK_DRIVER_LGFX_EPD
// (LovyanGFX Panel_EPD/Bus_EPD via m5stack/M5GFX). Unlike the LilyGo there is no
// PMIC/expander: the EPD rails are plain GPIOs (OE=45, PWR=46) that Bus_EPD's
// stock power sequence drives itself, so the board's LgfxEpdConfig
// (m5PaperS3LgfxConfig, BoardPaperS3 library in this directory) carries real pins and no
// power hooks. Pin map cross-checked M5GFX autodetect (board_M5PaperS3) +
// M5Unified + the official docs; where the docs pinmap disagrees (it labels G45
// "PWR" and omits G16/G46), M5GFX — the working vendor driver — wins.
//
// Inputs: there are NO firmware-readable buttons. The single side button feeds
// the PMS150G power-latch chip (press = on, 2 s hold = hard off), so paging and
// all navigation MUST come from the GT911 touch (tap zones/gestures are firmware
// policy). Power-off is not a latch release either: firmware pulses GPIO44
// (BoardPaperS3::powerOff()); there is no latch pin to hold.
//
// Pending hardware validation: panel rotation (M5GFX defaults the device to
// portrait via offset_rotation=3; this profile keeps the SDK's native-landscape
// convention with rotation 0 in the LgfxEpdConfig), touch flipX/flipY +
// gt911CoordsAtByte0 (no RST wired -> self-configured, like M5Paper v1.1), and
// the battery divider. IMU is a BMI270 at 0x68 on the internal bus — not a
// supported ImuType yet, so it is left out of sensors.
constexpr BoardProfile M5PAPER_S3 = {
    Board::M5PaperS3,
    "m5paper_s3",
    InputStyle::DigitalButtons,  // vacuous: no GPIO buttons exist (see note above)
    DisplayController::LgfxEpd,
    960,
    540,
    {PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED,
     PIN_UNASSIGNED},                            // no SPI display pins: parallel bus lives in LgfxEpdConfig
    0,                                           // displaySpiHz n/a (external bus)
    {39, 40, 38, 47, PIN_UNASSIGNED, false, 0},  // SD over SPI: SCLK39 MISO40 MOSI38 CS47, no power gate
    {PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED,
     PIN_UNASSIGNED, false},  // no GPIO buttons — touch-only navigation
    3,     // batteryAdc GPIO3 (ADC1_CH2)
    4,     // batteryChargeStatus GPIO4, LOW = charging (LGS4056H STAT)
    2.0f,  // divider 2:1 (M5Unified's _adc_ratio; pending hardware validation)
    // usbDetect: none. GPIO5 reads digital LOW with and without a cable (about
    // 0.29 V with USB, 0 V without), so it cannot signal a cable. The charge
    // STAT pin above answers instead.
    PIN_UNASSIGNED,
    // GT911 on the internal I2C bus SDA41/SCL42 (shared with the BM8563 RTC +
    // BMI270 IMU), INT=GPIO48, no reset wired (self-loads its config), 0x5D alt
    // 0x14. Portrait digitizer (540x960) on the landscape panel -> swapXY, rawMax
    // in post-swap panel order; flips mirror the LilyGo/M5Paper defaults pending
    // corner-tap validation. NOTE: GPIO48 is not an RTC IO on the S3, so touch
    // cannot be a deep-sleep EXT wake source (light-sleep GPIO wake only).
    {TouchController::Gt911, 41, 42, 48, PIN_UNASSIGNED, 0x5D, 0, 959, 0, 539, false, 0x14, false,
     true,  // gt911CoordsAtByte0: no reset/config dance, like M5Paper v1.1 (pending validation)
     PIN_UNASSIGNED, true, false, true},  // powerEnable none, swapXY=true, flipX=false, flipY=true
    NO_FRONTLIGHT,     // e-paper, no frontlight (the GPIO0 status LED is board-support)
    M5_PAPERS3_AUDIO,  // no output codec; LEDC buzzer on GPIO21 (Buzzer lib)
    NO_LEDS,           // single PWM LED on GPIO0 is not an addressable strip — board-support
    NO_FLIP,
    NO_SDMMC,  // SD is SPI, not SDMMC
    NO_GAUGE,  // ADC battery (GPIO3 above), no I2C fuel gauge
    NO_MIC,
    // BM8563 RTC (PCF8563 register-compatible) at 0x51 on the internal bus
    // SDA41/SCL42, shared with the GT911 — bus 0 (Wire), like the X4 Pro's shared
    // touch/RTC bus. The RTC INT line feeds the PMS150G power latch (wake-from-off
    // via Rtc alarm), not an ESP32 GPIO. BMI270 IMU (0x68) unsupported — omitted.
    {41, 42, 400000, 0x51, 0, 0, 0, RtcType::Pcf8563, ImuType::None},
    1.2f,  // uiScale: 4.7" 960x540 touch (~234 PPI) — finger-sized chrome, like LilyGo/M5Paper
    {},     // power: no latch (PMS150G self-latches; off = GPIO44 pulse via BoardPaperS3)
    0,      // displayControllerVariant
    {},     // viewableInsets
    false,  // batteryChargeStatusActiveHigh: GPIO4 STAT is LOW = charging (LGS4056H)
    NO_I2C_FRONTLIGHT,
    {},     // haptic: none
    0,      // headerOffsetY
    0,      // cornerRadius: flat panel
    0,      // tabBarOffsetY
    100,    // tabBarHeightPct
    100,    // tabBarWidthPct
    0,      // wifiMaxTxPower: radio default
    true};  // usbDetectActiveHigh: default (no USB detect pin)

}  // namespace BoardConfig
