#pragma once
#include <cstdlib>
constexpr unsigned MALLOC_CAP_DMA = 1u << 3;
constexpr unsigned MALLOC_CAP_8BIT = 1u << 2;
namespace fakeSdmmc {
inline size_t failMallocAbove = 0;
}  // namespace fakeSdmmc
inline void* heap_caps_malloc(size_t size, unsigned) {
  if (fakeSdmmc::failMallocAbove > 0 && size > fakeSdmmc::failMallocAbove) return nullptr;
  return malloc(size);
}
inline void heap_caps_free(void* p) { free(p); }
