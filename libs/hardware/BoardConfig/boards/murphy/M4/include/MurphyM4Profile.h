#pragma once

// FreeInk SDK — Murphy M4 board profile (ESP32-S3).
// Included through boards/BoardList.h; firmware includes BoardConfig.h.
// See boards/README.md for the layout.

#include "../../../../include/BoardConfigTypes.h"

// --- Build composition --------------------------------------------------------
// Selected with -DFREEINK_DEVICE_MURPHY_M4=1. When selected, this board states its MCU
// family, panel drivers and FREEINK_BOARD_* facts; BoardConfig.h derives the
// build's FREEINK_CAP_* / FREEINK_TOUCH_* defaults from them.
#ifndef FREEINK_DEVICE_MURPHY_M4
#define FREEINK_DEVICE_MURPHY_M4 0
#endif
#if FREEINK_DEVICE_MURPHY_M4
#define FREEINK_MCU_S3 1
#define FREEINK_DRIVER_SSD1677 1
#define FREEINK_BOARD_TOUCH 1
#define FREEINK_BOARD_TOUCH_FT6336U 1
#define FREEINK_BOARD_FRONTLIGHT 1
#define FREEINK_BOARD_WARMLIGHT 1
#define FREEINK_BOARD_SD_SDMMC 1
#endif

namespace BoardConfig {

// --- Murphy M4 — ESP32-S3R8, SSD1677 (480x800 portrait), FT6336U touch, dual frontlight ---
// Touch wiring follows the CrossPoint-derived Murphy Reader v1.2.16 implementation
// recovered from its ESP-IDF image.
namespace murphy_m4 {

// --- Pins ---------------------------------------------------------------------
// SPI bus for the display. Write-only.
constexpr int8_t SPI_BUS0_SCLK = 4;
constexpr int8_t SPI_BUS0_MOSI = 3;
constexpr int8_t SPI_CS_EPD = 5;

constexpr int8_t GPIO_EPD_DC = 6;
constexpr int8_t GPIO_EPD_RST = 7;
constexpr int8_t GPIO_EPD_BUSY = 8;

// SD slot, 4-bit SDMMC, with an independent power gate (active LOW).
constexpr int8_t SDMMC_BUS0_CLK = 16;
constexpr int8_t SDMMC_BUS0_CMD = 15;
constexpr int8_t SDMMC_BUS0_D0 = 17;
constexpr int8_t SDMMC_BUS0_D1 = 18;
constexpr int8_t SDMMC_BUS0_D2 = 11;
constexpr int8_t SDMMC_BUS0_D3 = 14;
constexpr int8_t GPIO_SD_POWER = 10;

// Top = up/prev, middle = down/next, bottom = confirm and power (shared, as on the
// M3). Active-low.
constexpr int8_t GPIO_BUTTON_UP = 1;
constexpr int8_t GPIO_BUTTON_DOWN = 2;
constexpr int8_t GPIO_BUTTON_CONFIRM = 0;

// Measured with a 2:1 divider on hardware.
constexpr int8_t ADC_BATTERY = 9;

// Touch I2C (Murphy Reader v1.2.16).
constexpr int8_t I2C_BUS0_SDA = 13;
constexpr int8_t I2C_BUS0_SCL = 12;

constexpr int8_t GPIO_TOUCH_INT = 44;     // active LOW
constexpr int8_t GPIO_TOUCH_POWER = 45;   // active LOW (PMOS)
constexpr int8_t GPIO_TOUCH_RST = GPIO_EPD_RST;  // shares GPIO7 with the panel reset

// Dual-channel frontlight, 25 kHz / 10-bit PWM, active-HIGH.
constexpr int8_t PWM_FRONTLIGHT_COOL = 47;
constexpr int8_t PWM_FRONTLIGHT_WARM = 48;

// --- I2C devices (I2C bus 0) -------------------------------------------------
constexpr uint8_t I2C_ADDR_TOUCH_FT6336U = 0x2E;

// --- Peripherals --------------------------------------------------------------
constexpr DisplayPins DISPLAY_PINS = {
    .sclk = SPI_BUS0_SCLK,
    .mosi = SPI_BUS0_MOSI,
    .cs = SPI_CS_EPD,
    .dc = GPIO_EPD_DC,
    .rst = GPIO_EPD_RST,
    .busy = GPIO_EPD_BUSY,
};

// The card is SDMMC (SDMMC below); SdPins carries only its power gate.
constexpr SdPins SD_PINS = {
    .sclk = PIN_UNASSIGNED,
    .miso = PIN_UNASSIGNED,
    .mosi = PIN_UNASSIGNED,
    .cs = PIN_UNASSIGNED,
    .powerEnable = GPIO_SD_POWER,
    .separateSpi = false,
    .powerActiveHigh = false,
    .powerCycleOnMount = true,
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

constexpr InputPins BUTTONS = {
    .confirm = GPIO_BUTTON_CONFIRM,
    .up = GPIO_BUTTON_UP,
    .down = GPIO_BUTTON_DOWN,
    .power = GPIO_BUTTON_CONFIRM,
    .powerActiveHigh = false,
};

// The sensor is portrait (X 0-479, Y 0-799) on a landscape panel: swapXY.
constexpr TouchConfig TOUCH = {
    .controller = TouchController::Ft6336u,
    .sda = I2C_BUS0_SDA,
    .scl = I2C_BUS0_SCL,
    .irq = GPIO_TOUCH_INT,
    .reset = GPIO_TOUCH_RST,
    .i2cAddress = I2C_ADDR_TOUCH_FT6336U,
    .rawMinX = 0,
    .rawMaxX = 799,
    .rawMinY = 0,
    .rawMaxY = 479,
    .synthesizeConfirm = false,
    .irqActiveLow = true,
    .powerEnable = GPIO_TOUCH_POWER,
    .swapXY = true,
    .flipX = false,
    .flipY = true,
    .hasHomeKey = false,
    .powerEnableActiveHigh = false,
};

constexpr FrontlightConfig FRONTLIGHT = {
    .gpio = PWM_FRONTLIGHT_COOL,
    .pwmFrequency = 25000,
    .pwmResolutionBits = 10,
    .activeHigh = true,
    .gpioWarm = PWM_FRONTLIGHT_WARM,
};

// Not measured: CrossPoint's historical default.
constexpr ViewableInsets INSETS = {.top = 9, .right = 3, .bottom = 3, .left = 3};

}  // namespace murphy_m4

// --- Profile ------------------------------------------------------------------
// Not on this board: audio, LEDs, fuel gauge, mic, I2C sensors, a charge-status
// pin, USB detect (native USB, no detect GPIO).
constexpr BoardProfile MURPHY_M4 = {
    .board = Board::MurphyM4,
    .name = "murphy_m4",
    .inputStyle = InputStyle::DigitalFiveKey,
    .displayController = DisplayController::SSD1677,
    // The GDEQ0426T82 panel has 800 source lines and 480 gate lines — landscape
    // regardless of physical housing orientation. SSD1677 gate count = height-1 =
    // 479, matching the factory firmware. The M4 physically mounts this landscape
    // panel in a portrait housing; a software rotation will be added later.
    .displayWidth = 800,
    .displayHeight = 480,
    .display = murphy_m4::DISPLAY_PINS,
    .displaySpiHz = 20000000,  // conservative start; SSD1677 supports up to 40 MHz
    .sd = murphy_m4::SD_PINS,
    .input = murphy_m4::BUTTONS,
    .batteryAdc = murphy_m4::ADC_BATTERY,
    .batteryDividerMultiplier = 2.0f,
    .touch = murphy_m4::TOUCH,
    .frontlight = murphy_m4::FRONTLIGHT,
    .orientation = NO_FLIP,
    .sdmmc = murphy_m4::SDMMC,
    .uiScale = 1.2f,  // touch device
    .viewableInsets = murphy_m4::INSETS,
};

}  // namespace BoardConfig
