/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 */

// EPDiy board definition for the Read Pico: the 16-bit E0470A01 bus, its scan
// timing and the power hooks from ReadPicoPower.cpp.

#include <EpdiyPanelConfig.h>
#include <sdkconfig.h>

#include "BoardReadPico.h"
#include "BoardReadPicoPins.h"

extern "C" {
#include <output_lcd/lcd_driver.h>
#include <waveforms/my_waveform.h>
}

#if CONFIG_ESP32S3_DATA_CACHE_LINE_SIZE < 64
#error "EPDiy halves the pixel clock below a 64-byte data cache line: set CONFIG_ESP32S3_DATA_CACHE_LINE_64B=y"
#endif

namespace freeink {
namespace {

// The vendor's 18 MHz gives a 19 us line in this EPDiy fork, which sizes the
// line for an 8-bit bus. 20 MHz, inside the vendor's 12-24 MHz range, gives the
// 17 us line the shared waveforms run at on the Metalio E-Ink4-Plus.
constexpr int kPclkMhz = 20;
constexpr int kBusWidth = 16;
constexpr int kLineStartNs = 300;  // panel minimums (read_pico_epd_timing.c)
constexpr int kLineBackNs = 800;
constexpr int kCkvHigh01us = 134;  // vendor gate-on time, 13.4 us

constexpr int clocksForNs(int ns) { return (ns * kPclkMhz + 999) / 1000; }

constexpr EpdDisplay_t kDisplay = {
    .width = 1216,
    .height = 684,
    .bus_width = kBusWidth,
    .bus_speed = kPclkMhz,
    .default_waveform = &MY_WAVEFORM,
    .display_type = DISPLAY_TYPE_GENERIC,
};

bool g_powerGood = false;

void boardInit(uint32_t) {
  // A failure here shows up as a failed power-on, which draws nothing.
  (void)BoardReadPico::epdPrepare();
  const LcdEpdConfig_t config = {
      .pixel_clock = static_cast<size_t>(kPclkMhz) * 1000 * 1000,
      .ckv_high_time = kCkvHigh01us,
      .line_front_porch = clocksForNs(kLineBackNs),
      .le_high_time = clocksForNs(kLineStartNs),
      .bus_width = kBusWidth,
      .bus = {.data = {gpio_num_t(READPICO_EP_D0), gpio_num_t(READPICO_EP_D1), gpio_num_t(READPICO_EP_D2),
                       gpio_num_t(READPICO_EP_D3), gpio_num_t(READPICO_EP_D4), gpio_num_t(READPICO_EP_D5),
                       gpio_num_t(READPICO_EP_D6), gpio_num_t(READPICO_EP_D7), gpio_num_t(READPICO_EP_D8),
                       gpio_num_t(READPICO_EP_D9), gpio_num_t(READPICO_EP_D10), gpio_num_t(READPICO_EP_D11),
                       gpio_num_t(READPICO_EP_D12), gpio_num_t(READPICO_EP_D13), gpio_num_t(READPICO_EP_D14),
                       gpio_num_t(READPICO_EP_D15)},
              .clock = gpio_num_t(READPICO_EP_XCL),
              .ckv = gpio_num_t(READPICO_EP_CKV),
              .start_pulse = gpio_num_t(READPICO_EP_XSTL),
              .leh = gpio_num_t(READPICO_EP_XLE),
              .stv = gpio_num_t(READPICO_EP_SPV)},
      // 0 keeps ckv_high_time: otherwise EPDiy closes the gate when the data
      // ends, which a 16-bit bus reaches in under 9 us.
      .dummy_clocks_after_data = 0,
      .white_border_pixels = 0,
  };
  epd_lcd_init(&config, kDisplay.width, kDisplay.height);
}

void boardDeinit() { epd_lcd_deinit(); }

// XOE and MODE are on the FCA9555, sequenced by the power hooks.
void boardSetCtrl(epd_ctrl_state_t*, const epd_ctrl_state_t* const) {}

void boardPowerOn(epd_ctrl_state_t*) { g_powerGood = BoardReadPico::epdPowerOn(); }

void boardPowerOff(epd_ctrl_state_t*) {
  BoardReadPico::epdPowerOff();
  g_powerGood = false;
}

// VCOM is paired with the glass at the factory. epdPowerOn() reads it from the
// PMU; measuring it or taking a value from EPDiy could damage the panel.
void boardMeasureVcom(epd_ctrl_state_t*) {}
void boardSetVcom(int) {}

float boardTemperature() { return 25.0f; }

const EpdBoardDefinition kBoard = {
    .init = boardInit,
    .deinit = boardDeinit,
    .set_ctrl = boardSetCtrl,
    .poweron = boardPowerOn,
    .measure_vcom = boardMeasureVcom,
    .poweroff = boardPowerOff,
    .set_vcom = boardSetVcom,
    .get_temperature = boardTemperature,
    .gpio_set_direction = nullptr,
    .gpio_read = nullptr,
    .gpio_write = nullptr,
};

bool powerGood() { return g_powerGood; }

}  // namespace

const EpdiyPanelConfig& readPicoEpdiyConfig() {
  // The S3's vector lookup uses the 1K table.
  static const EpdiyPanelConfig config = {&kBoard,    &kDisplay, EPD_LUT_1K,
                                          &powerGood, &BoardReadPico::epdSetScanActive, nullptr};
  return config;
}

}  // namespace freeink
