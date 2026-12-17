#pragma once

// FreeInk SDK — EEGO Reader A4 board profile (ESP32-S3).
// Included through boards/BoardList.h; firmware includes BoardConfig.h.
// See boards/README.md for the layout.

#include "../../../../include/BoardConfigTypes.h"

// --- Build composition --------------------------------------------------------
// Selected with -DFREEINK_DEVICE_EEGO_A4=1. When selected, this board states its MCU
// family, panel drivers and FREEINK_BOARD_* facts; BoardConfig.h derives the
// build's FREEINK_CAP_* / FREEINK_TOUCH_* defaults from them.
#ifndef FREEINK_DEVICE_EEGO_A4
#define FREEINK_DEVICE_EEGO_A4 0
#endif
#if FREEINK_DEVICE_EEGO_A4
#define FREEINK_MCU_S3 1
#define FREEINK_DRIVER_UC8279C 1
#define FREEINK_BOARD_TOUCH 1
#define FREEINK_BOARD_TOUCH_GSLX680 1
#define FREEINK_BOARD_FRONTLIGHT 1
#define FREEINK_BOARD_WARMLIGHT 1
#define FREEINK_BOARD_BATTERY_I2C_GAUGE 1
#define FREEINK_BOARD_RTC 1
#define FREEINK_BOARD_I2C_BUS_LOCK 1
#endif

namespace BoardConfig {

// --- EEGO Reader A4 — ESP32-S3 N16R8, UC8279C (768x552) + GSLX680 touch -------
// CrossPoint fork device; pins/resolution/calibration from stock-firmware RE,
// none hardware-confirmed. See docs/eego-a4-support.md.
namespace eego_a4 {

// --- Pins ---------------------------------------------------------------------
// SPI bus 0: the display.
constexpr int8_t SPI_BUS0_SCLK = 42;
constexpr int8_t SPI_BUS0_MOSI = 45;
constexpr int8_t SPI_CS_EPD = 21;

constexpr int8_t GPIO_EPD_DC = 14;
constexpr int8_t GPIO_EPD_RST = 13;
constexpr int8_t GPIO_EPD_BUSY = 41;
// Display enable (HIGH) here, which units without the CW2015 need for battery
// readings on ADC_BATTERY. SDCardManager reassigns it to SD power (active-low)
// when the gauge answers. See docs/eego-a4-support.md.
constexpr int8_t GPIO_EPD_POWER = 6;

// SPI bus 1: the SD card, separate from the display.
constexpr int8_t SPI_BUS1_SCLK = 39;
constexpr int8_t SPI_BUS1_MISO = 40;
constexpr int8_t SPI_BUS1_MOSI = 38;
constexpr int8_t SPI_CS_SD = 47;

// Power is active-HIGH (press drives 3V3) with a weak external pull-down;
// INPUT_PULLDOWN required (InputManager honors the polarity for pinMode). An
// internal pull-up leaves the pin mid-rail and phantom-pressed.
constexpr int8_t GPIO_BUTTON_UP = 5;
constexpr int8_t GPIO_BUTTON_DOWN = 7;
constexpr int8_t GPIO_BUTTON_POWER = 8;

constexpr int8_t ADC_BATTERY = 10;  // used when the CW2015 gauge does not answer
// Charger STAT, driven HIGH while charging, like the X4 Pro (hardware verified:
// with the active-low setting the charging indicator lit only when USB was
// unplugged).
constexpr int8_t GPIO_CHARGE_STATUS = 11;

// I2C bus shared by touch, gauge, RTC and frontlight.
constexpr int8_t I2C_BUS0_SDA = 2;
constexpr int8_t I2C_BUS0_SCL = 1;
constexpr uint32_t I2C_BUS0_HZ = 400000;

constexpr int8_t GPIO_TOUCH_RST = 3;
constexpr int8_t GPIO_FRONTLIGHT_ENABLE = 12;
constexpr int8_t GPIO_POWER_LATCH = 4;

// --- I2C devices (I2C bus 0, Wire) -------------------------------------------
constexpr uint8_t I2C_ADDR_FRONTLIGHT_LM3630A = 0x36;
constexpr uint8_t I2C_ADDR_TOUCH_GSLX680 = 0x40;
constexpr uint8_t I2C_ADDR_RTC_PCF8563 = 0x51;
constexpr uint8_t I2C_ADDR_GAUGE_CW2015 = 0x62;

// --- Peripherals --------------------------------------------------------------
constexpr DisplayPins DISPLAY_PINS = {
    .sclk = SPI_BUS0_SCLK,
    .mosi = SPI_BUS0_MOSI,
    .cs = SPI_CS_EPD,
    .dc = GPIO_EPD_DC,
    .rst = GPIO_EPD_RST,
    .busy = GPIO_EPD_BUSY,
    .powerEnable = GPIO_EPD_POWER,
};

// SD power enable: set at runtime (GPIO_EPD_POWER, active-low) on units with the
// CW2015.
constexpr SdPins SD_PINS = {
    .sclk = SPI_BUS1_SCLK,
    .miso = SPI_BUS1_MISO,
    .mosi = SPI_BUS1_MOSI,
    .cs = SPI_CS_SD,
    .separateSpi = true,
    .spiHz = 20000000,
};

constexpr InputPins BUTTONS = {
    .up = GPIO_BUTTON_UP,
    .down = GPIO_BUTTON_DOWN,
    .power = GPIO_BUTTON_POWER,
    .powerActiveHigh = true,
};

// pollGslx680 maps the digitizer linearly to panel-native x=0..767, y=0..551; this
// range then trims and rescales it, least-squares fitted from hardware taps on
// known targets (residuals within ~7px). No INT line.
constexpr TouchConfig TOUCH = {
    .controller = TouchController::Gslx680,
    .sda = I2C_BUS0_SDA,
    .scl = I2C_BUS0_SCL,
    .irq = PIN_UNASSIGNED,
    .reset = GPIO_TOUCH_RST,
    .i2cAddress = I2C_ADDR_TOUCH_GSLX680,
    .rawMinX = 12,
    .rawMaxX = 779,
    .rawMinY = 28,
    .rawMaxY = 553,
    .synthesizeConfirm = false,
    .irqActiveLow = false,
    .swapXY = false,
    .flipX = false,
    .flipY = false,
    .hasHomeKey = true,
    .powerEnableActiveHigh = true,
};

// Stock V1.0.3 probes the CW2015 at boot and falls back to ADC_BATTERY when it is
// absent; BatteryMonitor does the same.
constexpr BatteryGaugeConfig GAUGE = {
    .i2cSda = I2C_BUS0_SDA,
    .i2cScl = I2C_BUS0_SCL,
    .i2cHz = I2C_BUS0_HZ,
    .gaugeAddr = I2C_ADDR_GAUGE_CW2015,
    .i2cBus = 0,
    .gaugeType = GaugeType::Cw2015,
};

constexpr SensorsConfig SENSORS = {
    .i2cSda = I2C_BUS0_SDA,
    .i2cScl = I2C_BUS0_SCL,
    .i2cHz = I2C_BUS0_HZ,
    .rtcAddr = I2C_ADDR_RTC_PCF8563,
    .i2cBus = 0,
    .rtcType = RtcType::Pcf8563,
};

constexpr PowerConfig POWER = {.latch0 = GPIO_POWER_LATCH};

// Straight-edge clearance; the rounded corners are cornerRadius in the profile.
constexpr ViewableInsets INSETS = {.top = 24, .right = 8, .bottom = 16, .left = 8};

// Probed at runtime: some retail A4 units have no frontlight.
constexpr I2cFrontlightConfig I2C_FRONTLIGHT = {
    .controller = I2cFrontlightController::Lm3630a,
    .sda = I2C_BUS0_SDA,
    .scl = I2C_BUS0_SCL,
    .i2cHz = I2C_BUS0_HZ,
    .address = I2C_ADDR_FRONTLIGHT_LM3630A,
    .enable = GPIO_FRONTLIGHT_ENABLE,
};

}  // namespace eego_a4

// --- Profile ------------------------------------------------------------------
// Not on this board: PWM frontlight (the frontlit variant's light is the I2C
// LM3630A), audio, LEDs, USB detect, haptics.
constexpr BoardProfile EEGO_A4 = {
    .board = Board::EegoA4,
    .name = "eego_a4",
    .inputStyle = InputStyle::DigitalButtons,
    .displayController = DisplayController::UC8279C,
    .displayWidth = 768,
    .displayHeight = 552,
    .display = eego_a4::DISPLAY_PINS,
    .displaySpiHz = 20000000,
    .sd = eego_a4::SD_PINS,
    .input = eego_a4::BUTTONS,
    .batteryAdc = eego_a4::ADC_BATTERY,
    .batteryChargeStatus = eego_a4::GPIO_CHARGE_STATUS,
    .batteryDividerMultiplier = 1.559f,
    .touch = eego_a4::TOUCH,
    .orientation = NO_FLIP,
    .batteryGauge = eego_a4::GAUGE,
    .sensors = eego_a4::SENSORS,
    .uiScale = 1.2f,
    .power = eego_a4::POWER,
    .viewableInsets = eego_a4::INSETS,
    .batteryChargeStatusActiveHigh = true,
    .i2cFrontlight = eego_a4::I2C_FRONTLIGHT,
    .headerOffsetY = 6,  // header band top edge 6 px lower
    .cornerRadius = 24,
    .tabBarOffsetY = 8,
    .tabBarHeightPct = 80,
    .tabBarWidthPct = 80,
    .wifiMaxTxPower = 60,  // 15 dBm, the cap stock V1.0.3 applies
    .statusBarOffsetY = 6,
    .bottomCornerRadius = 40,
};

static_assert(EEGO_A4.displayWidth / 8 * EEGO_A4.displayHeight == 52992,
              "EEGO A4 framebuffer must be 52,992 bytes (768/8 x 552)");

}  // namespace BoardConfig
