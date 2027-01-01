#pragma once

// FreeInk SDK — Metalio E-Ink 4 board profile (ESP32-S3).
// Included through boards/BoardList.h; firmware includes BoardConfig.h.
// See boards/README.md for the layout.

#include "../../../../include/BoardConfigTypes.h"

// --- Build composition --------------------------------------------------------
// Selected with -DFREEINK_DEVICE_METALIO_EINK4=1. When selected, this board states its MCU
// family, panel drivers and FREEINK_BOARD_* facts; BoardConfig.h derives the
// build's FREEINK_CAP_* / FREEINK_TOUCH_* defaults from them.
#ifndef FREEINK_DEVICE_METALIO_EINK4
#define FREEINK_DEVICE_METALIO_EINK4 0
#endif
#if FREEINK_DEVICE_METALIO_EINK4
#define FREEINK_MCU_S3 1
#define FREEINK_DRIVER_SSD1677 1
#define FREEINK_BOARD_TOUCH_CST816S 1
#define FREEINK_BOARD_BATTERY_I2C_GAUGE 1
#define FREEINK_BOARD_AUDIO 1
#define FREEINK_BOARD_METALIO_AUDIO_MODULE 1
#define FREEINK_BOARD_MIC 1
#define FREEINK_BOARD_RTC 1
#define FREEINK_BOARD_IMU_SC7A20H 1
#define FREEINK_BOARD_HAPTIC 1
#define FREEINK_BOARD_SD_SDMMC 1
#define FREEINK_BOARD_I2C_BUS_LOCK 1
// Driver code (Wire, FreeRTOS): not held to BoardList.h's profile check.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#include "MetalioEInk4Board.h"
#pragma GCC diagnostic pop
#endif

namespace BoardConfig {

// Metalio E-Ink 4: pin mapping follows metalio-hw-test v2.0.51 config.h.
// The supplied GPIO workbook reverses DC/RST; see docs/metalio-eink4-support.md.
namespace metalio_eink4 {

// --- Pins ---------------------------------------------------------------------
// SPI bus for the display. Write-only.
constexpr int8_t SPI_BUS0_SCLK = 14;
constexpr int8_t SPI_BUS0_MOSI = 8;
constexpr int8_t SPI_CS_EPD = 45;

constexpr int8_t GPIO_EPD_DC = 13;
constexpr int8_t GPIO_EPD_RST = 18;
constexpr int8_t GPIO_EPD_BUSY = 9;

// SD slot, 1-bit SDMMC. GPIO46 is the input-only DAT3, unused in 1-bit mode; it
// requires a board pull-up.
constexpr int8_t SDMMC_BUS0_CLK = 38;
constexpr int8_t SDMMC_BUS0_CMD = 40;
constexpr int8_t SDMMC_BUS0_D0 = 39;

// BOOT is confirm. Volume +/- sit on the TCA9555 expander and become up/down in
// InputManager.
constexpr int8_t GPIO_BUTTON_BOOT = 0;
constexpr int8_t GPIO_BUTTON_POWER = 3;

// I2C bus shared by touch, gauge, RTC and IMU (and the TCA9555 expander).
constexpr int8_t I2C_BUS0_SDA = 41;
constexpr int8_t I2C_BUS0_SCL = 42;
constexpr uint32_t I2C_BUS0_HZ = 400000;

constexpr int8_t GPIO_TOUCH_INT = 1;

// I2S to the audio module. The mic shares BCLK as its clock and reads DIN.
constexpr int8_t I2S_BUS0_BCLK = 6;
constexpr int8_t I2S_BUS0_LRCLK = 43;  // WS
constexpr int8_t I2S_BUS0_DOUT = 7;
constexpr int8_t I2S_BUS0_DIN = 17;

// AT commands to the audio module.
constexpr uint8_t UART_AUDIO_NUM = 2;
constexpr int8_t UART_AUDIO_TX = 48;
constexpr int8_t UART_AUDIO_RX = 47;

constexpr int8_t PWM_HAPTIC = 44;

// --- I2C devices (I2C bus 0, Wire) -------------------------------------------
constexpr uint8_t I2C_ADDR_TOUCH_CST816S = 0x15;
constexpr uint8_t I2C_ADDR_IMU_SC7A20H = 0x19;
constexpr uint8_t I2C_ADDR_RTC_PCF8563 = 0x51;
constexpr uint8_t I2C_ADDR_GAUGE_BQ27220 = 0x55;
// Also on the bus: the TCA9555 expander at 0x20 that switches the main, screen and SD rails
// (MetalioEInk4Board.h).

// --- Peripherals --------------------------------------------------------------
constexpr DisplayPins DISPLAY_PINS = {
    .sclk = SPI_BUS0_SCLK,
    .mosi = SPI_BUS0_MOSI,
    .cs = SPI_CS_EPD,
    .dc = GPIO_EPD_DC,
    .rst = GPIO_EPD_RST,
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
    .busWidth = 1,
};

constexpr InputPins BUTTONS = {
    .confirm = GPIO_BUTTON_BOOT,
    .power = GPIO_BUTTON_POWER,
    .powerActiveHigh = false,
};

// Portrait digitizer -> native landscape: x = rawY, y = 479 - rawX.
constexpr TouchConfig TOUCH = {
    .controller = TouchController::Cst816s,
    .sda = I2C_BUS0_SDA,
    .scl = I2C_BUS0_SCL,
    .irq = GPIO_TOUCH_INT,
    .reset = PIN_UNASSIGNED,
    .i2cAddress = I2C_ADDR_TOUCH_CST816S,
    .rawMinX = 0,
    .rawMaxX = 799,
    .rawMinY = 0,
    .rawMaxY = 479,
    .synthesizeConfirm = false,
    .irqActiveLow = true,
    .swapXY = true,
    .flipX = false,
    .flipY = true,
    .hasHomeKey = true,
};

// The module masters the I2S clock at 16 kHz.
constexpr AudioConfig AUDIO = {
    .output = AudioOutput::MetalioModule,
    .bclk = I2S_BUS0_BCLK,
    .lrclk = I2S_BUS0_LRCLK,
    .dout = I2S_BUS0_DOUT,
    .uartNum = UART_AUDIO_NUM,
    .uartTx = UART_AUDIO_TX,
    .uartRx = UART_AUDIO_RX,
    .fixedRate = 16000,
};

constexpr BatteryGaugeConfig GAUGE = {
    .i2cSda = I2C_BUS0_SDA,
    .i2cScl = I2C_BUS0_SCL,
    .i2cHz = I2C_BUS0_HZ,
    .gaugeAddr = I2C_ADDR_GAUGE_BQ27220,
    .i2cBus = 0,
    .gaugeType = GaugeType::Bq27220,
};

constexpr MicConfig MIC = {
    .input = MicInput::MetalioModule,
    .clk = I2S_BUS0_BCLK,
    .data = I2S_BUS0_DIN,
};

constexpr SensorsConfig SENSORS = {
    .i2cSda = I2C_BUS0_SDA,
    .i2cScl = I2C_BUS0_SCL,
    .i2cHz = I2C_BUS0_HZ,
    .rtcAddr = I2C_ADDR_RTC_PCF8563,
    .imuAddr = I2C_ADDR_IMU_SC7A20H,
    .i2cBus = 0,
    .rtcType = RtcType::Pcf8563,
    .imuType = ImuType::Sc7a20h,
};

// Not measured: CrossPoint's historical default.
constexpr ViewableInsets INSETS = {.top = 9, .right = 3, .bottom = 3, .left = 3};

constexpr HapticConfig HAPTIC = {
    .gpio = PWM_HAPTIC,
    .activeHigh = true,
    .viaExpander = false,
    .pwmFrequency = 20000,
};

}  // namespace metalio_eink4

// --- Profile ------------------------------------------------------------------
// Not on this board: frontlight, LEDs, a battery ADC pin (the gauge reads the
// battery), a charge-status pin, USB detect. The power rails are on the TCA9555
// (see boardPowerUp below), not latch GPIOs.
constexpr BoardProfile METALIO_EINK4 = {
    .board = Board::MetalioEInk4,
    .name = "metalio_eink4",
    .inputStyle = InputStyle::DigitalButtons,
    .displayController = DisplayController::SSD1677,
    .displayWidth = 800,
    .displayHeight = 480,
    .display = metalio_eink4::DISPLAY_PINS,
    .displaySpiHz = 10000000,
    .sd = metalio_eink4::SD_PINS,
    .input = metalio_eink4::BUTTONS,
    .touch = metalio_eink4::TOUCH,
    .audio = metalio_eink4::AUDIO,
    .orientation = NO_FLIP,
    .sdmmc = metalio_eink4::SDMMC,
    .batteryGauge = metalio_eink4::GAUGE,
    .mic = metalio_eink4::MIC,
    .sensors = metalio_eink4::SENSORS,
    .uiScale = 1.25f,
    .viewableInsets = metalio_eink4::INSETS,
    .haptic = metalio_eink4::HAPTIC,
};

#if FREEINK_DEVICE_METALIO_EINK4
// Power up the TCA9555 expander, which switches the main, screen and SD rails.
template <>
inline void boardPowerUp<Board::MetalioEInk4>() {
  freeink::metalio::ensureBooted();
}
#endif

}  // namespace BoardConfig
