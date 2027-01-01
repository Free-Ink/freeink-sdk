#include "SdmmcBlockDevice.h"

#if FREEINK_SD_SDMMC

#include <Arduino.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/sdmmc_host.h"
#include "esp_heap_caps.h"
#include "esp_memory_utils.h"
#include "sdmmc_cmd.h"

namespace freeink {

bool SdmmcBlockDevice::begin(const BoardConfig::SdmmcPins& pins) {
  _readError = false;
  _beginError = BeginError::Unknown;
  if (pins.busWidth == 0) return false;
  // The sleep path may hold the bus pads (Picco); a held pad ignores the slot setup.
  for (const int8_t pin : {pins.clk, pins.cmd, pins.d0, pins.d1, pins.d2, pins.d3}) {
    if (pin >= 0) gpio_hold_dis(static_cast<gpio_num_t>(pin));
  }

#if FREEINK_DEVICE_METALIO_EINK4
  if (BoardConfig::isMetalioEInk4()) {
    // Vendor InitializeSdCard(): DAT3/CD must stay high during CMD0 even in
    // 1-bit mode. GPIO46 has a reset pull-down and isn't touched by the slot
    // driver when d3 is NC. Keep it INPUT, never add it as an SDMMC output.
    gpio_hold_dis(static_cast<gpio_num_t>(metalio::SD_DAT3_GPIO));
    gpio_config_t dat3 = {};
    dat3.pin_bit_mask = uint64_t(1) << metalio::SD_DAT3_GPIO;
    dat3.mode = GPIO_MODE_INPUT;
    dat3.pull_up_en = GPIO_PULLUP_ENABLE;
    dat3.pull_down_en = GPIO_PULLDOWN_DISABLE;
    dat3.intr_type = GPIO_INTR_DISABLE;
    const esp_err_t err = gpio_config(&dat3);
    if (err != ESP_OK) {
      if (Serial) Serial.printf("[%lu] [SD] Metalio DAT3 pull-up failed: %s\n", millis(), esp_err_to_name(err));
      return false;
    }
    delay(1);
    if (Serial)
      Serial.printf("[%lu] [SD] Metalio DAT3/CD GPIO46=%d (expected 1)\n", millis(),
                    gpio_get_level(static_cast<gpio_num_t>(metalio::SD_DAT3_GPIO)));
  }
#endif

  // Host config matches the OEM (recovered from app1's mountSD via Ghidra): full
  // default capability flags (0x37) with the actual width selected via slot.width
  // only, and the data clock at 40 MHz. The read timeouts we chased earlier were a
  // mount-sequencing problem, not a clock-margin one — see the retry loop below.
  sdmmc_host_t host = SDMMC_HOST_DEFAULT();
  host.max_freq_khz = SDMMC_FREQ_HIGHSPEED;  // 40 MHz (SDMMC_FREQ_DEFAULT is 20 MHz)

  // Slot pin map. The ESP32-S3 routes SDMMC through the GPIO matrix, so the data
  // and clock/command lines are assignable (unlike the classic ESP32's fixed slot).
  sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
  slot.width = pins.busWidth;
  slot.clk = static_cast<gpio_num_t>(pins.clk);
  slot.cmd = static_cast<gpio_num_t>(pins.cmd);
  slot.d0 = static_cast<gpio_num_t>(pins.d0);
  slot.d1 = static_cast<gpio_num_t>(pins.d1);
  slot.d2 = static_cast<gpio_num_t>(pins.d2);
  slot.d3 = static_cast<gpio_num_t>(pins.d3);
  slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;

  if (sdmmc_host_init() != ESP_OK) return false;
  if (sdmmc_host_init_slot(host.slot, &slot) != ESP_OK) {
    sdmmc_host_deinit();
    return false;
  }

  // NOTE: we used to force gpio_pullup_en() on CMD/DAT0 here (the slot's
  // INTERNAL_PULLUP flag doesn't always engage on GPIO-matrix SDMMC pins). It proved
  // redundant once the GPIO5 power-cycle below was in place — old-batch units mount
  // fine without it — and it deviated from the OEM (slot flag only), a suspected
  // cause of "no card in" on newer socket revisions. Removed.

  auto* card = static_cast<sdmmc_card_t*>(malloc(sizeof(sdmmc_card_t)));
  if (!card) {
    sdmmc_host_deinit();
    return false;
  }
  // SD power/enable pin (sd.powerEnable: GPIO5 on X4 Pro, GPIO6 on X4C).
  // OEM mountSD pulses it
  // HIGH→LOW before each attempt and runs the card with the pin held LOW; it is an
  // active-LOW enable that gates the card's data path, not a one-shot rail. Confirmed
  // on hardware: pulsing then holding LOW mounts reliably, whereas driving it HIGH
  // after init breaks every block read with 0x107.
  const int8_t sdPwr = BoardConfig::ACTIVE.sd.powerEnable;
  if (sdPwr >= 0) {
    gpio_hold_dis(static_cast<gpio_num_t>(sdPwr));
    pinMode(sdPwr, OUTPUT);
  }
  // Keep one DMA-capable bounce buffer for PSRAM/unaligned block I/O and the
  // single-sector read-ahead window. Prefer 16 KiB (32 sectors) so multi-sector
  // PSRAM transfers issue 4x fewer SDMMC commands, falling back to the 4 KiB
  // read-ahead minimum if internal DMA RAM is tight.
  _dmaBufferSectors = kMaxTransferSectors;
  _dmaBuffer =
      static_cast<uint8_t*>(heap_caps_malloc(kSectorSize * _dmaBufferSectors, MALLOC_CAP_DMA | MALLOC_CAP_8BIT));
  if (!_dmaBuffer && _dmaBufferSectors > SectorReadAhead::kSectors) {
    _dmaBufferSectors = SectorReadAhead::kSectors;
    _dmaBuffer =
        static_cast<uint8_t*>(heap_caps_malloc(kSectorSize * _dmaBufferSectors, MALLOC_CAP_DMA | MALLOC_CAP_8BIT));
  }
  if (!_dmaBuffer) {
    _dmaBufferSectors = 0;
    free(card);
    sdmmc_host_deinit();
    return false;
  }

  // Retry the WHOLE mount — init AND a real sector-0 read — power-cycling the
  // configured gate before
  // each attempt, mirroring the OEM mountSD. Retrying only card_init leaves SdFat's
  // first (un-retried) block read to hit a still-marginal data path and fail with
  // 0x107; validating a real read here means _card is only published once genuine
  // block I/O works, and the gate is left in the exact LOW state that read succeeded under.
  esp_err_t mountErr = ESP_FAIL;
  bool lastFailureWasCardInit = false;
  for (int attempt = 0; attempt < 4; attempt++) {
    if (sdPwr >= 0 && BoardConfig::ACTIVE.sd.powerCycleOnMount) {
      digitalWrite(sdPwr, HIGH);
      delay(80);
      digitalWrite(sdPwr, LOW);  // run with the enable held LOW
      delay(120);
    } else if (sdPwr >= 0) {
      digitalWrite(sdPwr, BoardConfig::ACTIVE.sd.powerActiveHigh ? HIGH : LOW);  // keep the rail on
    }
    esp_err_t e = sdmmc_card_init(&host, card);
    if (e != ESP_OK && card->csd.capacity == 0) {
      mountErr = e;  // failed before CSD — nothing to read; power-cycle and retry
      lastFailureWasCardInit = true;
      continue;
    }
    // CSD is valid (capacity known); prove real block I/O before committing.
    e = sdmmc_read_sectors(card, _dmaBuffer, 0, 1);
    mountErr = e;
    lastFailureWasCardInit = false;
    if (e == ESP_OK) break;
  }
  if (mountErr != ESP_OK) {
    _beginError = lastFailureWasCardInit ? BeginError::CardNotDetected : BeginError::CardCommunicationFailure;
    if (Serial) Serial.printf("[%lu] [SD] SDMMC mount failed after retries: %s\n", millis(), esp_err_to_name(mountErr));
    heap_caps_free(_dmaBuffer);
    _dmaBuffer = nullptr;
    _dmaBufferSectors = 0;
    free(card);
    sdmmc_host_deinit();
    return false;
  }
  _card = card;
  _readAhead.invalidate();  // a new bounce buffer holds no window yet
  return true;
}

void SdmmcBlockDevice::end() {
  _readAhead.invalidate();
  if (_card) {
    free(_card);
    _card = nullptr;
    sdmmc_host_deinit();
  }
  if (_dmaBuffer) {
    heap_caps_free(_dmaBuffer);
    _dmaBuffer = nullptr;
  }
  _dmaBufferSectors = 0;
}

// esp-idf SDMMC uses DMA, which requires the transfer buffer to be in DMA-capable
// internal RAM and word-aligned. SdFat's cache buffers aren't guaranteed to be
// (PSRAM / arbitrary alignment), which makes sdmmc_read/write_sectors fail. Bounce
// through a DMA-capable buffer. (heap_caps_aligned_alloc via MALLOC_CAP_DMA.)
bool SdmmcBlockDevice::readSectors(Sector_t sector, uint8_t* dst, size_t ns) {
  if (!_card || !_dmaBuffer || !dst || ns == 0) return false;
  if (ns == 1) {
    auto* const card = static_cast<sdmmc_card_t*>(_card);
    const bool ok =
        _readAhead.read(static_cast<uint32_t>(sector), dst, static_cast<uint32_t>(sectorCount()), _dmaBuffer,
                        [card](const uint32_t first, uint8_t* to, const uint32_t count) {
                          return sdmmc_read_sectors(card, to, first, count) == ESP_OK;
                        });
    // SdFat mounts through single-sector reads, and SDCardManager::begin() tells a card
    // that does not answer from a volume that does not mount by this flag.
    if (!ok) _readError = true;
    return ok;
  }
  if (esp_ptr_dma_capable(dst) && (reinterpret_cast<uintptr_t>(dst) & 3u) == 0) {
    // Word-aligned internal DMA RAM can stream straight from SDMMC without
    // bouncing through _dmaBuffer (and leaves the single-sector read-ahead intact).
    while (ns > 0) {
      const size_t count = ns > kMaxDirectDmaSectors ? kMaxDirectDmaSectors : ns;
      if (sdmmc_read_sectors(static_cast<sdmmc_card_t*>(_card), dst, sector, count) != ESP_OK) {
        _readError = true;
        return false;
      }
      sector += count;
      dst += count * kSectorSize;
      ns -= count;
    }
    return true;
  }
  _readAhead.invalidate();  // the loop below reuses the buffer the window is kept in
  while (ns > 0) {
    const size_t count = ns > _dmaBufferSectors ? _dmaBufferSectors : ns;
    const size_t bytes = count * kSectorSize;
    if (sdmmc_read_sectors(static_cast<sdmmc_card_t*>(_card), _dmaBuffer, sector, count) != ESP_OK) {
      _readError = true;
      return false;
    }
    memcpy(dst, _dmaBuffer, bytes);
    sector += count;
    dst += bytes;
    ns -= count;
  }
  return true;
}

bool SdmmcBlockDevice::writeSectors(Sector_t sector, const uint8_t* src, size_t ns) {
  if (!_card || !_dmaBuffer || !src || ns == 0) return false;
  _readAhead.invalidate();  // the buffer is reused, and the sectors written may be in the window
  if (ns > 1 && esp_ptr_dma_capable(src) && (reinterpret_cast<uintptr_t>(src) & 3u) == 0) {
    while (ns > 0) {
      const size_t count = ns > kMaxDirectDmaSectors ? kMaxDirectDmaSectors : ns;
      if (sdmmc_write_sectors(static_cast<sdmmc_card_t*>(_card), src, sector, count) != ESP_OK) return false;
      sector += count;
      src += count * kSectorSize;
      ns -= count;
    }
    return true;
  }
  while (ns > 0) {
    const size_t count = ns > _dmaBufferSectors ? _dmaBufferSectors : ns;
    const size_t bytes = count * kSectorSize;
    memcpy(_dmaBuffer, src, bytes);
    if (sdmmc_write_sectors(static_cast<sdmmc_card_t*>(_card), _dmaBuffer, sector, count) != ESP_OK) return false;
    sector += count;
    src += bytes;
    ns -= count;
  }
  return true;
}

Sector_t SdmmcBlockDevice::sectorCount() {
  return _card ? static_cast<Sector_t>(static_cast<sdmmc_card_t*>(_card)->csd.capacity) : 0;
}

}  // namespace freeink

#endif  // FREEINK_SD_SDMMC
