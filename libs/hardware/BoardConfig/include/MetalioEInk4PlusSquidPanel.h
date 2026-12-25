#pragma once

// The Metalio E-Ink4-Plus's panel for SquidDriver. Included by SquidPanel.h.
#include <BoardConfig.h>
#include <I2cBusLock.h>
#include <MetalioEInk4PlusBoard.h>
#include <Wire.h>
#include <driver/gpio.h>

extern "C" {
#include <squid/squid_metalio_waveforms.h>
#include <squid/squid_tps65185_power.h>
}

namespace freeink {
namespace metalioplus {
namespace squidpanel {

constexpr gpio_num_t PIN_XOE = GPIO_NUM_18;     // source driver outputs
constexpr gpio_num_t PIN_MODE = GPIO_NUM_19;    // gate driver outputs
constexpr gpio_num_t PIN_BORDER = GPIO_NUM_37;  // border drive: not used, held low

inline squid_err_t readPowerChip(void*, uint8_t reg, uint8_t* value) {
  const I2cBusLock lock;
  Wire.beginTransmission(SQUID_TPS65185_I2C_ADDRESS);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return SQUID_ERR_IO;
  if (Wire.requestFrom(static_cast<uint8_t>(SQUID_TPS65185_I2C_ADDRESS), static_cast<uint8_t>(1)) != 1) {
    return SQUID_ERR_IO;
  }
  *value = static_cast<uint8_t>(Wire.read());
  return SQUID_OK;
}

inline squid_err_t writePowerChip(void*, uint8_t reg, uint8_t value) {
  const I2cBusLock lock;
  Wire.beginTransmission(SQUID_TPS65185_I2C_ADDRESS);
  Wire.write(reg);
  Wire.write(value);
  return Wire.endTransmission() == 0 ? SQUID_OK : SQUID_ERR_IO;
}

// The power chip's lines are on the TCA9555.
inline squid_err_t setPowerLines(void*, bool wakeup, bool powerUp, bool vcom) {
  constexpr uint16_t LINES = (1u << PIN_TPS_WAKEUP) | (1u << PIN_TPS_PWRUP) | (1u << PIN_TPS_VCOM_CTRL);
  const uint16_t levels = (wakeup ? 1u << PIN_TPS_WAKEUP : 0) | (powerUp ? 1u << PIN_TPS_PWRUP : 0) |
                          (vcom ? 1u << PIN_TPS_VCOM_CTRL : 0);
  return setOutputs(LINES, levels) ? SQUID_OK : SQUID_ERR_IO;
}

inline squid_err_t readPowerGood(void*, bool* good) {
  uint16_t inputs = 0;
  if (!readInputs(inputs)) return SQUID_ERR_IO;
  *good = inputs & (1u << PIN_TPS_PWR_GOOD);
  return SQUID_OK;
}

inline void setOutputEnable(void*, bool enabled) {
  gpio_set_level(PIN_XOE, enabled ? 1 : 0);
  gpio_set_level(PIN_MODE, enabled ? 1 : 0);
}

inline squid_err_t prepare(void*) {
  for (const gpio_num_t pin : {PIN_XOE, PIN_MODE, PIN_BORDER}) {
    gpio_hold_dis(pin);  // a hold latched for deep sleep survives a CPU reset
    gpio_reset_pin(pin);
    gpio_set_direction(pin, GPIO_MODE_OUTPUT);
    gpio_set_level(pin, 0);
  }
  return ensureBooted(2000) ? SQUID_OK : SQUID_ERR_IO;
}

inline squid_err_t getWaveforms(void*, squid_display_waveforms_t* waveforms) {
  squid_metalio_waveforms_init();
  waveforms->full = squid_waveform_metalio();
  waveforms->partial = squid_waveform_metalio_fast();
  // DU from the full set: the short DU tables leave ghosts at 85 Hz.
  waveforms->fast = waveforms->full;
  return SQUID_OK;
}

// The panel has no thermistor: uses the BQ27220 battery gauge behind it.
inline squid_err_t readTemperature(void*, int* celsius) {
  constexpr uint8_t TEMPERATURE_COMMAND = 0x06;  // Temperature(), 0.1 K, low byte first
  const uint8_t gauge = BoardConfig::ACTIVE.batteryGauge.gaugeAddr;
  const I2cBusLock lock;
  Wire.beginTransmission(gauge);
  Wire.write(TEMPERATURE_COMMAND);
  if (Wire.endTransmission(false) != 0) return SQUID_ERR_IO;
  if (Wire.requestFrom(gauge, static_cast<uint8_t>(2)) != 2) return SQUID_ERR_IO;
  const int low = Wire.read();
  const int deciKelvin = low | (Wire.read() << 8);
  // To whole degrees C, rounded: 273.15 K = 0 C.
  *celsius = (deciKelvin - 2732 + (deciKelvin >= 2732 ? 5 : -5)) / 10;
  return SQUID_OK;
}

inline constexpr squid_tps65185_power_config_t POWER = {
    .chip = {.context = nullptr, .read_register = readPowerChip, .write_register = writePowerChip},
    .context = nullptr,
    .set_control_lines = setPowerLines,
    .read_power_good = readPowerGood,
    .set_output_enable = setOutputEnable,
    // The VCOM differs from panel to panel; used until this panel's is calibrated.
    .vcom_millivolts = 1200,
    .power_on_limit_ms = 0,  // default: the driver's hold plus one update
    .wakeup_settle_ms = 50,
    .output_disable_us = 12,     // XOE low before the rails drop
    .up_sequence_order = 0xE4,   // UPSEQ0
    .up_sequence_delays = 0x55,  // UPSEQ1
    .vcom_calibration = nullptr,  // SQUID's defaults
};

inline squid_err_t createPower(void*, const squid_power_options_t* options, squid_power_ops_t* power) {
  return squid_tps65185_create_ops(&POWER, options, power);
}

inline constexpr SquidPanel PANEL = {
    .board =
        {
            .panel = &squid_panel_ED047TC2_1216,
            .pins =
                {
                    .data_gpios = {8, 9, 10, 11, 12, 13, 14, 15},  // D0..D7
                    .pixel_clock_gpio = 16,                        // XCL
                    .latch_enable_gpio = 17,                       // XLE
                    .start_line_gpio = 4,                          // XSTL
                    .gate_start_gpio = 35,                         // SPV
                    .gate_clock_gpio = 40,                         // CKV
                },
            .packing = SQUID_PACKING_FIRST_PIXEL_HIGH_BITS,
            .context = nullptr,
            .create_power = createPower,
            .get_waveforms = getWaveforms,
            .prepare = prepare,
            .read_temperature = readTemperature,
        },
    .greys = {.textDark = 4, .textLight = 6, .pictureDark = 5, .pictureLight = 10},
};

}  // namespace squidpanel
}  // namespace metalioplus
}  // namespace freeink
