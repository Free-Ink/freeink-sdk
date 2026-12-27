// Declaration stub for tools/test/build_matrix.py (compiles, never links). Declare what the SDK uses.
#pragma once

#include <stdint.h>
#include "Stream.h"
class HWCDC : public Stream {
 public:
  void begin(unsigned long baud = 0);
  void end();
  int available() override;
  int availableForWrite() override;
  int peek() override;
  int read() override;
  size_t read(uint8_t *buffer, size_t size);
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
  void flush() override;
  void setTxTimeoutMs(uint32_t timeout);
  size_t setRxBufferSize(size_t);
  size_t setTxBufferSize(size_t);
  static bool isConnected();
  static bool isPlugged();
  operator bool() const;
};
extern HWCDC HWCDCSerial;
#define Serial HWCDCSerial
