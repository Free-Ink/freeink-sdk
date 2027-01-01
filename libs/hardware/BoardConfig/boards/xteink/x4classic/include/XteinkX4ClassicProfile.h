#pragma once

// FreeInk SDK — Xteink X4 Classic (X4C) board profile.
// ESP32-S3, 800x480 panel (SSD1677 / UC8179 / UC8279), seven GPIO buttons, no
// touch, no frontlight. CW2017 gauge, BM8563 RTC and QMI8658 IMU on one I2C bus,
// 1-bit SDMMC card.
// Included through boards/BoardList.h; firmware includes BoardConfig.h.
// See boards/README.md for the layout.
//
// The X4C shares the X4 Pro's ESP32-S3 board, glass, and display stack (SSD1677 /
// UC8179 / UC8279, selected the same way at boot), but DROPS the GT911 touchscreen
// and the warm/cool frontlight. The GPIOs those freed up (touch-power GPIO2,
// SD-power GPIO5, frontlight GPIO8/GPIO9) are reused as four extra discrete front
// ("Bottom Key") buttons.
//
// Evidence: reverse-engineered from the stock flash dump (flashx4c.bin, app0 =
// xteink_app v7.0.11). Board tag `ESP32S3_X4_CLA` (rev `ESP32S3_X4R2_CLA`), default
// panel string `ESP32S3_X4_CLA_SSD1677`. The single board hardware-init function
// FUN_4214c798 constructs the SPI display bus (FUN_4214d260(bus,11,12,13,14) ->
// MOSI11/SCLK12/CS13/DC14), the BM8563 RTC and the Cw2017 gauge on I2C SDA39/SCL38
// @400kHz, and registers every GPIO. The GPIO config call's mode arg is decoded from
// unambiguous pins: SPI drive lines + the GPIO1 rail use mode 1 = OUTPUT, the STAT
// line uses mode 0 = plain INPUT, buttons use mode 2 = input+ISR. Confidence:
//   HIGH   : display MOSI11/SCLK12/CS13/DC14/RST10/BUSY18. FUN_4214d260 stores
//            GPIO14 as the derived bus's D/C pin. The boot path binds the remaining
//            display tuple as bus/GPIO10/GPIO18; FUN_42148418 pulses tuple[1]
//            HIGH->LOW->HIGH as RESET, while tuple[2] is the BUSY input. GPIO6 is
//            attached to the storage object; FUN_4214d4a8 pulses it HIGH for 80 ms,
//            LOW for 120 ms, then runs SDMMC with the active-low gate held LOW. Also
//            confirmed: GPIO1 power rail, the discrete button GPIOs (0/7/3 primary
//            cluster + 2/5/8/9 front keys), charge-STAT=GPIO21, touch ABSENT,
//            frontlight ABSENT, and the SSD1677/UC8179/UC8279 controller set +
//            hw_calib/screenType.
//   PENDING hardware: the role of GPIO4 (configured as an input but NOT
//            interrupt-attached, so not a button), plus confirmation of the
//            charge-STAT polarity and panel orientation. See
//            docs/xteink-x4c-support.md.

#include "../../../../include/BoardConfigTypes.h"
#include "../../common/include/XteinkCommon.h"

// --- Build composition --------------------------------------------------------
// Selected with -DFREEINK_DEVICE_X4CLASSIC=1. When selected, this board states its MCU
// family, panel drivers and FREEINK_BOARD_* facts; BoardConfig.h derives the
// build's FREEINK_CAP_* / FREEINK_TOUCH_* defaults from them.
#ifndef FREEINK_DEVICE_X4CLASSIC
#define FREEINK_DEVICE_X4CLASSIC 0
#endif
#if FREEINK_DEVICE_X4CLASSIC
#define FREEINK_MCU_S3 1
#define FREEINK_DRIVER_SSD1677 1
#define FREEINK_DRIVER_UC8179 1
#define FREEINK_DRIVER_UC8279_X4 1
#define FREEINK_BOARD_BATTERY_I2C_GAUGE 1
#define FREEINK_BOARD_RTC 1
#define FREEINK_BOARD_IMU_QMI8658 1
#define FREEINK_BOARD_SD_SDMMC 1
#endif

namespace BoardConfig {
namespace xteink_x4classic {

// --- Pins ---------------------------------------------------------------------
// SPI bus for the display, recovered from the stock X4C image. Write-only (no MISO).
constexpr int8_t SPI_BUS0_SCLK = 12;
constexpr int8_t SPI_BUS0_MOSI = 11;
constexpr int8_t SPI_CS_EPD = 13;

constexpr int8_t GPIO_EPD_DC = 14;
constexpr int8_t GPIO_EPD_RST = 10;
constexpr int8_t GPIO_EPD_BUSY = 18;

// SD slot, run as 1-bit SDMMC on CLK/CMD/D0. In SPI mode the same pins are the
// card's own SPI bus (SCLK = CLK, MOSI = CMD, MISO = D0) with chip select SPI_CS_SD.
constexpr int8_t SDMMC_BUS0_CLK = 41;
constexpr int8_t SDMMC_BUS0_CMD = 42;
constexpr int8_t SDMMC_BUS0_D0 = 40;
constexpr int8_t SPI_CS_SD = 45;
// SD power enable, ACTIVE-LOW. The stock mount pulses it HIGH->LOW and leaves it
// LOW while the card is in use.
constexpr int8_t GPIO_SD_POWER = 6;

// Seven discrete active-low buttons, each an input+ISR in the board init (NOT an
// ADC ladder). Physical layout = the two side keys of the X4 Pro plus the four
// bottom keys of the C3 X4.
constexpr int8_t GPIO_BUTTON_SIDE_LEFT = 0;  // boot strap: do not hold during reset
constexpr int8_t GPIO_BUTTON_SIDE_RIGHT = 7;
constexpr int8_t GPIO_BUTTON_POWER = 3;
// Stock "Bottom Key 1-4", array order GPIO2, 5, 8, 9.
constexpr int8_t GPIO_BUTTON_BOTTOM_1 = 2;
constexpr int8_t GPIO_BUTTON_BOTTOM_2 = 5;
constexpr int8_t GPIO_BUTTON_BOTTOM_3 = 8;
constexpr int8_t GPIO_BUTTON_BOTTOM_4 = 9;

// I2C bus for the gauge, RTC and IMU.
constexpr int8_t I2C_BUS0_SDA = 39;
constexpr int8_t I2C_BUS0_SCL = 38;
constexpr uint32_t I2C_BUS0_HZ = 400000;

// Charger STAT, carried from the X4 Pro: driven HIGH while charging.
constexpr int8_t GPIO_CHARGE_STATUS = 21;
// The board's master peripheral/panel rail. (GPIO10 is display RESET, not a power
// latch, and is initialized by EpdBus.)
constexpr int8_t GPIO_PERIPHERAL_RAIL = 1;

// --- I2C devices (I2C bus 0, Wire) -------------------------------------------
constexpr uint8_t I2C_ADDR_RTC_BM8563 = 0x51;
constexpr uint8_t I2C_ADDR_GAUGE_CW2017 = 0x63;
// RE-confirmed: WHO_AM_I reg0 == 0x05, CTRL1/2/3/7 init on 0x6B, no INT pin.
constexpr uint8_t I2C_ADDR_IMU_QMI8658 = 0x6B;

// --- Peripherals --------------------------------------------------------------
// No display powerEnable: GPIO_PERIPHERAL_RAIL supplies the panel. The controller
// comes from NVS screenType.
constexpr DisplayPins DISPLAY_PINS = {
    .sclk = SPI_BUS0_SCLK,
    .mosi = SPI_BUS0_MOSI,
    .cs = SPI_CS_EPD,
    .dc = GPIO_EPD_DC,
    .rst = GPIO_EPD_RST,
    .busy = GPIO_EPD_BUSY,
};

// The card mounts through the native SDMMC block device (SDMMC below). This SPI
// view of the slot is kept for consistency and carries the SD power enable.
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

// Native SDMMC, 1-bit, slot 1. D1/D2/D3 are unused. The GPIO_SD_POWER gate is
// carried by SD_PINS.powerEnable.
constexpr SdmmcPins SDMMC = {
    .clk = SDMMC_BUS0_CLK,
    .cmd = SDMMC_BUS0_CMD,
    .d0 = SDMMC_BUS0_D0,
    .busWidth = 1,
};

// All six navigation actions are mapped (confirmed on hardware):
//   * The two SIDE keys page like the X4 Pro: left -> up/prev, right -> down/next.
//   * The four BOTTOM keys act like the C3 X4's cluster. With no touchscreen they
//     are how the reader gets back/confirm, and with all six actions mapped the UI
//     shows side-bezel button hints (DigitalButtons + no touch, like the X4/X3).
//     An earlier GPIO8/9 left/right assignment made the physical Confirm/Back keys
//     act as Up/Down.
//   * GPIO4 is a non-interrupt input, role PENDING — not a button.
constexpr InputPins BUTTONS = {
    .back = GPIO_BUTTON_BOTTOM_4,
    .confirm = GPIO_BUTTON_BOTTOM_3,
    .left = GPIO_BUTTON_BOTTOM_2,
    .right = GPIO_BUTTON_BOTTOM_1,
    .up = GPIO_BUTTON_SIDE_LEFT,
    .down = GPIO_BUTTON_SIDE_RIGHT,
    .power = GPIO_BUTTON_POWER,
    .powerActiveHigh = false,
};

// Same gauge as the X4 Pro. No charger IC on the bus.
constexpr BatteryGaugeConfig GAUGE = {
    .i2cSda = I2C_BUS0_SDA,
    .i2cScl = I2C_BUS0_SCL,
    .i2cHz = I2C_BUS0_HZ,
    .gaugeAddr = I2C_ADDR_GAUGE_CW2017,
    .i2cBus = 0,
    .gaugeType = GaugeType::Cw2017,
};

// BM8563 RTC (PCF8563 register-compatible) and a QMI8658 6-axis IMU.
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

constexpr PowerConfig POWER = {.latch0 = GPIO_PERIPHERAL_RAIL};

// Carried from the X4 Pro (same glass), pending measurement.
constexpr ViewableInsets INSETS = {.top = 9, .right = 7, .bottom = 3, .left = 7};

}  // namespace xteink_x4classic

// --- Profile ------------------------------------------------------------------
// Not on this board: touch (stock instantiates NoTouchDriver), frontlight (stock
// reports "Frontlight hardware is disabled on this board"), audio, LEDs, a battery
// ADC pin (the gauge reads the battery), USB detect (native S3 USB detects the
// cable).
constexpr BoardProfile XTEINK_X4_CLASSIC = {
    .board = Board::XteinkX4Classic,
    .name = "xteink_x4_classic",
    .inputStyle = InputStyle::DigitalButtons,
    .displayController = DisplayController::SSD1677,  // boot default; NVS screenType selects UC8179/UC8279
    .displayWidth = 800,
    .displayHeight = 480,
    .display = xteink_x4classic::DISPLAY_PINS,
    .displaySpiHz = XTEINK_DISPLAY_SPI_HZ,
    .sd = xteink_x4classic::SD_PINS,
    .input = xteink_x4classic::BUTTONS,
    .batteryChargeStatus = xteink_x4classic::GPIO_CHARGE_STATUS,
    .orientation = NO_FLIP,  // pending hardware; the native SSD1677 scan is 800x480 landscape
    .sdmmc = xteink_x4classic::SDMMC,
    .batteryGauge = xteink_x4classic::GAUGE,
    .sensors = xteink_x4classic::SENSORS,
    .uiScale = 1.0f,  // button-navigated: original pixel-era chrome sizes
    .power = xteink_x4classic::POWER,
    .viewableInsets = xteink_x4classic::INSETS,
    .batteryChargeStatusActiveHigh = true,
};

}  // namespace BoardConfig
