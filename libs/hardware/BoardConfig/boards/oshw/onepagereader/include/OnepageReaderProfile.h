#pragma once

// FreeInk SDK — OnePage board profile (ESP32-C61).
// Included by BoardConfig.h; do not include this directly from firmware.
// See boards/README.md for the layout.

#include "../../../../include/BoardConfigTypes.h"

namespace BoardConfig {

constexpr BoardProfile ONEPAGE = {
    Board::OnePage,
    "onepage",
    InputStyle::OnePageAdcLadder,
    DisplayController::SSD1677,
    800,
    480,
    // Display SPI: SCLK 22, MOSI 23, CS 25, DC 8, RST 27, BUSY 29, powerEnable PIN_UNASSIGNED
    {22, 23, 25, 8, 27, 29, PIN_UNASSIGNED},
    20000000,  // displaySpiHz: SSD1677 write limit (SD transactions remain at 20 MHz)
    // MicroSD (shared SPI bus): SCLK 22, MISO 24, MOSI 23, CS 26, powerEnable 27
    {22, 24, 23, 26, 27, false, 20000000, true},
    // Input: 4-key front ADC ladder on GPIO4 + 3 side GPIO keys (UP=6, DOWN=9, POWER=2)
    // {back, confirm, left, right, up, down, power, powerActiveHigh, adcLadderPin}
    {PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, 6, 9, 2, false, 4},
    5,               // batteryAdc: GPIO5 (ADC1_CH3)
    11,              // batteryChargeStatus: GPIO11 (LM66200 ST open-drain, low=USB present)
    2.0f,            // batteryDividerMultiplier
    11,              // usbDetect: GPIO11 (LM66200 ST)
    NO_TOUCH,        // touch: no touch
    NO_FRONTLIGHT,   // frontlight: none
    NO_AUDIO,        // audio: none
    NO_LEDS,         // leds: none
    NO_FLIP,         // orientation
    NO_SDMMC,        // sdmmc: none (SPI)
    NO_GAUGE,        // batteryGauge: none (ADC)
    NO_MIC,          // mic
    NO_SENSORS,      // sensors
    1.0f,            // uiScale: 1.0
    // Power: latch0, latch1, chargeEnable (GPIO10, active-high)
    {PIN_UNASSIGNED, PIN_UNASSIGNED, 10, true},
    0,               // displayControllerVariant
    {0, 0, 0, 0},    // viewableInsets: full 800x480 panel frame
    false,           // batteryChargeStatusActiveHigh: low = USB present
    NO_I2C_FRONTLIGHT,
    {},      // haptic: none
    0,       // headerOffsetY
    0,       // cornerRadius
    0,       // tabBarOffsetY
    100,     // tabBarHeightPct
    100,     // tabBarWidthPct
    0,       // wifiMaxTxPower: radio default
    false};  // usbDetectActiveHigh: GPIO11 is low while a cable is attached

static_assert(ONEPAGE.displayWidth / 8 * ONEPAGE.displayHeight == 48000,
              "OnePage framebuffer must be 48,000 bytes (800/8 x 480)");

}  // namespace BoardConfig
