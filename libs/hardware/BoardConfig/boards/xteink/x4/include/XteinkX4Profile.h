#pragma once

// FreeInk SDK — Xteink X4 board profile.
// ESP32-C3, SSD1677 800x480 panel (UC8179 / UC8279 on later batches), ADC button
// ladder, ADC battery sense. The X3 uses the same mainboard (boards/xteink/x3).
// Included through boards/BoardList.h; firmware includes BoardConfig.h.
// See boards/README.md for the layout.

#include "../../../../include/BoardConfigTypes.h"
#include "../../common/include/XteinkCommon.h"

// --- Build composition --------------------------------------------------------
// Selected with -DFREEINK_DEVICE_X4=1. When selected, this board states its MCU
// family, panel drivers and FREEINK_BOARD_* facts; BoardConfig.h derives the
// build's FREEINK_CAP_* / FREEINK_TOUCH_* defaults from them.
#ifndef FREEINK_DEVICE_X4
#define FREEINK_DEVICE_X4 0
#endif
#if FREEINK_DEVICE_X4
#define FREEINK_MCU_C3 1
#define FREEINK_DRIVER_SSD1677 1
#define FREEINK_DRIVER_UC8179 1
#define FREEINK_DRIVER_UC8279_X4 1
#endif

// Display SPI clock. Default 16 MHz, like the other Xteink profiles. Preserve the
// explicit legacy 40 MHz opt-in for consumers that have validated it on their
// hardware.
#ifdef FREEINK_X4_OVERCLOCK_SPI
#define FREEINK_X4_DISPLAY_SPI_HZ 40000000u
#else
#define FREEINK_X4_DISPLAY_SPI_HZ XTEINK_DISPLAY_SPI_HZ
#endif

namespace BoardConfig {
namespace xteink_x4 {

// --- Pins ---------------------------------------------------------------------
// SPI bus, shared by the display and the SD card.
constexpr int8_t SPI_BUS0_SCLK = 8;
constexpr int8_t SPI_BUS0_MOSI = 10;
constexpr int8_t SPI_BUS0_MISO = 7;  // only the SD card drives it
constexpr int8_t SPI_CS_EPD = 21;
constexpr int8_t SPI_CS_SD = 12;

constexpr int8_t GPIO_EPD_DC = 4;
constexpr int8_t GPIO_EPD_RST = 5;
constexpr int8_t GPIO_EPD_BUSY = 6;

constexpr int8_t ADC_BATTERY = 0;
constexpr int8_t GPIO_USB_DETECT = 20;  // HIGH while USB is connected

// Battery MOSFET gate. Known units self-latch through a pull once the power button
// bridges the rail, so firmware never had to assert it — but at least one hardware
// revision in the field does not self-latch and stays powered only while the
// button is held. Asserting the latch is a no-op on self-latching units. Driving
// it LOW is the battery power-off (see consumers' deep-sleep path).
constexpr int8_t GPIO_POWER_LATCH = 13;

// --- Peripherals --------------------------------------------------------------
constexpr DisplayPins DISPLAY_PINS = {
    .sclk = SPI_BUS0_SCLK,
    .mosi = SPI_BUS0_MOSI,
    .cs = SPI_CS_EPD,
    .dc = GPIO_EPD_DC,
    .rst = GPIO_EPD_RST,
    .busy = GPIO_EPD_BUSY,
};

// SPI SD card on the display's bus: SdPins carries no SCLK/MOSI of its own and the
// SD manager uses the display bus (separateSpi = false). No power enable: GPIO13 is
// the battery latch here (on the X3 the same GPIO switches the SD rail).
constexpr SdPins SD_PINS = {
    .sclk = PIN_UNASSIGNED,
    .miso = SPI_BUS0_MISO,
    .mosi = PIN_UNASSIGNED,
    .cs = SPI_CS_SD,
    .separateSpi = false,
};

constexpr PowerConfig POWER = {.latch0 = GPIO_POWER_LATCH};

// CrossPoint's historical default, tuned on the X4 bezel.
constexpr ViewableInsets INSETS = {.top = 9, .right = 3, .bottom = 3, .left = 3};

}  // namespace xteink_x4

// --- Profile ------------------------------------------------------------------
// Not on this board: touch, frontlight, audio, LEDs, fuel gauge, I2C sensors, a
// charge-status pin.
constexpr BoardProfile XTEINK_X4 = {
    .board = Board::XteinkX4,
    .name = "xteink_x4",
    .inputStyle = InputStyle::XteinkAdcLadder,
    .displayController = DisplayController::SSD1677,
    .displayWidth = 800,
    .displayHeight = 480,
    .display = xteink_x4::DISPLAY_PINS,
    .displaySpiHz = FREEINK_X4_DISPLAY_SPI_HZ,  // see FREEINK_X4_OVERCLOCK_SPI above
    .sd = xteink_x4::SD_PINS,
    .input = xteink_c3::ADC_LADDER_BUTTONS,
    .batteryAdc = xteink_x4::ADC_BATTERY,
    .batteryDividerMultiplier = 2.0f,
    .usbDetect = xteink_x4::GPIO_USB_DETECT,
    .orientation = NO_FLIP,
    .uiScale = 1.0f,  // button-navigated: original pixel-era chrome sizes
    .power = xteink_x4::POWER,
    .viewableInsets = xteink_x4::INSETS,
    .usbDetectActiveHigh = true,
};

}  // namespace BoardConfig
