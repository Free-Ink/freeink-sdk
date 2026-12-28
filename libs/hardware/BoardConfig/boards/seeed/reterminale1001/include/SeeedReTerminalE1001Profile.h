#pragma once

// FreeInk SDK — Seeed reTerminal E1001 board profile (ESP32-S3).
// Included through boards/BoardList.h; firmware includes BoardConfig.h.
// See boards/README.md for the layout.

#include "../../../../include/BoardConfigTypes.h"

// --- Build composition --------------------------------------------------------
// Selected with -DFREEINK_DEVICE_E1001=1. When selected, this board states its MCU
// family, panel drivers and FREEINK_BOARD_* facts; BoardConfig.h derives the
// build's FREEINK_CAP_* / FREEINK_TOUCH_* defaults from them.
#ifndef FREEINK_DEVICE_E1001
#define FREEINK_DEVICE_E1001 0
#endif
#if FREEINK_DEVICE_E1001
#define FREEINK_MCU_S3 1
#define FREEINK_DRIVER_UC8179_E1001 1
#define FREEINK_BOARD_RTC 1
#endif

namespace BoardConfig {

// --- Seeed reTerminal E1001: ESP32-S3R8 (8 MB PSRAM, 32 MB flash), UC8179 7.5" 800x480 ---
// Pins CONFIRMED on retail units with a bring-up sketch, then in daily use by the
// MicroSlate firmware (3.0.x releases): full refresh 1.6 s. No touch, no frontlight.
// Panel mount is NO_FLIP.
namespace seeed_e1001 {

// --- Pins ---------------------------------------------------------------------
// SPI bus, shared by the display and the SD card.
constexpr int8_t SPI_BUS0_SCLK = 7;
constexpr int8_t SPI_BUS0_MOSI = 9;
constexpr int8_t SPI_BUS0_MISO = 8;  // only the SD card drives it
constexpr int8_t SPI_CS_EPD = 10;
constexpr int8_t SPI_CS_SD = 14;

// The panel rail is always on.
constexpr int8_t GPIO_EPD_DC = 11;
constexpr int8_t GPIO_EPD_RST = 12;
constexpr int8_t GPIO_EPD_BUSY = 13;

constexpr int8_t GPIO_SD_POWER = 16;  // active-high

// Three active-low keys, bench-verified. KEY0 (green) is confirm on a click and
// sleep on a hold.
constexpr int8_t GPIO_BUTTON_KEY0 = 3;
constexpr int8_t GPIO_BUTTON_UP = 4;    // KEY1
constexpr int8_t GPIO_BUTTON_DOWN = 5;  // KEY2

// Battery through a 10k/10k divider. The divider has its own enable, which must be
// HIGH for the ADC reading to mean anything; it is carried as a power latch, driven
// HIGH first thing in boot.
constexpr int8_t ADC_BATTERY = 1;
constexpr int8_t GPIO_BATTERY_DIVIDER_ENABLE = 21;

// I2C0: RTC and the SHT40.
constexpr int8_t I2C_BUS0_SDA = 19;
constexpr int8_t I2C_BUS0_SCL = 20;
constexpr uint32_t I2C_BUS0_HZ = 400000;

// I2C1 (SDA 39 / SCL 40) carries the charger at 0x6B; not covered.

// --- I2C devices (I2C bus 0, Wire) -------------------------------------------
constexpr uint8_t I2C_ADDR_RTC_PCF8563 = 0x51;
// Also on the bus: SHT40 at 0x44, which has no EnvironmentSensor backend.

// --- Peripherals --------------------------------------------------------------
constexpr DisplayPins DISPLAY_PINS = {
    .sclk = SPI_BUS0_SCLK,
    .mosi = SPI_BUS0_MOSI,
    .cs = SPI_CS_EPD,
    .dc = GPIO_EPD_DC,
    .rst = GPIO_EPD_RST,
    .busy = GPIO_EPD_BUSY,
};

constexpr SdPins SD_PINS = {
    .sclk = SPI_BUS0_SCLK,
    .miso = SPI_BUS0_MISO,
    .mosi = SPI_BUS0_MOSI,
    .cs = SPI_CS_SD,
    .powerEnable = GPIO_SD_POWER,
    .separateSpi = false,
    .spiHz = 10000000,
    .powerActiveHigh = true,
    .powerCycleOnMount = true,
};

constexpr InputPins BUTTONS = {
    .confirm = GPIO_BUTTON_KEY0,
    .up = GPIO_BUTTON_UP,
    .down = GPIO_BUTTON_DOWN,
    .power = GPIO_BUTTON_KEY0,
    .powerActiveHigh = false,
};

constexpr SensorsConfig SENSORS = {
    .i2cSda = I2C_BUS0_SDA,
    .i2cScl = I2C_BUS0_SCL,
    .i2cHz = I2C_BUS0_HZ,
    .rtcAddr = I2C_ADDR_RTC_PCF8563,
    .i2cBus = 0,
    .rtcType = RtcType::Pcf8563,
};

constexpr PowerConfig POWER = {.latch0 = GPIO_BATTERY_DIVIDER_ENABLE};

// Not measured: CrossPoint's historical default.
constexpr ViewableInsets INSETS = {.top = 9, .right = 3, .bottom = 3, .left = 3};

}  // namespace seeed_e1001

// --- Profile ------------------------------------------------------------------
// Not on this board: touch, frontlight, audio, LEDs, SDMMC, fuel gauge, mic, a
// charge-status pin, USB detect.
constexpr BoardProfile SEEED_E1001 = {
    .board = Board::SeeedE1001,
    .name = "seeed_e1001",
    .inputStyle = InputStyle::DigitalConfirmPowerHold,  // green key: click confirms, hold sleeps
    .displayController = DisplayController::UC8179,
    .displayWidth = 800,
    .displayHeight = 480,
    .display = seeed_e1001::DISPLAY_PINS,
    // Probe-verified at 2 MHz; 4 MHz is the conservative first step up.
    .displaySpiHz = 4000000,
    .sd = seeed_e1001::SD_PINS,
    .input = seeed_e1001::BUTTONS,
    .batteryAdc = seeed_e1001::ADC_BATTERY,
    .batteryDividerMultiplier = 2.0f,
    .orientation = NO_FLIP,
    .sensors = seeed_e1001::SENSORS,
    .uiScale = 1.0f,  // button device
    .power = seeed_e1001::POWER,
    .viewableInsets = seeed_e1001::INSETS,
};

}  // namespace BoardConfig
