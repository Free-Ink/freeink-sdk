#pragma once

// FreeInk SDK — Xteink X4 board profile (ESP32-C3).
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

namespace BoardConfig {

// --- Xteink X4 — ESP32-C3, SSD1677 (800x480) ---------------------------------
// Default 16 MHz, like the other Xteink profiles. Preserve the explicit legacy
// 40 MHz opt-in for consumers that have validated it on their hardware.
#ifdef FREEINK_X4_OVERCLOCK_SPI
#define FREEINK_X4_DISPLAY_SPI_HZ 40000000u
#else
#define FREEINK_X4_DISPLAY_SPI_HZ XTEINK_DISPLAY_SPI_HZ
#endif
constexpr BoardProfile XTEINK_X4 = {Board::XteinkX4,
                                    "xteink_x4",
                                    InputStyle::XteinkAdcLadder,
                                    DisplayController::SSD1677,
                                    800,
                                    480,
                                    {8, 10, 21, 4, 5, 6, PIN_UNASSIGNED},
                                    FREEINK_X4_DISPLAY_SPI_HZ,  // displaySpiHz — see FREEINK_X4_OVERCLOCK_SPI above
                                    {PIN_UNASSIGNED, 7, PIN_UNASSIGNED, 12, PIN_UNASSIGNED, false, 0},
                                    {0, 1, 2, 3, 4, 5, 3, false},
                                    0,
                                    PIN_UNASSIGNED,
                                    2.0f,
                                    20,
                                    NO_TOUCH,
                                    NO_FRONTLIGHT,
                                    NO_AUDIO,
                                    NO_LEDS,
                                    NO_FLIP,
                                    NO_SDMMC,
                                    NO_GAUGE,
                                    NO_MIC,
                                    NO_SENSORS,
                                    1.0f,
                                    // GPIO13 gates the battery MOSFET. Known units self-latch through a
                                    // pull once the power button bridges the rail, so firmware never had
                                    // to assert it — but at least one hardware revision in the field does
                                    // not self-latch and stays powered only while the button is held.
                                    // Asserting the latch is a no-op on self-latching units. Driving it
                                    // LOW is the battery power-off (see consumers' deep-sleep path).
                                    {13, PIN_UNASSIGNED}};

}  // namespace BoardConfig
