#pragma once

// FreeInk SDK — EEGO Reader A4 board profile (ESP32-S3).
// Included through boards/BoardList.h; firmware includes BoardConfig.h.
// See boards/README.md for the layout.

#include "../../../../include/BoardConfigTypes.h"

// --- Build composition --------------------------------------------------------
// Selected with -DFREEINK_DEVICE_EEGO_A4=1. When selected, this board states its MCU
// family, panel drivers and FREEINK_BOARD_* facts; BoardConfig.h derives the
// build's FREEINK_CAP_* / FREEINK_TOUCH_* defaults from them.
#ifndef FREEINK_DEVICE_EEGO_A4
#define FREEINK_DEVICE_EEGO_A4 0
#endif
#if FREEINK_DEVICE_EEGO_A4
#define FREEINK_MCU_S3 1
#define FREEINK_DRIVER_UC8279C 1
#define FREEINK_BOARD_TOUCH 1
#define FREEINK_BOARD_TOUCH_GSLX680 1
#define FREEINK_BOARD_FRONTLIGHT 1
#define FREEINK_BOARD_WARMLIGHT 1
#define FREEINK_BOARD_BATTERY_I2C_GAUGE 1
#define FREEINK_BOARD_RTC 1
#define FREEINK_BOARD_I2C_BUS_LOCK 1
#endif

namespace BoardConfig {

// --- EEGO Reader A4 — ESP32-S3 N16R8, UC8279C (768x552) + GSLX680 touch -------
// CrossPoint fork device; pins/resolution/calibration from stock-firmware RE,
// none hardware-confirmed. See docs/eego-a4-support.md.
constexpr BoardProfile EEGO_A4 = {
    Board::EegoA4,
    "eego_a4",
    InputStyle::DigitalButtons,
    DisplayController::UC8279C,
    768,
    552,
    // GPIO6: display enable (HIGH) here, which units without the CW2015 need for
    // GPIO10 battery readings. SDCardManager reassigns it to SD power (active-low)
    // when the gauge answers. See docs/eego-a4-support.md.
    {42, 45, 21, 14, 13, 41, 6},
    20000000,
    // SD power enable: set at runtime (GPIO6, active-low) on units with the CW2015.
    {39, 40, 38, 47, PIN_UNASSIGNED, true, 20000000},
    // UP DOWN POWER. Power is active-HIGH (press drives 3V3) with a weak
    // external pull-down; INPUT_PULLDOWN required (InputManager honors the
    // polarity for pinMode). An internal pull-up leaves the pin mid-rail and
    // phantom-pressed.
    {PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, 5, 7, 8, true},
    10,      // batteryAdc: used when the CW2015 gauge below does not answer
    11,      // batteryChargeStatus
    1.559f,  // divider
    PIN_UNASSIGNED,
    // GSLX680: pollGslx680 maps the digitizer linearly to panel-native
    // x=0..767, y=0..551; this range then trims and rescales it, least-squares
    // fitted from hardware taps on known targets (residuals within ~7px).
    {TouchController::Gslx680, 2, 1, PIN_UNASSIGNED, 3, 0x40, 12, 779, 28, 553, false, 0, false, false,
     PIN_UNASSIGNED, false, false, false, true, true},  // powerEnable, swapXY, flipX, flipY, hasHomeKey, pwrEnActiveHigh
    // The frontlight is an LM3630A driven via the i2cFrontlight field below, not
    // this LEDC/PWM FrontlightConfig — the frontlit variant's light is I2C only.
    NO_FRONTLIGHT,
    NO_AUDIO,
    NO_LEDS,
    NO_FLIP,
    NO_SDMMC,
    // CW2015 fuel gauge at 0x62 on the shared touch/RTC bus. Stock V1.0.3 probes it at
    // boot and falls back to the GPIO10 ADC when it is absent; BatteryMonitor does the same.
    {2, 1, 400000, 0x62, 0, 0, GaugeType::Cw2015},
    NO_MIC,
    {2, 1, 400000, 0x51, 0, 0, 0, RtcType::Pcf8563, ImuType::None},  // PCF8563 on the shared touch bus
    1.2f,
    {4},  // power latch GPIO4
    0,    // displayControllerVariant (UC8279C, not probed)
    // Straight-edge clearance; the rounded corners are cornerRadius below.
    // {top, right, bottom, left}
    {24, 8, 16, 8},
    // Charger STAT GPIO11 is driven HIGH while charging, like the X4 Pro
    // (hardware verified: with the active-low default the charging indicator
    // lit only when USB was unplugged).
    true,
    // LM3630A on the shared I2C bus (SDA2/SCL1), enable GPIO12.
    // Probed at runtime: some retail A4 units have no frontlight.
    {I2cFrontlightController::Lm3630a, 2, 1, 400000, 0x36, 12},
    {},  // haptic: none
    6,    // headerOffsetY: header band top edge 6px lower
    24,   // cornerRadius
    8,    // tabBarOffsetY
    80,   // tabBarHeightPct
    80,   // tabBarWidthPct
    60,    // wifiMaxTxPower: 15 dBm, the cap stock V1.0.3 applies
    true,  // usbDetectActiveHigh: default (no USB detect pin)
    6,     // statusBarOffsetY
    40};   // bottomCornerRadius

static_assert(EEGO_A4.displayWidth / 8 * EEGO_A4.displayHeight == 52992,
              "EEGO A4 framebuffer must be 52,992 bytes (768/8 x 552)");

}  // namespace BoardConfig
