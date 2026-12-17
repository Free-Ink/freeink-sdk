#pragma once

// FreeInk SDK — Onyx Picco / BOOX Tiles board profile (ESP32-S3).
// Included through boards/BoardList.h; firmware includes BoardConfig.h.
// See boards/README.md for the layout.

#include "../../../../include/BoardConfigTypes.h"

// --- Build composition --------------------------------------------------------
// Selected with -DFREEINK_DEVICE_PICCO=1. When selected, this board states its MCU
// family, panel drivers and FREEINK_BOARD_* facts; BoardConfig.h derives the
// build's FREEINK_CAP_* / FREEINK_TOUCH_* defaults from them.
#ifndef FREEINK_DEVICE_PICCO
#define FREEINK_DEVICE_PICCO 0
#endif
#if FREEINK_DEVICE_PICCO
#define FREEINK_MCU_S3 1
#define FREEINK_DRIVER_SSD1677 1
#define FREEINK_BOARD_TOUCH 1
#define FREEINK_BOARD_TOUCH_TMA525C 1
#define FREEINK_BOARD_FRONTLIGHT 1
#define FREEINK_BOARD_WARMLIGHT 1
#define FREEINK_BOARD_BATTERY_I2C_GAUGE 1
#define FREEINK_BOARD_RTC 1
#define FREEINK_BOARD_IMU 1
#define FREEINK_BOARD_SD_SDMMC 1
#define FREEINK_BOARD_FB_PSRAM 1
// Set a held pin's level before releasing its hold, so the keep-alive latch never dips.
#define FREEINK_BOARD_SET_LEVEL_BEFORE_HOLD_RELEASE 1
#endif

namespace BoardConfig {

// --- Onyx Picco / BOOX Tiles — ESP32-S3 (16MB flash, 8MB octal PSRAM), SSD1677/2677 ---
// Ultra-compact 3.97" 800x480 mono e-reader. Everything below was recovered from
// the retail firmware (build 2621) by reverse-engineering, NOT from vendor sources
// or a datasheet.
//
// Confirmed (high confidence): the display bus, 4-bit SDMMC card, the shared I2C
// bus, and the power/wake button.
//
// Pending hardware validation / deeper RE (shipped conservatively here):
//   * Buttons — up=21 / down=9 confirmed on hardware; GPIO5's role is not.
//   * Frontlight — it's a 2-channel warm/cool I2C LED driver @0x38 (not PWM, not
//     the LM3630A the I2cFrontlight backend supports) → NO_FRONTLIGHT until a
//     driver is added.
//   * Battery — ADC on GPIO1 (x2 divider) plus an SGM41562 charger @0x03 on the
//     shared I2C bus for charge state / USB power-good / ship mode (build 2912).
//   * Slide switch — GPIO6, INPUT_PULLUP, "on" = LOW (switch down), 5 ms debounce
//     in stock (build 2912).
//   * Orientation — panel is 800x480 native, device is mounted portrait; the
//     rotation is applied app-side, so the mount transform ships NO_FLIP.
constexpr BoardProfile PICCO = {
    Board::Picco,
    "picco",
    InputStyle::DigitalButtons,
    DisplayController::SSD1677,  // SSD1677/SSD2677 auto-detected by the driver over the bus
    800,
    480,
    // SCLK48 MOSI/SDA47 CS18 DC17 RST16 BUSY15; no MISO, no panel power-enable GPIO.
    // From the stock panel constructor (build 2912: CS=0x12, DC=0x11, RST=0x10,
    // BUSY=0x0F, SCLK=0x30, SDA=0x2F). Retail firmware bit-bangs these; the SDK
    // drives HW-SPI on the same pins via the GPIO matrix.
    {48, 47, 18, 17, 16, 15, PIN_UNASSIGNED},
    20000000,  // displaySpiHz: the stock firmware's SPI2 device clock (0x1312D00)
    // SD is 4-bit SDMMC (sdmmc field below); these SPI pins are unused. powerEnable =
    // GPIO0, an ACTIVE-LOW peripheral rail: stock's power-manager begin (FUN_420094f4)
    // drives it LOW at boot, and its deep-sleep path drives it HIGH (FUN_4200953c).
    // holdPowerRails() turns it on first thing (stock order: before RTC/IMU); the
    // SDMMC mount keeps it on without the X4 Pro-style power cycle, as stock does.
    {PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, 0, false, 0, false, false},
    // Buttons: power/wake = GPIO2 (active-low, RTC ext0 wake source). Up = GPIO21 and
    // Down = GPIO9 (hardware-confirmed). GPIO5 is the remaining input from the stock
    // button constructor (2, 5, 21, 9); carried as confirm, physical role unconfirmed.
    // Slide switch on GPIO6.
    {PIN_UNASSIGNED, 5, PIN_UNASSIGNED, PIN_UNASSIGNED, 21, 9, 2, false, PIN_UNASSIGNED, 6},
    1,               // batteryAdc: GPIO1 (ADC1, 12 dB attenuation in stock)
    PIN_UNASSIGNED,  // batteryChargeStatus: no STAT pin; charge state comes from the SGM41562
    2.0f,
    PIN_UNASSIGNED,  // usbDetect
    // Capacitive touch (Parade TMA525C @ I2C 0x24 on the shared bus SDA7/SCL8, RST=10,
    // INT=11 active-low). Native digitizer is 480x800 portrait on the 800x480
    // landscape panel, so swapXY maps it to panel axes (like the Sticky).
    {TouchController::Tma525c, 7, 8, 11, 10, 0x24, 0, 799, 0, 479, false, 0, true, false, PIN_UNASSIGNED, true,
     false, true},  // swapXY; flipX=false; flipY=true (portrait horizontal was reversed on hardware)
    NO_FRONTLIGHT,   // no LEDC pins; the frontlight is the I2C driver in i2cFrontlight below
    NO_AUDIO,
    NO_LEDS,
    NO_FLIP,  // portrait rotation is app-side; mount transform pending validation
    // SDMMC 4-bit: CLK41 CMD42 D0=40 D1=39 D2=44 D3=43 (card-detect CD=38 is board-support).
    {41, 42, 40, 39, 44, 43, 4},
    // ADC battery (no fuel gauge) + SGM41562 charger @0x03 on the shared I2C bus.
    {7, 8, 400000, 0, 0x03, 0, GaugeType::Bq27220, 0, ChargerType::Sgm41562},
    NO_MIC,
    // Shared I2C bus SDA7/SCL8 @400k (same bus as touch 0x24 + frontlight 0x38):
    // BM8563/PCF8563-class RTC @0x51 and a QMI8658 6-axis IMU @0x6A. RE-confirmed in
    // build 2912 (RTC: 7-byte read from reg 0x02, VL-strip, BCD; IMU: probe 0x6A/0x6B/
    // 0x6D, WHO_AM_I reg0==0x05, CTRL init). {sda,scl,hz,rtcAddr,tempHum,imuAddr,bus,rtcType,imuType}
    {7, 8, 400000, 0x51, 0, 0x6A, 0, RtcType::Pcf8563, ImuType::Qmi8658},
    1.2f,   // uiScale: small 3.97" touch device — bump chrome toward finger size
    // power.latch0 = GPIO4: stock drives it HIGH at boot and gpio_hold_en()s it through
    // deep sleep (FUN_420094f4).
    {4},
    0,      // displayControllerVariant: not probed
    {},     // viewableInsets: none measured
    false,  // batteryChargeStatusActiveHigh
    // Frontlight: dual-channel warm/cool I2C LED driver @0x38 on the SHARED I2C bus
    // (SDA7/SCL8, same as touch), no separate enable GPIO. FrontlightManager's
    // PiccoDualLed backend drives it from the recovered 10x10x4 LUT.
    {I2cFrontlightController::PiccoDualLed, 7, 8, 400000, 0x38, PIN_UNASSIGNED}};

// The GPIO0 enable carried as sd.powerEnable also feeds peripherals the sensor bus
// needs. Stock turns it on in its power-manager begin, before the RTC/IMU init
// (FUN_42011a00 -> FUN_420094f4); waiting for the SD mount left the RTC unpowered
// (NACK) at probe time.
template <>
inline void boardPowerRailsHeld<Board::Picco>() {
  releaseSdRail();
}

static_assert(PICCO.displayWidth / 8 * PICCO.displayHeight == 48000,
              "Picco framebuffer must be 48,000 bytes (800/8 x 480)");

}  // namespace BoardConfig
