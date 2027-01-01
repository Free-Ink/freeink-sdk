#pragma once

// FreeInk SDK — OnePage board profile (ESP32-C61).
// Included through boards/BoardList.h; firmware includes BoardConfig.h.
// See boards/README.md for the layout.

#include "../../../../include/BoardConfigTypes.h"

// --- Build composition --------------------------------------------------------
// Selected with -DFREEINK_DEVICE_ONEPAGE=1. When selected, this board states its MCU
// family, panel drivers and FREEINK_BOARD_* facts; BoardConfig.h derives the
// build's FREEINK_CAP_* / FREEINK_TOUCH_* defaults from them.
#ifndef FREEINK_DEVICE_ONEPAGE
#define FREEINK_DEVICE_ONEPAGE 0
#endif
#if FREEINK_DEVICE_ONEPAGE
#define FREEINK_MCU_C61 1
#define FREEINK_DRIVER_SSD1677 1
#endif

namespace BoardConfig {

namespace onepage {

// --- Pins ---------------------------------------------------------------------
// SPI bus, shared by the display and the SD card.
constexpr int8_t SPI_BUS0_SCLK = 22;
constexpr int8_t SPI_BUS0_MOSI = 23;
constexpr int8_t SPI_BUS0_MISO = 24;  // only the SD card drives it
constexpr int8_t SPI_CS_EPD = 25;
constexpr int8_t SPI_CS_SD = 26;

constexpr int8_t GPIO_EPD_DC = 8;
constexpr int8_t GPIO_EPD_RST = 27;
constexpr int8_t GPIO_EPD_BUSY = 29;

constexpr int8_t GPIO_SD_POWER = 27;  // the same GPIO as GPIO_EPD_RST

// 4-key front ADC ladder plus three side GPIO keys. Active-low.
constexpr int8_t ADC_BUTTON_LADDER = 4;
constexpr int8_t GPIO_BUTTON_UP = 6;
constexpr int8_t GPIO_BUTTON_DOWN = 9;
constexpr int8_t GPIO_BUTTON_POWER = 2;

constexpr int8_t ADC_BATTERY = 5;  // ADC1_CH3

// LM66200 ST: open-drain, LOW while USB is present. Read both as the charge status
// and as USB detect.
constexpr int8_t GPIO_USB_STATUS = 11;

constexpr int8_t GPIO_CHARGE_ENABLE = 10;  // active-high

// --- Peripherals --------------------------------------------------------------
constexpr DisplayPins DISPLAY_PINS = {
    .sclk = SPI_BUS0_SCLK,
    .mosi = SPI_BUS0_MOSI,
    .cs = SPI_CS_EPD,
    .dc = GPIO_EPD_DC,
    .rst = GPIO_EPD_RST,
    .busy = GPIO_EPD_BUSY,
};

// SD transactions stay at 20 MHz.
constexpr SdPins SD_PINS = {
    .sclk = SPI_BUS0_SCLK,
    .miso = SPI_BUS0_MISO,
    .mosi = SPI_BUS0_MOSI,
    .cs = SPI_CS_SD,
    .powerEnable = GPIO_SD_POWER,
    .separateSpi = false,
    .spiHz = 20000000,
    .powerActiveHigh = true,
    .powerCycleOnMount = true,
};

constexpr InputPins BUTTONS = {
    .up = GPIO_BUTTON_UP,
    .down = GPIO_BUTTON_DOWN,
    .power = GPIO_BUTTON_POWER,
    .powerActiveHigh = false,
    .adcLadderPin = ADC_BUTTON_LADDER,
};

constexpr PowerConfig POWER = {
    .chargeEnable = GPIO_CHARGE_ENABLE,
    .chargeEnableActiveHigh = true,
};

// The full 800x480 panel frame is viewable.
constexpr ViewableInsets INSETS = {.top = 0, .right = 0, .bottom = 0, .left = 0};

}  // namespace onepage

// --- Profile ------------------------------------------------------------------
// Not on this board: touch, frontlight, audio, LEDs, SDMMC, fuel gauge, mic, I2C
// sensors.
constexpr BoardProfile ONEPAGE = {
    .board = Board::OnePage,
    .name = "onepage",
    .inputStyle = InputStyle::OnePageAdcLadder,
    .displayController = DisplayController::SSD1677,
    .displayWidth = 800,
    .displayHeight = 480,
    .display = onepage::DISPLAY_PINS,
    .displaySpiHz = 20000000,  // SSD1677 write limit
    .sd = onepage::SD_PINS,
    .input = onepage::BUTTONS,
    .batteryAdc = onepage::ADC_BATTERY,
    .batteryChargeStatus = onepage::GPIO_USB_STATUS,
    .batteryDividerMultiplier = 2.0f,
    .usbDetect = onepage::GPIO_USB_STATUS,
    .orientation = NO_FLIP,
    .uiScale = 1.0f,
    .power = onepage::POWER,
    .viewableInsets = onepage::INSETS,
    .batteryChargeStatusActiveHigh = false,  // LOW = USB present
    .usbDetectActiveHigh = false,            // LOW while a cable is attached
};

static_assert(ONEPAGE.displayWidth / 8 * ONEPAGE.displayHeight == 48000,
              "OnePage framebuffer must be 48,000 bytes (800/8 x 480)");

}  // namespace BoardConfig
