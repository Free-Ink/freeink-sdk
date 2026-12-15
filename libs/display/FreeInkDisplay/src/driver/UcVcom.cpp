#include "UcVcom.h"

#include <nvs.h>

#include <cstring>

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
constexpr char PREVIOUS_KEY[] = "vcom_prev";
struct VcomHistory {
  uint8_t count = 0;
  uint8_t readings[3] = {};
};

static_assert(sizeof(VcomHistory) == sizeof(uint32_t));

bool loadHistory(nvs_handle_t nvs, VcomHistory& history) {
  uint32_t previous;
  const auto status = nvs_get_u32(nvs, PREVIOUS_KEY, &previous);
  if (status == ESP_OK) {
    std::memcpy(&history, &previous, sizeof(history));
    return history.count <= 3;
  }
  if (status != ESP_ERR_NVS_NOT_FOUND) return false;

  size_t size = sizeof(history);
  const auto result = nvs_get_blob(nvs, HISTORY_KEY, &history, &size);
  if (result != ESP_OK && result != ESP_ERR_NVS_NOT_FOUND && result != ESP_ERR_NVS_INVALID_LENGTH) return false;
  if (result != ESP_OK || size != sizeof(history) || history.count > 3) history = {};
  return true;
}
}  // namespace

uint8_t ucVcomFromHistory(const uint8_t fallback) {
  nvs_handle_t nvs;
  if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) != ESP_OK) return fallback;
  VcomHistory history;
  const bool loaded = loadHistory(nvs, history);
  nvs_close(nvs);
  if (!loaded || history.count < 3) return fallback;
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

static bool saveHistory(nvs_handle_t nvs, const VcomHistory& previous, const VcomHistory& history) {
  // ESP_ERR_NVS_REMOVE_FAILED can publish the replacement after NVS reinitializes.
  // Keep the old history authoritative until the new blob has committed.
  uint32_t backup;
  std::memcpy(&backup, &previous, sizeof(backup));
  if (nvs_set_u32(nvs, PREVIOUS_KEY, backup) != ESP_OK || nvs_commit(nvs) != ESP_OK) return false;
  if (nvs_set_blob(nvs, HISTORY_KEY, &history, sizeof(history)) != ESP_OK || nvs_commit(nvs) != ESP_OK) return false;
  return nvs_erase_key(nvs, PREVIOUS_KEY) == ESP_OK && nvs_commit(nvs) == ESP_OK;
}

bool ucvcom::saveCalibration(const uint8_t (&newestFirst)[3]) {
  nvs_handle_t nvs;
  if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs) != ESP_OK) return false;
  VcomHistory previous;
  const bool stored = loadHistory(nvs, previous) &&
                      saveHistory(nvs, previous, {3, {newestFirst[0], newestFirst[1], newestFirst[2]}});
  nvs_close(nvs);
  return stored;
}

bool ucRecordVcomReading(EpdBus& bus, const ucvcom::Window window) {
  uint8_t value;
  return measure(bus, window, value) && ucvcom::record(value);
}

bool ucvcom::record(uint8_t value) {
  nvs_handle_t nvs;
  if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs) != ESP_OK) return false;
  VcomHistory history;
  if (!loadHistory(nvs, history)) {
    nvs_close(nvs);
    return false;
  }
  const VcomHistory previous = history;
  // Newest first; the oldest reading drops out.
  history.readings[2] = history.readings[1];
  history.readings[1] = history.readings[0];
  history.readings[0] = value;
  if (history.count < 3) ++history.count;
  const bool stored = saveHistory(nvs, previous, history);
  nvs_close(nvs);
  return stored;
}

}  // namespace freeink
