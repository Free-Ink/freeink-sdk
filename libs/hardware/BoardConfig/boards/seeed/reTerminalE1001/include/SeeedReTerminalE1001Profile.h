#pragma once

// FreeInk SDK — Seeed reTerminal E1001 board profile (ESP32-S3).
// Included through boards/BoardList.h; firmware includes BoardConfig.h.
// See boards/README.md for the layout.

#include "../../../../include/BoardConfigTypes.h"

// --- Build composition --------------------------------------------------------
// Selected with -DFREEINK_DEVICE_E1001=1. When selected, this board states its MCU
// family, panel drivers and FREEINK_BOARD_* facts; BoardConfig.h derives the
// build's FREEINK_CAP_* / FREEINK_TOUCH_* defaults from them.
#ifndef FREEINK_DEVICE_E1001
#define FREEINK_DEVICE_E1001 0
#endif
#if FREEINK_DEVICE_E1001
#define FREEINK_MCU_S3 1
#define FREEINK_DRIVER_UC8179_E1001 1
#define FREEINK_BOARD_RTC 1
#endif

namespace BoardConfig {

// --- Seeed reTerminal E1001: ESP32-S3R8 (8 MB PSRAM, 32 MB flash), UC8179 7.5" 800x480 ---
// Pins CONFIRMED on retail units with a bring-up sketch, then in daily use by the MicroSlate
// firmware (3.0.x releases): full refresh 1.6 s; microSD over SPI (shared SCK7/MOSI9, MISO8, CS14,
// power-enable 16 HIGH); I2C0 SDA19/SCL20 has the SHT40 0x44 + PCF8563 0x51; I2C1 SDA39/SCL40 has the
// charger 0x6B; battery ADC GPIO1 (x2 divider, divider enable GPIO21 HIGH). Three active-low keys on
// GPIO3 / GPIO4 / GPIO5. No touch, no frontlight. Panel mount is NO_FLIP.
//   * The battery-divider enable is carried as a power "latch" (driven HIGH first thing in boot).
//   * Keys: DigitalConfirmPowerHold. GPIO3 (green) = confirm click / sleep hold, GPIO4 = up, GPIO5 = down.
//   * Not covered: the SHT40 (no EnvironmentSensor backend) and the charger on I2C1.
constexpr BoardProfile SEEED_E1001 = {
    Board::SeeedE1001,
    "seeed_e1001",
    InputStyle::DigitalConfirmPowerHold,  // green key: click confirms, hold sleeps (as on the Sticky)
    DisplayController::UC8179,
    800,
    480,
    // SCK7 MOSI9 CS10 DC11 RST12 BUSY13; the panel rail is always on.
    {7, 9, 10, 11, 12, 13, PIN_UNASSIGNED},
    4000000,  // displaySpiHz: probe-verified at 2 MHz; 4 MHz is the conservative first step up
    // SD over SPI, sharing SCK/MOSI with the panel: {sclk, miso, mosi, cs, powerEnable, separateSpi, spiHz}.
    {7, 8, 9, 14, 16, false, 10000000},
    // {back, confirm, left, right, up, down, power, powerActiveHigh}
    // Bench-verified pins: KEY0=GPIO3 (green) = confirm + power (click / hold), KEY1=GPIO4 up, KEY2=GPIO5 down.
    {PIN_UNASSIGNED, 3, PIN_UNASSIGNED, PIN_UNASSIGNED, 4, 5, 3, false},
    1,  // batteryAdc: GPIO1 through a 10k/10k divider
    PIN_UNASSIGNED,
    2.0f,
    PIN_UNASSIGNED,
    NO_TOUCH,
    NO_FRONTLIGHT,
    NO_AUDIO,
    NO_LEDS,
    NO_FLIP,
    NO_SDMMC,
    NO_GAUGE,
    NO_MIC,
    // I2C0 SDA19/SCL20: PCF8563 RTC (0x51); the SHT40 (0x44) has no backend here.
    {19, 20, 400000, 0x51, 0, 0, 0, RtcType::Pcf8563, ImuType::None},
    1.0f,  // uiScale: button/keyboard device
    // latch0 = GPIO21, the battery-divider enable: must be HIGH for the ADC reading to mean anything.
    {21, PIN_UNASSIGNED}};

}  // namespace BoardConfig
