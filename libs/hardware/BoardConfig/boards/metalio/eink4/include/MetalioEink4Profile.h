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
#define FREEINK_BOARD_TOUCH 1
#define FREEINK_BOARD_TOUCH_CST816S 1
#define FREEINK_BOARD_BATTERY_I2C_GAUGE 1
#define FREEINK_BOARD_AUDIO 1
#define FREEINK_BOARD_MIC 1
#define FREEINK_BOARD_RTC 1
#define FREEINK_BOARD_IMU 1
#define FREEINK_BOARD_HAPTIC 1
#define FREEINK_BOARD_SD_SDMMC 1
#define FREEINK_BOARD_I2C_BUS_LOCK 1
#include "../../../../include/MetalioEInk4Board.h"
#endif

namespace BoardConfig {

// Metalio E-Ink 4: pin mapping follows metalio-hw-test v2.0.51 config.h.
// The supplied GPIO workbook reverses DC/RST; see docs/metalio-eink4-support.md.
constexpr BoardProfile METALIO_EINK4 = {
    Board::MetalioEInk4, "metalio_eink4", InputStyle::DigitalButtons,
    DisplayController::SSD1677, 800, 480,
    {14, 8, 45, 13, 18, 9, PIN_UNASSIGNED}, 10000000,
    {PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, false, 0},
    // BOOT = confirm; volume +/- on TCA9555 become up/down in InputManager.
    {PIN_UNASSIGNED, 0, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, 3, false},
    PIN_UNASSIGNED, PIN_UNASSIGNED, 2.0f, PIN_UNASSIGNED,
    // Portrait digitizer -> native landscape: x=rawY, y=479-rawX.
    {TouchController::Cst816s, 41, 42, 1, PIN_UNASSIGNED, 0x15,
     0, 799, 0, 479, false, 0, true, false, PIN_UNASSIGNED, true, false, true, true},
    NO_FRONTLIGHT,
    {AudioOutput::MetalioModule, 6, 43, 7, PIN_UNASSIGNED, PIN_UNASSIGNED, true,
     PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, 0, PIN_UNASSIGNED},
    NO_LEDS, NO_FLIP,
    // GPIO46 is input-only DAT3, unused in 1-bit mode; requires board pull-up.
    {38, 40, 39, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, 1},
    {41, 42, 400000, 0x55, 0},
    {MicInput::MetalioModule, 6, 17, PIN_UNASSIGNED, true},
    {41, 42, 400000, 0x51, 0, 0x19, 0, RtcType::Pcf8563, ImuType::Sc7a20h}, 1.25f,
    {}, 0, {}, false, NO_I2C_FRONTLIGHT, {44, true, false, 20000}};

#if FREEINK_DEVICE_METALIO_EINK4
// Power up the TCA9555 expander, which switches the main, screen and SD rails.
template <>
inline void boardPowerUp<Board::MetalioEInk4>() {
  freeink::metalio::ensureBooted();
}
#endif

}  // namespace BoardConfig
