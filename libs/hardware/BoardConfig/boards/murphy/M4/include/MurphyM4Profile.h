#pragma once

// FreeInk SDK — Murphy M4 board profile (ESP32-S3).
// Included by BoardConfig.h; do not include this directly from firmware.
// See boards/README.md for the layout.

#include "../../../../include/BoardConfigTypes.h"

namespace BoardConfig {

// --- Murphy M4 — ESP32-S3R8, SSD1677 (480x800 portrait), FT6336U touch, dual frontlight ---
// Touch wiring below follows the CrossPoint-derived Murphy Reader v1.2.16
// implementation recovered from its ESP-IDF image. GPIO10 is the independent
// SD power gate and GPIO4 is the display clock; neither is part of touch I2C.
// Confirmed pins: display MOSI=3 SCK=4 CS=5 DC=6 RST=7 BUSY=8, SD CLK=16 CMD=15
// D0=17 D1=18 D2=11 D3=14 power=10(active LOW), touch SDA=10 SCL=4 INT=44 power=45(active LOW).
constexpr BoardProfile MURPHY_M4 = {
    Board::MurphyM4,
    "murphy_m4",
    InputStyle::DigitalFiveKey,
    DisplayController::SSD1677,
    // The GDEQ0426T82 panel has 800 source lines and 480 gate lines — landscape
    // regardless of physical housing orientation. SSD1677 gate count = height-1 =
    // 479, matching the factory firmware. The M4 physically mounts this landscape
    // panel in a portrait housing; a software rotation will be added later.
    800,
    480,
    // SSD1677 SPI: SCLK=4 (shared with I2C SCL), MOSI=3, CS=5, DC=6, RST=7, BUSY=8
    {4, 3, 5, 6, 7, 8, PIN_UNASSIGNED},
    20000000,  // 20 MHz — conservative start; SSD1677 supports up to 40 MHz
    // SD power via GPIO10 active-LOW. SPI pins unused; SDMMC wiring below.
    {PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, 10, false, 0, false},
    // {back, confirm, left, right, up, down, power, powerActiveHigh}
    // top=GPIO1(up/prev), middle=GPIO2(down/next), bottom=GPIO0(confirm+power shared, same as M3)
    {PIN_UNASSIGNED, 0, PIN_UNASSIGNED, PIN_UNASSIGNED, 1, 2, 0, false},
    9,               // battery ADC, measured with a 2:1 divider on hardware
    PIN_UNASSIGNED,  // batteryChargeStatus
    2.0f,
    PIN_UNASSIGNED,  // usbDetect: native USB, no dedicated detect GPIO
    // Murphy Reader v1.2.16: SDA=GPIO13, SCL=GPIO12, address=0x2E.
    // INT=44 (active LOW), touch power=GPIO45 (active LOW, PMOS)
    // Physical sensor is portrait (X:0-479, Y:0-799), landscape panel: swapXY=true.
    // {ctrl,sda,scl,irq,rst,addr,minX,maxX,minY,maxY,synthConfirm,altAddr,irqActiveLow,gt911Byte0,
    //  powerEnable,swapXY,flipX,flipY,hasHomeKey,powerEnableActiveHigh}
    {TouchController::Ft6336u,
     13,
     12,
     44,
     7,
     0x2E,
     0,
     799,
     0,
     479,
     false,
     0,
     true,
     false,
     45,
     true,
     false,
     true,
     false,
     false},
    // Dual-channel frontlight: cool=GPIO47, warm=GPIO48, 25 kHz / 10-bit PWM, active-HIGH
    {47, 25000, 10, true, 48},
    NO_AUDIO,
    NO_LEDS,
    NO_FLIP,
    // 4-bit SDMMC: CLK=16, CMD=15, D0=17, D1=18, D2=11, D3=14
    {16, 15, 17, 18, 11, 14, 4},
    NO_GAUGE,
    NO_MIC,
    NO_SENSORS,
    1.2f,  // uiScale: touch device
};

}  // namespace BoardConfig
