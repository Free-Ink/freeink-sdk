#pragma once

#include <cstddef>
#include <cstdint>

#if defined(ESP_PLATFORM)
#include <Arduino.h>
#include <SPI.h>
#include <driver/spi_master.h>
#include <esp_heap_caps.h>
#include <cstring>

namespace freeink::detail {

struct EpdBouncePool {
  static constexpr size_t kChunkMax = 4096;
  uint8_t* buf[2] = {nullptr, nullptr};

  EpdBouncePool() {
    buf[0] = static_cast<uint8_t*>(heap_caps_malloc(kChunkMax, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
    buf[1] = static_cast<uint8_t*>(heap_caps_malloc(kChunkMax, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
  }

  ~EpdBouncePool() {
    if (buf[0]) heap_caps_free(buf[0]);
    if (buf[1]) heap_caps_free(buf[1]);
  }

  EpdBouncePool(const EpdBouncePool&) = delete;
  EpdBouncePool& operator=(const EpdBouncePool&) = delete;

  bool ready() const { return buf[0] != nullptr && buf[1] != nullptr; }
};

inline void writeChunkedWithBounce(const uint8_t* src, size_t len, spi_device_handle_t dmaDev,
                                   bool canAcquireDma) {
  bool dmaSent = false;
  if (canAcquireDma) {
    EpdBouncePool pool;
    if (pool.ready() && spi_device_acquire_bus(dmaDev, portMAX_DELAY) == ESP_OK) {
      size_t off = 0;
      uint8_t bufIdx = 0;
      while (off < len) {
        const size_t n = (len - off) > EpdBouncePool::kChunkMax ? EpdBouncePool::kChunkMax : (len - off);
        memcpy(pool.buf[bufIdx], src + off, n);
        const bool isLast = (off + n) >= len;
        spi_transaction_t t{};
        t.flags = isLast ? 0u : SPI_TRANS_CS_KEEP_ACTIVE;
        t.length = n * 8u;
        t.tx_buffer = pool.buf[bufIdx];
        spi_device_polling_transmit(dmaDev, &t);
        off += n;
        bufIdx ^= 1u;
      }
      spi_device_release_bus(dmaDev);
      dmaSent = true;
    }
  }

  if (!dmaSent) {
    size_t off = 0;
    while (off < len) {
      const size_t n = (len - off) > EpdBouncePool::kChunkMax ? EpdBouncePool::kChunkMax : (len - off);
      SPI.writeBytes(src + off, static_cast<uint16_t>(n));
      off += n;
    }
  }
}

template <typename EmitFn>
inline void streamWindow2DChunks(const uint8_t* fb, uint16_t strideBytes, uint16_t x0Byte, uint16_t y0,
                                 uint16_t widthBytes, uint16_t rows, bool flipY, EpdBouncePool& pool,
                                 EmitFn&& emit) {
  uint8_t bufIdx = 0;
  size_t fill = 0;
  for (uint16_t r = 0; r < rows; ++r) {
    const uint16_t srcRow = flipY ? static_cast<uint16_t>(y0 + rows - 1u - r) : static_cast<uint16_t>(y0 + r);
    const uint8_t* rowPtr = fb + static_cast<size_t>(srcRow) * strideBytes + x0Byte;
    size_t rowOff = 0;
    while (rowOff < widthBytes) {
      const size_t space = EpdBouncePool::kChunkMax - fill;
      const size_t rem = widthBytes - rowOff;
      const size_t take = rem < space ? rem : space;
      memcpy(pool.buf[bufIdx] + fill, rowPtr + rowOff, take);
      fill += take;
      rowOff += take;
      const bool isFinalByte = (r + 1 == rows) && (rowOff == widthBytes);
      if (fill == EpdBouncePool::kChunkMax || isFinalByte) {
        bufIdx = emit(pool.buf[bufIdx], fill, isFinalByte, bufIdx);
        fill = 0;
      }
    }
  }
}

inline void writeWindow2DWithBounce(const uint8_t* fb, uint16_t strideBytes, uint16_t x0Byte, uint16_t y0,
                                    uint16_t widthBytes, uint16_t rows, bool flipY,
                                    spi_device_handle_t dmaDev, bool canAcquireDma) {
  bool dmaSent = false;
  if (canAcquireDma) {
    EpdBouncePool pool;
    if (pool.ready() && spi_device_acquire_bus(dmaDev, portMAX_DELAY) == ESP_OK) {
      streamWindow2DChunks(fb, strideBytes, x0Byte, y0, widthBytes, rows, flipY, pool,
                           [&](const uint8_t* buf, size_t len, bool isFinalByte, uint8_t bufIdx) -> uint8_t {
                             spi_transaction_t t{};
                             t.flags = isFinalByte ? 0u : SPI_TRANS_CS_KEEP_ACTIVE;
                             t.length = len * 8u;
                             t.tx_buffer = buf;
                             spi_device_polling_transmit(dmaDev, &t);
                             return bufIdx ^ 1u;
                           });
      spi_device_release_bus(dmaDev);
      dmaSent = true;
    }
  }

  if (!dmaSent) {
    for (uint16_t r = 0; r < rows; ++r) {
      const uint16_t srcRow = flipY ? static_cast<uint16_t>(y0 + rows - 1u - r) : static_cast<uint16_t>(y0 + r);
      SPI.writeBytes(fb + static_cast<size_t>(srcRow) * strideBytes + x0Byte, widthBytes);
    }
  }
}

}  // namespace freeink::detail
#endif  // defined(ESP_PLATFORM)
