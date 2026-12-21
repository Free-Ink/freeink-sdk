// Declaration stub for tools/test/build_matrix.py (compiles, never links). Declare what the SDK uses.
#pragma once

#include <stdint.h>
#include "Stream.h"
enum SerialConfig {
  SERIAL_5N1 = 0x8000010,
  SERIAL_6N1 = 0x8000014,
  SERIAL_7N1 = 0x8000018,
  SERIAL_8N1 = 0x800001c,
  SERIAL_8N2 = 0x800003c,
  SERIAL_8E1 = 0x800001e,
  SERIAL_8O1 = 0x800001f,
};
class HardwareSerial : public Stream {
 public:
  HardwareSerial(uint8_t uart_nr);
  void begin(unsigned long baud, uint32_t config = SERIAL_8N1, int8_t rxPin = -1, int8_t txPin = -1,
             bool invert = false, unsigned long timeout_ms = 20000UL, uint8_t rxfifo_full_thrhd = 120);
  void end();
  size_t setRxBufferSize(size_t new_size);
  size_t setTxBufferSize(size_t new_size);
  int available() override;
  int availableForWrite() override;
  int peek() override;
  int read() override;
  size_t read(uint8_t *buffer, size_t size);
  void flush() override;
  void flush(bool txOnly);
  size_t write(uint8_t) override;
  size_t write(const uint8_t *buffer, size_t size) override;
  // arduino-esp32 declares these instead of `using Print::write`: Print's write(const char *) stays hidden, so
  // write(0) is not ambiguous.
  size_t write(const char *buffer, size_t size);
  size_t write(const char *s);
  size_t write(unsigned long n);
  size_t write(long n);
  size_t write(unsigned int n);
  size_t write(int n);
  operator bool() const;
};
extern HardwareSerial Serial0;
extern HardwareSerial Serial1;
#if defined(ARDUINO_USB_CDC_ON_BOOT) && ARDUINO_USB_CDC_ON_BOOT
#include "HWCDC.h"
#else
extern HardwareSerial Serial;
#endif
