#pragma once
#include "driver/gpio.h"
#include "esp_err.h"

struct sdmmc_host_t {
  int slot;
  int max_freq_khz;
};
struct sdmmc_slot_config_t {
  int width;
  gpio_num_t clk, cmd, d0, d1, d2, d3;
  unsigned flags;
};
constexpr int SDMMC_FREQ_HIGHSPEED = 40000;
constexpr unsigned SDMMC_SLOT_FLAG_INTERNAL_PULLUP = 1u;
#define SDMMC_HOST_DEFAULT() sdmmc_host_t{1, 20000}
#define SDMMC_SLOT_CONFIG_DEFAULT() sdmmc_slot_config_t{1, -1, -1, -1, -1, -1, -1, 0}
inline esp_err_t sdmmc_host_init() { return ESP_OK; }
inline esp_err_t sdmmc_host_init_slot(int, const sdmmc_slot_config_t*) { return ESP_OK; }
inline esp_err_t sdmmc_host_deinit() { return ESP_OK; }
