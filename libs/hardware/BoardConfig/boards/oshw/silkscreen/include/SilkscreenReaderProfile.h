#pragma once

// FreeInk SDK — Silkscreen board profile (ESP32-S3).
// Included through boards/BoardList.h; firmware includes BoardConfig.h.
// See boards/README.md for the layout.

#include "../../../../include/BoardConfigTypes.h"

// --- Build composition --------------------------------------------------------
// Selected with -DFREEINK_DEVICE_SILKSCREEN=1. When selected, this board states its MCU
// family, panel drivers and FREEINK_BOARD_* facts; BoardConfig.h derives the
// build's FREEINK_CAP_* / FREEINK_TOUCH_* defaults from them.
#if !defined(FREEINK_DEVICE_SILKSCREEN) && defined(FREEINK_DEVICE_DELINK) && FREEINK_DEVICE_DELINK
#define FREEINK_DEVICE_SILKSCREEN 1  // the board's former name
#endif
#ifndef FREEINK_DEVICE_SILKSCREEN
#define FREEINK_DEVICE_SILKSCREEN 0
#endif
#if FREEINK_DEVICE_SILKSCREEN
#define FREEINK_MCU_S3 1
#define FREEINK_DRIVER_SSD1677 1
#define FREEINK_BOARD_FRONTLIGHT 1
#define FREEINK_BOARD_SD_SDMMC 1
#endif

namespace BoardConfig {

// --- Silkscreen (X4-class GDEQ0426T82 panel on ESP32-S3) — SSD1677 + frontlight ---
// Open-hardware reader mainboard, formerly "de-link":
// https://github.com/iandchasse/silkscreen-pcb
// Reuses the SSD1677 driver (same controller/panel as X4); differs at the board
// level: S3 MCU, SDMMC SD, warm/cool PWM frontlight.
//
// Orientation: this profile ships NO_FLIP (X4 orientation). A board that mounts
// the panel rotated sets `ROTATE_180` (or a mirror) here, and the SSD1677 driver
// applies it in hardware (mirrorX via RAM addressing, mirrorY via gate scan). Any
// board injects its own mount transform the same way.
namespace silkscreen {

// --- Pins ---------------------------------------------------------------------
// SPI bus for the display. Write-only.
constexpr int8_t SPI_BUS0_SCLK = 8;
constexpr int8_t SPI_BUS0_MOSI = 10;
constexpr int8_t SPI_CS_EPD = 21;

constexpr int8_t GPIO_EPD_DC = 4;
constexpr int8_t GPIO_EPD_RST = 5;
constexpr int8_t GPIO_EPD_BUSY = 6;

// SD slot, 4-bit SDMMC. SdFat can't drive SDIO, so SDCardManager mounts an
// FsVolume on a native esp-idf SDMMC block device (FREEINK_SD_SDMMC).
constexpr int8_t SDMMC_BUS0_CLK = 39;
constexpr int8_t SDMMC_BUS0_CMD = 40;
constexpr int8_t SDMMC_BUS0_D0 = 38;
constexpr int8_t SDMMC_BUS0_D1 = 48;
constexpr int8_t SDMMC_BUS0_D2 = 42;
constexpr int8_t SDMMC_BUS0_D3 = 41;

constexpr int8_t GPIO_BUTTON_POWER = 3;  // active-HIGH (INPUT_PULLDOWN)

// NOTE: GPIO4 and GPIO5 are each listed twice, here and for the panel (D/C, reset), and
// GPIO6 is both the panel's BUSY and one of the light pins below. Each pin can have only
// one of those uses, so check them against the schematic before relying on them.
constexpr int8_t ADC_BATTERY = 4;

// Primary brightness PWM. The warm/cool/rail/fault pins (GPIO6/7/17/18) are not
// driven.
constexpr int8_t PWM_FRONTLIGHT = 5;

// --- Peripherals --------------------------------------------------------------
constexpr DisplayPins DISPLAY_PINS = {
    .sclk = SPI_BUS0_SCLK,
    .mosi = SPI_BUS0_MOSI,
    .cs = SPI_CS_EPD,
    .dc = GPIO_EPD_DC,
    .rst = GPIO_EPD_RST,
    .busy = GPIO_EPD_BUSY,
};

// The card runs SDMMC (SDMMC below). This is the SPI-mode view of the same card
// pins, unused.
constexpr SdPins SD_PINS = {
    .sclk = SDMMC_BUS0_CLK,
    .miso = SDMMC_BUS0_D0,
    .mosi = SDMMC_BUS0_CMD,
    .cs = SDMMC_BUS0_D3,
    .separateSpi = true,
};

constexpr SdmmcPins SDMMC = {
    .clk = SDMMC_BUS0_CLK,
    .cmd = SDMMC_BUS0_CMD,
    .d0 = SDMMC_BUS0_D0,
    .d1 = SDMMC_BUS0_D1,
    .d2 = SDMMC_BUS0_D2,
    .d3 = SDMMC_BUS0_D3,
    .busWidth = 4,
};

// Front buttons on the X4's resistor ladders: back..down are InputManager button
// IDs (BTN_BACK = 0 ... BTN_DOWN = 5), NOT GPIOs. See xteink_c3::ADC_LADDER_BUTTONS.
// Power is a real GPIO, active-HIGH here.
constexpr InputPins BUTTONS = {
    .back = 0,
    .confirm = 1,
    .left = 2,
    .right = 3,
    .up = 4,
    .down = 5,
    .power = GPIO_BUTTON_POWER,
    .powerActiveHigh = true,
};

constexpr FrontlightConfig FRONTLIGHT = {
    .gpio = PWM_FRONTLIGHT,
    .pwmFrequency = 20000,
    .pwmResolutionBits = 8,
    .activeHigh = true,
};

// Not measured: CrossPoint's historical default.
constexpr ViewableInsets INSETS = {.top = 9, .right = 3, .bottom = 3, .left = 3};

}  // namespace silkscreen

// --- Profile ------------------------------------------------------------------
// Not on this board: touch, audio, LEDs, fuel gauge, mic, I2C sensors, a
// charge-status pin, USB detect.
constexpr BoardProfile SILKSCREEN = {
    .board = Board::Silkscreen,
    .name = "silkscreen",
    .inputStyle = InputStyle::XteinkAdcLadder,
    .displayController = DisplayController::SSD1677,
    .displayWidth = 800,
    .displayHeight = 480,
    .display = silkscreen::DISPLAY_PINS,
    .displaySpiHz = 0,  // SSD1677 driver default (20 MHz)
    .sd = silkscreen::SD_PINS,
    .input = silkscreen::BUTTONS,
    .batteryAdc = silkscreen::ADC_BATTERY,
    .batteryDividerMultiplier = 2.0f,
    .frontlight = silkscreen::FRONTLIGHT,
    .orientation = NO_FLIP,
    .sdmmc = silkscreen::SDMMC,
    .uiScale = 1.0f,
    .viewableInsets = silkscreen::INSETS,
};
[[deprecated("renamed to SILKSCREEN")]] inline constexpr const BoardProfile& DE_LINK = SILKSCREEN;

}  // namespace BoardConfig
