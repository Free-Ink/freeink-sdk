#pragma once

// FreeInk SDK — Silkscreen board profile (ESP32-S3).
// Included through boards/BoardList.h; firmware includes BoardConfig.h.
// See boards/README.md for the layout.

#include "../../../../include/BoardConfigTypes.h"

// --- Build composition --------------------------------------------------------
// Selected with -DFREEINK_DEVICE_SILKSCREEN=1. When selected, this board states its MCU
// family, panel drivers and FREEINK_BOARD_* facts; BoardConfig.h derives the
// build's FREEINK_CAP_* / FREEINK_TOUCH_* defaults from them.
#if !defined(FREEINK_DEVICE_SILKSCREEN) && defined(FREEINK_DEVICE_DELINK) && FREEINK_DEVICE_DELINK
#define FREEINK_DEVICE_SILKSCREEN 1  // the board's former name
#endif
#ifndef FREEINK_DEVICE_SILKSCREEN
#define FREEINK_DEVICE_SILKSCREEN 0
#endif
#if FREEINK_DEVICE_SILKSCREEN
#define FREEINK_MCU_S3 1
#define FREEINK_DRIVER_SSD1677 1
#define FREEINK_BOARD_FRONTLIGHT 1
#define FREEINK_BOARD_SD_SDMMC 1
#endif

namespace BoardConfig {

// --- Silkscreen (X4-class GDEQ0426T82 panel on ESP32-S3) — SSD1677 + frontlight ---
// Open-hardware reader mainboard, formerly "de-link":
// https://github.com/iandchasse/silkscreen-pcb
// Reuses the SSD1677 driver (same controller/panel as X4); differs at the board
// level: S3 MCU, SDMMC SD, warm/cool PWM frontlight.
//
// Orientation: this profile ships NO_FLIP (X4 orientation). A board that mounts
// the panel rotated sets `ROTATE_180` (or a mirror) here, and the SSD1677 driver
// applies it in hardware (mirrorX via RAM addressing, mirrorY via gate scan). Any
// board injects its own mount transform the same way.
constexpr BoardProfile SILKSCREEN = {Board::Silkscreen,
                                     "silkscreen",
                                     InputStyle::XteinkAdcLadder,
                                     DisplayController::SSD1677,
                                     800,
                                     480,
                                     {8, 10, 21, 4, 5, 6, PIN_UNASSIGNED},
                                     0,  // displaySpiHz: SSD1677 default (20 MHz)
                                     // SD on Silkscreen is 4-bit SDMMC. SdFat can't drive SDIO, so SDCardManager
                                     // mounts an FsVolume on a native esp-idf SDMMC block device (FREEINK_SD_SDMMC);
                                     // the wiring is in the sdmmc field below. These SPI sd pins are unused.
                                     {39, 38, 40, 41, PIN_UNASSIGNED, true, 0},
                                     {0, 1, 2, 3, 4, 5, 3, true},  // power button active-HIGH (INPUT_PULLDOWN) on Silkscreen
                                     4,                            // batteryAdc GPIO4
                                     PIN_UNASSIGNED,
                                     2.0f,
                                     PIN_UNASSIGNED,
                                     NO_TOUCH,
                                     // Primary brightness PWM (GPIO5). Warm/cool/rail/fault pins (GPIO6/7/17/18)
                                     // are not driven.
                                     {5, 20000, 8, true},
                                     NO_AUDIO,
                                     NO_LEDS,
                                     NO_FLIP,
                                     {39, 40, 38, 48, 42, 41, 4},  // SDMMC 4-bit: CLK39 CMD40 D0=38 D1=48 D2=42 D3=41
                                     NO_GAUGE};
[[deprecated("renamed to SILKSCREEN")]] inline constexpr const BoardProfile& DE_LINK = SILKSCREEN;

}  // namespace BoardConfig
