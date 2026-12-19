#pragma once

// FreeInk SDK — M5Paper v1.1 board profile (ESP32).
// Included through boards/BoardList.h; firmware includes BoardConfig.h.
// See boards/README.md for the layout.

#include "../../../../include/BoardConfigTypes.h"

// --- Build composition --------------------------------------------------------
// Selected with -DFREEINK_DEVICE_M5PAPER=1. When selected, this board states its MCU
// family, panel drivers and FREEINK_BOARD_* facts; BoardConfig.h derives the
// build's FREEINK_CAP_* / FREEINK_TOUCH_* defaults from them.
#ifndef FREEINK_DEVICE_M5PAPER
#define FREEINK_DEVICE_M5PAPER 0
#endif
#if FREEINK_DEVICE_M5PAPER
#define FREEINK_MCU_ESP32 1
#define FREEINK_DRIVER_IT8951 1
#define FREEINK_BOARD_TOUCH 1
#define FREEINK_BOARD_TOUCH_GT911 1
#define FREEINK_BOARD_FB_PSRAM 1
#endif

namespace BoardConfig {

// --- M5Paper v1.1 4.7" (ED047TC1 behind an IT8951E controller) — ESP32 --------
// 540x960 16-gray panel driven through an IT8951E timing controller over SPI. The
// framebuffer is landscape 960x540 (byte-aligned; 540 is not a multiple of 8) and
// the IT8951 driver rotates it onto the portrait panel — the rotation is an
// injectable driver-config field, so a board that mounts the panel differently
// flips it without code changes. GT911 touch is reused from InputManager. Battery
// is read on an ADC pin. The 3-position rotary switch maps push=CONFIRM(38),
// left(39), right(37).
//
// System note: M5Paper latches its own power through a MOSFET on GPIO2 — it must
// be driven HIGH at boot or the device powers off the moment USB is unplugged.
// The profile's power.latch0 carries it, asserted by holdPowerRails() (call it
// first thing in setup(), like the Sticky). EXT power (GPIO5) and EPD power
// (GPIO23) gate the peripheral and panel rails; the IT8951 driver asserts GPIO23
// (the EPD rail) itself.
namespace m5stack_paper {

// --- Pins ---------------------------------------------------------------------
// SPI bus shared by the IT8951 and the SD card.
constexpr int8_t SPI_BUS0_SCLK = 14;
constexpr int8_t SPI_BUS0_MOSI = 12;
constexpr int8_t SPI_BUS0_MISO = 13;
constexpr int8_t SPI_CS_EPD = 15;
constexpr int8_t SPI_CS_SD = 4;

constexpr int8_t GPIO_EPD_HRDY = 27;   // IT8951 host-ready, used as BUSY
constexpr int8_t GPIO_EPD_POWER = 23;  // EPD_PWR_EN

// Rotary wheel, active-low via external pull-ups. The push is also the power/wake
// button: 38 is an RTC GPIO, so it's the ext1 deep-sleep wake source.
constexpr int8_t GPIO_WHEEL_UP = 37;
constexpr int8_t GPIO_WHEEL_PUSH = 38;
constexpr int8_t GPIO_WHEEL_DOWN = 39;

constexpr int8_t ADC_BATTERY = 35;  // 2:1 divider, pending hardware validation

// I2C bus for touch.
constexpr int8_t I2C_BUS0_SDA = 21;
constexpr int8_t I2C_BUS0_SCL = 22;

constexpr int8_t GPIO_TOUCH_INT = 36;

constexpr int8_t GPIO_POWER_LATCH = 2;  // main-power MOSFET

// --- I2C devices (I2C bus 0, Wire) -------------------------------------------
constexpr uint8_t I2C_ADDR_TOUCH_GT911 = 0x5D;
constexpr uint8_t I2C_ADDR_TOUCH_GT911_ALT = 0x14;

// --- Peripherals --------------------------------------------------------------
// The IT8951 has no DC or RST line here.
constexpr DisplayPins DISPLAY_PINS = {
    .sclk = SPI_BUS0_SCLK,
    .mosi = SPI_BUS0_MOSI,
    .cs = SPI_CS_EPD,
    .dc = PIN_UNASSIGNED,
    .rst = PIN_UNASSIGNED,
    .busy = GPIO_EPD_HRDY,
    .powerEnable = GPIO_EPD_POWER,
};

// SD shares the SPI bus. 20 MHz, not the 40 MHz default: the bus is shared with
// the EPD, and 40 MHz gives SdFat READ_TIMEOUT on the CSD/data read.
constexpr SdPins SD_PINS = {
    .sclk = SPI_BUS0_SCLK,
    .miso = SPI_BUS0_MISO,
    .mosi = SPI_BUS0_MOSI,
    .cs = SPI_CS_SD,
    .separateSpi = false,
    .spiHz = 20000000,
};

// The wheel is M5Paper's only button input. Its two sides MUST drive page
// navigation — CrossPoint's reader pages on BTN_UP/BTN_DOWN (the fixed side
// buttons), so up=37, down=39 (matches the physical wheel orientation; direction
// is also user-swappable in settings). The push is CONFIRM and doubles as power, so
// confirm and power share pin 38 by design. Back/left/right have no GPIO (only 3
// wheel inputs); M5Paper uses its GT911 touch for those.
constexpr InputPins BUTTONS = {
    .confirm = GPIO_WHEEL_PUSH,
    .up = GPIO_WHEEL_UP,
    .down = GPIO_WHEEL_DOWN,
    .power = GPIO_WHEEL_PUSH,
    .powerActiveHigh = false,
};

// No reset GPIO. The GT911 reports in the silicon's native PORTRAIT frame
// (540x960), but the IT8951 driver rotates the 960x540 framebuffer 90° onto that
// silicon, so the renderer + tap pipeline (GfxRenderer::tapToLogical) work in the
// 960x540 FRAMEBUFFER frame. Align touch to that frame like every other board (cf.
// Sticky): swapXY with rawMax in FB-landscape order (959 x 539). Without the swap
// the tap normalizes over 540x960 while tapToLogical scales by 960x540 —
// aspect/axis-swapped coords: the back corner still roughly hits but mid-screen
// taps are way off (worst along the tall 960 axis). flipY keeps the back gesture
// upright (silicon (0,0) = physical top-left, from the working back-gesture
// corner); X was never mirrored. Coords start at byte 0 (no track-id) on M5Paper.
constexpr TouchConfig TOUCH = {
    .controller = TouchController::Gt911,
    .sda = I2C_BUS0_SDA,
    .scl = I2C_BUS0_SCL,
    .irq = GPIO_TOUCH_INT,
    .reset = PIN_UNASSIGNED,
    .i2cAddress = I2C_ADDR_TOUCH_GT911,
    .rawMinX = 0,
    .rawMaxX = 959,
    .rawMinY = 0,
    .rawMaxY = 539,
    .synthesizeConfirm = false,
    .i2cAddressAlt = I2C_ADDR_TOUCH_GT911_ALT,
    .irqActiveLow = false,
    .gt911CoordsAtByte0 = true,
    .swapXY = true,
    .flipX = false,
    .flipY = true,
    .hasHomeKey = false,
};

constexpr PowerConfig POWER = {.latch0 = GPIO_POWER_LATCH};

// Not measured: CrossPoint's historical default.
constexpr ViewableInsets INSETS = {.top = 9, .right = 3, .bottom = 3, .left = 3};

}  // namespace m5stack_paper

// --- Profile ------------------------------------------------------------------
// Not on this board: frontlight, audio, LEDs, fuel gauge, I2C sensors, a
// charge-status pin, USB detect.
constexpr BoardProfile M5PAPER_V11 = {
    .board = Board::M5PaperV11,
    .name = "m5paper_v11",
    .inputStyle = InputStyle::DigitalButtons,
    .displayController = DisplayController::IT8951,
    .displayWidth = 960,  // landscape framebuffer (byte-aligned); driver rotates onto the 540x960 panel
    .displayHeight = 540,
    .display = m5stack_paper::DISPLAY_PINS,
    .displaySpiHz = 0,  // IT8951 driver default (10 MHz)
    .sd = m5stack_paper::SD_PINS,
    .input = m5stack_paper::BUTTONS,
    .batteryAdc = m5stack_paper::ADC_BATTERY,
    .batteryDividerMultiplier = 2.0f,
    .touch = m5stack_paper::TOUCH,
    .orientation = NO_FLIP,
    .uiScale = 1.2f,  // 4.7" 960x540 touch (~234 PPI): finger-sized chrome, like Sticky
    .power = m5stack_paper::POWER,
    .viewableInsets = m5stack_paper::INSETS,
};

}  // namespace BoardConfig
