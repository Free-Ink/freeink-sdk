// Declaration stub for tools/test/build_matrix.py (compiles, never links). Declare what the SDK uses.
#pragma once

#include <stddef.h>
#include <stdint.h>
class EspClass {
 public:
  uint32_t getHeapSize();
  uint32_t getFreeHeap();
  uint32_t getMinFreeHeap();
  uint32_t getMaxAllocHeap();
  uint32_t getPsramSize();
  uint32_t getFreePsram();
  uint32_t getMinFreePsram();
  uint32_t getMaxAllocPsram();
  uint32_t getCpuFreqMHz();
  uint32_t getFlashChipSize();
  uint64_t getEfuseMac();
  const char *getChipModel();
  uint8_t getChipRevision();
  void restart();
  void deepSleep(uint64_t time_us);
};
extern EspClass ESP;
