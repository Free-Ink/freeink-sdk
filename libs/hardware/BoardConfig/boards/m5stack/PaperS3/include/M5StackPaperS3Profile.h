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

// --- M5Stack PaperS3 4.7" (ED047TC1 raw-parallel EPD) — ESP32-S3 ---------------
// The S3 successor to M5Paper v1.1: the same 960x540 16-gray ED047TC1 glass, but
// with NO IT8951 — the S3 drives the panel directly over the 8-bit parallel bus,
// exactly the LilyGo T5 S3 display class, so it shares FREEINK_DRIVER_LGFX_EPD
// (LovyanGFX Panel_EPD/Bus_EPD via m5stack/M5GFX). Unlike the LilyGo there is no
// PMIC/expander: the EPD rails are plain GPIOs (OE=45, PWR=46) that Bus_EPD's
// stock power sequence drives itself, so the board's LgfxEpdConfig
// (m5PaperS3LgfxConfig, BoardPaperS3 library in this directory) carries real pins
// and no power hooks. Pin map cross-checked M5GFX autodetect (board_M5PaperS3) +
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
namespace m5stack_papers3 {

// --- Pins ---------------------------------------------------------------------
// The display's parallel bus lives in the BoardPaperS3 library's LgfxEpdConfig,
// not here.

// SPI bus for the SD card. No power gate.
constexpr int8_t SPI_BUS0_SCLK = 39;
constexpr int8_t SPI_BUS0_MISO = 40;
constexpr int8_t SPI_BUS0_MOSI = 38;
constexpr int8_t SPI_CS_SD = 47;

constexpr int8_t ADC_BATTERY = 3;          // ADC1_CH2
constexpr int8_t GPIO_CHARGE_STATUS = 4;   // LGS4056H STAT, LOW = charging
// No USB detect: GPIO5 reads digital LOW with and without a cable (about 0.29 V
// with USB, 0 V without), so it cannot signal a cable. GPIO_CHARGE_STATUS answers
// instead, so a full battery on the cable reports as not charging.

// Internal I2C bus shared by touch, RTC and IMU.
constexpr int8_t I2C_BUS0_SDA = 41;
constexpr int8_t I2C_BUS0_SCL = 42;
constexpr uint32_t I2C_BUS0_HZ = 400000;

// GPIO48 is not an RTC IO on the S3, so touch cannot be a deep-sleep EXT wake
// source (light-sleep GPIO wake only).
constexpr int8_t GPIO_TOUCH_INT = 48;

constexpr int8_t PWM_BUZZER = 21;

// --- I2C devices (I2C bus 0, Wire) -------------------------------------------
constexpr uint8_t I2C_ADDR_RTC_BM8563 = 0x51;
constexpr uint8_t I2C_ADDR_TOUCH_GT911 = 0x5D;
constexpr uint8_t I2C_ADDR_TOUCH_GT911_ALT = 0x14;
// Also on the bus, not supported: a BMI270 IMU at 0x68.

// --- Peripherals --------------------------------------------------------------
constexpr DisplayPins DISPLAY_PINS = {
    .sclk = PIN_UNASSIGNED,
    .mosi = PIN_UNASSIGNED,
    .cs = PIN_UNASSIGNED,
    .dc = PIN_UNASSIGNED,
    .rst = PIN_UNASSIGNED,
    .busy = PIN_UNASSIGNED,
};

constexpr SdPins SD_PINS = {
    .sclk = SPI_BUS0_SCLK,
    .miso = SPI_BUS0_MISO,
    .mosi = SPI_BUS0_MOSI,
    .cs = SPI_CS_SD,
    .separateSpi = false,
};

// No GPIO buttons: touch-only navigation.
constexpr InputPins BUTTONS = {
    .power = PIN_UNASSIGNED,
    .powerActiveHigh = false,
};

// No reset wired (the GT911 self-loads its config). Portrait digitizer (540x960) on
// the landscape panel -> swapXY, rawMax in post-swap panel order; flips mirror the
// LilyGo/M5Paper values pending corner-tap validation. Coords at byte 0: no
// reset/config dance, like M5Paper v1.1 (pending validation).
constexpr TouchConfig TOUCH = {
    .controller = TouchController::Gt911,
    .sda = I2C_BUS0_SDA,
    .scl = I2C_BUS0_SCL,
    .irq = GPIO_TOUCH_INT,
    .reset = PIN_UNASSIGNED,
    .i2cAddress = I2C_ADDR_TOUCH_GT911,
    .rawMinX = 0,
    .rawMaxX = 959,
    .rawMinY = 0,
    .rawMaxY = 539,
    .synthesizeConfirm = false,
    .i2cAddressAlt = I2C_ADDR_TOUCH_GT911_ALT,
    .irqActiveLow = false,
    .gt911CoordsAtByte0 = true,
    .swapXY = true,
    .flipX = false,
    .flipY = true,
    .hasHomeKey = false,
};

// No output codec — just the LEDC buzzer (per the official pin map and M5Unified's
// buzzer speaker config). Same shape as Sticky.
constexpr AudioConfig AUDIO = {
    .output = AudioOutput::None,
    .buzzer = PWM_BUZZER,
};

// The RTC INT line feeds the PMS150G power latch (wake-from-off via Rtc alarm), not
// an ESP32 GPIO. Bus 0 (Wire), shared with the GT911, like the X4 Pro.
constexpr SensorsConfig SENSORS = {
    .i2cSda = I2C_BUS0_SDA,
    .i2cScl = I2C_BUS0_SCL,
    .i2cHz = I2C_BUS0_HZ,
    .rtcAddr = I2C_ADDR_RTC_BM8563,
    .i2cBus = 0,
    .rtcType = RtcType::Pcf8563,  // BM8563, PCF8563 register-compatible
};

// Not measured: CrossPoint's historical default.
constexpr ViewableInsets INSETS = {.top = 9, .right = 3, .bottom = 3, .left = 3};

}  // namespace m5stack_papers3

// --- Profile ------------------------------------------------------------------
// Not on this board: frontlight (e-paper only; the GPIO0 status LED is board
// support), addressable LEDs, fuel gauge, mic, a power latch (the PMS150G
// self-latches; off = GPIO44 pulse via BoardPaperS3).
constexpr BoardProfile M5PAPER_S3 = {
    .board = Board::M5PaperS3,
    .name = "m5paper_s3",
    .inputStyle = InputStyle::DigitalButtons,  // vacuous: no GPIO buttons exist (see note above)
    .displayController = DisplayController::LgfxEpd,
    .displayWidth = 960,
    .displayHeight = 540,
    .display = m5stack_papers3::DISPLAY_PINS,  // parallel bus: see LgfxEpdConfig
    .displaySpiHz = 0,                         // n/a: external bus
    .sd = m5stack_papers3::SD_PINS,
    .input = m5stack_papers3::BUTTONS,
    .batteryAdc = m5stack_papers3::ADC_BATTERY,
    .batteryChargeStatus = m5stack_papers3::GPIO_CHARGE_STATUS,
    .batteryDividerMultiplier = 2.0f,  // 2:1 (M5Unified's _adc_ratio; pending hardware validation)
    .touch = m5stack_papers3::TOUCH,
    .audio = m5stack_papers3::AUDIO,
    .orientation = NO_FLIP,
    .sensors = m5stack_papers3::SENSORS,
    .uiScale = 1.2f,  // 4.7" 960x540 touch (~234 PPI): finger-sized chrome, like LilyGo/M5Paper
    .viewableInsets = m5stack_papers3::INSETS,
    .batteryChargeStatusActiveHigh = false,
};

}  // namespace BoardConfig
