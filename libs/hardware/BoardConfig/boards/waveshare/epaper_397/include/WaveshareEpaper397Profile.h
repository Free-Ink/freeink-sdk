#pragma once

// FreeInk SDK — Waveshare ESP32-S3-ePaper-3.97 board profile (ESP32-S3).
// Included through boards/BoardList.h; firmware includes BoardConfig.h.
// See boards/README.md for the layout.

#include "../../../../include/BoardConfigTypes.h"

// --- Build composition --------------------------------------------------------
// Selected with -DFREEINK_DEVICE_WS397=1. When selected, this board states its MCU
// family, panel drivers and FREEINK_BOARD_* facts; BoardConfig.h derives the
// build's FREEINK_CAP_* / FREEINK_TOUCH_* defaults from them.
#ifndef FREEINK_DEVICE_WS397
#define FREEINK_DEVICE_WS397 0
#endif
#if FREEINK_DEVICE_WS397
#define FREEINK_MCU_S3 1
#define FREEINK_DRIVER_SSD1677 1
#define FREEINK_BOARD_BATTERY_I2C_GAUGE 1
#define FREEINK_BOARD_RTC 1
#define FREEINK_BOARD_IMU 1
#define FREEINK_BOARD_SD_SDMMC 1
#endif

namespace BoardConfig {

// --- Waveshare ESP32-S3-ePaper-3.97 — ESP32-S3-WROOM-1-N16R8, SSD1677 800x480 --
// Pins come from the vendor demo sources (waveshareteam/ESP32-S3-ePaper-3.97):
// Arduino/examples DEV_Config.h + 05_SD_Test, and ESP-IDF/08_.../components
// (epaper_port, sdcard_bsp, button_bsp, user_config.h).
//
// The panel is the same SSD1677 800x480 class as the X4 / Sticky, and the vendor
// bring-up is byte-identical to Sticky's (booster AE C7 C3 C0 80, scan 0x02, data
// entry 0x01, update sequences 0xF7 full / 0xFF partial), so the driver reuses
// ssd1677StickyConfig().
//
// The EPD rail is NOT a GPIO: it hangs off the AXP2101 PMIC's ALDO3, and the same
// PMIC is the battery gauge and the power button. Axp2101.h owns that bus; EpdBus
// and BatteryMonitor call into it.
//
// Buttons: three side keys (UP 4 / OK 5 / DOWN 6) plus BOOT (GPIO0), all
// active-low. BOOT doubles as Back and as the deep-sleep wake pin — hold it to
// sleep, press it to wake. The PMIC's own PWRKEY still does the hardware 1 s
// power-on / 4 s power-off; firmware never sees it.
//
// Hardware-confirmed on a unit, reading an EPUB end to end: panel bring-up through
// the PMIC rail, NO_FLIP orientation, PCF85063 RTC, 4-bit SDMMC, buttons, and BOOT
// waking the board out of deep sleep. The 20 MHz SPI clock stays: page-turn time is
// panel waveform (407 ms) + gray display (226 ms) against 24 ms of SPI, so the
// a 40 MHz clock would buy ~10 ms of 910. PENDING: the reused Sticky grayscale LUT.
constexpr BoardProfile WS_EPAPER_397 = {
    Board::WsEpaper397,
    "ws397",
    InputStyle::DigitalButtons,
    DisplayController::SSD1677,
    800,
    480,
    // SCK11 MOSI12 CS10 DC9 RST46 BUSY3; no power-enable GPIO (ALDO3, see above).
    {11, 12, 10, 9, 46, 3, PIN_UNASSIGNED},
    20000000,  // displaySpiHz: the vendor demo's 20 MHz (same as the SSD1677 default)
    // SD is 4-bit SDMMC (sdmmc field below); these SPI pins are unused.
    {PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, false, 0},
    // back=BOOT(0), confirm=OK(5), no left/right, up=4, down=6. BOOT is also the
    // power key (hold to sleep, press to wake) — it is the pin the vendor demo
    // arms as its deep-sleep wake source. All active-low.
    //
    // GPIO38 is NOT a button: it is the AXP2101's active-low interrupt output,
    // which sits LOW for as long as any PMIC interrupt is pending. Mapping it as
    // a key reads as one held down forever. The case-labelled PWR key has not
    // been located yet — see docs/waveshare-epaper-397-support.md.
    {0, 5, PIN_UNASSIGNED, PIN_UNASSIGNED, 4, 6, 0, false},
    PIN_UNASSIGNED,  // batteryAdc: none — the AXP2101 reports SoC over I2C
    PIN_UNASSIGNED,  // batteryChargeStatus: PMIC register, not a pin
    2.0f,
    PIN_UNASSIGNED,  // usbDetect: PMIC VBUS status, not a pin
    NO_TOUCH,
    NO_FRONTLIGHT,
    NO_AUDIO,  // ES8311 codec + NS4150B amp are wired but unused by the reader
    NO_LEDS,
    NO_FLIP,
    {16, 17, 15, 7, 8, 18, 4},  // SDMMC 4-bit: CLK16 CMD17 D0=15 D1=7 D2=8 D3=18
    // AXP2101 PMIC at 0x34 on the board's single I2C bus (SDA41/SCL42), read as a
    // fuel gauge (percent + VBAT + charge state).
    {41, 42, 400000, 0x34, 0, 0, GaugeType::Axp2101},
    {MicInput::None, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, true},
    // Same I2C bus: PCF85063 RTC (0x51) and QMI8658 IMU (0x6B, probed 0x6A too).
    // The SHTC3 (0x70) has no EnvironmentSensor backend yet, so it stays 0.
    {41, 42, 400000, 0x51, 0, 0x6B, 0, RtcType::Pcf85063, ImuType::Qmi8658}};

}  // namespace BoardConfig
