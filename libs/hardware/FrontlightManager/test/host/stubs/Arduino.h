#pragma once
#include <cstddef>
#include <cstdint>
inline unsigned long fakeNow = 0;
inline unsigned long millis() { return fakeNow; }
inline void delay(unsigned long ms) { fakeNow += ms; }
inline void ledcSetup(uint8_t, uint32_t, uint8_t) {}
inline void ledcAttachPin(int8_t, uint8_t) {}
inline void ledcDetachPin(int8_t) {}
inline uint32_t pwmDuty[2]{};
inline void ledcWrite(uint8_t channel, uint32_t duty) { pwmDuty[channel] = duty; }
#include <initializer_list>
constexpr int HIGH = 1, LOW = 0, OUTPUT = 3;
inline int Serial = 0;
inline void pinMode(int, int) {}
inline void digitalWrite(int, int) {}
constexpr int INPUT_PULLUP = 2;
inline int digitalRead(int) { return HIGH; }
inline void esp_restart() {}
