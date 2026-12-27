#pragma once
#include <cstddef>
#include <cstring>
#include <string>
#define SERIAL_8N1 0
inline std::string uartCommands;
inline int uartBegins = 0, uartEnds = 0;
inline bool uartFail = false;
// Recorded, not asserted: the two Metalio boards use different UART instances
// and pins, so a stub that hardcodes one of them cannot test the other.
inline int uartNum = -1, uartBaud = 0, uartRx = -1, uartTx = -1;
class HardwareSerial {
 public:
  explicit HardwareSerial(int n) { uartNum = n; }
  void begin(int baud, int, int rx, int tx) {
    uartBaud = baud; uartRx = rx; uartTx = tx;
    ++uartBegins;
  }
  size_t print(const char* text) { uartCommands += text; return uartFail ? 0 : strlen(text); }
  void flush() {}
  void end() { ++uartEnds; }
};
