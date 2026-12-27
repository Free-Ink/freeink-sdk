#pragma once
#include <stdint.h>
#define ESP_OK 0
// A unit that is not on the EEGO A4 unlit list.
inline int esp_efuse_mac_get_default(uint8_t* mac) {
  for (int i = 0; i < 6; ++i) mac[i] = 0;
  return ESP_OK;
}
