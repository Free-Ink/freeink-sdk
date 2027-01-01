#pragma once

// FreeInk SDK — values shared by every Xteink board profile.
// Included through boards/BoardList.h; firmware includes BoardConfig.h.
// See boards/README.md for the layout.

#include "../../../../include/BoardConfigTypes.h"

namespace BoardConfig {

// Shared display SPI default for every Xteink board and controller variant.
constexpr uint32_t XTEINK_DISPLAY_SPI_HZ = 16000000u;  // 80 MHz APB / 5

// The ESP32-C3 mainboard shared by the X4 and the X3.
namespace xteink_c3 {

constexpr int8_t GPIO_BUTTON_POWER = 3;

// Front buttons (InputStyle::XteinkAdcLadder). The six navigation keys sit on two
// resistor ladders that InputManager samples itself: ADC GPIO1 carries
// back/confirm/left/right and ADC GPIO2 carries up/down
// (InputManager::BUTTON_ADC_PIN_1/2). So back..down here are InputManager button
// IDs (BTN_BACK = 0 ... BTN_DOWN = 5), NOT GPIOs. Power is a real GPIO.
constexpr InputPins ADC_LADDER_BUTTONS = {
    .back = 0,
    .confirm = 1,
    .left = 2,
    .right = 3,
    .up = 4,
    .down = 5,
    .power = GPIO_BUTTON_POWER,
    .powerActiveHigh = false,  // pressed reads LOW (INPUT_PULLUP)
};

}  // namespace xteink_c3
}  // namespace BoardConfig
