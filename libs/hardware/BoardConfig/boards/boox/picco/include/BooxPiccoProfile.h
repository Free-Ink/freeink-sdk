#pragma once

// FreeInk SDK — Onyx Picco / BOOX Tiles board profile (ESP32-S3).
// Included through boards/BoardList.h; firmware includes BoardConfig.h.
// See boards/README.md for the layout.

#include "../../../../include/BoardConfigTypes.h"

// --- Build composition --------------------------------------------------------
// Selected with -DFREEINK_DEVICE_PICCO=1. When selected, this board states its MCU
// family, panel drivers and FREEINK_BOARD_* facts; BoardConfig.h derives the
// build's FREEINK_CAP_* / FREEINK_TOUCH_* defaults from them.
#ifndef FREEINK_DEVICE_PICCO
#define FREEINK_DEVICE_PICCO 0
#endif
#if FREEINK_DEVICE_PICCO
#define FREEINK_MCU_S3 1
#define FREEINK_DRIVER_SSD1677 1
#define FREEINK_BOARD_TOUCH_TMA525C 1
// Newer units carry an FT6336U at 0x2E instead; InputManager falls back to it.
#define FREEINK_BOARD_TOUCH_FT5X06 1
#define FREEINK_BOARD_FRONTLIGHT 1
#define FREEINK_BOARD_WARMLIGHT 1
#define FREEINK_BOARD_BATTERY_I2C_GAUGE 1
#define FREEINK_BOARD_RTC 1
#define FREEINK_BOARD_IMU_QMI8658 1
#define FREEINK_BOARD_SD_SDMMC 1
#define FREEINK_BOARD_FB_PSRAM 1
// Set a held pin's level before releasing its hold, so the keep-alive latch never dips.
#define FREEINK_BOARD_SET_LEVEL_BEFORE_HOLD_RELEASE 1
#endif

namespace BoardConfig {

// --- Onyx Picco / BOOX Tiles — ESP32-S3 (16MB flash, 8MB octal PSRAM), SSD1677/2677 ---
// Ultra-compact 3.97" 800x480 mono e-reader. Everything below was recovered from
// the retail firmware (build 2621) by reverse-engineering, NOT from vendor sources
// or a datasheet.
//
// Confirmed (high confidence): the display bus, 4-bit SDMMC card, the shared I2C
// bus, and the power/wake button.
//
// Pending hardware validation / deeper RE (shipped conservatively here):
//   * Buttons — up=21 / down=9 confirmed on hardware; GPIO5's role is not.
//   * Battery — ADC on GPIO1 (x2 divider) plus an SGM41562 charger @0x03 on the
//     shared I2C bus for charge state / USB power-good / ship mode (build 2912).
//   * Slide switch — GPIO6, INPUT_PULLUP, "on" = LOW (switch down), 5 ms debounce
//     in stock (build 2912).
//   * Orientation — panel is 800x480 native, device is mounted portrait; the
//     rotation is applied app-side, so the mount transform ships NO_FLIP.
namespace boox_picco {

// --- Pins ---------------------------------------------------------------------
// SPI bus for the display. Write-only (no MISO), no panel power-enable GPIO. From
// the stock panel constructor (build 2912: CS=0x12, DC=0x11, RST=0x10, BUSY=0x0F,
// SCLK=0x30, SDA=0x2F). Retail firmware bit-bangs these; the SDK drives HW-SPI on
// the same pins via the GPIO matrix.
constexpr int8_t SPI_BUS0_SCLK = 48;
constexpr int8_t SPI_BUS0_MOSI = 47;
constexpr int8_t SPI_CS_EPD = 18;

constexpr int8_t GPIO_EPD_DC = 17;
constexpr int8_t GPIO_EPD_RST = 16;
constexpr int8_t GPIO_EPD_BUSY = 15;

// SD slot, 4-bit SDMMC. Card detect (CD = GPIO38) is board support.
constexpr int8_t SDMMC_BUS0_CLK = 41;
constexpr int8_t SDMMC_BUS0_CMD = 42;
constexpr int8_t SDMMC_BUS0_D0 = 40;
constexpr int8_t SDMMC_BUS0_D1 = 39;
constexpr int8_t SDMMC_BUS0_D2 = 44;
constexpr int8_t SDMMC_BUS0_D3 = 43;
// ACTIVE-LOW peripheral rail that also powers the card: stock's power-manager begin
// (FUN_420094f4) drives it LOW at boot, and its deep-sleep path drives it HIGH
// (FUN_4200953c). holdPowerRails() turns it on first thing (stock order: before
// RTC/IMU); the SDMMC mount keeps it on without the X4 Pro-style power cycle, as
// stock does.
constexpr int8_t GPIO_SD_POWER = 0;

// Power/wake button (active-low, RTC ext0 wake source). Up and down are
// hardware-confirmed. GPIO5 is the remaining input from the stock button
// constructor (2, 5, 21, 9); carried as confirm, physical role unconfirmed.
constexpr int8_t GPIO_BUTTON_POWER = 2;
constexpr int8_t GPIO_BUTTON_UP = 21;
constexpr int8_t GPIO_BUTTON_DOWN = 9;
constexpr int8_t GPIO_BUTTON_5 = 5;
constexpr int8_t GPIO_SLIDE_SWITCH = 6;

constexpr int8_t ADC_BATTERY = 1;  // ADC1, 12 dB attenuation in stock

// I2C bus shared by touch, frontlight, charger, RTC and IMU.
constexpr int8_t I2C_BUS0_SDA = 7;
constexpr int8_t I2C_BUS0_SCL = 8;
constexpr uint32_t I2C_BUS0_HZ = 400000;

constexpr int8_t GPIO_TOUCH_INT = 11;  // active-low
constexpr int8_t GPIO_TOUCH_RST = 10;

// Stock drives it HIGH at boot and gpio_hold_en()s it through deep sleep
// (FUN_420094f4).
constexpr int8_t GPIO_POWER_LATCH = 4;

// --- I2C devices (I2C bus 0, Wire) -------------------------------------------
constexpr uint8_t I2C_ADDR_CHARGER_SGM41562 = 0x03;
constexpr uint8_t I2C_ADDR_TOUCH_TMA525C = 0x24;
constexpr uint8_t I2C_ADDR_FRONTLIGHT_DUAL_LED = 0x38;
constexpr uint8_t I2C_ADDR_RTC_BM8563 = 0x51;
constexpr uint8_t I2C_ADDR_IMU_QMI8658 = 0x6A;
// On newer units, an FT6336U touch controller at 0x2E instead of the TMA525C.

// --- Peripherals --------------------------------------------------------------
constexpr DisplayPins DISPLAY_PINS = {
    .sclk = SPI_BUS0_SCLK,
    .mosi = SPI_BUS0_MOSI,
    .cs = SPI_CS_EPD,
    .dc = GPIO_EPD_DC,
    .rst = GPIO_EPD_RST,
    .busy = GPIO_EPD_BUSY,
};

// The card is SDMMC (SDMMC below); SdPins only carries its power enable.
constexpr SdPins SD_PINS = {
    .sclk = PIN_UNASSIGNED,
    .miso = PIN_UNASSIGNED,
    .mosi = PIN_UNASSIGNED,
    .cs = PIN_UNASSIGNED,
    .powerEnable = GPIO_SD_POWER,
    .separateSpi = false,
    .powerActiveHigh = false,
    .powerCycleOnMount = false,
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
    .confirm = GPIO_BUTTON_5,
    .up = GPIO_BUTTON_UP,
    .down = GPIO_BUTTON_DOWN,
    .power = GPIO_BUTTON_POWER,
    .powerActiveHigh = false,
    .toggleSwitch = GPIO_SLIDE_SWITCH,
};

// Parade TMA525C. Native digitizer is 480x800 portrait on the 800x480 landscape
// panel, so swapXY maps it to panel axes (like the Sticky). flipY: portrait
// horizontal was reversed on hardware.
constexpr TouchConfig TOUCH = {
    .controller = TouchController::Tma525c,
    .sda = I2C_BUS0_SDA,
    .scl = I2C_BUS0_SCL,
    .irq = GPIO_TOUCH_INT,
    .reset = GPIO_TOUCH_RST,
    .i2cAddress = I2C_ADDR_TOUCH_TMA525C,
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

// No fuel gauge: the battery is read on ADC_BATTERY. The SGM41562 charger gives
// charge state.
constexpr BatteryGaugeConfig GAUGE = {
    .i2cSda = I2C_BUS0_SDA,
    .i2cScl = I2C_BUS0_SCL,
    .i2cHz = I2C_BUS0_HZ,
    .gaugeAddr = 0,
    .chargerAddr = I2C_ADDR_CHARGER_SGM41562,
    .i2cBus = 0,
    .gaugeType = GaugeType::Bq27220,  // unused: no gauge
    .chargerType = ChargerType::Sgm41562,
};

// RE-confirmed in build 2912. RTC: 7-byte read from reg 0x02, VL-strip, BCD. IMU:
// probe 0x6A/0x6B/0x6D, WHO_AM_I reg0 == 0x05, CTRL init.
constexpr SensorsConfig SENSORS = {
    .i2cSda = I2C_BUS0_SDA,
    .i2cScl = I2C_BUS0_SCL,
    .i2cHz = I2C_BUS0_HZ,
    .rtcAddr = I2C_ADDR_RTC_BM8563,
    .imuAddr = I2C_ADDR_IMU_QMI8658,
    .i2cBus = 0,
    .rtcType = RtcType::Pcf8563,
    .imuType = ImuType::Qmi8658,
};

constexpr PowerConfig POWER = {.latch0 = GPIO_POWER_LATCH};

// Portrait. The default's 9 px top is tuned on the X4's bezel. 3 px, like the other
// sides, looks right on one unit; the overlap is not measured.
constexpr ViewableInsets INSETS = {.top = 3, .right = 3, .bottom = 3, .left = 3};

// Dual-channel warm/cool I2C LED driver, no separate enable GPIO. FrontlightManager's
// PiccoDualLed backend drives it from the recovered 10x10x4 LUT.
constexpr I2cFrontlightConfig I2C_FRONTLIGHT = {
    .controller = I2cFrontlightController::PiccoDualLed,
    .sda = I2C_BUS0_SDA,
    .scl = I2C_BUS0_SCL,
    .i2cHz = I2C_BUS0_HZ,
    .address = I2C_ADDR_FRONTLIGHT_DUAL_LED,
};

}  // namespace boox_picco

// --- Profile ------------------------------------------------------------------
// Not on this board: PWM frontlight (the light is the I2C driver), audio, LEDs, a
// charge-status pin (charge state comes from the SGM41562), USB detect.
constexpr BoardProfile PICCO = {
    .board = Board::Picco,
    .name = "picco",
    .inputStyle = InputStyle::DigitalButtons,
    .displayController = DisplayController::SSD1677,  // SSD1677/SSD2677 auto-detected by the driver
    .displayWidth = 800,
    .displayHeight = 480,
    .display = boox_picco::DISPLAY_PINS,
    .displaySpiHz = 20000000,  // the stock firmware's SPI2 device clock (0x1312D00)
    .sd = boox_picco::SD_PINS,
    .input = boox_picco::BUTTONS,
    .batteryAdc = boox_picco::ADC_BATTERY,
    .batteryDividerMultiplier = 2.0f,
    .touch = boox_picco::TOUCH,
    .orientation = NO_FLIP,  // portrait rotation is app-side; mount transform pending validation
    .sdmmc = boox_picco::SDMMC,
    .batteryGauge = boox_picco::GAUGE,
    .sensors = boox_picco::SENSORS,
    .uiScale = 1.2f,  // small 3.97" touch device: bump chrome toward finger size
    .power = boox_picco::POWER,
    .viewableInsets = boox_picco::INSETS,
    .i2cFrontlight = boox_picco::I2C_FRONTLIGHT,
    // Tab row 7px lower and narrower: icons clear the cover row above, and the
    // outer tabs sit under the outer cover columns (hardware checked).
    .tabBarOffsetY = 2,
    .tabBarHeightPct = 86,
    .tabBarWidthPct = 82,
    // Bottom-corner readouts (reader status line, footers) keep 7px from the
    // side edges, clear of the rounded bezel corners (hardware checked).
    .bottomCornerRadius = 7,
};

// The GPIO0 enable carried as sd.powerEnable also feeds peripherals the sensor bus
// needs. Stock turns it on in its power-manager begin, before the RTC/IMU init
// (FUN_42011a00 -> FUN_420094f4); waiting for the SD mount left the RTC unpowered
// (NACK) at probe time.
#if FREEINK_DEVICE_PICCO
template <>
inline void boardPowerRailsHeld<Board::Picco>() {
  releaseSdRail();
}
#endif

static_assert(PICCO.displayWidth / 8 * PICCO.displayHeight == 48000,
              "Picco framebuffer must be 48,000 bytes (800/8 x 480)");

}  // namespace BoardConfig
