#include "UcVcom.h"

#include <nvs.h>

namespace freeink {
namespace {
constexpr char NVS_NAMESPACE[] = "freeink_epd";
constexpr char NVS_KEY[] = "vcom_dc";
constexpr uint8_t CMD_AUTO_MEASURE_VCOM = 0x80;
constexpr uint8_t CMD_VCOM_VALUE = 0x81;
// AMVT = 01 with AMVE. On a UC8279C this runs about 9.4 s; the shortest
// setting (about 4.7 s) read up to 0x03 lower on the same panel.
constexpr uint8_t AUTO_MEASURE_START = 0x11;
// Readings outside this range are failures: a timed-out measurement reads
// 0x00, the all-gates-on mode 0x04, a floating line 0xff.
constexpr uint8_t VCOM_MIN = 0x05;
constexpr uint8_t VCOM_MAX = 0x4f;
// Stored when a measurement failed, so it is not retried on every boot.
constexpr uint8_t MEASURE_FAILED = 0x00;
}  // namespace

uint8_t ucMeasuredVcomDc(EpdBus& bus, const uint8_t fallback) {
  nvs_handle_t nvs;
  if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs) != ESP_OK) return fallback;
  uint8_t vcom = MEASURE_FAILED;
  if (nvs_get_u8(nvs, NVS_KEY, &vcom) != ESP_OK) {
    bus.cmdData(CMD_AUTO_MEASURE_VCOM, &AUTO_MEASURE_START, 1);
    // waitBusy() returns at once if BUSY has not asserted yet; reading back
    // then gives 0x00 while the measurement is still running.
    const unsigned long start = millis();
    while (!bus.isBusy() && millis() - start < 50) delay(1);
    bus.waitBusy(" VCOM auto-measure");
    bus.readHalfDuplex(CMD_VCOM_VALUE, &vcom, 1);
    Serial.printf("[%lu] [EPD] VCOM auto-measure read 0x%02X\n", millis(), vcom);
    if (vcom < VCOM_MIN || vcom > VCOM_MAX) vcom = MEASURE_FAILED;
    nvs_set_u8(nvs, NVS_KEY, vcom);
    nvs_commit(nvs);
  }
  nvs_close(nvs);
  return vcom == MEASURE_FAILED ? fallback : vcom;
}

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

bool ucRecordVcomReading(EpdBus& bus) {
  const unsigned long start = millis();
  bus.cmdData(CMD_AUTO_MEASURE_VCOM, &AUTO_MEASURE_START, 1);
  while (!bus.isBusy() && millis() - start < 50) delay(1);
  bus.waitBusy(" VCOM auto-measure");
  const unsigned long runMs = millis() - start;
  uint8_t value = 0;
  bus.readHalfDuplex(CMD_VCOM_VALUE, &value, 1);
  if (!ucvcom::validReading(value, runMs)) return false;
  nvs_handle_t nvs;
  if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs) != ESP_OK) return false;
  VcomHistory history = loadHistory(nvs);
  // Newest first; the oldest reading drops out.
  history.readings[2] = history.readings[1];
  history.readings[1] = history.readings[0];
  history.readings[0] = value;
  if (history.count < 3) ++history.count;
  const bool stored = nvs_set_blob(nvs, HISTORY_KEY, &history, sizeof(history)) == ESP_OK && nvs_commit(nvs) == ESP_OK;
  nvs_close(nvs);
  return stored;
}

}  // namespace freeink
