// Declaration stub for tools/test/build_matrix.py (compiles, never links). Declare what the SDK uses.
#pragma once

#include <stdbool.h>
#include <stdint.h>
static inline bool usb_serial_jtag_ll_txfifo_writable(void) { return true; }
static inline uint32_t usb_serial_jtag_ll_write_txfifo(const uint8_t *buf, uint32_t wr_len) { (void)buf; return wr_len; }
static inline void usb_serial_jtag_ll_txfifo_flush(void) {}
static inline bool usb_serial_jtag_ll_txfifo_empty(void) { return true; }
static inline uint32_t usb_serial_jtag_ll_get_intsts_mask(void) { return 0; }
