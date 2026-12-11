#pragma once

#include <cstdint>

#include "../bus/EpdBus.h"

namespace freeink {

// VCOM_DC (0x82 value) for a UC8179/UC8279-family panel. The best value differs
// from panel to panel. The first call measures it with the controller's
// auto-measure (0x80 AMV, read back with 0x81 VV) and stores the result in NVS;
// later calls return the stored value. Call it with the controller initialized
// and powered on. The measurement takes about 10 s. Returns `fallback` when the
// reading is outside the controller's range or NVS is unavailable.
uint8_t ucMeasuredVcomDc(EpdBus& bus, uint8_t fallback);

// Measured VCOM_DC kept as a history of the last three valid readings (EEGO A4).
// A reading counts only inside a window around stock 0x32 and from a run of
// normal length (about 9.3 s); a failed run reads 0x00 or 0x01, or ends early.
namespace ucvcom {
constexpr uint8_t MIN_READING = 0x28;
constexpr uint8_t MAX_READING = 0x46;
constexpr unsigned long MIN_RUN_MS = 8000;
constexpr unsigned long MAX_RUN_MS = 11000;
constexpr bool validReading(uint8_t value, unsigned long runMs) {
  return value >= MIN_READING && value <= MAX_READING && runMs >= MIN_RUN_MS && runMs <= MAX_RUN_MS;
}
constexpr uint8_t median3(uint8_t a, uint8_t b, uint8_t c) {
  return a > b ? (b > c ? b : (a > c ? c : a)) : (a > c ? a : (b > c ? c : b));
}
}  // namespace ucvcom

// The median of the last three recorded readings, or `fallback` until three exist.
// Reads NVS only; never measures.
uint8_t ucVcomFromHistory(uint8_t fallback);
// Measures VCOM_DC (controller freshly initialized, about 9.3 s) and records the
// reading when the run is valid. The measurement drives the panel and lightens
// dark areas, so call it only before the screen is redrawn. Returns true when a
// reading was recorded.
bool ucRecordVcomReading(EpdBus& bus);

}  // namespace freeink
