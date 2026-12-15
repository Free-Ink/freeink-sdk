#pragma once
#include <cassert>
inline struct FakeWire {
  int ackAt = 0, attempts = 0;
  bool begin(int, int, int) { return true; }
  void beginTransmission(int address) { assert(address == 0x62); }
  int endTransmission() { return ++attempts == ackAt ? 0 : 2; }
} Wire;
