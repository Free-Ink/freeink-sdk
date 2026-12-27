// Declaration stub of arduino-esp32 3.x's WiFiClient (a typedef of NetworkClient there) for
// tools/test/build_matrix.py (compiles, never links). Declare what the SDK uses.
#pragma once

#include <stdint.h>
#include "Arduino.h"
#include "Client.h"
class WiFiClient : public Client {
 public:
  WiFiClient();
  ~WiFiClient();
  int connect(IPAddress ip, uint16_t port) override;
  int connect(IPAddress ip, uint16_t port, int32_t timeout_ms);
  int connect(const char *host, uint16_t port) override;
  int connect(const char *host, uint16_t port, int32_t timeout_ms);
  size_t write(uint8_t data) override;
  size_t write(const uint8_t *buf, size_t size) override;
  using Print::write;
  int available() override;
  int read() override;
  int read(uint8_t *buf, size_t size) override;
  int peek() override;
  void flush() override;
  void stop() override;
  uint8_t connected() override;
  operator bool() override;
  void setConnectionTimeout(uint32_t milliseconds);
  int setNoDelay(bool nodelay);
  int fd() const;
  IPAddress remoteIP() const;
};
