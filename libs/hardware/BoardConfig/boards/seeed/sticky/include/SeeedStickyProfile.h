#pragma once

// FreeInk SDK — Seeed Sticky board profile (ESP32-S3).
// Included through boards/BoardList.h; firmware includes BoardConfig.h.
// See boards/README.md for the layout.

#include "../../../../include/BoardConfigTypes.h"

// --- Build composition --------------------------------------------------------
// Selected with -DFREEINK_DEVICE_STICKY=1. When selected, this board states its MCU
// family, panel drivers and FREEINK_BOARD_* facts; BoardConfig.h derives the
// build's FREEINK_CAP_* / FREEINK_TOUCH_* defaults from them.
#ifndef FREEINK_DEVICE_STICKY
#define FREEINK_DEVICE_STICKY 0
#endif
#if FREEINK_DEVICE_STICKY
#define FREEINK_MCU_S3 1
// The USB-C port is a WCH USB-UART bridge on UART0, not native USB CDC.
#define FREEINK_BOARD_SERIAL_UART0 1
#define FREEINK_DRIVER_SSD1677 1
#define FREEINK_BOARD_TOUCH 1
#define FREEINK_BOARD_TOUCH_GT911 1
#define FREEINK_BOARD_BATTERY_I2C_GAUGE 1
#define FREEINK_BOARD_MIC 1
#define FREEINK_BOARD_RTC 1
#define FREEINK_BOARD_TEMP_HUMIDITY 1
#define FREEINK_BOARD_IMU 1
#define FREEINK_BOARD_BUZZER 1
// Log transport hint; when several selected boards set one, the first in
// boards/BoardList.h wins.
#ifndef FREEINK_BOARD_LOG_TRANSPORT
#define FREEINK_BOARD_LOG_TRANSPORT FREEINK_LOG_TRANSPORT_ROM_PRINTF
#endif
#endif

namespace BoardConfig {

// --- Sticky (Seeed Sticky) — ESP32-S3R8, SSD1677 + GT911 touch ---------------
// 3.97" 800x480 B/W e-paper on a 24-pin FPC, controller confirmed SSD1677 by the
// vendor peripheral demo (pin_config.h: "E-paper SSD1677 (SPI)") — same driver,
// controller, and resolution as X4/Silkscreen; its GDR/RESE/BS1 + dual VSH1/VSH2 +
// external VGH/VGL/VSL/VCOM charge pump is the SSD1677 reference circuit.
// Capacitive GT911 touch on its own I2C bus, MicroSD over SPI (shared display
// bus), BQ27220 fuel gauge, PDM mic + buzzer. Pins are triple-sourced (V01
// schematic 2026-06-05 + porting spec + vendor demo pin_config.h).
//
// Pending hardware validation:
//   * orientation — panel mount transform unknown; ships NO_FLIP (set ROTATE_180/
//     a mirror here once the reader's "up" is confirmed on a unit).
//   * MicroSD shares the display SPI bus; the vendor demo doesn't exercise SD, so
//     bus-sharing / CS arbitration with the panel needs a hardware check.
//   * PDM mic pins (19/20/38) are from the schematic/spec; no vendor demo uses the
//     mic, so they're unconfirmed in code.
namespace seeed_sticky {

// --- Pins ---------------------------------------------------------------------
// SPI bus, shared by the display and the SD card. The vendor demo's pin_config.h
// confirms SCLK/MOSI/MISO as the EPD bus pins. SD bus-sharing is inferred (the
// demo doesn't exercise SD): verify CS/transactions don't collide with the panel
// on hardware.
constexpr int8_t SPI_BUS0_SCLK = 13;
constexpr int8_t SPI_BUS0_MOSI = 14;  // SDI
constexpr int8_t SPI_BUS0_MISO = 12;
constexpr int8_t SPI_CS_EPD = 15;
constexpr int8_t SPI_CS_SD = 8;

constexpr int8_t GPIO_EPD_DC = 16;
constexpr int8_t GPIO_EPD_RST = 17;
constexpr int8_t GPIO_EPD_BUSY = 18;
constexpr int8_t GPIO_EPD_POWER = 47;  // EP_PWR_EN

constexpr int8_t GPIO_SD_POWER = 10;  // SD_PWR_EN

// OK/confirm is the power button (vendor demo: PIN_BTN_OK = PIN_POWER_BTN).
// back/left/right come from touch. Active-low (10K pull-ups to VDD_3V3, button to
// GND).
constexpr int8_t GPIO_BUTTON_OK = 4;
constexpr int8_t GPIO_BUTTON_UP = 5;
constexpr int8_t GPIO_BUTTON_DOWN = 6;

// CHARGE_STATE from the BQ25616. There is no battery ADC pin (the fuel gauge reads
// the battery) and no USB detect: PWR_IN_VOLT (GPIO9 ADC) is board-support, not a
// digital detect.
constexpr int8_t GPIO_CHARGE_STATUS = 40;

// I2C bus 0 (Wire): touch.
constexpr int8_t I2C_BUS0_SDA = 3;
constexpr int8_t I2C_BUS0_SCL = 2;

constexpr int8_t GPIO_TOUCH_INT = 21;
constexpr int8_t GPIO_TOUCH_RST = 41;
constexpr int8_t GPIO_TOUCH_POWER = 42;  // TOUCH_EN

// I2C bus 1 (Wire1, the BFG/MISC bus): fuel gauge, RTC, temperature/humidity, IMU.
// NOTE: GPIO0 is an ESP32-S3 strapping pin — the board init must not leave a pull
// state that corrupts boot mode.
constexpr int8_t I2C_BUS1_SDA = 1;
constexpr int8_t I2C_BUS1_SCL = 0;
constexpr uint32_t I2C_BUS1_HZ = 400000;

// No output codec, just an LEDC buzzer (Buzzer lib).
constexpr int8_t PWM_BUZZER = 48;

// PDM mic (MSM261DDB020); its power enable is active-high via a load switch.
constexpr int8_t PDM_BUS0_CLK = 19;
constexpr int8_t PDM_BUS0_DATA = 20;
constexpr int8_t GPIO_MIC_ENABLE = 38;  // PDM_EN

// PWR_HOLD and PWR_LOCK, driven HIGH first thing in boot (the vendor demo's first
// init step) — see holdPowerRails().
constexpr int8_t GPIO_POWER_HOLD = 45;
constexpr int8_t GPIO_POWER_LOCK = 46;

// EN_BAT_CHGn -> BQ25616 /CE, active-low (confirmed by Seeed's firmware team; native
// firmware drives it). Without it the pin's JTAG reset-default pull-up disables
// charging the whole time we're awake (~0.06 A USB input awake vs ~0.5 A once sleep
// isolates the pad).
constexpr int8_t GPIO_CHARGE_ENABLE = 39;

// --- I2C devices --------------------------------------------------------------
// I2C bus 0 (Wire): touch
constexpr uint8_t I2C_ADDR_TOUCH_GT911 = 0x5D;
constexpr uint8_t I2C_ADDR_TOUCH_GT911_ALT = 0x14;
// I2C bus 1 (Wire1): sensors
constexpr uint8_t I2C_ADDR_TEMP_HUMIDITY_SHT40 = 0x44;
constexpr uint8_t I2C_ADDR_RTC_PCF8563 = 0x51;
constexpr uint8_t I2C_ADDR_GAUGE_BQ27220 = 0x55;
constexpr uint8_t I2C_ADDR_IMU_LSM6DS3 = 0x6A;  // LSM6DS3TR-C

// --- Peripherals --------------------------------------------------------------
constexpr DisplayPins DISPLAY_PINS = {
    .sclk = SPI_BUS0_SCLK,
    .mosi = SPI_BUS0_MOSI,
    .cs = SPI_CS_EPD,
    .dc = GPIO_EPD_DC,
    .rst = GPIO_EPD_RST,
    .busy = GPIO_EPD_BUSY,
    .powerEnable = GPIO_EPD_POWER,
};

// 20 MHz: the SD clock Seeed's stock firmware uses.
constexpr SdPins SD_PINS = {
    .sclk = SPI_BUS0_SCLK,
    .miso = SPI_BUS0_MISO,
    .mosi = SPI_BUS0_MOSI,
    .cs = SPI_CS_SD,
    .powerEnable = GPIO_SD_POWER,
    .separateSpi = false,
    .spiHz = 20000000,
    .powerActiveHigh = true,
    .powerCycleOnMount = true,
};

constexpr InputPins BUTTONS = {
    .confirm = GPIO_BUTTON_OK,
    .up = GPIO_BUTTON_UP,
    .down = GPIO_BUTTON_DOWN,
    .power = GPIO_BUTTON_OK,
    .powerActiveHigh = false,
};

// GT911 reports pixel coords, so the raw range is the panel size; standard
// datasheet frame layout (RST wired -> reset/config dance runs).
// gt911CoordsAtByte0: this panel's GT911 reports coords at byte 0 (no track-id),
// like M5Paper — confirmed by raw point dumps during bring-up.
// Portrait digitizer on a landscape panel: swapXY + flip both maps the sensor
// frame onto the panel-native frame (confirmed by corner + menu bring-up taps).
// rawMax* are the panel axes (post-swap).
constexpr TouchConfig TOUCH = {
    .controller = TouchController::Gt911,
    .sda = I2C_BUS0_SDA,
    .scl = I2C_BUS0_SCL,
    .irq = GPIO_TOUCH_INT,
    .reset = GPIO_TOUCH_RST,
    .i2cAddress = I2C_ADDR_TOUCH_GT911,
    .rawMinX = 0,
    .rawMaxX = 799,
    .rawMinY = 0,
    .rawMaxY = 479,
    .synthesizeConfirm = false,
    .i2cAddressAlt = I2C_ADDR_TOUCH_GT911_ALT,
    .irqActiveLow = false,
    .gt911CoordsAtByte0 = true,
    .powerEnable = GPIO_TOUCH_POWER,
    .swapXY = true,
    .flipX = true,
    .flipY = true,
    .hasHomeKey = false,
    .powerEnableActiveHigh = true,
};

// output = None, so hasAudio() stays false; the buzzer field carries the tone pin.
// The PDM mic is separate (MIC).
constexpr AudioConfig AUDIO = {
    .output = AudioOutput::None,
    .buzzer = PWM_BUZZER,
};

// Wire1: the GT911 touch owns Wire on its own bus, so the gauge gets the second
// I2C controller to avoid a clash. No I2C charger (BQ25616 status is a GPIO).
constexpr BatteryGaugeConfig GAUGE = {
    .i2cSda = I2C_BUS1_SDA,
    .i2cScl = I2C_BUS1_SCL,
    .i2cHz = I2C_BUS1_HZ,
    .gaugeAddr = I2C_ADDR_GAUGE_BQ27220,
    .i2cBus = 1,
    .gaugeType = GaugeType::Bq27220,
};

constexpr MicConfig MIC = {
    .input = MicInput::Pdm,
    .clk = PDM_BUS0_CLK,
    .data = PDM_BUS0_DATA,
    .enable = GPIO_MIC_ENABLE,
    .enableActiveHigh = true,
};

// imuSwapXY: the IMU sits 90° rotated vs the X3-frame convention — field report:
// left/right tilt gestures landed on the up/down axis. Flip signs pending hardware
// validation of gesture direction.
constexpr SensorsConfig SENSORS = {
    .i2cSda = I2C_BUS1_SDA,
    .i2cScl = I2C_BUS1_SCL,
    .i2cHz = I2C_BUS1_HZ,
    .rtcAddr = I2C_ADDR_RTC_PCF8563,
    .tempHumidityAddr = I2C_ADDR_TEMP_HUMIDITY_SHT40,
    .imuAddr = I2C_ADDR_IMU_LSM6DS3,
    .i2cBus = 1,
    .rtcType = RtcType::Pcf8563,
    .imuType = ImuType::Lsm6ds3,
    .imuSwapXY = true,
    .imuFlipX = false,
    .imuFlipY = false,
};

constexpr PowerConfig POWER = {
    .latch0 = GPIO_POWER_HOLD,
    .latch1 = GPIO_POWER_LOCK,
    .chargeEnable = GPIO_CHARGE_ENABLE,
    .chargeEnableActiveHigh = false,
};

// Not measured: CrossPoint's historical default.
constexpr ViewableInsets INSETS = {.top = 9, .right = 3, .bottom = 3, .left = 3};

}  // namespace seeed_sticky

// --- Profile ------------------------------------------------------------------
// Not on this board: frontlight (the charge LED is board-support), LEDs (the
// charge-state LED is charger-driven, not an addressable strip), SDMMC (SD is SPI),
// a battery ADC pin, USB detect.
constexpr BoardProfile STICKY = {
    .board = Board::Sticky,
    .name = "sticky",
    .inputStyle = InputStyle::DigitalConfirmPowerHold,  // shared OK/PWR: click confirms, hold sleeps
    .displayController = DisplayController::SSD1677,
    .displayWidth = 800,
    .displayHeight = 480,
    .display = seeed_sticky::DISPLAY_PINS,
    // 0 = SSD1677 driver default (20 MHz). The vendor peripheral demo clocks it at a
    // conservative 10 MHz; if the SD-shared bus proves flaky on hardware, pin this
    // to 10000000.
    .displaySpiHz = 0,
    .sd = seeed_sticky::SD_PINS,
    .input = seeed_sticky::BUTTONS,
    .batteryChargeStatus = seeed_sticky::GPIO_CHARGE_STATUS,
    .touch = seeed_sticky::TOUCH,
    .audio = seeed_sticky::AUDIO,
    .orientation = NO_FLIP,  // mount orientation pending validation; see note above
    .batteryGauge = seeed_sticky::GAUGE,
    .mic = seeed_sticky::MIC,
    .sensors = seeed_sticky::SENSORS,
    .uiScale = 1.2f,  // touch device, 3.97" 800x480 — bump chrome to finger size
    .power = seeed_sticky::POWER,
    .viewableInsets = seeed_sticky::INSETS,
    .batteryChargeStatusActiveHigh = false,
    .wifiMaxTxPower = 68,  // 17 dBm, the cap Seeed's stock firmware applies
};

}  // namespace BoardConfig
