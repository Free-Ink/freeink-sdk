#pragma once

// FreeInk SDK — LilyGo T5 S3 board profile (ESP32-S3).
// Included through boards/BoardList.h; firmware includes BoardConfig.h.
// See boards/README.md for the layout.

#include "../../../../include/BoardConfigTypes.h"

// --- Build composition --------------------------------------------------------
// Selected with -DFREEINK_DEVICE_LILYGO=1. When selected, this board states its MCU
// family, panel drivers and FREEINK_BOARD_* facts; BoardConfig.h derives the
// build's FREEINK_CAP_* / FREEINK_TOUCH_* defaults from them.
#ifndef FREEINK_DEVICE_LILYGO
#define FREEINK_DEVICE_LILYGO 0
#endif
#if FREEINK_DEVICE_LILYGO
#define FREEINK_MCU_S3 1
#define FREEINK_DRIVER_LGFX_EPD 1
#define FREEINK_BOARD_TOUCH_GT911 1
#define FREEINK_BOARD_FRONTLIGHT 1
#define FREEINK_BOARD_BATTERY_I2C_GAUGE 1
#define FREEINK_BOARD_RTC 1
// Started by BoardT5S3::beginI2C(), whose own PCA9535/TPS65185 lock is this mutex.
#define FREEINK_BOARD_I2C_BUS_LOCK 1
// Log transport hint; when several selected boards set one, the first in
// boards/BoardList.h wins.
#ifndef FREEINK_BOARD_LOG_TRANSPORT
#define FREEINK_BOARD_LOG_TRANSPORT FREEINK_LOG_TRANSPORT_USB_CDC_WRITE
#endif
#endif

namespace BoardConfig {

// --- LilyGo T5 S3 4.7" (ED047TC1 raw-parallel EPD) — ESP32-S3 -----------------
// 960x540 16-gray raw parallel panel driven via LovyanGFX (FREEINK_DRIVER_LGFX_EPD);
// the panel can't power up without the board's PMIC (TPS65185) + PCA9535 expander
// sequence, which the board injects through LgfxEpdConfig::power (see the LilyGo
// support doc). Geometry is the physical/native landscape scan size; app-level
// orientation handles rotated reader layouts. Display + GT911 touch + PWM backlight
// + the I2C fuel gauge (BQ27220/BQ25896) + RTC are wired here. The user button (behind
// the PCA9535 expander), and LoRa/GPS remain board-support — see
// docs/lilygo-t5s3-support.md.
namespace lilygo_t5s3 {

// --- Pins ---------------------------------------------------------------------
// The display's parallel bus lives in the BoardT5S3 library's LgfxEpdConfig, not
// here.

// SPI bus for the SD card.
constexpr int8_t SPI_BUS0_SCLK = 14;
constexpr int8_t SPI_BUS0_MISO = 21;
constexpr int8_t SPI_BUS0_MOSI = 13;
constexpr int8_t SPI_CS_SD = 12;

// BOOT is the only direct GPIO button (active-low); the user button is behind the
// PCA9535 expander (board support).
constexpr int8_t GPIO_BUTTON_BOOT = 0;

// Main I2C bus shared by touch, gauge, charger and RTC.
constexpr int8_t I2C_BUS0_SDA = 39;
constexpr int8_t I2C_BUS0_SCL = 40;
constexpr uint32_t I2C_BUS0_HZ = 400000;

constexpr int8_t GPIO_TOUCH_INT = 3;
constexpr int8_t GPIO_TOUCH_RST = 9;

constexpr int8_t PWM_BACKLIGHT = 11;  // BL_EN

// No power latch. GPIO2 is RTC_INT here (the PCF8563's open-drain alarm output,
// per the T5 E-paper S3 Pro schematic), so driving it HIGH as a latch fought the
// RTC. The BQ25896 sequences power from its /QON button.

// --- I2C devices (I2C bus 0, Wire) -------------------------------------------
constexpr uint8_t I2C_ADDR_RTC_PCF8563 = 0x51;
constexpr uint8_t I2C_ADDR_GAUGE_BQ27220 = 0x55;
constexpr uint8_t I2C_ADDR_TOUCH_GT911 = 0x5D;
constexpr uint8_t I2C_ADDR_TOUCH_GT911_ALT = 0x14;
constexpr uint8_t I2C_ADDR_CHARGER_BQ25896 = 0x6B;
// Also on the bus: the PCA9535 expander at 0x20 and the TPS65185 panel PMIC at 0x68
// (BoardT5S3Pins.h).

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
    // No SD rail, so sleep holds CS HIGH.
    .holdCsInSleep = true,
};

constexpr InputPins BUTTONS = {
    .power = GPIO_BUTTON_BOOT,
    .powerActiveHigh = false,
};

// The digitizer reports a portrait 540x960 frame on the landscape 960x540 panel, so
// swap axes into the panel-native display frame before app-level orientation
// mapping. INT is not used for wake here (irqActiveLow = false).
//
// hasHomeKey: the board HAS a capacitive home key below the panel. The vendor
// wiki's button list ("RST + BOOT + IO48 + PWR") omits it entirely, so it was found
// by tracing the GT911 status bit (0x10) on hardware. InputManager reads that bit
// unconditionally, so detection always worked -- it was the consumers gated on this
// flag (wasHomeGesture()/wasHomeKeyHold()) that discarded every press. On a board
// with one physical nav key that is a real loss.
constexpr TouchConfig TOUCH = {
    .controller = TouchController::Gt911,
    .sda = I2C_BUS0_SDA,
    .scl = I2C_BUS0_SCL,
    .irq = GPIO_TOUCH_INT,
    .reset = GPIO_TOUCH_RST,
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
    .hasHomeKey = true,
    // Nothing gates this GT911's power, so sleep parks it in reset (GPIO9).
    .holdResetInSleep = true,
};

// Frontlight: PT4103 boost EN behind GPIO11, PWM 1 kHz / 12-bit, active-high.
// 5 kHz at 13 bits overran the 40 MHz LEDC clock and failed the attach. The boost
// needs a minimum on-time (~10 us lights, ~4.4 us does not), which at 1 kHz is the
// 10 / 5 permille start and hold floors.
constexpr FrontlightConfig FRONTLIGHT = {
    .gpio = PWM_BACKLIGHT,
    .pwmFrequency = 1000,
    .pwmResolutionBits = 12,
    .activeHigh = true,
    .minStartPermille = 10,
    .minHoldPermille = 5,
};

// BQ27220 gauge + BQ25896 charger, 1500 mAh cell.
constexpr BatteryGaugeConfig GAUGE = {
    .i2cSda = I2C_BUS0_SDA,
    .i2cScl = I2C_BUS0_SCL,
    .i2cHz = I2C_BUS0_HZ,
    .gaugeAddr = I2C_ADDR_GAUGE_BQ27220,
    .chargerAddr = I2C_ADDR_CHARGER_BQ25896,
    .i2cBus = 0,
    .gaugeType = GaugeType::Bq27220,
    .designCapacityMah = 1500,
    .chargerType = ChargerType::Bq25896,
};

// Battery-backed RTC. The vendor schematic (hardware/T5 E-paper S3 Pro V1.0
// 24-12-24.pdf, page 3 / U3) shows a PCF8563TS at 0x51; the README's product table
// says PCF85063, and the vendor's own docs/pinmap.md notes say to prefer the
// schematic and the mounted part. Was NO_SENSORS, so the board kept time in
// software and lost it whenever power was actually cut rather than merely
// deep-slept.
constexpr SensorsConfig SENSORS = {
    .i2cSda = I2C_BUS0_SDA,
    .i2cScl = I2C_BUS0_SCL,
    .i2cHz = I2C_BUS0_HZ,
    .rtcAddr = I2C_ADDR_RTC_PCF8563,
    .i2cBus = 0,
    .rtcType = RtcType::Pcf8563,
};

// This case sits closer over the glass at the sides than the X4's, so 3 px sides
// leave the first and last characters of a line hard to read. Measured by eye on
// hardware in two passes (3 -> 6 -> 8); top/bottom are correct at the X4 values.
// Compare the X4 Pro's 7 px sides.
constexpr ViewableInsets INSETS = {.top = 9, .right = 8, .bottom = 3, .left = 8};

}  // namespace lilygo_t5s3

// --- Profile ------------------------------------------------------------------
// Not on this board (or board support): audio, LEDs, a battery ADC pin (the gauge
// reads the battery), a charge-status pin, USB detect, a power latch.
constexpr BoardProfile LILYGO_T5S3 = {
    .board = Board::LilyGoT5S3,
    .name = "lilygo_t5s3",
    .inputStyle = InputStyle::DigitalButtons,
    .displayController = DisplayController::LgfxEpd,
    .displayWidth = 960,
    .displayHeight = 540,
    .display = lilygo_t5s3::DISPLAY_PINS,  // parallel bus: see LgfxEpdConfig
    .displaySpiHz = 0,                     // n/a: external bus
    .sd = lilygo_t5s3::SD_PINS,
    .input = lilygo_t5s3::BUTTONS,
    .touch = lilygo_t5s3::TOUCH,
    .frontlight = lilygo_t5s3::FRONTLIGHT,
    .orientation = NO_FLIP,
    .batteryGauge = lilygo_t5s3::GAUGE,
    .sensors = lilygo_t5s3::SENSORS,
    .uiScale = 1.2f,  // 4.7" 960x540 touch (~234 PPI): finger-sized chrome, like Sticky
    .viewableInsets = lilygo_t5s3::INSETS,
};

}  // namespace BoardConfig
