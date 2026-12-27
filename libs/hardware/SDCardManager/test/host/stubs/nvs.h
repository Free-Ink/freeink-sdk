#pragma once
#include <cassert>
#include <cstdint>
#include <cstring>
using nvs_handle_t = int;
constexpr int NVS_READONLY = 1;
inline int savedProfile = -1;
inline int nvs_open(const char* ns, int mode, nvs_handle_t* handle) {
  assert(!strcmp(ns, "a4_hardware") && mode == NVS_READONLY);
  *handle = 1;
  return savedProfile < 0 ? -1 : 0;
}
inline int nvs_get_u8(nvs_handle_t, const char* key, uint8_t* value) {
  assert(!strcmp(key, "power_profile"));
  *value = savedProfile;
  return 0;
}
inline void nvs_close(nvs_handle_t) {}
