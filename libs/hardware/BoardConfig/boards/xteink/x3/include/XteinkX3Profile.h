#pragma once

// FreeInk SDK — Xteink X3 board profiles.
// ESP32-C3 on the X4 mainboard pinout, 792x528 panel: UC8253 on early units,
// UC8279d on later ones (two profiles, chosen at boot). Adds a BQ27220 fuel
// gauge, DS3231 RTC and QMI8658 IMU on one I2C bus.
// Included through boards/BoardList.h; firmware includes BoardConfig.h.
// See boards/README.md for the layout.

#include "../../../../include/BoardConfigTypes.h"
#include "../../common/include/XteinkCommon.h"

// --- Build composition --------------------------------------------------------
// Selected with -DFREEINK_DEVICE_X3=1. When selected, this board states its MCU
// family, panel drivers and FREEINK_BOARD_* facts; BoardConfig.h derives the
// build's FREEINK_CAP_* / FREEINK_TOUCH_* defaults from them.
#ifndef FREEINK_DEVICE_X3
#define FREEINK_DEVICE_X3 0
#endif
#if FREEINK_DEVICE_X3
#define FREEINK_MCU_C3 1
#define FREEINK_DRIVER_UC8253_X3 1
#define FREEINK_DRIVER_UC8279 1
#define FREEINK_BOARD_BATTERY_I2C_GAUGE 1
#define FREEINK_BOARD_RTC 1
#define FREEINK_BOARD_IMU_QMI8658 1
#endif

namespace BoardConfig {
namespace xteink_x3 {

// --- Pins ---------------------------------------------------------------------
// Same board and pinout as the X4 (boards/xteink/x4); it differs in the panel
// controller and size, and in the I2C peripherals below.

// SPI bus, shared by the display and the SD card.
constexpr int8_t SPI_BUS0_SCLK = 8;
constexpr int8_t SPI_BUS0_MOSI = 10;
constexpr int8_t SPI_BUS0_MISO = 7;  // only the SD card drives it
constexpr int8_t SPI_CS_EPD = 21;
constexpr int8_t SPI_CS_SD = 12;

constexpr int8_t GPIO_EPD_DC = 4;
constexpr int8_t GPIO_EPD_RST = 5;
constexpr int8_t GPIO_EPD_BUSY = 6;

// The X4's battery pin. On the X3, GPIO0 is the I2C clock (I2C_BUS0_SCL) and the gauge
// reports the battery, so BatteryMonitor does not read this pin.
constexpr int8_t ADC_BATTERY = 0;

// SD-rail power switch, active-high: HIGH at boot powers the card, the sleep path
// drives it LOW. Confirmed by X3 factory-firmware RE: setup() does
// digitalWrite(13, HIGH); every deep sleep does digitalWrite(13, LOW). Without it,
// powerDownRailsForSleep() has no SD enable to cut and the card stays powered
// through sleep (battery drain). The X4 uses the same GPIO13 as its battery latch.
constexpr int8_t GPIO_SD_POWER = 13;

// I2C bus for the gauge, RTC and IMU. GPIO20 is SDA here, so the X4's USB-detect
// input on GPIO20 does not exist on the X3.
constexpr int8_t I2C_BUS0_SDA = 20;
constexpr int8_t I2C_BUS0_SCL = 0;
constexpr uint32_t I2C_BUS0_HZ = 400000;

// --- I2C devices (I2C bus 0, Wire) -------------------------------------------
constexpr uint8_t I2C_ADDR_GAUGE_BQ27220 = 0x55;
constexpr uint8_t I2C_ADDR_RTC_DS3231 = 0x68;
constexpr uint8_t I2C_ADDR_IMU_QMI8658 = 0x6B;

// --- Peripherals --------------------------------------------------------------
constexpr DisplayPins DISPLAY_PINS = {
    .sclk = SPI_BUS0_SCLK,
    .mosi = SPI_BUS0_MOSI,
    .cs = SPI_CS_EPD,
    .dc = GPIO_EPD_DC,
    .rst = GPIO_EPD_RST,
    .busy = GPIO_EPD_BUSY,
};

// SPI SD card on the display's bus: SdPins carries no SCLK/MOSI of its own and the
// SD manager uses the display bus (separateSpi = false).
constexpr SdPins SD_PINS = {
    .sclk = PIN_UNASSIGNED,
    .miso = SPI_BUS0_MISO,
    .mosi = PIN_UNASSIGNED,
    .cs = SPI_CS_SD,
    .powerEnable = GPIO_SD_POWER,
    .separateSpi = false,
    .spiHz = 20000000u,  // within the 25 MHz SD SPI spec and the C3's 26.7 MHz GPIO-matrix limit
    .powerActiveHigh = true,
};

// 650 mAh cell. No charger IC.
constexpr BatteryGaugeConfig GAUGE = {
    .i2cSda = I2C_BUS0_SDA,
    .i2cScl = I2C_BUS0_SCL,
    .i2cHz = I2C_BUS0_HZ,
    .gaugeAddr = I2C_ADDR_GAUGE_BQ27220,
    .i2cBus = 0,
    .gaugeType = GaugeType::Bq27220,
    .designCapacityMah = 650,
};

constexpr SensorsConfig SENSORS = {
    .i2cSda = I2C_BUS0_SDA,
    .i2cScl = I2C_BUS0_SCL,
    .i2cHz = I2C_BUS0_HZ,
    .rtcAddr = I2C_ADDR_RTC_DS3231,
    .imuAddr = I2C_ADDR_IMU_QMI8658,
    .i2cBus = 0,
    .rtcType = RtcType::Ds3231,
    .imuType = ImuType::Qmi8658,
};

// CrossPoint's historical default, tuned on the X4 bezel.
constexpr ViewableInsets INSETS = {.top = 9, .right = 3, .bottom = 3, .left = 3};

}  // namespace xteink_x3

// --- Profiles -----------------------------------------------------------------
// Not on this board: touch, frontlight, audio, LEDs, USB detect, a charge-status
// pin, a power latch.

// Xteink X3 — UC8253 (792x528). Selected at runtime (setDisplayX3) so one C3
// binary drives both the X4 and the X3. Keeping it a real sibling profile means
// resolution comes from BoardProfile for X3 like every other device — the panel
// driver never special-cases its own geometry.
constexpr BoardProfile XTEINK_X3 = {
    .board = Board::XteinkX3,
    .name = "xteink_x3",
    .inputStyle = InputStyle::XteinkAdcLadder,
    .displayController = DisplayController::UC8253,
    .displayWidth = 792,
    .displayHeight = 528,
    .display = xteink_x3::DISPLAY_PINS,
    .displaySpiHz = XTEINK_DISPLAY_SPI_HZ,
    .sd = xteink_x3::SD_PINS,
    .input = xteink_c3::ADC_LADDER_BUTTONS,
    .batteryAdc = xteink_x3::ADC_BATTERY,
    .batteryDividerMultiplier = 2.0f,
    .orientation = NO_FLIP,
    .batteryGauge = xteink_x3::GAUGE,
    .sensors = xteink_x3::SENSORS,
    .uiScale = 1.0f,  // button-navigated: original pixel-era chrome sizes
    .viewableInsets = xteink_x3::INSETS,
};

// Xteink X3 (UC8279d run) — newer production units swap the UC8253 for a UC8279d
// ("d_B" silicon; the TFT-module UltraChip BWR part driven in KW mode) on the same
// board, glass and pinout. Only the panel controller differs from XTEINK_X3; which
// sibling is running is fingerprinted at boot by the XteinkDetect display-controller
// probe (UC8279 VER/FLG readback). UC8279 serial write timing is rated to 20 MHz.
constexpr BoardProfile XTEINK_X3_UC8279 = {
    .board = Board::XteinkX3Uc8279,
    .name = "xteink_x3_uc8279",
    .inputStyle = InputStyle::XteinkAdcLadder,
    .displayController = DisplayController::UC8279,
    .displayWidth = 792,
    .displayHeight = 528,
    .display = xteink_x3::DISPLAY_PINS,
    .displaySpiHz = XTEINK_DISPLAY_SPI_HZ,
    .sd = xteink_x3::SD_PINS,
    .input = xteink_c3::ADC_LADDER_BUTTONS,
    .batteryAdc = xteink_x3::ADC_BATTERY,
    .batteryDividerMultiplier = 2.0f,
    .orientation = NO_FLIP,
    .batteryGauge = xteink_x3::GAUGE,
    .sensors = xteink_x3::SENSORS,
    .uiScale = 1.0f,  // button-navigated: original pixel-era chrome sizes
    .viewableInsets = xteink_x3::INSETS,
};

}  // namespace BoardConfig
