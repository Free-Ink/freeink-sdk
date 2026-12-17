#pragma once

// FreeInk SDK — values shared by every Xteink board profile.
// Included through boards/BoardList.h; firmware includes BoardConfig.h.
// See boards/README.md for the layout.

#include "../../../../include/BoardConfigTypes.h"

namespace BoardConfig {

// Shared display SPI default for every Xteink board and controller variant.
constexpr uint32_t XTEINK_DISPLAY_SPI_HZ = 16000000u;  // 80 MHz APB / 5

}  // namespace BoardConfig
