#include "UcVcom.h"

#include <nvs.h>

namespace freeink {
namespace {
constexpr char NVS_NAMESPACE[] = "freeink_epd";
constexpr uint8_t CMD_AUTO_MEASURE_VCOM = 0x80;
constexpr uint8_t CMD_VCOM_VALUE = 0x81;
// AMVT = 01 with AMVE. On a UC8279C this runs about 9.4 s; the shortest
// setting (about 4.7 s) read up to 0x03 lower on the same panel.
constexpr uint8_t AUTO_MEASURE_START = 0x11;
}  // namespace

namespace {
constexpr char HISTORY_KEY[] = "vcom_hist";
struct VcomHistory {
  uint8_t count = 0;
  uint8_t readings[3] = {};
};

VcomHistory loadHistory(nvs_handle_t nvs) {
  VcomHistory history;
  size_t size = sizeof(history);
  if (nvs_get_blob(nvs, HISTORY_KEY, &history, &size) != ESP_OK || size != sizeof(history) || history.count > 3)
    history = {};
  return history;
}
}  // namespace

uint8_t ucVcomFromHistory(const uint8_t fallback) {
  nvs_handle_t nvs;
  if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) != ESP_OK) return fallback;
  const VcomHistory history = loadHistory(nvs);
  nvs_close(nvs);
  if (history.count < 3) return fallback;
  return ucvcom::median3(history.readings[0], history.readings[1], history.readings[2]);
}

bool ucvcom::measureA4(EpdBus& bus, uint8_t& value, const bool manual) {
  const unsigned long start = millis();
  bus.cmdData(CMD_AUTO_MEASURE_VCOM, &AUTO_MEASURE_START, 1);
  const auto result = bus.waitActiveLow(" VCOM auto-measure", MAX_RUN_MS, 12000);
  const unsigned long elapsed = millis() - start;
  if (result == EpdBus::WaitResult::Stuck) return false;
  // Elapsed time without an observed BUSY pulse proves nothing about the
  // reading. Only an explicit three-sample calibration may use timed reads.
  const bool timed = result == EpdBus::WaitResult::Missing;
  if (timed && !manual) return false;
  bus.readHalfDuplex(CMD_VCOM_VALUE, &value, 1);
  if (timed) return value >= A4_WINDOW.minReading && value <= A4_WINDOW.maxReading;
  return validReading(value, elapsed, A4_WINDOW);
}

static bool measure(EpdBus& bus, const ucvcom::Window window, uint8_t& value) {
  const unsigned long start = millis();
  bus.cmdData(CMD_AUTO_MEASURE_VCOM, &AUTO_MEASURE_START, 1);
  while (!bus.isBusy() && millis() - start < 50) delay(1);
  bus.waitBusy(" VCOM auto-measure");
  const unsigned long runMs = millis() - start;
  value = 0;
  bus.readHalfDuplex(CMD_VCOM_VALUE, &value, 1);
  return ucvcom::validReading(value, runMs, window);
}

static bool saveHistory(nvs_handle_t nvs, const VcomHistory& history) {
  const bool stored = nvs_set_blob(nvs, HISTORY_KEY, &history, sizeof(history)) == ESP_OK && nvs_commit(nvs) == ESP_OK;
  nvs_close(nvs);
  return stored;
}

bool ucvcom::saveCalibration(const uint8_t (&newestFirst)[3]) {
  nvs_handle_t nvs;
  if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs) != ESP_OK) return false;
  return saveHistory(nvs, {3, {newestFirst[0], newestFirst[1], newestFirst[2]}});
}

bool ucRecordVcomReading(EpdBus& bus, const ucvcom::Window window) {
  uint8_t value;
  return measure(bus, window, value) && ucvcom::record(value);
}

bool ucvcom::record(uint8_t value) {
  nvs_handle_t nvs;
  if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs) != ESP_OK) return false;
  VcomHistory history = loadHistory(nvs);
  // Newest first; the oldest reading drops out.
  history.readings[2] = history.readings[1];
  history.readings[1] = history.readings[0];
  history.readings[0] = value;
  if (history.count < 3) ++history.count;
  return saveHistory(nvs, history);
}

}  // namespace freeink
