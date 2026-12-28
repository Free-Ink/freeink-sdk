#pragma once

// FreeInk SDK — Waveshare ESP32-S3-ePaper-3.97 board profile (ESP32-S3).
// Included through boards/BoardList.h; firmware includes BoardConfig.h.
// See boards/README.md for the layout.

#include "../../../../include/BoardConfigTypes.h"

// --- Build composition --------------------------------------------------------
// Selected with -DFREEINK_DEVICE_WS397=1. When selected, this board states its MCU
// family, panel drivers and FREEINK_BOARD_* facts; BoardConfig.h derives the
// build's FREEINK_CAP_* / FREEINK_TOUCH_* defaults from them.
#ifndef FREEINK_DEVICE_WS397
#define FREEINK_DEVICE_WS397 0
#endif
#if FREEINK_DEVICE_WS397
#define FREEINK_MCU_S3 1
#define FREEINK_DRIVER_SSD1677 1
#define FREEINK_BOARD_BATTERY_I2C_GAUGE 1
#define FREEINK_BOARD_RTC 1
#define FREEINK_BOARD_IMU_QMI8658 1
#define FREEINK_BOARD_SD_SDMMC 1
#endif

namespace BoardConfig {

// --- Waveshare ESP32-S3-ePaper-3.97 — ESP32-S3-WROOM-1-N16R8, SSD1677 800x480 --
// Pins come from the vendor demo sources (waveshareteam/ESP32-S3-ePaper-3.97):
// Arduino/examples DEV_Config.h + 05_SD_Test, and ESP-IDF/08_.../components
// (epaper_port, sdcard_bsp, button_bsp, user_config.h).
//
// The panel is the same SSD1677 800x480 class as the X4 / Sticky, and the vendor
// bring-up is byte-identical to Sticky's (booster AE C7 C3 C0 80, scan 0x02, data
// entry 0x01, update sequences 0xF7 full / 0xFF partial), so the driver reuses
// ssd1677StickyConfig().
//
// The EPD rail is NOT a GPIO: it hangs off the AXP2101 PMIC's ALDO3, and the same
// PMIC is the battery gauge and the power button. Axp2101.h owns that bus; EpdBus
// and BatteryMonitor call into it.
//
// Buttons: three side keys (UP 4 / OK 5 / DOWN 6) plus BOOT (GPIO0), all
// active-low. BOOT doubles as Back and as the deep-sleep wake pin — hold it to
// sleep, press it to wake. The PMIC's own PWRKEY still does the hardware 1 s
// power-on / 4 s power-off; firmware never sees it.
//
// Hardware-confirmed on a unit, reading an EPUB end to end: panel bring-up through
// the PMIC rail, NO_FLIP orientation, PCF85063 RTC, 4-bit SDMMC, buttons, and BOOT
// waking the board out of deep sleep. The 20 MHz SPI clock stays: page-turn time is
// panel waveform (407 ms) + gray display (226 ms) against 24 ms of SPI, so the
// a 40 MHz clock would buy ~10 ms of 910. PENDING: the reused Sticky grayscale LUT.
namespace ws_epaper_397 {

// --- Pins ---------------------------------------------------------------------
// SPI bus for the display. Write-only. No power-enable GPIO (ALDO3, see above).
constexpr int8_t SPI_BUS0_SCLK = 11;
constexpr int8_t SPI_BUS0_MOSI = 12;
constexpr int8_t SPI_CS_EPD = 10;

constexpr int8_t GPIO_EPD_DC = 9;
constexpr int8_t GPIO_EPD_RST = 46;
constexpr int8_t GPIO_EPD_BUSY = 3;

// SD slot, 4-bit SDMMC.
constexpr int8_t SDMMC_BUS0_CLK = 16;
constexpr int8_t SDMMC_BUS0_CMD = 17;
constexpr int8_t SDMMC_BUS0_D0 = 15;
constexpr int8_t SDMMC_BUS0_D1 = 7;
constexpr int8_t SDMMC_BUS0_D2 = 8;
constexpr int8_t SDMMC_BUS0_D3 = 18;

// All active-low. GPIO38 is NOT a button: it is the AXP2101's active-low interrupt
// output, which sits LOW for as long as any PMIC interrupt is pending. Mapping it
// as a key reads as one held down forever. The case-labelled PWR key has not been
// located yet — see docs/waveshare-epaper-397-support.md.
constexpr int8_t GPIO_BUTTON_BOOT = 0;
constexpr int8_t GPIO_BUTTON_UP = 4;
constexpr int8_t GPIO_BUTTON_OK = 5;
constexpr int8_t GPIO_BUTTON_DOWN = 6;

// The board's single I2C bus: PMIC, RTC, IMU.
constexpr int8_t I2C_BUS0_SDA = 41;
constexpr int8_t I2C_BUS0_SCL = 42;
constexpr uint32_t I2C_BUS0_HZ = 400000;

// --- I2C devices (I2C bus 0, Wire) -------------------------------------------
constexpr uint8_t I2C_ADDR_PMIC_AXP2101 = 0x34;
constexpr uint8_t I2C_ADDR_RTC_PCF85063 = 0x51;
constexpr uint8_t I2C_ADDR_IMU_QMI8658 = 0x6B;  // the driver probes 0x6A too
// Also on the bus: SHTC3 at 0x70, which has no EnvironmentSensor backend yet.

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
    .d1 = SDMMC_BUS0_D1,
    .d2 = SDMMC_BUS0_D2,
    .d3 = SDMMC_BUS0_D3,
    .busWidth = 4,
};

// BOOT is back and also the power key (hold to sleep, press to wake): it is the
// pin the vendor demo arms as its deep-sleep wake source.
constexpr InputPins BUTTONS = {
    .back = GPIO_BUTTON_BOOT,
    .confirm = GPIO_BUTTON_OK,
    .up = GPIO_BUTTON_UP,
    .down = GPIO_BUTTON_DOWN,
    .power = GPIO_BUTTON_BOOT,
    .powerActiveHigh = false,
};

// The AXP2101 PMIC read as a fuel gauge (percent + VBAT + charge state).
constexpr BatteryGaugeConfig GAUGE = {
    .i2cSda = I2C_BUS0_SDA,
    .i2cScl = I2C_BUS0_SCL,
    .i2cHz = I2C_BUS0_HZ,
    .gaugeAddr = I2C_ADDR_PMIC_AXP2101,
    .i2cBus = 0,
    .gaugeType = GaugeType::Axp2101,
};

constexpr SensorsConfig SENSORS = {
    .i2cSda = I2C_BUS0_SDA,
    .i2cScl = I2C_BUS0_SCL,
    .i2cHz = I2C_BUS0_HZ,
    .rtcAddr = I2C_ADDR_RTC_PCF85063,
    .imuAddr = I2C_ADDR_IMU_QMI8658,
    .i2cBus = 0,
    .rtcType = RtcType::Pcf85063,
    .imuType = ImuType::Qmi8658,
};

// Not measured: CrossPoint's historical default.
constexpr ViewableInsets INSETS = {.top = 9, .right = 3, .bottom = 3, .left = 3};

}  // namespace ws_epaper_397

// --- Profile ------------------------------------------------------------------
// Not on this board: touch, frontlight, LEDs, mic, a battery ADC pin, a
// charge-status pin or USB detect (the PMIC reports both over I2C). Audio: the
// ES8311 codec + NS4150B amp are wired but unused by the reader.
constexpr BoardProfile WS_EPAPER_397 = {
    .board = Board::WsEpaper397,
    .name = "ws397",
    .inputStyle = InputStyle::DigitalButtons,
    .displayController = DisplayController::SSD1677,
    .displayWidth = 800,
    .displayHeight = 480,
    .display = ws_epaper_397::DISPLAY_PINS,
    .displaySpiHz = 20000000,  // the vendor demo's 20 MHz (same as the SSD1677 default)
    .sd = ws_epaper_397::SD_PINS,
    .input = ws_epaper_397::BUTTONS,
    .orientation = NO_FLIP,
    .sdmmc = ws_epaper_397::SDMMC,
    .batteryGauge = ws_epaper_397::GAUGE,
    .sensors = ws_epaper_397::SENSORS,
    .uiScale = 1.0f,
    .viewableInsets = ws_epaper_397::INSETS,
};

}  // namespace BoardConfig
