#pragma once

// FreeInk SDK — Metalio E-Ink4-Plus board profile (ESP32-S31).
// Included through boards/BoardList.h; firmware includes BoardConfig.h.
// See boards/README.md for the layout.

#include "../../../../include/BoardConfigTypes.h"

// --- Build composition --------------------------------------------------------
// Selected with -DFREEINK_DEVICE_METALIO_EINK4_PLUS=1. When selected, this board states its MCU
// family, panel drivers and FREEINK_BOARD_* facts; BoardConfig.h derives the
// build's FREEINK_CAP_* / FREEINK_TOUCH_* defaults from them.
#ifndef FREEINK_DEVICE_METALIO_EINK4_PLUS
#define FREEINK_DEVICE_METALIO_EINK4_PLUS 0
#endif
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
#define FREEINK_MCU_S31 1
#define FREEINK_DRIVER_EPDIY 1
#define FREEINK_BOARD_TOUCH 1
// The profile names its FT6336U, but InputManager runs it on the CST816S poll
// path (same 0x02 point frame, plus its bezel keys and second contact), so the
// Plus also enables the CST816S driver.
#define FREEINK_BOARD_TOUCH_FT6336U 1
#define FREEINK_BOARD_TOUCH_CST816S 1
#define FREEINK_BOARD_FRONTLIGHT 1
#define FREEINK_BOARD_WARMLIGHT 1
#define FREEINK_BOARD_BATTERY_I2C_GAUGE 1
#define FREEINK_BOARD_RTC 1
#define FREEINK_BOARD_IMU 1
#define FREEINK_BOARD_HAPTIC 1
#define FREEINK_BOARD_SD_SDMMC 1
#define FREEINK_BOARD_I2C_BUS_LOCK 1
#include "../../../../include/MetalioEInk4PlusBoard.h"
#endif

namespace BoardConfig {

// --- Metalio E-Ink4-Plus — ESP32-S31 (16MB flash, octal PSRAM), raw parallel EPD ---
// Pins follow the vendor's config.h for board rev 1.3/1.4 (CloudZao/Metalio-E-INK4-Plus).
// The 1216x684 E0470A14-AF panel is driven by the EPDiy core; its bus pins, the
// TPS65185 PMIC and the TCA9555 rails live in libs/hardware/MetalioPlusBoard.
// Input: BOOT (GPIO61) = confirm; volume +/- and the power key sit on the TCA9555
// (P1.0/P1.1/P1.7) and are read in InputManager. FT6336U touch at 0x38 (INT=GPIO5,
// reset on TCA P1.2) also reports the HOME/PREV/NEXT bezel keys below the glass.
// Audio (BH1098G module) is not wired yet.
// Panel x=0 is at the top of the device held upright and y=0 at its right edge,
// which is the renderer's Portrait mapping, so the mount needs no flip.
constexpr BoardProfile METALIO_EINK4_PLUS = {
    Board::MetalioEInk4Plus,
    "metalio_eink4_plus",
    InputStyle::DigitalButtons,
    DisplayController::Epdiy,
    1216,
    684,
    {PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED,
     PIN_UNASSIGNED},  // no SPI display pins: the parallel bus belongs to the EPDiy board glue
    0,                 // displaySpiHz n/a (external bus)
    {PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, false, 0},
    // BOOT (GPIO61, active-low) = confirm. The other keys sit on the TCA9555.
    {PIN_UNASSIGNED, 61, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, false},
    PIN_UNASSIGNED,  // batteryAdc: none, the BQ27220 gauge below
    PIN_UNASSIGNED,
    2.0f,
    PIN_UNASSIGNED,
    // Portrait digitizer (684x1216 raw) -> native landscape: x=rawY, y=683-rawX.
    // Reset is on the expander, released by metalioplus::ensureBooted().
    {TouchController::Ft6336u, 0, 1, 5, PIN_UNASSIGNED, 0x38, 0, 1215, 0, 683, false, 0, true, false,
     PIN_UNASSIGNED, true, false, true, true},
    // Match vendor PWM timing and resolution.
    {6, 20000, 10, true, 7},
    NO_AUDIO,
    NO_LEDS,
    NO_FLIP,
    // SDMMC 4-bit on the S31's dedicated SDIO pads: CLK24 CMD25 D0=20 D1=21 D2=22 D3=23.
    {24, 25, 20, 21, 22, 23, 4},
    // BQ27220 gauge (0x55) on the shared bus SDA0/SCL1. The CX25601N charger (0x6B)
    // is read for charge and USB-input status only; its setup is left as the hardware has it.
    {0, 1, 400000, 0x55, 0x6B, 0, GaugeType::Bq27220, 0, ChargerType::Cx25601n},
    NO_MIC,
    // PCF8563 RTC (0x51) and SC7A20H accelerometer (0x19) on the shared bus.
    {0, 1, 400000, 0x51, 0, 0x19, 0, RtcType::Pcf8563, ImuType::Sc7a20h},
    1.5f,  // uiScale: slightly smaller controls on the 4.7" 1216x684 panel
    {},    // power: no latch GPIO; the power switch is pulsed through the TCA9555
    0,     // displayControllerVariant: not probed
    // viewableInsets (portrait): the case covers the glass's bottom edge more than
    // the vendor's 2 px UI margin clipped the button hints; 12 px is a first estimate.
    {2, 2, 12, 2},
    false,              // batteryChargeStatusActiveHigh: n/a
    NO_I2C_FRONTLIGHT,  // the frontlight is LEDC, above
    // Vibration motor: TCA9555 P0.3, active high, on/off only.
    {PIN_UNASSIGNED, true, true, 0},
    0,    // headerOffsetY
    0,    // cornerRadius
    0,    // tabBarOffsetY
    100,  // tabBarHeightPct
    100,  // tabBarWidthPct
    // At the radio's default ~20 dBm the AP dropped the board for missing ACKs
    // (802.11 reason 34) seconds after joining, though it heard the AP at -40 dBm.
    60};  // wifiMaxTxPower: 15 dBm

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
// Bring up the TCA9555 expander: screen and radio rails on, touch out of reset.
template <>
inline void boardPowerUp<Board::MetalioEInk4Plus>() {
  freeink::metalioplus::ensureBooted();
}
#endif

}  // namespace BoardConfig
