#pragma once

// FreeInk SDK — Xteink X4 Pro board profile.
// ESP32-S3 with 8 MB PSRAM, 800x480 panel (SSD1677 / UC8179 / UC8279), GT911 touch,
// warm/cool frontlight, two side keys, CW2017 gauge and BM8563 RTC, 1-bit SDMMC.
// Included through boards/BoardList.h; firmware includes BoardConfig.h.
// See boards/README.md for the layout.
//
// Recovered from the OEM flash dump (x4pro_flash_dump.bin); full evidence and
// confidence levels in docs/xteink-x4pro-support.md. This is a DISTINCT device from
// the C3 XTEINK_X4 (boards/xteink/x4): the same display size, but an ESP32-S3, a
// GT911 capacitive digitizer, and a dual warm/cool color-temperature frontlight.
//
// Hardware-confirmed: display pins, GT911 pins/orientation, digital buttons,
// GPIO8/GPIO9 frontlight channels, 1-bit SDMMC with GPIO5 enable, BM8563 RTC, and
// CW2017 gauge. Panel mount orientation and USB/VBUS detection remain unconfirmed.

#include "../../../../include/BoardConfigTypes.h"
#include "../../common/include/XteinkCommon.h"

// --- Build composition --------------------------------------------------------
// Selected with -DFREEINK_DEVICE_X4PRO=1. When selected, this board states its MCU
// family, panel drivers and FREEINK_BOARD_* facts; BoardConfig.h derives the
// build's FREEINK_CAP_* / FREEINK_TOUCH_* defaults from them.
#ifndef FREEINK_DEVICE_X4PRO
#define FREEINK_DEVICE_X4PRO 0
#endif
#if FREEINK_DEVICE_X4PRO
#define FREEINK_MCU_S3 1
#define FREEINK_DRIVER_SSD1677 1
#define FREEINK_DRIVER_UC8179 1
#define FREEINK_DRIVER_UC8279_X4 1
#define FREEINK_BOARD_TOUCH_GT911 1
#define FREEINK_BOARD_FRONTLIGHT 1
#define FREEINK_BOARD_WARMLIGHT 1
#define FREEINK_BOARD_BATTERY_I2C_GAUGE 1
#define FREEINK_BOARD_RTC 1
#define FREEINK_BOARD_SD_SDMMC 1
#endif

namespace BoardConfig {
namespace xteink_x4pro {

// --- Pins ---------------------------------------------------------------------
// SPI bus for the display — CONFIRMED ON HARDWARE via a raw bit-banged pin sweep
// (the panel painted with these and only these). Write-only, no MISO. Note vs the
// RE guesses: SCLK/MOSI are app0's order (the app1 RE's 11/12 was backwards) and
// CS/DC are swapped from app0's 18/13.
constexpr int8_t SPI_BUS0_SCLK = 12;
constexpr int8_t SPI_BUS0_MOSI = 11;
constexpr int8_t SPI_CS_EPD = 13;

constexpr int8_t GPIO_EPD_DC = 18;
constexpr int8_t GPIO_EPD_RST = 14;
constexpr int8_t GPIO_EPD_BUSY = 6;

// SD slot, run as 1-bit SDMMC on CLK/CMD/D0. In SPI mode the same pins are the
// card's own SPI bus (SCLK = CLK, MOSI = CMD, MISO = D0) with chip select SPI_CS_SD.
constexpr int8_t SDMMC_BUS0_CLK = 41;
constexpr int8_t SDMMC_BUS0_CMD = 42;
constexpr int8_t SDMMC_BUS0_D0 = 40;
constexpr int8_t SPI_CS_SD = 45;
// SD power enable, ACTIVE-LOW: SdmmcBlockDevice pulses it HIGH->LOW before each
// mount attempt and runs the card with it held LOW (matching the OEM mountSD;
// holding it HIGH breaks every block read with 0x107). The sleep path drives it
// HIGH to power the card down.
constexpr int8_t GPIO_SD_POWER = 5;

// Buttons, confirmed on hardware (watch-up edge test), all active-LOW
// (INPUT_PULLUP, no rail needed).
constexpr int8_t GPIO_BUTTON_SIDE_LEFT = 0;  // boot strap: fine as long as it isn't held during reset
constexpr int8_t GPIO_BUTTON_SIDE_RIGHT = 7;
constexpr int8_t GPIO_BUTTON_POWER = 3;

// I2C bus shared by touch, RTC and gauge.
constexpr int8_t I2C_BUS0_SDA = 39;
constexpr int8_t I2C_BUS0_SCL = 38;
constexpr uint32_t I2C_BUS0_HZ = 400000;

// GT911 control lines, CONFIRMED ON HARDWARE (a first RE had INT/RST reversed).
constexpr int8_t GPIO_TOUCH_INT = 10;
constexpr int8_t GPIO_TOUCH_RST = 4;
// Touch controller power rail, ACTIVE-LOW: the GT911 stays unpowered and silent
// until GPIO2 is driven LOW (GPIO_PERIPHERAL_RAIL must also be HIGH). The OEM board
// init drives it LOW as an output. GPIO1/GPIO2 are therefore NOT the ADC button
// ladder — that earlier assumption was wrong; the ladder pins remain unconfirmed.
constexpr int8_t GPIO_TOUCH_POWER = 2;

// Frontlight LEDC PWM channels (hardware-confirmed): cool on GPIO8 (LEDC ch4),
// warm on GPIO9 (LEDC ch5).
constexpr int8_t PWM_FRONTLIGHT_COOL = 8;
constexpr int8_t PWM_FRONTLIGHT_WARM = 9;

// Charger STAT, ACTIVE-HIGH: stock's Cw2017PowerHal configures GPIO21 input/no-pull
// and reports the raw level as "charging" (vtable slot 3 -> FUN_4214f67c; gpio
// object configured pin=0x15 in board init FUN_4214eeb0). This is the OEM
// battery-icon source — the CW2017 itself cannot observe charging.
constexpr int8_t GPIO_CHARGE_STATUS = 21;

// Master peripheral-rail enable: the OEM board init drives it HIGH first, before
// any SPI/display/SD bring-up (recovered: standalone OUTPUT, level=1, acted on first
// in board_begin at IROM 0x420a23dc). Without it the panel rail and the SD slot
// both stay unpowered (the bring-up symptom: EPD BUSY never asserts, SD returns
// 0xFF). GPIO1 also triggers a panel refresh when toggled, but the panel does not
// need it as a display powerEnable.
constexpr int8_t GPIO_PERIPHERAL_RAIL = 1;

// --- I2C devices (I2C bus 0, Wire) -------------------------------------------
// BM8563: recovered driver init at IROM 0x420a2834 adds device 0x51 on a bus object
// configured with {39, 38, 400000}.
constexpr uint8_t I2C_ADDR_RTC_BM8563 = 0x51;
constexpr uint8_t I2C_ADDR_TOUCH_GT911 = 0x5D;
constexpr uint8_t I2C_ADDR_TOUCH_GT911_ALT = 0x14;
constexpr uint8_t I2C_ADDR_GAUGE_CW2017 = 0x63;

// --- Peripherals --------------------------------------------------------------
// The plain X4 OTP waveform develops the image — no custom LUT/voltages/PMIC.
constexpr DisplayPins DISPLAY_PINS = {
    .sclk = SPI_BUS0_SCLK,
    .mosi = SPI_BUS0_MOSI,
    .cs = SPI_CS_EPD,
    .dc = GPIO_EPD_DC,
    .rst = GPIO_EPD_RST,
    .busy = GPIO_EPD_BUSY,
};

// SD is native SDMMC (SDMMC below): the card is silent to SPI-mode CMD0 on
// hardware. This SPI view of the slot is kept for its powerEnable, the SD enable
// used by the SDMMC mount path; its bus pins are unused because busWidth != 0
// routes through the SDMMC block device.
constexpr SdPins SD_PINS = {
    .sclk = SDMMC_BUS0_CLK,
    .miso = SDMMC_BUS0_D0,
    .mosi = SDMMC_BUS0_CMD,
    .cs = SPI_CS_SD,
    .powerEnable = GPIO_SD_POWER,
    .separateSpi = true,
    .powerActiveHigh = false,
    .powerCycleOnMount = true,
};

// CONFIRMED on hardware: 1-bit, slot 1, internal pull-ups, 40 MHz. D1/D2/D3 are
// unused. Mounts reliably via SdmmcBlockDevice, which power-cycles GPIO_SD_POWER
// and validates a real sector-0 read per attempt.
constexpr SdmmcPins SDMMC = {
    .clk = SDMMC_BUS0_CLK,
    .cmd = SDMMC_BUS0_CMD,
    .d0 = SDMMC_BUS0_D0,
    .busWidth = 1,
};

// Two physical nav keys map to the reader's page pair (left -> up/prev, right ->
// down/next). Back/confirm come from the GT911 (touch + the capacitive home key).
constexpr InputPins BUTTONS = {
    .up = GPIO_BUTTON_SIDE_LEFT,
    .down = GPIO_BUTTON_SIDE_RIGHT,
    .power = GPIO_BUTTON_POWER,
    .powerActiveHigh = false,
};

// Like the Sticky panel, the GT911 SELF-LOADS its internal config on the standard
// reset dance — no host config upload needed. Mounted PORTRAIT (reports X 0..480,
// Y 0..800) on the 800x480 landscape panel, so swapXY; the raw ranges describe the
// post-swap panel axes. swapXY + flipY are confirmed by a corner tap. Coords start
// at byte 0 of the 0x8150 read. INT asserts LOW in the low-level hold mode the
// driver programs for wake (FREEINK_GT911_INT_WAKE) and idles HIGH on its pull-up
// between report frames.
constexpr TouchConfig TOUCH = {
    .controller = TouchController::Gt911,
    .sda = I2C_BUS0_SDA,
    .scl = I2C_BUS0_SCL,
    .irq = GPIO_TOUCH_INT,
    .reset = GPIO_TOUCH_RST,
    .i2cAddress = I2C_ADDR_TOUCH_GT911,
    .rawMinX = 0,
    .rawMaxX = 799,
    .rawMinY = 0,
    .rawMaxY = 479,
    .synthesizeConfirm = false,
    .i2cAddressAlt = I2C_ADDR_TOUCH_GT911_ALT,
    .irqActiveLow = true,
    .gt911CoordsAtByte0 = true,
    .powerEnable = GPIO_TOUCH_POWER,
    .swapXY = true,
    .flipX = false,
    .flipY = true,
    .hasHomeKey = true,
    .powerEnableActiveHigh = false,
};

// Dual warm/cool LEDC PWM with color temperature (NVS lightWarmValue/lightColdValue/
// lightCT/lightBri/lightOn). Recovered from the OEM LEDC init (IROM 0x420a2130 ->
// helper 0x420a20c0). The original bring-up dump used 10 kHz; stock 7.0.8 passes
// 25 kHz / 10-bit to the frontlight initializer on the same pins, so that recovered
// value is used. Both channels are active-HIGH (init drives the pin LOW = off,
// brightness raises duty). FrontlightManager mixes them for color temperature.
constexpr FrontlightConfig FRONTLIGHT = {
    .gpio = PWM_FRONTLIGHT_COOL,
    .pwmFrequency = 25000,
    .pwmResolutionBits = 10,
    .activeHigh = true,
    .gpioWarm = PWM_FRONTLIGHT_WARM,
};

// BatteryMonitor uploads the 80-byte BATINFO battery profile (recovered from app1's
// XTEink Cw2017PowerHal via Ghidra) if the gauge hasn't got one, then reads SoC from
// reg 0x04. No charger IC on the gauge bus.
constexpr BatteryGaugeConfig GAUGE = {
    .i2cSda = I2C_BUS0_SDA,
    .i2cScl = I2C_BUS0_SCL,
    .i2cHz = I2C_BUS0_HZ,
    .gaugeAddr = I2C_ADDR_GAUGE_CW2017,
    .i2cBus = 0,
    .gaugeType = GaugeType::Cw2017,
};

// BM8563 RTC (PCF8563 register-compatible, class XTEink::BM8563Driver in the dump).
// Bus 0 (Wire), matching the touch driver so both drive the same peripheral on the
// shared pins. No temp/humidity sensor and no IMU.
constexpr SensorsConfig SENSORS = {
    .i2cSda = I2C_BUS0_SDA,
    .i2cScl = I2C_BUS0_SCL,
    .i2cHz = I2C_BUS0_HZ,
    .rtcAddr = I2C_ADDR_RTC_BM8563,
    .i2cBus = 0,
    .rtcType = RtcType::Pcf8563,
};

// Carried as latch0 so holdPowerRails() asserts the peripheral rail early.
constexpr PowerConfig POWER = {.latch0 = GPIO_PERIPHERAL_RAIL};

// Bezel overlap: the panel sits recessed, and 7 px is the empirically tuned side
// inset that keeps an edge-hugging scroll indicator visible (was the firmware's
// hardcoded X4 Pro scrollbar inset); top/bottom keep the X4 historical values
// pending measurement.
constexpr ViewableInsets INSETS = {.top = 9, .right = 7, .bottom = 3, .left = 7};

}  // namespace xteink_x4pro

// --- Profile ------------------------------------------------------------------
// Not on this board: audio, LEDs. Not yet found: the battery ADC pin (stock has
// "Battery Meter" / "Low battery", but the pin is not isolated) and USB detect
// (USB-MSC/VBUS detect is present; GPIO10 is a candidate, unconfirmed).
constexpr BoardProfile XTEINK_X4_PRO = {
    .board = Board::XteinkX4Pro,
    .name = "xteink_x4_pro",
    .inputStyle = InputStyle::DigitalButtons,  // confirmed: plain active-low GPIO buttons, not the OEM ADC ladder
    .displayController = DisplayController::SSD1677,
    .displayWidth = 800,
    .displayHeight = 480,
    .display = xteink_x4pro::DISPLAY_PINS,
    .displaySpiHz = XTEINK_DISPLAY_SPI_HZ,  // 16 MHz across SSD1677/UC8179/UC8279 batches
    .sd = xteink_x4pro::SD_PINS,
    .input = xteink_x4pro::BUTTONS,
    .batteryChargeStatus = xteink_x4pro::GPIO_CHARGE_STATUS,
    .touch = xteink_x4pro::TOUCH,
    .frontlight = xteink_x4pro::FRONTLIGHT,
    .orientation = NO_FLIP,  // pending hardware; the native SSD1677 scan is 800x480 landscape
    .sdmmc = xteink_x4pro::SDMMC,
    .batteryGauge = xteink_x4pro::GAUGE,
    .sensors = xteink_x4pro::SENSORS,
    .uiScale = 1.2f,  // 800x480 touch device: finger-sized chrome, like the other touch boards
    .power = xteink_x4pro::POWER,
    .viewableInsets = xteink_x4pro::INSETS,
    .batteryChargeStatusActiveHigh = true,
    // Tab row 6px lower and narrower: icons clear the cover row above, and the
    // outer tabs sit under the outer cover columns (hardware checked).
    .tabBarOffsetY = 1,
    .tabBarHeightPct = 86,
    .tabBarWidthPct = 82,
};

}  // namespace BoardConfig
