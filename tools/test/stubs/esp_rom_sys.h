// Declaration stub for tools/test/build_matrix.py (compiles, never links). Declare what the SDK uses.
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

int esp_rom_printf(const char *fmt, ...);
void esp_rom_delay_us(uint32_t us);
#ifdef __cplusplus
}
#endif
