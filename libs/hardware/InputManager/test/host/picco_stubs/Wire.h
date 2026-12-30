#pragma once
// Fake Parade TMA525C (PIP) at 0x24 for the Picco touch test.
#include <cstdint>
#include <deque>
#include <vector>

#include "Arduino.h"
struct WireStub {
  std::deque<std::vector<uint8_t>> reports;  // pending PIP reports (INT low while non-empty)
  std::vector<std::vector<uint8_t>> writes;
  std::vector<uint8_t> tx, rx;
  uint8_t address = 0, mode = 0xF7;
  unsigned offset = 0;
  bool ftPresent = false, tmaPresent = true, ftReadFails = false;
  uint8_t ftReg = 0;
  std::vector<uint8_t> ftFrame = std::vector<uint8_t>(11, 0xff);
  bool ftSleep = false;
  std::vector<std::vector<uint8_t>> ftWrites;

  uint8_t maxContacts = 4;
  uint8_t stockDistance = 30, distance = 30;
  bool rejectDistance = false;
  std::vector<uint8_t> distanceAck = {7, 0, 0x1F, 0, 6, 0x0A, 1};
  unsigned distanceWrites = 0;
  unsigned resets = 0;
  bool replySysinfo = true;
  uint8_t sysinfoLength = 51;
  uint8_t sysinfoCommand = 2;
  bool touchAwake = false;
  bool wakeWriteFails = false;
  bool forceIrqLow = false;
  unsigned wakeCommands = 0;
  std::vector<uint8_t> wakeReply = {5, 0, 0xF0, 0, 8};
  std::vector<std::vector<uint8_t>> beforeWakeReply;
  bool begin(int, int, uint32_t) { return true; }
  void setTimeOut(int) {}
  void beginTransmission(uint8_t a) {
    address = a;
    tx.clear();
  }
  void write(uint8_t v) { tx.push_back(v); }
  void write(const uint8_t* v, size_t n) { tx.insert(tx.end(), v, v + n); }
  void sync() { gpioLevels[11] = reports.empty() && !forceIrqLow ? 1 : 0; }
  void push(std::vector<uint8_t> r) {
    if (r.size() >= 3 && r[2] == 1 && !touchAwake) return;
    reports.push_back(r);
    sync();
  }
  int endTransmission(bool = true) {
    if (address == 0x2E) {
      if (!ftPresent || tx.empty()) return 2;
      ftReg = tx[0];
      ftWrites.push_back(tx);
      if (tx == std::vector<uint8_t>{0xA5, 0x03}) ftSleep = true;
      return 0;
    }
    if (address != 0x24 || !tmaPresent) return 2;
    writes.push_back(tx);
    if (tx == std::vector<uint8_t>{5, 0, 0, 8}) {
      ++wakeCommands;
      if (wakeWriteFails) return 2;
      touchAwake = true;
      for (const auto& report : beforeWakeReply) push(report);
      if (!wakeReply.empty()) push(wakeReply);
    } else if (tx == std::vector<uint8_t>{5, 0, 1, 8}) {
      touchAwake = false;
      push({5, 0, 0xF0, 1, 8});
    } else if (tx == std::vector<uint8_t>{0x01, 0x00}) {
      push({0x20, 0x00, mode, 0x00});  // HID descriptor reply
    } else if (tx.size() == 13 && tx[7] == 0x3B) {
      mode = 0xF7;
      push({0x05, 0x00, 0x1F, 0x00, 0x3B});
    } else if (tx == std::vector<uint8_t>{4, 0, 6, 0, 0x2F, 0, 5, 0x0A}) {
      push({8, 0, 0x1F, 0, 5, 0x0A, 1, distance});
    } else if (tx == std::vector<uint8_t>{4, 0, 8, 0, 0x2F, 0, 6, 0x0A, 1, 1}) {
      ++distanceWrites;
      if (!rejectDistance) distance = 1;
      if (!distanceAck.empty()) push(distanceAck);
    } else if (tx == std::vector<uint8_t>{0x04, 0x00, 0x05, 0x00, 0x2F, 0x00, 0x02} && replySysinfo) {
      std::vector<uint8_t> info(51, 0);
      info[0] = sysinfoLength;
      info[2] = 0x1F;
      info[4] = sysinfoCommand;
      info[9] = 1;
      info[10] = 10;
      info[21] = 0x21;
      info[22] = 0x0B;
      info[33] = 9;
      info[34] = 15;
      info[39] = 0xE0;
      info[40] = 1;
      info[41] = 0x20;
      info[42] = 3;
      info[50] = maxContacts;
      info.resize(sysinfoLength);
      push(info);
    }
    return 0;
  }
  int requestFrom(uint8_t a, uint8_t n, uint8_t) {
    rx.clear();
    offset = 0;
    if (a == 0x2E && ftPresent) {
      if (ftReg == 0xA3 && n == 6)
        rx = {0x64, 0, 0, 3, 0, 0};
      else if (ftReg == 0x02 && n == 11 && !ftReadFails)
        rx = ftFrame;
      return rx.size();
    }
    if (a != 0x24 || reports.empty()) {
      if (n == 2) rx = {0, 0};
      return rx.size();
    }
    const auto& r = reports.front();
    if (n == 2) {
      rx = {r[0], r[1]};
      return 2;
    }
    rx = r;
    rx.resize(n);
    reports.pop_front();
    sync();
    return rx.size();
  }
  int available() { return rx.size() - offset; }
  uint8_t read() { return rx.at(offset++); }
};
inline WireStub Wire;
