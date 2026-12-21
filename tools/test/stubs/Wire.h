// Declaration stub for tools/test/build_matrix.py (compiles, never links). Declare what the SDK uses.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <functional>
#include "Stream.h"
class TwoWire : public Stream {
 public:
  TwoWire(uint8_t bus_num);
  bool setPins(int sda, int scl);
  bool begin();
  bool begin(uint8_t address);
  bool begin(int sda, int scl, uint32_t frequency = 0);
  bool begin(uint8_t slaveAddr, int sda, int scl, uint32_t frequency);
  bool end();
  size_t setBufferSize(size_t bSize);
  void setTimeOut(uint16_t timeOutMillis);
  uint16_t getTimeOut();
  bool setClock(uint32_t freq);
  uint32_t getClock();
  void beginTransmission(uint8_t address);
  uint8_t endTransmission(bool stopBit);
  uint8_t endTransmission();
  size_t requestFrom(uint8_t address, size_t len, bool stopBit);
  size_t requestFrom(uint8_t address, size_t len);
  uint8_t requestFrom(uint8_t address, uint8_t len, uint8_t stopBit);
  uint8_t requestFrom(uint8_t address, uint8_t len);
  uint8_t requestFrom(int address, int len, int stopBit);
  uint8_t requestFrom(int address, int len);
  size_t write(uint8_t) override;
  size_t write(const uint8_t *, size_t) override;  // and no `using Print::write`, as in arduino-esp32
  int available() override;
  int read() override;
  int peek() override;
  void flush() override;
  void onReceive(const std::function<void(int)> &);
  void onRequest(const std::function<void()> &);
};
extern TwoWire Wire;
extern TwoWire Wire1;
