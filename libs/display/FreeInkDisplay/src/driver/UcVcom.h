#pragma once

#include <cstdint>

#include "../bus/EpdBus.h"

namespace freeink {

// VCOM_DC (0x82 value) for a UC8179/UC8279-family panel, measured with the
// controller's auto-measure (0x80 AMV, read back with 0x81 VV) and kept as a
// history of the last three valid readings. A reading counts only inside the
// panel's window around its stock value and from a run of normal length (about
// 9.3 s); a failed run reads 0x00 or 0x01, or ends early.
namespace ucvcom {
struct Window {
  uint8_t minReading;
  uint8_t maxReading;
};
constexpr Window A4_WINDOW = {0x28, 0x46};  // EEGO A4, stock 0x32
constexpr Window X4_WINDOW = {0x0A, 0x28};  // Xteink X4 Pro / X4 Classic, stock 0x14
constexpr unsigned long MIN_RUN_MS = 8000;
constexpr unsigned long MAX_RUN_MS = 11000;
constexpr bool validReading(uint8_t value, unsigned long runMs, Window window) {
  return value >= window.minReading && value <= window.maxReading && runMs >= MIN_RUN_MS && runMs <= MAX_RUN_MS;
}
constexpr uint8_t median3(uint8_t a, uint8_t b, uint8_t c) {
  return a > b ? (b > c ? b : (a > c ? c : a)) : (a > c ? a : (b > c ? c : b));
}
// Read without touching history. Store a completed calibration in one NVS update.
bool measureA4(EpdBus& bus, uint8_t& value, bool manual);
bool record(uint8_t value);
bool saveCalibration(const uint8_t (&newestFirst)[3]);
}  // namespace ucvcom

// The median of the last three recorded readings, or `fallback` until three exist.
// Reads NVS only; never measures.
uint8_t ucVcomFromHistory(uint8_t fallback);
// Measures VCOM_DC (controller freshly initialized, about 9.3 s) and records the
// reading when the run is valid. The measurement drives the panel and lightens
// dark areas, so call it only before the screen is redrawn. Returns true when a
// reading was recorded.
bool ucRecordVcomReading(EpdBus& bus, ucvcom::Window window);

}  // namespace freeink
