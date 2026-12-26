#pragma once

// FreeInk SDK — M5Stack PaperColor board profile (ESP32-S3).
// Included through boards/BoardList.h; firmware includes BoardConfig.h.
// See boards/README.md for the layout.

#include "../../../../include/BoardConfigTypes.h"

// --- Build composition --------------------------------------------------------
// Selected with -DFREEINK_DEVICE_M5=1. When selected, this board states its MCU
// family, panel drivers and FREEINK_BOARD_* facts; BoardConfig.h derives the
// build's FREEINK_CAP_* / FREEINK_TOUCH_* defaults from them.
#ifndef FREEINK_DEVICE_M5
#define FREEINK_DEVICE_M5 0
#endif
#if FREEINK_DEVICE_M5
#define FREEINK_MCU_S3 1
#define FREEINK_BOARD_COLOR 1
#define FREEINK_BOARD_AUDIO 1
#define FREEINK_BOARD_LED 1
// Two interchangeable display backends: the hand-rolled ED2208 driver (default)
// or M5's official M5GFX/M5Unified path (-DFREEINK_M5_OFFICIAL=1).
#if defined(FREEINK_M5_OFFICIAL) && FREEINK_M5_OFFICIAL
#define FREEINK_DRIVER_M5_OFFICIAL 1
#else
#define FREEINK_DRIVER_ED2208 1
#endif
#endif

namespace BoardConfig {

// --- M5Stack PaperColor — ESP32-S3, ED2208 color panel, M5PM1 PMIC -----------
namespace m5stack_papercolor {

// --- Pins ---------------------------------------------------------------------
// SPI bus shared by the display and the SD card.
constexpr int8_t SPI_BUS0_SCLK = 15;
constexpr int8_t SPI_BUS0_MOSI = 13;
constexpr int8_t SPI_BUS0_MISO = 14;
constexpr int8_t SPI_CS_EPD = 44;
constexpr int8_t SPI_CS_SD = 47;

constexpr int8_t GPIO_EPD_DC = 43;
constexpr int8_t GPIO_EPD_RST = 12;
constexpr int8_t GPIO_EPD_BUSY = 11;

// One key is confirm, back (on hold) and power.
constexpr int8_t GPIO_BUTTON_MAIN = 1;
constexpr int8_t GPIO_BUTTON_UP = 10;
constexpr int8_t GPIO_BUTTON_DOWN = 9;

// System I2C bus, shared with the M5PM1 PMIC, 100 kHz.
constexpr int8_t I2C_BUS0_SDA = 3;
constexpr int8_t I2C_BUS0_SCL = 2;

// Audio, from the official pin map (docs.m5stack.com/en/core/PaperColor) and
// M5Unified's speaker bring-up. The MCLK line (GPIO42) is deliberately left
// unwired: like M5Unified, the codec derives its clock from BCLK (reg 0x01=0xB5 /
// 0x02=0x18), which makes the init sample-rate-agnostic.
constexpr int8_t I2S_BUS0_BCLK = 40;
constexpr int8_t I2S_BUS0_LRCLK = 41;  // WS
constexpr int8_t I2S_BUS0_DOUT = 38;
constexpr int8_t GPIO_AUDIO_POWER = 45;  // AUDIO_PWR_EN: powers the codec/mic rail
constexpr int8_t GPIO_SPEAKER_AMP = 46;  // SPK_EN: AW8737A amp, raised only while playing

constexpr int8_t GPIO_LED_DATA = 21;  // WS2812 RGB LEDs

// --- I2C devices (I2C bus 0, Wire) -------------------------------------------
constexpr uint8_t I2C_ADDR_CODEC_ES8311 = 0x18;
// Also on the bus, not driven here: the M5PM1 PMIC (M5Pm1.h) and the ES7210 mic
// ADC (0x40).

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
    .separateSpi = false,
};

constexpr InputPins BUTTONS = {
    .back = GPIO_BUTTON_MAIN,
    .confirm = GPIO_BUTTON_MAIN,
    .up = GPIO_BUTTON_UP,
    .down = GPIO_BUTTON_DOWN,
    .power = GPIO_BUTTON_MAIN,
    .powerActiveHigh = false,
};

// ES8311 mono codec, I2S master.
constexpr AudioConfig AUDIO = {
    .output = AudioOutput::I2sEs8311,
    .bclk = I2S_BUS0_BCLK,
    .lrclk = I2S_BUS0_LRCLK,
    .dout = I2S_BUS0_DOUT,
    .mclk = PIN_UNASSIGNED,
    .enable = GPIO_AUDIO_POWER,
    .enableActiveHigh = true,
    .ampEnable = GPIO_SPEAKER_AMP,
    .codecSda = I2C_BUS0_SDA,
    .codecScl = I2C_BUS0_SCL,
    .codecAddr = I2C_ADDR_CODEC_ES8311,
};

// Bench-verified GRB. The LED rail is the M5PM1's 3.3V LDO.
constexpr LedConfig LEDS = {
    .data = GPIO_LED_DATA,
    .count = 2,
    .colorOrder = LedColorOrder::GRB,
    .pmicRgbPower = true,
};

// Not measured: CrossPoint's historical default.
constexpr ViewableInsets INSETS = {.top = 9, .right = 3, .bottom = 3, .left = 3};

}  // namespace m5stack_papercolor

// --- Profile ------------------------------------------------------------------
// Not on this board: touch, frontlight, battery ADC pin, fuel gauge, I2C sensors,
// a charge-status pin, USB detect, a power latch.
constexpr BoardProfile M5STACK_PAPER_COLOR = {
    .board = Board::M5StackPaperColor,
    .name = "m5stack_papercolor",
    .inputStyle = InputStyle::DigitalConfirmBackHold,
    .displayController = DisplayController::ED2208,
    .displayWidth = 400,
    .displayHeight = 600,
    .display = m5stack_papercolor::DISPLAY_PINS,
    .displaySpiHz = 0,  // ED2208 driver default (4 MHz)
    .sd = m5stack_papercolor::SD_PINS,
    .input = m5stack_papercolor::BUTTONS,
    .audio = m5stack_papercolor::AUDIO,
    .leds = m5stack_papercolor::LEDS,
    .orientation = NO_FLIP,
    .uiScale = 1.0f,
    .viewableInsets = m5stack_papercolor::INSETS,
};

}  // namespace BoardConfig
