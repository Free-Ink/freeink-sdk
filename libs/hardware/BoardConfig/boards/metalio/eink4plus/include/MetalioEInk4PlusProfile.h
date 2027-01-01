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
// The profile names its FT6336U, but InputManager runs it on the CST816S poll
// path (same 0x02 point frame, plus its bezel keys and second contact), so the
// Plus also enables the CST816S driver.
#define FREEINK_BOARD_TOUCH_FT6336U 1
#define FREEINK_BOARD_TOUCH_CST816S 1
#define FREEINK_BOARD_FRONTLIGHT 1
#define FREEINK_BOARD_WARMLIGHT 1
#define FREEINK_BOARD_BATTERY_I2C_GAUGE 1
#define FREEINK_BOARD_AUDIO 1
#define FREEINK_BOARD_METALIO_AUDIO_MODULE 1
#define FREEINK_BOARD_MIC 1
#define FREEINK_BOARD_RTC 1
#define FREEINK_BOARD_IMU_SC7A20H 1
#define FREEINK_BOARD_HAPTIC 1
#define FREEINK_BOARD_SD_SDMMC 1
#define FREEINK_BOARD_I2C_BUS_LOCK 1
// Driver code (Wire, std::mutex): not held to BoardList.h's profile check.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#include "MetalioEInk4PlusBoard.h"
#pragma GCC diagnostic pop
#endif

namespace BoardConfig {

// --- Metalio E-Ink4-Plus — ESP32-S31 (16MB flash, octal PSRAM), raw parallel EPD ---
// Pins follow the vendor's config.h for board rev 1.3/1.4 (CloudZao/Metalio-E-INK4-Plus);
// see docs/metalio-eink4-plus-support.md. The 1216x684 E0470A14-AF panel is driven by
// the EPDiy core: its parallel bus, the TPS65185 PMIC and the TCA9555 rails belong to
// the MetalioPlusBoard library in this directory, not this profile.
//
// Several lines sit on the TCA9555 expander, not on ESP GPIOs, so they are not in the
// profile (indices in MetalioEInk4PlusBoard.h): volume +/- and the power key (read in
// InputManager), touch reset (released by metalioplus::ensureBooted()), the vibration
// motor, the amplifier enable (setAmplifier()), the screen and radio rails and the
// power-switch pulse.
//
// Panel x=0 is at the top of the device held upright and y=0 at its right edge,
// which is the renderer's Portrait mapping, so the mount needs no flip.
namespace metalio_eink4_plus {

// --- Pins ---------------------------------------------------------------------
// SD slot, 4-bit SDMMC on the S31's dedicated SDIO pads.
constexpr int8_t SDMMC_BUS0_CLK = 24;
constexpr int8_t SDMMC_BUS0_CMD = 25;
constexpr int8_t SDMMC_BUS0_D0 = 20;
constexpr int8_t SDMMC_BUS0_D1 = 21;
constexpr int8_t SDMMC_BUS0_D2 = 22;
constexpr int8_t SDMMC_BUS0_D3 = 23;

// BOOT, active-low, is confirm.
constexpr int8_t GPIO_BUTTON_BOOT = 61;

// I2C bus shared by the expander, touch, TPS65185, gauge, charger, RTC and IMU.
constexpr int8_t I2C_BUS0_SDA = 0;
constexpr int8_t I2C_BUS0_SCL = 1;
constexpr uint32_t I2C_BUS0_HZ = 400000;

constexpr int8_t GPIO_TOUCH_INT = 5;

// Two LEDC channels at the vendor's PWM timing and resolution.
constexpr int8_t PWM_FRONTLIGHT_COOL = 6;
constexpr int8_t PWM_FRONTLIGHT_WARM = 7;

// I2S to the BH1098G audio module. The mic shares BCLK as its clock and reads DIN.
constexpr int8_t I2S_BUS0_BCLK = 42;
constexpr int8_t I2S_BUS0_LRCLK = 43;  // WS
constexpr int8_t I2S_BUS0_DOUT = 44;
constexpr int8_t I2S_BUS0_DIN = 45;

// AT commands to the audio module. UART2 on this board is the 4G modem.
constexpr uint8_t UART_AUDIO_NUM = 1;
constexpr int8_t UART_AUDIO_TX = 39;
constexpr int8_t UART_AUDIO_RX = 38;

// --- I2C devices (I2C bus 0, Wire) -------------------------------------------
constexpr uint8_t I2C_ADDR_IMU_SC7A20H = 0x19;
constexpr uint8_t I2C_ADDR_TOUCH_FT6336U = 0x38;
constexpr uint8_t I2C_ADDR_RTC_PCF8563 = 0x51;
constexpr uint8_t I2C_ADDR_GAUGE_BQ27220 = 0x55;
constexpr uint8_t I2C_ADDR_CHARGER_CX25601N = 0x6B;
// Also on the bus: the TCA9555 expander at 0x20 (MetalioEInk4PlusBoard.h) and the
// TPS65185 panel PMIC at 0x68 (MetalioPlusEpdBoard.h).

// --- Peripherals --------------------------------------------------------------
// No SPI display pins: the parallel bus belongs to the EPDiy board glue.
constexpr DisplayPins DISPLAY_PINS = {
    .sclk = PIN_UNASSIGNED,
    .mosi = PIN_UNASSIGNED,
    .cs = PIN_UNASSIGNED,
    .dc = PIN_UNASSIGNED,
    .rst = PIN_UNASSIGNED,
    .busy = PIN_UNASSIGNED,
};

// The card is SDMMC (SDMMC below); SdPins carries nothing.
constexpr SdPins SD_PINS = {
    .sclk = PIN_UNASSIGNED,
    .miso = PIN_UNASSIGNED,
    .mosi = PIN_UNASSIGNED,
    .cs = PIN_UNASSIGNED,
    .separateSpi = false,
};

constexpr SdmmcPins SDMMC = {
    .clk = SDMMC_BUS0_CLK,
    .cmd = SDMMC_BUS0_CMD,
    .d0 = SDMMC_BUS0_D0,
    .d1 = SDMMC_BUS0_D1,
    .d2 = SDMMC_BUS0_D2,
    .d3 = SDMMC_BUS0_D3,
    .busWidth = 4,
};

// The power key is on the expander, so there is no power GPIO.
constexpr InputPins BUTTONS = {
    .confirm = GPIO_BUTTON_BOOT,
    .power = PIN_UNASSIGNED,
    .powerActiveHigh = false,
};

// Portrait digitizer (684x1216 raw) -> native landscape: x = rawY, y = 683 - rawX.
// Reset is on the expander. The HOME/PREV/NEXT bezel keys below the glass report
// through the touch controller.
constexpr TouchConfig TOUCH = {
    .controller = TouchController::Ft6336u,
    .sda = I2C_BUS0_SDA,
    .scl = I2C_BUS0_SCL,
    .irq = GPIO_TOUCH_INT,
    .reset = PIN_UNASSIGNED,
    .i2cAddress = I2C_ADDR_TOUCH_FT6336U,
    .rawMinX = 0,
    .rawMaxX = 1215,
    .rawMinY = 0,
    .rawMaxY = 683,
    .synthesizeConfirm = false,
    .irqActiveLow = true,
    .swapXY = true,
    .flipX = false,
    .flipY = true,
    .hasHomeKey = true,
};

constexpr FrontlightConfig FRONTLIGHT = {
    .gpio = PWM_FRONTLIGHT_COOL,
    .pwmFrequency = 20000,
    .pwmResolutionBits = 10,
    .activeHigh = true,
    .gpioWarm = PWM_FRONTLIGHT_WARM,
};

// The BH1098G masters the I2S clock at 16 kHz. The NS4150 amplifier enable is
// expander P0.4, which setAmplifier() owns, so ampEnable stays unassigned.
constexpr AudioConfig AUDIO = {
    .output = AudioOutput::MetalioModule,
    .bclk = I2S_BUS0_BCLK,
    .lrclk = I2S_BUS0_LRCLK,
    .dout = I2S_BUS0_DOUT,
    .uartNum = UART_AUDIO_NUM,
    .uartTx = UART_AUDIO_TX,
    .uartRx = UART_AUDIO_RX,
    .fixedRate = 16000,
};

constexpr MicConfig MIC = {
    .input = MicInput::MetalioModule,
    .clk = I2S_BUS0_BCLK,
    .data = I2S_BUS0_DIN,
};

// The CX25601N charger is read for charge and USB-input status only; its setup is
// left as the hardware has it.
constexpr BatteryGaugeConfig GAUGE = {
    .i2cSda = I2C_BUS0_SDA,
    .i2cScl = I2C_BUS0_SCL,
    .i2cHz = I2C_BUS0_HZ,
    .gaugeAddr = I2C_ADDR_GAUGE_BQ27220,
    .chargerAddr = I2C_ADDR_CHARGER_CX25601N,
    .i2cBus = 0,
    .gaugeType = GaugeType::Bq27220,
    .chargerType = ChargerType::Cx25601n,
};

constexpr SensorsConfig SENSORS = {
    .i2cSda = I2C_BUS0_SDA,
    .i2cScl = I2C_BUS0_SCL,
    .i2cHz = I2C_BUS0_HZ,
    .rtcAddr = I2C_ADDR_RTC_PCF8563,
    .imuAddr = I2C_ADDR_IMU_SC7A20H,
    .i2cBus = 0,
    .rtcType = RtcType::Pcf8563,
    .imuType = ImuType::Sc7a20h,
};

// Portrait insets: the case covers the glass's bottom edge more than the vendor's
// 2 px UI margin clipped the button hints; 12 px is a first estimate.
constexpr ViewableInsets INSETS = {.top = 2, .right = 2, .bottom = 12, .left = 2};

// Vibration motor on expander P0.3, active high, on/off only.
constexpr HapticConfig HAPTIC = {
    .gpio = PIN_UNASSIGNED,
    .activeHigh = true,
    .viaExpander = true,
    .pwmFrequency = 0,
};

}  // namespace metalio_eink4_plus

// --- Profile ------------------------------------------------------------------
// Not on this board: LEDs, a battery ADC pin (the gauge reads the battery), a
// charge-status pin or USB detect (the charger reports both over I2C), power latch
// GPIOs (the power switch is pulsed through the expander).
constexpr BoardProfile METALIO_EINK4_PLUS = {
    .board = Board::MetalioEInk4Plus,
    .name = "metalio_eink4_plus",
    .inputStyle = InputStyle::DigitalButtons,
    .displayController = DisplayController::Epdiy,
    .displayWidth = 1216,
    .displayHeight = 684,
    .display = metalio_eink4_plus::DISPLAY_PINS,
    .displaySpiHz = 0,  // n/a: external bus
    .sd = metalio_eink4_plus::SD_PINS,
    .input = metalio_eink4_plus::BUTTONS,
    .touch = metalio_eink4_plus::TOUCH,
    .frontlight = metalio_eink4_plus::FRONTLIGHT,
    .audio = metalio_eink4_plus::AUDIO,
    .orientation = NO_FLIP,
    .sdmmc = metalio_eink4_plus::SDMMC,
    .batteryGauge = metalio_eink4_plus::GAUGE,
    .mic = metalio_eink4_plus::MIC,
    .sensors = metalio_eink4_plus::SENSORS,
    .uiScale = 1.5f,  // slightly smaller controls on the 4.7" 1216x684 panel
    .viewableInsets = metalio_eink4_plus::INSETS,
    .haptic = metalio_eink4_plus::HAPTIC,
    // At the radio's default ~20 dBm the AP dropped the board for missing ACKs
    // (802.11 reason 34) seconds after joining, though it heard the AP at -40 dBm.
    .wifiMaxTxPower = 60,  // 15 dBm
};

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
// Bring up the TCA9555 expander: screen and radio rails on, touch out of reset.
template <>
inline void boardPowerUp<Board::MetalioEInk4Plus>() {
  freeink::metalioplus::ensureBooted();
}
#endif

}  // namespace BoardConfig
