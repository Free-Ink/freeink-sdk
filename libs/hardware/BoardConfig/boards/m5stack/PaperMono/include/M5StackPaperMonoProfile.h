#pragma once

// FreeInk SDK — M5Stack Paper Mono board profile (ESP32-S3).
// Included through boards/BoardList.h; firmware includes BoardConfig.h.
// See boards/README.md for the layout.

#include "../../../../include/BoardConfigTypes.h"

// --- Build composition --------------------------------------------------------
// Selected with -DFREEINK_DEVICE_PAPERMONO=1. When selected, this board states its MCU
// family, panel drivers and FREEINK_BOARD_* facts; BoardConfig.h derives the
// build's FREEINK_CAP_* / FREEINK_TOUCH_* defaults from them.
#ifndef FREEINK_DEVICE_PAPERMONO
#define FREEINK_DEVICE_PAPERMONO 0
#endif
#if FREEINK_DEVICE_PAPERMONO
#define FREEINK_MCU_S3 1
#define FREEINK_DRIVER_PAPER_MONO 1
#define FREEINK_BOARD_TOUCH 1
#define FREEINK_BOARD_TOUCH_FT5X06 1
#define FREEINK_BOARD_FRONTLIGHT 1
#define FREEINK_BOARD_MIC 1
#define FREEINK_BOARD_RTC 1
#define FREEINK_BOARD_IMU 1
#define FREEINK_BOARD_BUZZER 1
#define FREEINK_BOARD_LED 1
#define FREEINK_BOARD_SD_SDMMC 1
#define FREEINK_BOARD_FB_PSRAM 1
#endif

namespace BoardConfig {

// --- M5Stack Paper Mono — ESP32-S3, 800x480 SSD1677 --------------------------
// EPD power/reset and the microSD rail are switched by the on-board M5IOE1;
// their direct GPIO fields stay unassigned and the consumer board-support
// library supplies the corresponding hooks (see M5Ioe1.h for the pin map).
namespace m5stack_papermono {

// --- Pins ---------------------------------------------------------------------
// SPI bus for the display. Write-only; reset is on the M5IOE1.
constexpr int8_t SPI_BUS0_SCLK = 15;
constexpr int8_t SPI_BUS0_MOSI = 14;
constexpr int8_t SPI_CS_EPD = 16;

constexpr int8_t GPIO_EPD_DC = 17;
constexpr int8_t GPIO_EPD_BUSY = 18;

// SD slot, 4-bit SDMMC. Its power rail is on the M5IOE1.
constexpr int8_t SDMMC_BUS0_CLK = 13;
constexpr int8_t SDMMC_BUS0_CMD = 12;
constexpr int8_t SDMMC_BUS0_D0 = 11;
constexpr int8_t SDMMC_BUS0_D1 = 10;
constexpr int8_t SDMMC_BUS0_D2 = 9;
constexpr int8_t SDMMC_BUS0_D3 = 8;

constexpr int8_t GPIO_BUTTON_UP = 2;
constexpr int8_t GPIO_BUTTON_DOWN = 3;

// Internal I2C bus shared by the M5PM1, M5IOE1, touch, RTC and IMU.
constexpr int8_t I2C_BUS0_SDA = 47;
constexpr int8_t I2C_BUS0_SCL = 48;
constexpr uint32_t I2C_BUS0_HZ = 100000;

constexpr int8_t GPIO_TOUCH_INT = 4;

// Passive beeper switched by an NMOS from the 3V3_L2 core rail: a plain LEDC tone
// pin for the Buzzer lib, no codec on board.
constexpr int8_t PWM_BUZZER = 42;

// PDM MEMS mic. Its power rail is M5IOE1 IO12, not an ESP GPIO — the consumer's
// board bring-up raises it (m5ioe1::PIN_MIC_POWER) before capture.
constexpr int8_t PDM_BUS0_CLK = 45;
constexpr int8_t PDM_BUS0_DATA = 46;

// --- I2C devices (I2C bus 0, Wire) -------------------------------------------
constexpr uint8_t I2C_ADDR_RTC_RX8130 = 0x32;
constexpr uint8_t I2C_ADDR_TOUCH_FT6336 = 0x38;
constexpr uint8_t I2C_ADDR_IMU_BMI270 = 0x68;
// Also on the bus: the M5PM1 PMIC (M5Pm1.h) and the M5IOE1 expander (M5Ioe1.h).

// --- Peripherals --------------------------------------------------------------
constexpr DisplayPins DISPLAY_PINS = {
    .sclk = SPI_BUS0_SCLK,
    .mosi = SPI_BUS0_MOSI,
    .cs = SPI_CS_EPD,
    .dc = GPIO_EPD_DC,
    .rst = PIN_UNASSIGNED,
    .busy = GPIO_EPD_BUSY,
};

// The card is SDMMC (SDMMC below); SdPins carries nothing.
constexpr SdPins SD_PINS = {
    .sclk = PIN_UNASSIGNED,
    .miso = PIN_UNASSIGNED,
    .mosi = PIN_UNASSIGNED,
    .cs = PIN_UNASSIGNED,
    .separateSpi = false,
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

// Two keys; holds synthesize back/confirm/power (DigitalTwoButton).
constexpr InputPins BUTTONS = {
    .up = GPIO_BUTTON_UP,
    .down = GPIO_BUTTON_DOWN,
    .power = PIN_UNASSIGNED,
    .powerActiveHigh = false,
};

// FT6336 is register-compatible with the FT5x06 family. It reports a portrait
// 480x800 frame, so swap it into the panel-native 800x480 frame. Paper Mono's EPD
// source is rotated 180 degrees by the board profile; flip the post-swap Y axis so
// touch follows the displayed framebuffer.
constexpr TouchConfig TOUCH = {
    .controller = TouchController::Ft5x06,
    .sda = I2C_BUS0_SDA,
    .scl = I2C_BUS0_SCL,
    .irq = GPIO_TOUCH_INT,
    .reset = PIN_UNASSIGNED,
    .i2cAddress = I2C_ADDR_TOUCH_FT6336,
    .rawMinX = 0,
    .rawMaxX = 799,
    .rawMinY = 0,
    .rawMaxY = 479,
    .synthesizeConfirm = false,
    .irqActiveLow = true,
    .swapXY = true,
    .flipX = false,
    .flipY = true,
    .hasHomeKey = false,
};

// AW9967 boost LED driver whose CTRL input is the M5PM1's GPIO3 routed to its PWM0
// engine (5 kHz, 12-bit) — no ESP pin involved. The AW9967 runs from the EPD rail,
// so it only lights while EPD power is on.
constexpr FrontlightConfig FRONTLIGHT = {
    .gpio = PIN_UNASSIGNED,
    .pwmFrequency = 5000,
    .pwmResolutionBits = 12,
    .activeHigh = true,
    .viaPm1Pwm = true,
};

// No codec: output None, the buzzer carries the tone pin.
constexpr AudioConfig AUDIO = {
    .output = AudioOutput::None,
    .buzzer = PWM_BUZZER,
};

// One discrete RGB LED: red on the PM1's LED output, green/blue on IOE1 IO8/IO9.
// LedManager's paperMonoDiscrete path drives it; colorOrder is unused.
constexpr LedConfig LEDS = {
    .data = PIN_UNASSIGNED,
    .count = 1,
    .colorOrder = LedColorOrder::RGB,
    .pmicRgbPower = false,
    .paperMonoDiscrete = true,
};

constexpr MicConfig MIC = {
    .input = MicInput::Pdm,
    .clk = PDM_BUS0_CLK,
    .data = PDM_BUS0_DATA,
};

// The BMI270 sits rotated 180° against the X3-frame convention, so both tilt axes
// are flipped. Its INT1 reaches the PM1's GPIO4, not an ESP pin; it is not used
// here.
constexpr SensorsConfig SENSORS = {
    .i2cSda = I2C_BUS0_SDA,
    .i2cScl = I2C_BUS0_SCL,
    .i2cHz = I2C_BUS0_HZ,
    .rtcAddr = I2C_ADDR_RTC_RX8130,
    .imuAddr = I2C_ADDR_IMU_BMI270,
    .i2cBus = 0,
    .rtcType = RtcType::Rx8130,
    .imuType = ImuType::Bmi270,
    .imuSwapXY = false,
    .imuFlipX = true,
    .imuFlipY = true,
};

// The recessed panel swallows an edge-hugging scroll indicator on the sides. 7 px
// sides as a starting value (mirroring the X4 Pro's tuned inset) — adjust after
// on-device measurement.
constexpr ViewableInsets INSETS = {.top = 9, .right = 7, .bottom = 3, .left = 7};

}  // namespace m5stack_papermono

// --- Profile ------------------------------------------------------------------
// Not on this board: battery ADC pin and fuel gauge (the M5PM1 reports the
// battery), a charge-status pin, USB detect, a power latch.
constexpr BoardProfile PAPER_MONO = {
    .board = Board::PaperMono,
    .name = "m5stack_paper_mono",
    .inputStyle = InputStyle::DigitalTwoButton,
    .displayController = DisplayController::SSD1677,
    .displayWidth = 800,
    .displayHeight = 480,
    .display = m5stack_papermono::DISPLAY_PINS,
    .displaySpiHz = 20000000,
    .sd = m5stack_papermono::SD_PINS,
    .input = m5stack_papermono::BUTTONS,
    .touch = m5stack_papermono::TOUCH,
    .frontlight = m5stack_papermono::FRONTLIGHT,
    .audio = m5stack_papermono::AUDIO,
    .leds = m5stack_papermono::LEDS,
    .orientation = ROTATE_180,
    .sdmmc = m5stack_papermono::SDMMC,
    .mic = m5stack_papermono::MIC,
    .sensors = m5stack_papermono::SENSORS,
    .uiScale = 1.0f,
    .viewableInsets = m5stack_papermono::INSETS,
};

}  // namespace BoardConfig
