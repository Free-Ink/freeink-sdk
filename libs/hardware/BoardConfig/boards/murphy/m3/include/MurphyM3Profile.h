#pragma once

// FreeInk SDK — Murphy M3 board profile (ESP32-S3).
// Included through boards/BoardList.h; firmware includes BoardConfig.h.
// See boards/README.md for the layout.

#include "../../../../include/BoardConfigTypes.h"

// --- Build composition --------------------------------------------------------
// Selected with -DFREEINK_DEVICE_MURPHY=1. When selected, this board states its MCU
// family, panel drivers and FREEINK_BOARD_* facts; BoardConfig.h derives the
// build's FREEINK_CAP_* / FREEINK_TOUCH_* defaults from them.
#ifndef FREEINK_DEVICE_MURPHY
#define FREEINK_DEVICE_MURPHY 0
#endif
#if FREEINK_DEVICE_MURPHY
#define FREEINK_MCU_S3 1
#define FREEINK_DRIVER_UC8253_MURPHY 1
#define FREEINK_BOARD_TOUCH_CHSC6X 1
#define FREEINK_BOARD_FRONTLIGHT 1
#define FREEINK_BOARD_AUDIO 1
#define FREEINK_BOARD_BUZZER 1
#define FREEINK_BOARD_RTC 1
#endif
// Experimental four-level gray on the Murphy M3 panel. See Uc8253MurphyDriver.h.
#ifndef FREEINK_MURPHY_GRAY
#define FREEINK_MURPHY_GRAY 0
#endif

namespace BoardConfig {

// --- Murphy M3 (CrowPanel 3.7") — UC8253, CHSC6x touch, PWM frontlight --------
namespace murphy_m3 {

// --- Pins ---------------------------------------------------------------------
// SPI bus 0: the display. Write-only.
constexpr int8_t SPI_BUS0_SCLK = 4;
constexpr int8_t SPI_BUS0_MOSI = 3;
constexpr int8_t SPI_CS_EPD = 5;

constexpr int8_t GPIO_EPD_DC = 6;
constexpr int8_t GPIO_EPD_RST = 7;
constexpr int8_t GPIO_EPD_BUSY = 8;

// SPI bus 1: the SD card. NOTE: these pins are a guess that predates the OEM
// firmware audio recovery, and they conflict with the proven I2S pins (39/40/41/42)
// and the shared I2C bus (13). Audio is the verified owner of those pins.
constexpr int8_t SPI_BUS1_SCLK = 39;
constexpr int8_t SPI_BUS1_MISO = 13;
constexpr int8_t SPI_BUS1_MOSI = 40;
constexpr int8_t SPI_CS_SD = 10;

// Top = up/prev, middle = down/next, bottom = confirm and power (shared). Active-low.
constexpr int8_t GPIO_BUTTON_UP = 1;
constexpr int8_t GPIO_BUTTON_DOWN = 2;
constexpr int8_t GPIO_BUTTON_CONFIRM = 0;

// The stock firmware samples analogRead(9) for battery voltage.
constexpr int8_t ADC_BATTERY = 9;

// I2C bus shared by touch, the audio codec and the RTC. The OEM firmware runs it at
// 100 kHz, and the touch driver starts it at that speed.
constexpr int8_t I2C_BUS0_SDA = 13;
constexpr int8_t I2C_BUS0_SCL = 12;
constexpr uint32_t I2C_BUS0_HZ = 100000;

constexpr int8_t GPIO_TOUCH_INT = 44;
// Active-LOW power gate for the touch chip (LOW = powered), not a reset line. It is
// in TouchConfig::reset, which the CHSC6x driver does not drive. Do not set
// holdResetInSleep: that would keep the chip powered during sleep.
constexpr int8_t GPIO_TOUCH_POWER = 45;

constexpr int8_t PWM_FRONTLIGHT = 48;

// Audio, recovered from the OEM firmware: I2S master (DIN unused). GPIO43 is driven
// HIGH by the stock board init and is kept as the enable line (not proven to be
// audio-specific, but the OEM bring-up notes say keep it high). GPIO46 carries a
// separate LEDC tone/buzzer path. No separate amp-enable pin.
constexpr int8_t I2S_BUS0_BCLK = 40;
constexpr int8_t I2S_BUS0_LRCLK = 39;  // WS
constexpr int8_t I2S_BUS0_DOUT = 41;
constexpr int8_t I2S_BUS0_MCLK = 42;
constexpr int8_t GPIO_AUDIO_ENABLE = 43;
constexpr int8_t PWM_BUZZER = 46;

// --- I2C devices (I2C bus 0) -------------------------------------------------
constexpr uint8_t I2C_ADDR_CODEC_ES8388 = 0x10;  // ES8388-compatible
constexpr uint8_t I2C_ADDR_TOUCH_CHSC6X = 0x2E;
constexpr uint8_t I2C_ADDR_RTC_RX8010 = 0x32;
// An AHT30 temperature/humidity sensor is at 0x38. It has no driver yet.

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
    .sclk = SPI_BUS1_SCLK,
    .miso = SPI_BUS1_MISO,
    .mosi = SPI_BUS1_MOSI,
    .cs = SPI_CS_SD,
    .separateSpi = true,
};

constexpr InputPins BUTTONS = {
    .confirm = GPIO_BUTTON_CONFIRM,
    .up = GPIO_BUTTON_UP,
    .down = GPIO_BUTTON_DOWN,
    .power = GPIO_BUTTON_CONFIRM,
    .powerActiveHigh = false,
};

constexpr TouchConfig TOUCH = {
    .controller = TouchController::Chsc6x,
    .sda = I2C_BUS0_SDA,
    .scl = I2C_BUS0_SCL,
    .irq = GPIO_TOUCH_INT,
    .reset = GPIO_TOUCH_POWER,
    .i2cAddress = I2C_ADDR_TOUCH_CHSC6X,
    .rawMinX = 24,
    .rawMaxX = 224,
    .rawMinY = 24,
    .rawMaxY = 398,
    .synthesizeConfirm = false,
    .irqActiveLow = true,
    .swapXY = false,
    .flipX = false,
    .flipY = false,
};

constexpr FrontlightConfig FRONTLIGHT = {
    .gpio = PWM_FRONTLIGHT,
    .pwmFrequency = 25000,
    .pwmResolutionBits = 10,
    .activeHigh = true,
};

constexpr AudioConfig AUDIO = {
    .output = AudioOutput::I2sEs8388,
    .bclk = I2S_BUS0_BCLK,
    .lrclk = I2S_BUS0_LRCLK,
    .dout = I2S_BUS0_DOUT,
    .mclk = I2S_BUS0_MCLK,
    .enable = GPIO_AUDIO_ENABLE,
    .enableActiveHigh = true,
    .codecSda = I2C_BUS0_SDA,
    .codecScl = I2C_BUS0_SCL,
    .codecAddr = I2C_ADDR_CODEC_ES8388,
    .buzzer = PWM_BUZZER,
};

// Epson RX8010SJ. It runs from the 3V3 LDO, which has no enable pin, so it keeps time
// for as long as the battery lasts; there is no backup cell. The bus needs
// GPIO_AUDIO_ENABLE high: with it low or floating nothing on the bus answers, touch
// included, though the clock runs on. After a reset it is high, as UART0's idle TX.
constexpr SensorsConfig SENSORS = {
    .i2cSda = I2C_BUS0_SDA,
    .i2cScl = I2C_BUS0_SCL,
    .i2cHz = I2C_BUS0_HZ,
    .rtcAddr = I2C_ADDR_RTC_RX8010,
    .i2cBus = 0,
    .rtcType = RtcType::Rx8010,
};

// Not measured: CrossPoint's historical default.
constexpr ViewableInsets INSETS = {.top = 9, .right = 3, .bottom = 3, .left = 3};

}  // namespace murphy_m3

// --- Profile ------------------------------------------------------------------
// Not on this board: LEDs, SDMMC, fuel gauge, mic, IMU, a charge-status pin
// (not identified), USB detect.
constexpr BoardProfile MURPHY_M3 = {
    .board = Board::MurphyM3,
    .name = "murphy_m3",
    .inputStyle = InputStyle::DigitalFiveKey,
    .displayController = DisplayController::UC8253,
    // Framebuffer is landscape 416x240: the panel is a 240x416 controller held
    // rotated 90°, and the Murphy driver rotates each plane into controller RAM.
    .displayWidth = 416,
    .displayHeight = 240,
    .display = murphy_m3::DISPLAY_PINS,
    .displaySpiHz = 0,  // Murphy UC8253 driver default (4 MHz)
    .sd = murphy_m3::SD_PINS,
    .input = murphy_m3::BUTTONS,
    .batteryAdc = murphy_m3::ADC_BATTERY,
    // The stock firmware scales the ADC by 0.0016 / 0.33, implying a 1:0.33 divider.
    .batteryDividerMultiplier = 3.030303f,
    .touch = murphy_m3::TOUCH,
    .frontlight = murphy_m3::FRONTLIGHT,
    .audio = murphy_m3::AUDIO,
    .orientation = NO_FLIP,
    .sensors = murphy_m3::SENSORS,
    .uiScale = 1.0f,
    .viewableInsets = murphy_m3::INSETS,
};

}  // namespace BoardConfig
