#pragma once

#include <cassert>
#include <cstdint>
#include <cstring>
#include <optional>

using nvs_handle_t = int;
constexpr int ESP_OK = 0, ESP_ERR_NVS_NOT_FOUND = 1, ESP_ERR_NVS_REMOVE_FAILED = 2, ESP_ERR_NVS_INVALID_LENGTH = 3;
constexpr int NVS_READONLY = 0, NVS_READWRITE = 1;

namespace fakeNvs {
inline std::optional<uint32_t> history, previous, pending;
inline bool failReplacement = false, failBackup = false;

inline void reinitialize() {
  assert(pending);
  history = pending;
  pending.reset();
}
}  // namespace fakeNvs

inline int nvs_open(const char*, int, int* handle) {
  *handle = 1;
  return ESP_OK;
}
inline int nvs_get_blob(int, const char* key, void* out, size_t* size) {
  assert(!std::strcmp(key, "vcom_hist") && *size == sizeof(uint32_t));
  if (!fakeNvs::history) return ESP_ERR_NVS_NOT_FOUND;
  std::memcpy(out, &*fakeNvs::history, *size);
  return ESP_OK;
}
inline int nvs_set_blob(int, const char* key, const void* data, size_t size) {
  assert(!std::strcmp(key, "vcom_hist") && size == sizeof(uint32_t));
  uint32_t value;
  std::memcpy(&value, data, size);
  if (fakeNvs::failReplacement) {
    fakeNvs::pending = value;
    return ESP_ERR_NVS_REMOVE_FAILED;
  }
  fakeNvs::history = value;
  return ESP_OK;
}
inline int nvs_get_u32(int, const char* key, uint32_t* value) {
  assert(!std::strcmp(key, "vcom_prev"));
  if (!fakeNvs::previous) return ESP_ERR_NVS_NOT_FOUND;
  *value = *fakeNvs::previous;
  return ESP_OK;
}
inline int nvs_set_u32(int, const char* key, uint32_t value) {
  assert(!std::strcmp(key, "vcom_prev"));
  if (fakeNvs::failBackup) return -1;
  fakeNvs::previous = value;
  return ESP_OK;
}
inline int nvs_erase_key(int, const char* key) {
  assert(!std::strcmp(key, "vcom_prev"));
  fakeNvs::previous.reset();
  return ESP_OK;
}
inline int nvs_commit(int) { return ESP_OK; }
inline void nvs_close(int) {}
