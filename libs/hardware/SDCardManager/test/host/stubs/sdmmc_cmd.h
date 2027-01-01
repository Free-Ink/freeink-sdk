#pragma once
// The ESP-IDF card commands SdmmcBlockDevice uses, over a card the test describes.
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "driver/sdmmc_host.h"

typedef struct {
  struct {
    int capacity;
  } csd;
} sdmmc_card_t;

namespace fakeSdmmc {
inline int capacity = 1024;
inline bool readsFail = false;
inline unsigned reads = 0;
inline const void* lastReadDst = nullptr;
inline size_t lastReadCount = 0;
inline unsigned writes = 0;
inline const void* lastWriteSrc = nullptr;
inline size_t lastWriteCount = 0;
}  // namespace fakeSdmmc

inline esp_err_t sdmmc_card_init(const sdmmc_host_t*, sdmmc_card_t* card) {
  card->csd.capacity = fakeSdmmc::capacity;
  return ESP_OK;
}
// Each sector reads as its own number in every byte.
inline esp_err_t sdmmc_read_sectors(sdmmc_card_t*, void* dst, size_t first, size_t count) {
  ++fakeSdmmc::reads;
  fakeSdmmc::lastReadDst = dst;
  fakeSdmmc::lastReadCount = count;
  if (fakeSdmmc::readsFail) return ESP_FAIL;
  for (size_t i = 0; i < count; ++i) memset(static_cast<uint8_t*>(dst) + i * 512, int((first + i) & 0xFF), 512);
  return ESP_OK;
}
inline esp_err_t sdmmc_write_sectors(sdmmc_card_t*, const void* src, size_t, size_t count) {
  ++fakeSdmmc::writes;
  fakeSdmmc::lastWriteSrc = src;
  fakeSdmmc::lastWriteCount = count;
  return ESP_OK;
}
