#pragma once

// FreeInk SDK — board profile types.
//
// The vocabulary every board profile is written in: the enums, the pin/config
// structs, BoardProfile itself, and the shared "none" defaults (NO_TOUCH,
// NO_AUDIO, NO_FLIP, ...). It holds no device data and no build-composition
// logic, so a board header under boards/ can include it on its own.
// Firmware keeps including BoardConfig.h, which includes this.

#include <stdint.h>

namespace BoardConfig {

// Physical device family. X3 and X4 are sibling devices on the same ESP32-C3
// board (identical pinout, different panel/size): both profiles compile into the
// C3 binary and one is chosen at runtime (setDisplayX3() -> selectDevice).
enum class Board : uint8_t {
  XteinkX4,
  XteinkX3,
  XteinkX3Uc8279,  // newer X3 production run: same board/glass, UC8279d controller
  XteinkX4Pro,     // ESP32-S3 sibling of the C3 X4: SSD1677 + GT911 touch + warm/cold frontlight
  XteinkX4Classic,  // ESP32-S3 "X4 Classic" (X4C): same panel/glass as the X4 Pro but NO touch and
                    // NO frontlight — those pins become four extra discrete front keys
  M5StackPaperColor,
  MurphyM3,
  MurphyM4,
  Silkscreen,  // open-hardware ESP32-S3 reader mainboard, formerly "de-link"
  LilyGoT5S3,
  M5PaperV11,
  Sticky,
  PaperMono,
  M5PaperS3,  // ESP32-S3 sibling of M5Paper v1.1: same ED047TC1 glass, no IT8951 — raw parallel via LovyanGFX
  EegoA4,     // EEGO Reader A4: ESP32-S3, UC8279C 768x552 SPI panel, GSLX680 touch, PCF8563 RTC
  OnePage,    // OnePage: ESP32-C61, SSD1677 800x480 SPI panel, 4-key ADC ladder + 3 side keys
  WsEpaper397,  // Waveshare ESP32-S3-ePaper-3.97: SSD1677 800x480, 3 keys + BOOT, AXP2101 PMIC
  MetalioEInk4,  // ESP32-S3, GDEM0397T81, CST816S, TCA9555
  Picco,        // Onyx Picco / BOOX Tiles: ESP32-S3 (16MB flash, 8MB octal PSRAM), SSD1677/2677 800x480 portrait,
                // capacitive touch, 2-ch I2C frontlight, 4-bit SDMMC, ADC battery. RE'd from retail
                // firmware.
  MetalioEInk4Plus,  // ESP32-S31, E0470A14-AF 1216x684 raw parallel (EPDiy), FT6336U, TCA9555
  SeeedE1001,   // Seeed reTerminal E1001: ESP32-S3, UC8179 7.5" 800x480 SPI panel, 3 keys, microSD over SPI
  DeLink [[deprecated("renamed to Board::Silkscreen")]] = Silkscreen,
};

// How the board reports button presses.
enum class InputStyle : uint8_t {
  XteinkAdcLadder,          // resistor ladder on two ADC pins (X3/X4)
  DigitalButtons,           // plain active-low GPIO buttons
  DigitalConfirmBackHold,   // confirm held > N ms synthesizes BACK (M5 PaperColor)
  DigitalConfirmPowerHold,  // confirm click, power hold on a shared GPIO
  DigitalFiveKey,           // 3 physical GPIO keys + synthesized events (Murphy M3)
  DigitalTwoButton,         // short up/down; holds synthesize back/confirm/power
  OnePageAdcLadder,         // OnePage: 4 front keys on GPIO4 ADC ladder + 3 side GPIO keys
};

// Panel controller silicon. Drivers are selected from this at begin().
// LgfxEpd = a raw-parallel EPD with no on-glass controller, driven via LovyanGFX
// (e.g. ED047TC1 on LilyGo T5 S3).
// UC8179 and UC8279 are the UltraChip siblings that newer batches ship in place
// of the original controller (UC8179/UC8279 for the X4 family's SSD1677, UC8279d
// for the X3's UC8253). Same UC81xx KW command family, separate drivers. Which
// one a unit carries is resolved at boot by the display-bus probe (0x70 VER /
// 0x71 FLG read, which SSD1677 lacks; VER byte2 LUT_VER tells UC8179 from
// UC8279). NVS hw_calib/screenType is read for diagnostics only. See
// XteinkDetect::applyXteinkDisplayController.
// Paper Mono uses SSD1677 silicon with a board-specific driver and host-authored
// waveforms, so its profile reports the actual controller here.
enum class DisplayController : uint8_t {
  SSD1677 = 0,
  UC8253 = 2,
  ED2208 = 3,
  LgfxEpd = 4,
  IT8951 = 5,
  UC8279 = 6,
  UC8179 = 7,
  UC8279C = 8,  // EEGO A4 768x552 sibling of the UC8279 family (Uc8279cA4Driver)
  Epdiy = 9     // raw-parallel EPD driven by the EPDiy core (Metalio E-Ink4-Plus)
};

// Optional capacitive touch controller.
// Tma525c: Parade TMA525C (PIP protocol), Onyx Picco at I2C 0x24.
enum class TouchController : uint8_t { None, Chsc6x, Gt911, Ft5x06, Ft6336u, Gslx680, Cst816s, Tma525c };

// Optional audio output path. Murphy M3 ships an ES8388-compatible stereo
// codec (I2S slave, control over the shared touch I2C bus) — the contract was
// recovered from the OEM firmware dump; see the consumer's audio notes.
// M5 PaperColor ships an ES8311 mono codec + AW8737A speaker amp — the
// contract comes from the official pin map and M5Unified's speaker bring-up.
enum class AudioOutput : uint8_t { None, I2sDac, I2sEs8388, I2sEs8311, PwmBuzzer, MetalioModule };

// Optional addressable RGB LED strip. PaperColor has two RGB LEDs on GPIO21
// behind the M5PM1 LDO3V3 RGB rail.
enum class LedColorOrder : uint8_t { RGB, GRB };

constexpr int8_t PIN_UNASSIGNED = -1;

struct DisplayPins {
  int8_t sclk;
  int8_t mosi;
  int8_t cs;
  int8_t dc;
  int8_t rst;
  int8_t busy;
  int8_t powerEnable = PIN_UNASSIGNED;
};

struct SdPins {
  int8_t sclk;
  int8_t miso;
  int8_t mosi;
  int8_t cs;
  int8_t powerEnable = PIN_UNASSIGNED;
  bool separateSpi;
  uint32_t spiHz = 0;  // 0 = use the SD manager default (40 MHz)
  // Polarity of powerEnable: true = active-high (drive HIGH to power the card, LOW
  // to cut it). false = active-LOW enable (e.g. X4 Pro's GPIO5, which gates the card
  // while held LOW); the sleep path then drives it HIGH to power the card down.
  // Only read when powerEnable is set; a profile that sets powerEnable sets this.
  bool powerActiveHigh = true;
  // SDMMC mount power-cycles powerEnable (off 80 ms, on 120 ms) before each
  // attempt, as the X4 Pro's stock mountSD does. false just holds it on — for
  // boards whose enable also feeds other already-running peripherals (Picco).
  // Only read for an SDMMC card with powerEnable set; such a profile sets this.
  bool powerCycleOnMount = true;
  // Hold `cs` HIGH through deep sleep, for boards whose card stays powered
  // (no powerEnable) so it idles deselected instead of on a floating CS
  // (LilyGo T5 S3). Opt-in, not inferred from `powerEnable < 0`: other
  // rail-less profiles have not been checked with CS latched, and on
  // Silkscreen the unused SPI `cs` is SDMMC D3.
  // PowerManager::powerDownRailsForSleep() latches the level;
  // SDCardManager::begin() and releaseSdRail() release it.
  bool holdCsInSleep = false;
};

// 4-bit SDMMC/SDIO wiring (e.g. Silkscreen). SdFat can't drive SDIO, so a board with
// busWidth != 0 gets the native esp-idf SDMMC block device instead of SPI/SdFat.
struct SdmmcPins {
  int8_t clk;
  int8_t cmd;
  int8_t d0;
  int8_t d1 = PIN_UNASSIGNED;
  int8_t d2 = PIN_UNASSIGNED;
  int8_t d3 = PIN_UNASSIGNED;
  uint8_t busWidth;  // 0 = not an SDMMC board (use SdPins/SPI), 1 or 4 = SDMMC
};

// The I2C fuel-gauge silicon a board carries. Each type has its own register map and
// init, so BatteryMonitor dispatches on it. Bq27220: TI command registers, no profile
// upload (LilyGo/X3). Cw2017: CellWise gauge that needs an 80-byte BATINFO battery
// profile loaded before it reports a valid SoC (Xteink X4 Pro). Cw2015: CellWise gauge
// with a 64-byte BATINFO profile; probed at runtime, and the board's ADC pin is used
// when it does not answer (EEGO A4).
// Axp2101: not a gauge chip but a PMIC whose fuel-gauge block reports SoC directly
// (Waveshare ESP32-S3-ePaper-3.97). Its registers live in Axp2101.h.
enum class GaugeType : uint8_t { Bq27220, Cw2017, Axp2101, Cw2015 };

// The I2C charger IC at batteryGauge.chargerAddr. All report CHRG_STAT in bits
// [4:3] of a status register (BQ25896 REG0B, SGM41562 and AW32001 REG08); SGM41562
// also reports input present in REG08 bit 1 and has a BATFET-off ship mode.
// Aw32001 is never set in a profile: BatteryMonitor switches an Sgm41562 profile to
// it at runtime when the AW32001 answers at 0x49 instead (some retail Picco units).
// The CX25601N (Metalio E-Ink4-Plus) keeps CHG_STAT in REG1E [4:3]; its VBUS_STAT
// reads 0 with USB in, so input presence comes from REG1F bit 7 (set while absent).
enum class ChargerType : uint8_t { Bq25896, Sgm41562, Aw32001, Cx25601n };

// I2C fuel-gauge / charger wiring (e.g. BQ27220 + BQ25896 on LilyGo T5 S3). When
// gaugeAddr != 0 (and FREEINK_BATTERY_I2C_GAUGE is set), BatteryMonitor reads the
// gauge over I2C instead of an ADC pin. chargerAddr is optional (0 = none) and
// only used for charge status.
struct BatteryGaugeConfig {
  int8_t i2cSda;
  int8_t i2cScl;
  uint32_t i2cHz;
  uint8_t gaugeAddr;    // BQ27220 = 0x55; CW2017 = 0x63; CW2015 = 0x62; 0 = no I2C gauge (use ADC)
  uint8_t chargerAddr = 0;  // BQ25896 = 0x6B; SGM41562 = 0x03; 0 = none
  // Arduino I2C controller index: 0 = Wire, 1 = Wire1. Set to 1 on
  // boards where the gauge sits on a different physical bus than another I2C
  // peripheral (e.g. Sticky's GT911 touch on Wire/SDA3-SCL2 vs gauge on
  // Wire1/SDA1-SCL0) so they don't fight over one controller. Only honored on
  // multi-bus SoCs (SOC_I2C_NUM > 1); single-bus parts (ESP32-C3) ignore it.
  uint8_t i2cBus;
  GaugeType gaugeType;  // register map / init to use
  // BQ27220 cell capacity for BatteryMonitor::loadDesignCapacity(); 0 = leave it alone.
  uint16_t designCapacityMah = 0;
  // Register map for chargerAddr. Only read when chargerAddr is set; a profile that
  // sets chargerAddr sets this.
  ChargerType chargerType = ChargerType::Bq25896;
};

struct InputPins {
  int8_t back = PIN_UNASSIGNED;
  int8_t confirm = PIN_UNASSIGNED;
  int8_t left = PIN_UNASSIGNED;
  int8_t right = PIN_UNASSIGNED;
  int8_t up = PIN_UNASSIGNED;
  int8_t down = PIN_UNASSIGNED;
  int8_t power;
  bool powerActiveHigh;  // true = pressed reads HIGH (INPUT_PULLDOWN); false = active-LOW (INPUT_PULLUP)
  int8_t adcLadderPin = PIN_UNASSIGNED;  // ADC pin for single resistor ladder (e.g. OnePage GPIO4)
  // Two-position slide switch, read with INPUT_PULLUP; "on" = the pin reads LOW.
  // Reported as a level (InputManager::isToggleSwitchOn), not as a button press.
  int8_t toggleSwitch = PIN_UNASSIGNED;
};

// Capacitive touch panel description (TouchController::None disables it).
struct TouchConfig {
  TouchController controller;
  int8_t sda;
  int8_t scl;
  int8_t irq;
  int8_t reset;
  uint8_t i2cAddress;
  uint16_t rawMinX, rawMaxX;  // raw controller range, mapped to display coords
  uint16_t rawMinY, rawMaxY;
  bool synthesizeConfirm;  // emit a CONFIRM button event on tap
  uint8_t i2cAddressAlt = 0;   // alternate I2C address to probe (GT911 0x14; 0 = none)
  // Asserted level of the irq pin (true = LOW). Reported by
  // InputManager::touchWakeIrqActiveLow() so a host can arm the right level as a
  // light-sleep wake source; the GT911 INT-wake path also refuses to configure a
  // profile that claims active-high, since it only programs a low-level hold.
  bool irqActiveLow;
  // GT911 point-frame layout: false = datasheet standard (track-id at 0x8150, so
  // coords start at byte 1); true = coords start at byte 0 (no track-id), as seen
  // on M5Paper's GT911 which boots without a reset/config dance. Ignored (CHSC6x).
  bool gt911CoordsAtByte0 = false;
  // Touch power-rail enable. PIN_UNASSIGNED on boards whose touch controller is always
  // powered; otherwise driven to its ON level before the reset/probe on boards that
  // gate it (e.g. Sticky's active-high TOUCH_EN, or the X4 Pro's active-low GPIO2).
  int8_t powerEnable = PIN_UNASSIGNED;
  // Touch-to-panel mounting correction, applied to the raw coords so the touch
  // frame aligns with the display's NATIVE (panel) frame before orientation
  // mapping. swapXY first (digitizer rotated 90° vs panel, e.g. Sticky's portrait
  // sensor on a landscape panel), then per-axis flip. rawMinX/MaxX/etc describe the
  // POST-swap (panel) axes. All false = aligned. The display orientation is handled
  // separately by GfxRenderer::tapToLogical, so taps follow rotation automatically.
  bool swapXY;
  bool flipX;
  bool flipY;
  // Capacitive home key below the panel, reported by the touch controller itself
  // (GT911 "have key" status bit 0x10, surfaced as InputManager::wasHomeKeyPressed()).
  // Lets firmware move "exit to home" off a swipe gesture on boards that have one.
  bool hasHomeKey = false;
  // Polarity of powerEnable. true = active-high (drive HIGH to power the controller).
  // false = active-LOW (drive LOW to power it, e.g. X4 Pro's GPIO2). The reset path
  // drives the ON level; the sleep path drives the OFF level. Only read when
  // powerEnable is set; a profile that sets powerEnable sets this.
  bool powerEnableActiveHigh = true;
  // Park the controller by holding `reset` LOW through deep sleep, for boards
  // with no switched touch rail (LilyGo T5 S3): a GT911 left scanning draws
  // several mA. Opt-in, not inferred from `powerEnable < 0`: MURPHY_M3's touch
  // pin 45 is an active-LOW power gate, so LOW there would power the chip.
  // PowerManager::powerDownRailsForSleep() latches the level; InputManager's
  // touch bring-up releases the hold before its reset pulse.
  bool holdResetInSleep = false;
};

// PWM frontlight description (gpio == PIN_UNASSIGNED disables it).
struct FrontlightConfig {
  int8_t gpio;  // primary channel: the sole LED on a single-channel board, or the "cool"
                // channel of a warm/cool pair.
  uint32_t pwmFrequency;
  uint8_t pwmResolutionBits;
  bool activeHigh;
  // Optional second PWM channel for a warm/cool color-temperature frontlight (e.g. the
  // Xteink X4 Pro: cool=gpio GPIO8, warm=gpioWarm GPIO9). PIN_UNASSIGNED on single-channel
  // boards (Silkscreen / LilyGo / Murphy), where setColorTemperature() stays a no-op. The warm
  // channel shares the primary's frequency / resolution / active level. FrontlightManager
  // treats `gpio` as cool and `gpioWarm` as warm; if a board's pair is physically reversed,
  // the color-temperature direction inverts (cosmetic, and user-flippable in firmware).
  int8_t gpioWarm = PIN_UNASSIGNED;
  // Paper Mono: the frontlight PWM is generated by the M5PM1 PMIC (its GPIO3
  // routed to alt-function PWM0 drives an AW9967 boost LED driver), not by an
  // ESP LEDC channel. `gpio` stays PIN_UNASSIGNED (ESP GPIO3 is a button
  // there!); FrontlightManager talks to the PMIC over I2C instead. The AW9967
  // is fed from the EPD rail, so the frontlight only lights while EPD power is
  // on. pwmFrequency still applies (PM1 PWM_FREQ register); resolution is the
  // PM1's fixed 12 bits.
  bool viaPm1Pwm = false;
  // Boost-driver floors, in permille of full duty. Zero on boards whose LED
  // hangs directly off the PWM pin, which leaves the dimming curve untouched.
  //
  // On a board that PWMs a boost converter's EN pin, an on-time shorter than the
  // boost's start-up window produces NO light rather than dim light, so a
  // perceptual dimming curve has to land its bottom on the boost's floor rather
  // than on one duty LSB.
  //   minStartPermille: lowest duty the boost reliably IGNITES from cold.
  //   minHoldPermille:  lowest duty it stays lit at once running (<= start;
  //                     FrontlightManager bridges the gap with a brief kick at
  //                     start level when turning on into the hold band).
  uint16_t minStartPermille = 0;
  uint16_t minHoldPermille = 0;
};

// I2C frontlight controller (LM3630A on the EEGO A4). The controller is driven
// over a board I2C bus with a separate enable GPIO; the enable is also the
// hardware probe: an unpopulated optional circuit (some retail A4 units ship
// without a frontlight) never ACKs, so FrontlightManager only reports present()
// after a successful probe.
// Lm3630a: TI single-die backlight (EEGO A4), one brightness bank split into
// warm/cool. PiccoDualLed: the Onyx Picco's dual-channel warm/cool I2C LED driver
// at 0x38 (reg0 enable, reg3 cool PWM, reg4 warm PWM, reg5/6 per-channel current),
// driven from a recovered 10x10x4 brightness/color-temp LUT — see FrontlightManager.
enum class I2cFrontlightController : uint8_t { None, Lm3630a, PiccoDualLed };
struct I2cFrontlightConfig {
  I2cFrontlightController controller;
  int8_t sda;
  int8_t scl;
  uint32_t i2cHz;
  uint8_t address;
  int8_t enable = PIN_UNASSIGNED;
};
constexpr I2cFrontlightConfig NO_I2C_FRONTLIGHT = {I2cFrontlightController::None, PIN_UNASSIGNED, PIN_UNASSIGNED, 0,
                                                   0, PIN_UNASSIGNED};

// Audio output description (AudioOutput::None disables it).
struct AudioConfig {
  AudioOutput output;
  int8_t bclk = PIN_UNASSIGNED;    // I2S bit clock (unused for PWM buzzer)
  int8_t lrclk = PIN_UNASSIGNED;   // I2S word select (unused for PWM buzzer)
  int8_t dout = PIN_UNASSIGNED;    // I2S data out, or the PWM pin for a buzzer
  int8_t mclk = PIN_UNASSIGNED;    // I2S master clock (PIN_UNASSIGNED if not wired)
  int8_t enable = PIN_UNASSIGNED;  // codec power / rail enable pin (PIN_UNASSIGNED if none)
  bool enableActiveHigh = true;
  int8_t ampEnable = PIN_UNASSIGNED;  // separate speaker-amp enable (e.g. AW8737A SPK_EN), held
                     // high only while playing; PIN_UNASSIGNED if none. Active-high.
  int8_t codecSda = PIN_UNASSIGNED;   // codec control I2C — may be a shared bus (e.g. touch)
  int8_t codecScl = PIN_UNASSIGNED;
  uint8_t codecAddr = 0;  // 7-bit codec address, 0 = no control codec
  int8_t buzzer = PIN_UNASSIGNED;      // separate LEDC tone pin (PIN_UNASSIGNED if none)

  // An output controlled over a UART rather than I2C (AudioOutput::MetalioModule).
  // uartNum differs per board: on the E-Ink4-Plus, UART2 belongs to the 4G modem.
  uint8_t uartNum = 2;
  int8_t uartTx = PIN_UNASSIGNED;
  int8_t uartRx = PIN_UNASSIGNED;

  // The rate this output masters, when it masters one. 0 = it follows the
  // stream, as the ES8388 and ES8311 do. The Metalio module supplies the I2S
  // clock itself, so it fixes the rate and callers must resample to meet it.
  uint32_t fixedRate = 0;
};

struct LedConfig {
  int8_t data;
  uint8_t count;
  LedColorOrder colorOrder;
  bool pmicRgbPower;  // true = enable M5PM1 RGB LED power rail before use
  // Paper Mono: one discrete RGB LED with no addressable controller — red is
  // the M5PM1's LED output (PWR_CFG bit 4), green/blue are M5IOE1 pins IO8/IO9.
  // On/off per channel (no per-channel intensity); `data` stays PIN_UNASSIGNED.
  bool paperMonoDiscrete = false;
};

// Microphone input path (MicInput::None disables it). PDM mics (e.g. the Sticky's
// MSM261DDB020) need a clock out + data in; `enable` powers the mic rail.
enum class MicInput : uint8_t { None, Pdm, MetalioModule };
struct MicConfig {
  MicInput input;
  int8_t clk;     // PDM clock (output to mic)
  int8_t data;    // PDM data (input from mic)
  int8_t enable = PIN_UNASSIGNED;  // mic power/enable pin (PIN_UNASSIGNED if none)
  bool enableActiveHigh = true;
};

enum class RtcType : uint8_t { None, Pcf8563, Ds3231, Rx8130, Pcf85063, Rx8010 };
enum class ImuType : uint8_t { None, Lsm6ds3, Qmi8658, Sc7a20h, Bmi270 };

// On-board I2C sensors sharing one bus (e.g. the Sticky's RTC + temp/humidity +
// IMU on SDA1/SCL0, the same bus as its fuel gauge). Each addr is 0 when that
// sensor is absent; the matching sensor lib reads its addr from here.
struct SensorsConfig {
  int8_t i2cSda;
  int8_t i2cScl;
  uint32_t i2cHz;
  uint8_t rtcAddr = 0;           // PCF8563 = 0x51, DS3231 = 0x68; 0 = none
  uint8_t tempHumidityAddr = 0;  // SHT40 = 0x44; 0 = none
  uint8_t imuAddr = 0;           // LSM6DS3TR-C = 0x6A, QMI8658 = 0x6B/0x6A, BMI270 = 0x68/0x69; 0 = none
  uint8_t i2cBus;        // 0 = Wire, 1 = Wire1 on multi-bus SoCs
  RtcType rtcType = RtcType::None;
  ImuType imuType = ImuType::None;
  // IMU mount correction, applied to raw accel + gyro samples so Imu::read()
  // reports a board-independent frame: gyro X = the portrait left/right tilt
  // axis, gyro Y = the landscape one (the X3/X4 convention existing consumers
  // assume). swapXY first (IMU rotated 90° on the PCB), then per-axis sign
  // flip — same ordering as TouchConfig's swapXY/flip mapping.
  bool imuSwapXY = false;
  bool imuFlipX = false;
  bool imuFlipY = false;
};

// How the panel is mounted relative to the driver's native scan. Any board injects
// its own mirroring here; a 180° rotation is mirrorX && mirrorY. (90°/270° need a
// software transpose — they swap width/height and aren't expressible by panel RAM
// addressing alone — so they are not a flag here.)
struct DisplayOrientation {
  bool mirrorX;  // reverse source/column (X) order
  bool mirrorY;  // reverse gate/row (Y) order
};

// Power-rail latch pins a battery-powered board must drive HIGH early in boot
// to keep itself on (PWR_HOLD / PWR_LOCK style latches, e.g. the Sticky's
// GPIO45/46). Board truth lives here; asserting them is firmware policy — see
// holdPowerRails(). Releasing the pins later is a software power-off.
struct PowerConfig {
  int8_t latch0 = PIN_UNASSIGNED;
  int8_t latch1 = PIN_UNASSIGNED;
  // Battery-charger enable input (e.g. the Sticky's EN_BAT_CHGn -> BQ25616 /CE
  // on GPIO39). holdPowerRails() drives it to its active level and latches it
  // with gpio_hold_en so the charger stays enabled awake AND through deep sleep.
  // Left unmapped, an S3 JTAG-group pin like GPIO39 keeps its reset-default weak
  // pull-up while the firmware runs — /CE sits high and the device won't charge
  // until sleep isolates the pad and lets the line float back to enabled.
  int8_t chargeEnable = PIN_UNASSIGNED;
  bool chargeEnableActiveHigh = false;  // "n"-suffixed enables are active-low
};

// Panel rows/columns the device's bezel physically overlaps, in the panel's
// native portrait frame; firmware keeps content out of them. Boards not yet
// measured use {9, 3, 3, 3}, the value CrossPoint historically hardcoded for every
// board (tuned on the X4 bezel).
struct ViewableInsets {
  uint8_t top;
  uint8_t right;
  uint8_t bottom;
  uint8_t left;
};

// GPIO-driven vibration motor, PWM duty controls drive strength.
// Frequency is board configuration, not the pattern repetition rate.
struct HapticConfig {
  int8_t gpio = PIN_UNASSIGNED;
  bool activeHigh = true;
  // An on/off motor line on the board's I/O expander instead of an ESP GPIO;
  // gpio and pwmFrequency are unused. Only the Metalio E-Ink4-Plus (TCA9555
  // P0.3) implements it; other boards set it false.
  bool viaExpander = false;
  uint32_t pwmFrequency = 20000;
};
constexpr HapticConfig NO_HAPTIC = {};

// "Absent" values for optional features: the BoardProfile defaults, and what a
// profile can name for a feature its board does not have. Spelled out
// field by field: `{}` would leave pins at 0 (GPIO0), not PIN_UNASSIGNED.
constexpr TouchConfig NO_TOUCH = {TouchController::None,
                                  PIN_UNASSIGNED,
                                  PIN_UNASSIGNED,
                                  PIN_UNASSIGNED,
                                  PIN_UNASSIGNED,
                                  0,
                                  0,
                                  0,
                                  0,
                                  0,
                                  false,
                                  0,
                                  false,
                                  false,
                                  PIN_UNASSIGNED,
                                  false,
                                  false,
                                  false};
constexpr FrontlightConfig NO_FRONTLIGHT = {PIN_UNASSIGNED, 0, 0, true};
constexpr AudioConfig NO_AUDIO = {AudioOutput::None,
                                  PIN_UNASSIGNED,
                                  PIN_UNASSIGNED,
                                  PIN_UNASSIGNED,
                                  PIN_UNASSIGNED,
                                  PIN_UNASSIGNED,
                                  true,
                                  PIN_UNASSIGNED,
                                  PIN_UNASSIGNED,
                                  PIN_UNASSIGNED,
                                  0,
                                  PIN_UNASSIGNED};
constexpr LedConfig NO_LEDS = {PIN_UNASSIGNED, 0, LedColorOrder::GRB, false};

constexpr MicConfig NO_MIC = {MicInput::None, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, true};
constexpr SensorsConfig NO_SENSORS = {PIN_UNASSIGNED, PIN_UNASSIGNED, 0, 0, 0, 0, 0, RtcType::None, ImuType::None};

constexpr DisplayOrientation NO_FLIP = {false, false};   // native scan
constexpr DisplayOrientation ROTATE_180 = {true, true};  // upside-down mount
constexpr DisplayOrientation MIRROR_X = {true, false};   // horizontal mirror
constexpr DisplayOrientation MIRROR_Y = {false, true};   // vertical mirror
constexpr SdmmcPins NO_SDMMC = {
    PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, PIN_UNASSIGNED, 0};
constexpr BatteryGaugeConfig NO_GAUGE = {PIN_UNASSIGNED, PIN_UNASSIGNED, 0, 0, 0, 0, GaugeType::Bq27220};  // ADC battery

// One board's hardware description.
//
// Members without a default are REQUIRED: boards/BoardList.h makes leaving one out
// a compile error (-Wmissing-field-initializers). Members with a default are the
// ones a board may not have; the default means "absent" (PIN_UNASSIGNED, address
// 0, a NO_* feature) or "use the driver's own value" (0). A profile still sets a
// defaulted member explicitly whenever the board uses it. Profiles in boards/xteink/
// show the style: designated initializers, in declaration order.
struct BoardProfile {
  Board board;
  const char* name;
  InputStyle inputStyle;
  DisplayController displayController;
  uint16_t displayWidth;
  uint16_t displayHeight;
  DisplayPins display;
  uint32_t displaySpiHz = 0;  // 0 = use the panel driver's controller-appropriate default
  SdPins sd;
  InputPins input;
  int8_t batteryAdc = PIN_UNASSIGNED;
  int8_t batteryChargeStatus = PIN_UNASSIGNED;
  // Voltage divider on batteryAdc (battery mV = ADC mV x this). Required when
  // batteryAdc is set (BoardConfig.h checks it); unused otherwise.
  float batteryDividerMultiplier = 0.0f;
  int8_t usbDetect = PIN_UNASSIGNED;
  TouchConfig touch = NO_TOUCH;
  FrontlightConfig frontlight = NO_FRONTLIGHT;
  AudioConfig audio = NO_AUDIO;
  LedConfig leds = NO_LEDS;
  DisplayOrientation orientation;               // panel mount transform (mirrorX/mirrorY)
  SdmmcPins sdmmc = NO_SDMMC;                   // 4-bit SDMMC wiring (busWidth 0 = use SPI/SdFat)
  BatteryGaugeConfig batteryGauge = NO_GAUGE;  // I2C fuel gauge (gaugeAddr 0 = use ADC pin)
  // Microphone (PDM in).
  MicConfig mic = NO_MIC;
  // On-board I2C sensors (RTC / temp+humidity / IMU): the bus pins plus each
  // present sensor's address.
  SensorsConfig sensors = NO_SENSORS;
  // Multiplier the firmware applies to its whole fixed-pixel layout (fonts,
  // padding, row and icon sizes) for panels denser than the ~220-235 PPI the
  // themes were drawn for. 1.0 = the themes' own pixel sizes.
  float uiScale;
  // Power-rail latch pins (see PowerConfig).
  PowerConfig power = {};
  // Panel-controller variant byte, filled in at boot by the display probe when it
  // matters (UC8279 800x480: VER byte2 LUT_VER, 0x02 vs 0x68 — selects which AA
  // waveform table the driver uploads). 0 = not probed / not applicable.
  uint8_t displayControllerVariant = 0;
  // Bezel-covered edge insets (see ViewableInsets).
  ViewableInsets viewableInsets;
  // Polarity of batteryChargeStatus. false = MCP73832-style /STAT: open-drain, LOW =
  // charging, read with the internal pull-up. true = the line is push-pull driven
  // HIGH while charging and carries no pull (the X4 Pro's GPIO21, recovered from the
  // stock Cw2017PowerHal — stock configures it input/no-pull and reports the raw
  // level). Only read when batteryChargeStatus is set; a profile that sets
  // batteryChargeStatus sets this.
  bool batteryChargeStatusActiveHigh = false;
  // I2C frontlight (LM3630A on the EEGO A4, the Picco's dual LED driver).
  I2cFrontlightConfig i2cFrontlight = NO_I2C_FRONTLIGHT;
  HapticConfig haptic = NO_HAPTIC;
  // Pixels the firmware lowers its header band's top edge (status line, title)
  // from the theme's fixed position; the band's bottom edge stays put.
  int8_t headerOffsetY = 0;
  // Radius of the panel's rounded viewable corners. Chrome placed in a corner
  // (header status line, footer readouts) keeps at least this far from the
  // side edges; viewableInsets stays the straight-edge clearance.
  uint8_t cornerRadius = 0;
  // Bottom tab bar fit to the panel: pixels it moves down, its drawn height as
  // a percent of the theme's (bottom-aligned in the theme's slot, so the layout
  // above keeps its size), and the share of the row its tabs spread across
  // (centered). Defaults keep the theme's layout.
  int8_t tabBarOffsetY = 0;
  uint8_t tabBarHeightPct = 100;
  uint8_t tabBarWidthPct = 100;
  // WiFi transmit-power ceiling in 0.25 dBm units (esp_wifi_set_max_tx_power),
  // applied whenever WiFi starts. 0 = the radio's default.
  uint8_t wifiMaxTxPower = 0;
  // Polarity of `usbDetect`. true = HIGH while USB is present. false = the pin is
  // driven LOW while a cable is attached, so consumers must read it with a pull-up
  // and invert. Only read when usbDetect is set; a profile that sets usbDetect sets
  // this.
  bool usbDetectActiveHigh = true;
  // Pixels the firmware lowers its bottom status line (toward the screen edge)
  // from the theme's position.
  int8_t statusBarOffsetY = 0;
  // Side clearance for chrome in the bottom corners (status line, footer
  // readouts) when those corners need more room than cornerRadius. 0 = use
  // cornerRadius.
  uint8_t bottomCornerRadius = 0;
};


// Board power hooks, called by holdPowerRails() for the active board: boardPowerUp
// first, boardPowerRailsHeld after the latch and charge-enable pins are driven. A
// board header specializes either for its own Board value; the defaults do nothing
// and compile to nothing.
template <Board B>
inline void boardPowerUp() {}
template <Board B>
inline void boardPowerRailsHeld() {}
inline void releaseSdRail();  // defined in BoardConfig.h; available to board hooks

}  // namespace BoardConfig
