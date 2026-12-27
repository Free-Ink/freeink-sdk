#include "SDCardManager.h"

#include <BoardConfig.h>
#include <SPI.h>
#include <driver/gpio.h>
#include <esp_task_wdt.h>

#include <cstring>
#include <new>

#include "SdmmcBlockDevice.h"  // no-op unless FREEINK_SD_SDMMC

#if FREEINK_DEVICE_PAPERMONO
#include <PaperMonoBoard.h>
#endif
#if FREEINK_DEVICE_EEGO_A4
#include <I2cBusLock.h>
#include <Wire.h>
#include <nvs.h>

// EEGO V1.1.7 binds GPIO6 to the SD switch on CW2015 boards. A missed
// gauge probe must not turn off their card. Leave the OEM binding read-only.
static bool eegoHasSdSwitch() {
  const auto& g = BoardConfig::ACTIVE.batteryGauge;
  {
    freeink::I2cBusLock lock;
    if (Wire.begin(g.i2cSda, g.i2cScl, g.i2cHz)) {
      for (int attempt = 0; attempt < 5; ++attempt) {
        if (attempt) delay(2);
        Wire.beginTransmission(g.gaugeAddr);
        if (Wire.endTransmission() == 0) return true;
      }
    }
  }
  nvs_handle_t handle;
  if (nvs_open("a4_hardware", NVS_READONLY, &handle) != ESP_OK) return false;
  uint8_t profile = 0;
  const bool bound = nvs_get_u8(handle, "power_profile", &profile) == ESP_OK;
  nvs_close(handle);
  return bound && profile == 2;
}
#endif

SDCardManager SDCardManager::instance;

#if FREEINK_SD_SDMMC
SDCardManager::SDCardManager() {}

bool SDCardManager::begin() {
  if (initialized) {
    startupError_ = StartupError::None;
    return true;
  }
  startupError_ = StartupError::Unknown;
#if FREEINK_DEVICE_METALIO_EINK4
  if (BoardConfig::isMetalioEInk4() && !freeink::metalio::ensureBooted()) return false;
#endif

  // Native SDMMC: SdFat can't drive SDIO, so mount a plain FsVolume on the esp-idf
  // SDMMC block device. FsFile from this volume is the same type the SPI path
  // returns, so the public API and consumers are unchanged.
  if (_powerHook) _powerHook();  // board brings up its SD rail (e.g. PMIC) if needed
#if FREEINK_DEVICE_PAPERMONO
  // Paper Mono's TF rail is switched by the IOE1 expander (PYB_TF_EN), not an
  // ESP GPIO, and the boot bring-up leaves it LOW. Direct call rather than the
  // weak-ref consumer hook, same as EpdBus's Paper Mono path.
  freeink::papermono::setSdPower(true);
#endif
  // The SD power-enable (sd.powerEnable) is driven by SdmmcBlockDevice itself, which
  // reproduces the OEM's timed HIGH->LOW power-cycle around each mount attempt — do
  // NOT assert it here (holding it HIGH going in breaks that reset sequence).
  if (_dev) {
    // detachFilesystemForRawAccess() intentionally keeps the host and card
    // alive for USB-MSC. Tear that session down before mounting the volume
    // again, otherwise sdmmc_host_init() rejects the second initialization.
    _dev->end();
  } else {
    _dev = new (std::nothrow) freeink::SdmmcBlockDevice();
    if (!_dev) {
      if (Serial) Serial.printf("[%lu] [SD] SDMMC block-device allocation failed\n", millis());
      return false;
    }
  }
  if (!_dev->begin(BoardConfig::ACTIVE.sdmmc)) {
    if (Serial) Serial.printf("[%lu] [SD] SDMMC init failed\n", millis());
    initialized = false;
    switch (_dev->beginError()) {
      case freeink::SdmmcBlockDevice::BeginError::CardNotDetected:
        startupError_ = StartupError::CardNotDetected;
        break;
      case freeink::SdmmcBlockDevice::BeginError::CardCommunicationFailure:
        startupError_ = StartupError::CardCommunicationFailure;
        break;
      case freeink::SdmmcBlockDevice::BeginError::None:
      case freeink::SdmmcBlockDevice::BeginError::Unknown:
      default:
        startupError_ = StartupError::Unknown;
        break;
    }
    cachedTotalBytes = 0;
    cachedUsedBytesValid = false;
    return false;
  }
  _dev->clearReadError();
  if (!_vol.begin(_dev)) {
    startupError_ = _dev->hadReadError() ? StartupError::CardCommunicationFailure : StartupError::VolumeMountFailed;
    if (Serial) {
      // Which read failed: the MBR, or the first partition's boot sector.
      static uint8_t sec[512];
      const bool mbrOk = _dev->readSector(0, sec);
      const uint32_t lba = mbrOk ? (sec[454] | sec[455] << 8 | sec[456] << 16 | uint32_t(sec[457]) << 24) : 0;
      const uint8_t type = mbrOk ? sec[450] : 0;
      const bool sig = mbrOk && sec[510] == 0x55 && sec[511] == 0xAA;
      const bool bootOk = mbrOk && lba != 0 && _dev->readSector(lba, sec);
      Serial.printf("[%lu] [SD] SDMMC volume mount failed (mbr read=%d sig=%d p1 type=0x%02X lba=%lu read=%d)\n",
                    millis(), mbrOk, sig, type, static_cast<unsigned long>(lba), bootOk);
    }
    initialized = false;
    cachedTotalBytes = 0;
    cachedUsedBytesValid = false;
    return false;
  }
  startupError_ = StartupError::None;
  if (Serial) Serial.printf("[%lu] [SD] SDMMC card mounted\n", millis());
  initialized = true;
  cachedTotalBytes = static_cast<uint64_t>(vol().clusterCount()) * vol().bytesPerCluster();
  cachedUsedBytesValid = false;
  return initialized;
}

FsBlockDeviceInterface* SDCardManager::rawBlockDevice() { return _dev; }

FsBlockDeviceInterface* SDCardManager::detachFilesystemForRawAccess() {
  if (!initialized || !_dev) return nullptr;
  if (!syncFilesystem()) return nullptr;
  _vol.end();
  initialized = false;
  cachedTotalBytes = 0;
  cachedUsedBytes = 0;
  cachedUsedBytesValid = false;
  return _dev;
}

bool SDCardManager::shutdown() {
  if (!initialized || !_dev) return true;
  if (!syncFilesystem()) return false;
  // end() only releases the mounted volume; syncFilesystem() must succeed
  // before stopping the host or changing the bus pads.
  _vol.end();
  _dev->end();  // frees the card and runs sdmmc_host_deinit()
  // sdmmc_host_deinit() leaves the bus pads in their last GPIO-matrix state:
  // CLK/CMD/D0-D3 idle high and back-feed the card's VDD net through the bus
  // pull-ups for the whole sleep (VDD measures 3.3 V with the enable gate
  // driven off). Float the pads so the net can fall; the sleep path's
  // esp_sleep_config_gpio_isolate() keeps them isolated.
  const BoardConfig::SdmmcPins& p = BoardConfig::ACTIVE.sdmmc;
  for (const int8_t pin : {p.clk, p.cmd, p.d0, p.d1, p.d2, p.d3}) {
    if (pin < 0) continue;
    const auto g = static_cast<gpio_num_t>(pin);
    gpio_set_direction(g, GPIO_MODE_INPUT);
    gpio_pullup_dis(g);
    gpio_pulldown_dis(g);
  }
  initialized = false;
  cachedTotalBytes = 0;
  cachedUsedBytes = 0;
  cachedUsedBytesValid = false;
  return true;
}
#else
SDCardManager::SDCardManager() : sd() {}

bool SDCardManager::begin() {
  startupError_ = StartupError::Unknown;
  // Profiles whose SD CS is not yet known leave it unassigned so the card stays
  // dormant — bail out before any pin is touched, or SdFat drives "pin 255" and
  // floods the log. (Native-SDMMC boards like the X4 Pro take the #if branch above.)
  if (BoardConfig::ACTIVE.sd.cs < 0) {
    if (Serial)
      Serial.printf("[%lu] [SD] SD disabled: CS unassigned in the %s profile\n", millis(), BoardConfig::ACTIVE.name);
    initialized = false;
    cachedTotalBytes = 0;
    cachedUsedBytesValid = false;
    return false;
  }

  // Pins/clock come from the runtime-active profile (board-overridable via
  // BoardConfig::ACTIVE.sd.spiHz; 0 = default). Read after device selection.
  const uint8_t SD_CS = BoardConfig::ACTIVE.sd.cs;
  const int8_t SD_SCLK = BoardConfig::ACTIVE.sd.sclk >= 0
                             ? BoardConfig::ACTIVE.sd.sclk
                             : (BoardConfig::ACTIVE.sd.separateSpi ? -1 : BoardConfig::ACTIVE.display.sclk);
  const int8_t SD_MOSI = BoardConfig::ACTIVE.sd.mosi >= 0
                             ? BoardConfig::ACTIVE.sd.mosi
                             : (BoardConfig::ACTIVE.sd.separateSpi ? -1 : BoardConfig::ACTIVE.display.mosi);
  const int8_t SD_MISO = BoardConfig::ACTIVE.sd.miso;
  const uint32_t SPI_FQ = BoardConfig::ACTIVE.sd.spiHz != 0 ? BoardConfig::ACTIVE.sd.spiHz : 40000000;

  if (_powerHook) _powerHook();  // board brings up its SD rail (e.g. PMIC) if needed

#if FREEINK_DEVICE_EEGO_A4
  // On legacy units GPIO6 must stay HIGH for the GPIO10 battery divider.
  if (BoardConfig::isEegoA4()) {
    static bool decided = false;
    const int8_t gpio6 = BoardConfig::ACTIVE.display.powerEnable;
    if (!decided && gpio6 >= 0) {
      decided = true;
      const bool switched = eegoHasSdSwitch();
      if (switched) {
        BoardConfig::ACTIVE.sd.powerEnable = gpio6;
        BoardConfig::ACTIVE.sd.powerActiveHigh = false;
        BoardConfig::ACTIVE.display.powerEnable = BoardConfig::PIN_UNASSIGNED;
      }
      if (Serial)
        Serial.printf("[%lu] [SD] EEGO A4: GPIO%d = %s\n", millis(), gpio6,
                      switched ? "SD power (active-low)" : "display enable (HIGH)");
    }
  }
#endif

  // Boards that gate the SD rail with a plain GPIO (e.g. Sticky's SD_PWR_EN on
  // GPIO10) must power it before probing. Active-high enable + a brief settle.
  // No-op when unassigned, and complements _powerHook for PMIC-gated boards.
  // gpio_hold_dis first: the sleep path holds this pin LOW and the hold survives
  // the deep-sleep wake reset; the HIGH write is a no-op until it is released.
  if (BoardConfig::ACTIVE.sd.powerEnable >= 0) {
    gpio_hold_dis(static_cast<gpio_num_t>(BoardConfig::ACTIVE.sd.powerEnable));
    pinMode(BoardConfig::ACTIVE.sd.powerEnable, OUTPUT);
    // ON level: HIGH for active-high enables, LOW for active-low ones.
    digitalWrite(BoardConfig::ACTIVE.sd.powerEnable, BoardConfig::ACTIVE.sd.powerActiveHigh ? HIGH : LOW);
    delay(BoardConfig::isOnePage() ? 80 : 25);
  }

  // Shared SPI bus: when the display controller sits on the same SCLK as the SD
  // card (e.g. M5Paper's IT8951 on 14/12/13), deselect it (CS high) before
  // probing the card. SD init runs before the display driver's begin(), so a
  // powered, never-deselected panel can drive the shared MISO and break
  // detection. Harmless when the display is on a separate bus or has no CS pin.
  if (BoardConfig::ACTIVE.display.cs >= 0 && BoardConfig::ACTIVE.display.sclk == SD_SCLK) {
    pinMode(BoardConfig::ACTIVE.display.cs, OUTPUT);
    digitalWrite(BoardConfig::ACTIVE.display.cs, HIGH);
  }

  // The sleep path latches CS deasserted on boards with no SD rail, and the hold
  // survives a reset. Release it before SdFat claims the pin, or CS is stuck
  // HIGH and the card is never selected.
  if (BoardConfig::ACTIVE.sd.cs >= 0) gpio_hold_dis(static_cast<gpio_num_t>(SD_CS));

  // A board with a dedicated SD SPI bus (separateSpi) MUST NOT reconfigure the
  // global SPI object: that bus belongs to the display, and Arduino's second
  // SPI.begin() won't remap its pins, so the panel would end up transmitting on
  // the SD pins. Give SD its own HSPI instance and leave the global SPI for the
  // display. Other boards keep sharing the global SPI as before.
  const auto classifyCardInitFailure = [this]() {
    if (!sd.card()) return StartupError::Unknown;
    const uint8_t errorCode = sd.sdErrorCode();
    if (errorCode == SD_CARD_ERROR_CMD0) return StartupError::CardNotDetected;
    return errorCode ? StartupError::CardCommunicationFailure : StartupError::Unknown;
  };
  bool cardReady = false;
  bool volumeReady = false;
#if FREEINK_MCU_S3 || FREEINK_MCU_ESP32
  if (BoardConfig::ACTIVE.sd.separateSpi && SD_SCLK >= 0 && SD_MOSI >= 0 && SD_MISO >= 0) {
    static SPIClass dedicatedSdSpi(HSPI);
    if (dedicatedSdSpi.begin(SD_SCLK, SD_MISO, SD_MOSI, SD_CS)) {
      cardReady = sd.cardBegin(SdSpiConfig(SD_CS, SHARED_SPI | USER_SPI_BEGIN, SPI_FQ, &dedicatedSdSpi));
      if (cardReady) {
        volumeReady = sd.volumeBegin();
        if (!volumeReady) {
          startupError_ = sd.sdErrorCode() ? StartupError::CardCommunicationFailure : StartupError::VolumeMountFailed;
        }
      } else {
        startupError_ = classifyCardInitFailure();
      }
    }
  } else {
#endif
    if (SD_SCLK >= 0 && SD_MOSI >= 0 && SD_MISO >= 0) {
      SPI.begin(SD_SCLK, SD_MISO, SD_MOSI, SD_CS);
    }
    // Retry cold-powered SD rails (e.g. X3 GPIO13) so slower UHS-I cards finish
    // internal power-up; non-gated boards keep a single attempt for fast missing-card detection.
    const int attempts = BoardConfig::isOnePage() ? 5 : (BoardConfig::ACTIVE.sd.powerEnable >= 0 ? 3 : 1);
    for (int attempt = 0; attempt < attempts; ++attempt) {
      cardReady = sd.cardBegin(SdSpiConfig(SD_CS, SHARED_SPI, SPI_FQ));
      if (cardReady) {
        volumeReady = sd.volumeBegin();
        if (!volumeReady) {
          startupError_ = sd.sdErrorCode() ? StartupError::CardCommunicationFailure : StartupError::VolumeMountFailed;
        }
      } else {
        startupError_ = classifyCardInitFailure();
      }
      if (volumeReady || attempt + 1 == attempts) break;
      delay(80);
    }
#if FREEINK_MCU_S3 || FREEINK_MCU_ESP32
  }
#endif

  if (!volumeReady) {
    if (Serial) {
      const char* reason = "SD initialization failed";
      switch (startupError_) {
        case StartupError::CardNotDetected:
          reason = "card did not respond";
          break;
        case StartupError::CardCommunicationFailure:
          reason = "card communication failed";
          break;
        case StartupError::VolumeMountFailed:
          reason = "volume mount failed";
          break;
        case StartupError::None:
        case StartupError::Unknown:
        default:
          break;
      }
      Serial.printf("[%lu] [SD] %s (err=0x%02X data=0x%02X cs=%d sclk=%d miso=%d mosi=%d clk=%luHz)\n", millis(),
                    reason, sd.sdErrorCode(), sd.sdErrorData(), SD_CS, SD_SCLK, SD_MISO, SD_MOSI,
                    (unsigned long)SPI_FQ);
    }
    initialized = false;
    cachedTotalBytes = 0;
    cachedUsedBytesValid = false;
  } else {
    startupError_ = StartupError::None;
    if (Serial) Serial.printf("[%lu] [SD] SD card detected\n", millis());
    initialized = true;
    cachedTotalBytes = static_cast<uint64_t>(vol().clusterCount()) * vol().bytesPerCluster();
    cachedUsedBytesValid = false;
  }

  return initialized;
}

// SdFat's card object already IS a block device: with USE_BLOCK_DEVICE_INTERFACE
// (or HAS_SDIO_CLASS) set, SdSpiCard derives from FsBlockDeviceInterface and
// implements the same readSector(s)/writeSector(s) contract SdmmcBlockDevice
// does. So the SPI path needs no second driver for USB-MSC — it only needs the
// volume dropped while the card session stays up.
//
// Without that option SdSpiCard is a plain concrete class with no such base, so
// there is nothing to hand out. The build hook (inject_build_flags.py) turns the
// option on whenever FREEINK_CAP_USB_MSC is set, so the stubs below are what a
// board that never asked for USB Drive links.
#if USE_BLOCK_DEVICE_INTERFACE || HAS_SDIO_CLASS

FsBlockDeviceInterface* SDCardManager::rawBlockDevice() { return initialized ? sd.card() : nullptr; }

FsBlockDeviceInterface* SDCardManager::detachFilesystemForRawAccess() {
  if (!initialized) return nullptr;
  auto* const card = sd.card();
  if (!card) return nullptr;
  if (!syncFilesystem()) return nullptr;
  // FsVolume::end() ONLY — deliberately not sd.end(), which would also call
  // SdCard::end() and tear down the card session the USB host is about to read
  // through. The card stays initialized and selected; remounting later goes
  // back through begin(), whose sd.begin() re-runs SdCard::begin() on the same
  // (factory-owned, statically allocated) card object.
  sd.FsVolume::end();
  initialized = false;
  cachedTotalBytes = 0;
  cachedUsedBytes = 0;
  cachedUsedBytesValid = false;
  return card;
}

#else  // USE_BLOCK_DEVICE_INTERFACE || HAS_SDIO_CLASS

FsBlockDeviceInterface* SDCardManager::rawBlockDevice() { return nullptr; }
FsBlockDeviceInterface* SDCardManager::detachFilesystemForRawAccess() { return nullptr; }

#endif  // USE_BLOCK_DEVICE_INTERFACE || HAS_SDIO_CLASS
#endif  // FREEINK_SD_SDMMC

bool SDCardManager::syncFilesystem() {
  if (!initialized) return false;
  // FsFile stores the root handle inline. Its sync() reaches the mounted
  // FAT/exFAT volume cache, unlike FsVolume::end(), which only forgets it.
  FsFile root;
  if (!root.openRoot(&vol())) {
    if (Serial) Serial.printf("[%lu] [SD] Could not open volume for sync\n", millis());
    return false;
  }
  const bool synced = root.sync();
  const bool closed = root.close();
  if ((!synced || !closed) && Serial)
    Serial.printf("[%lu] [SD] Volume sync failed; keeping filesystem mounted\n", millis());
  return synced && closed;
}

bool SDCardManager::ready() const { return initialized; }

std::vector<String> SDCardManager::listFiles(const char* path, const int maxFiles) {
  std::vector<String> ret;
  if (!initialized) {
    if (Serial) Serial.printf("[%lu] [SD] not initialized, returning empty list\n", millis());
    return ret;
  }

  auto root = vol().open(path);
  if (!root) {
    if (Serial) Serial.printf("[%lu] [SD] Failed to open directory\n", millis());
    return ret;
  }
  if (!root.isDirectory()) {
    if (Serial) Serial.printf("[%lu] [SD] Path is not a directory\n", millis());
    root.close();
    return ret;
  }

  int count = 0;
  char name[128];
  for (auto f = root.openNextFile(); f && count < maxFiles; f = root.openNextFile()) {
    if (f.isDirectory()) {
      f.close();
      continue;
    }
    if (f.getName(name, sizeof(name))) ret.emplace_back(name);  // 0 = name longer than the buffer
    f.close();
    count++;
  }
  root.close();
  return ret;
}

String SDCardManager::readFile(const char* path) {
  if (!initialized) {
    if (Serial) Serial.printf("[%lu] [SD] not initialized; cannot read file\n", millis());
    return {""};
  }

  FsFile f;
  if (!openFileForReadWithBackup(path, f)) {
    return {""};
  }

  // A whole file in RAM is bounded. A larger file fails instead of coming back
  // cut short: a partial file parses as corrupt, or worse, as valid.
  constexpr size_t maxSize = 50000;
  String content;
  const uint64_t size = f.size();
  if (size > maxSize) {
    if (Serial)
      Serial.printf("[%lu] [SD] %s is too large for readFile (%u bytes)\n", millis(), path,
                    static_cast<unsigned>(size));
    f.close();
    return content;
  }
  if (size > 0 && !content.reserve(static_cast<unsigned int>(size))) {
    if (Serial)
      Serial.printf("[%lu] [SD] out of memory reading %s (%u bytes)\n", millis(), path, static_cast<unsigned>(size));
    f.close();
    return content;
  }
  // Block reads into the reserved String: appending byte by byte reallocated as it grew.
  char buf[256];
  int n;
  while ((n = f.read(buf, sizeof(buf))) > 0) {
    content.concat(buf, static_cast<unsigned int>(n));
  }
  f.close();
  return content;
}

bool SDCardManager::readFileToStream(const char* path, Print& out, const size_t chunkSize) {
  if (!initialized) {
    if (Serial) Serial.println("SDCardManager: not initialized; cannot read file");
    return false;
  }

  FsFile f;
  if (!openFileForReadWithBackup(path, f)) {
    return false;
  }

  constexpr size_t localBufSize = 256;
  uint8_t buf[localBufSize];
  const size_t toRead = (chunkSize == 0) ? localBufSize : (chunkSize < localBufSize ? chunkSize : localBufSize);

  // A big file streams for longer than the task watchdog allows, and nothing in
  // this loop ever blocks long enough for the caller to feed it. Measured on a
  // LilyGo T5 S3 Pro, 2026-09-06: a 733 kB file served over WebDAV reset the
  // board 16 s into the transfer, 545 kB of it already delivered, with
  // `task_wdt: - loopTask (CPU 1)` and this function in the backtrace.
  //
  // The yield belongs here rather than in the caller, which sees one call and
  // has no place to put it. Budgeted by time, not per chunk: chunks are 256
  // bytes, so that file is ~2900 iterations and a tick of delay on each would
  // add ~2.9 s to every large read. Every 100 ms costs ~160 ms in total.
  //
  // `esp_task_wdt_reset()` is what actually feeds the watchdog -- `vTaskDelay`
  // does not -- but it logs an error when the calling task is not subscribed,
  // so ask once, quietly, instead of on every pass.
  constexpr uint32_t yieldIntervalMs = 100;
  const bool watchdogWatchesThisTask = (esp_task_wdt_status(nullptr) == ESP_OK);
  uint32_t lastYieldMs = millis();

  uint64_t remaining = f.fileSize();
  while (remaining > 0) {
    const size_t want = remaining < toRead ? static_cast<size_t>(remaining) : toRead;
    const int r = f.read(buf, want);
    if (r <= 0) {
      if (Serial) Serial.printf("SDCardManager: incomplete read of %s\n", path);
      f.close();
      return false;
    }

    const size_t count = static_cast<size_t>(r);
    size_t sent = 0;
    while (sent < count) {
      const size_t written = out.write(buf + sent, count - sent);
      if (written == 0 || written > count - sent) {
        if (Serial) Serial.printf("SDCardManager: incomplete write while streaming %s\n", path);
        f.close();
        return false;
      }
      sent += written;

      if (millis() - lastYieldMs >= yieldIntervalMs) {
        if (watchdogWatchesThisTask) {
          esp_task_wdt_reset();
        }
        vTaskDelay(1);  // let every other task on this core run
        lastYieldMs = millis();
      }
    }
    remaining -= count;
  }

  f.close();
  return true;
}

size_t SDCardManager::readFileToBuffer(const char* path, char* buffer, const size_t bufferSize, const size_t maxBytes) {
  if (!buffer || bufferSize == 0) return 0;
  if (!initialized) {
    if (Serial) Serial.println("SDCardManager: not initialized; cannot read file");
    buffer[0] = '\0';
    return 0;
  }

  FsFile f;
  if (!openFileForReadWithBackup(path, f)) {
    buffer[0] = '\0';
    return 0;
  }

  const size_t maxToRead = (maxBytes == 0) ? (bufferSize - 1) : min(maxBytes, bufferSize - 1);
  size_t total = 0;

  while (f.available() && total < maxToRead) {
    constexpr size_t chunk = 64;
    const size_t want = maxToRead - total;
    const size_t readLen = (want < chunk) ? want : chunk;
    const int r = f.read(buffer + total, readLen);
    if (r > 0) {
      total += static_cast<size_t>(r);
    } else {
      break;
    }
  }

  buffer[total] = '\0';
  f.close();
  return total;
}

bool SDCardManager::recoverWrittenFile(const char* path) {
  if (!initialized || !path) return false;
  const String backup = String(path) + ".bak";
  if (backup.length() != strlen(path) + 4) return false;
  if (!vol().exists(backup.c_str())) return true;
  // A main file next to the backup was renamed from a synced temporary, so it is complete and newer.
  if (vol().exists(path) ? !vol().remove(backup.c_str()) : !vol().rename(backup.c_str(), path)) {
    if (Serial) Serial.printf("[%lu] [SD] Could not recover saved file: %s\n", millis(), path);
    return false;
  }
  return true;
}

bool SDCardManager::replaceFile(const char* tmpPath, const char* path) {
  if (!recoverWrittenFile(path)) return false;
  const String backup = String(path) + ".bak";
  if (backup.length() != strlen(path) + 4) return false;
  const bool previous = vol().exists(path);
  if (previous && !vol().rename(path, backup.c_str())) return false;
  if (!vol().rename(tmpPath, path)) {
    if (previous) recoverWrittenFile(path);
    return false;
  }
  if (previous && !vol().remove(backup.c_str())) {
    if (!vol().remove(path) || !vol().rename(backup.c_str(), path)) {
      if (Serial) Serial.printf("[%lu] [SD] Could not restore previous file: %s\n", millis(), path);
    }
    return false;
  }
  return true;
}

bool SDCardManager::writeFile(const char* path, const String& content) {
  if (!recoverWrittenFile(path)) return false;
  const String tmp = String(path) + ".tmp";
  if (tmp.length() != strlen(path) + 4) return false;
  FsFile f;
  if (!openFileForWrite("SD", tmp.c_str(), f)) {
    if (Serial) Serial.printf("Failed to open file for write: %s\n", tmp.c_str());
    return false;
  }
  const bool complete = f.print(content) == content.length();
  const bool synced = complete && f.sync();
  const bool closed = f.close();
  if (!synced || !closed) {
    if (Serial) Serial.printf("Could not finish write, keeping previous %s\n", path);
    if (!vol().remove(tmp.c_str()) && vol().exists(tmp.c_str()) && Serial) {
      Serial.printf("[%lu] [SD] Could not remove incomplete temporary file: %s\n", millis(), tmp.c_str());
    }
    return false;
  }
  if (!replaceFile(tmp.c_str(), path)) {
    if (!vol().remove(tmp.c_str()) && vol().exists(tmp.c_str()) && Serial) {
      Serial.printf("[%lu] [SD] Could not remove temporary file after failed replacement: %s\n", millis(), tmp.c_str());
    }
    if (Serial) Serial.printf("Could not publish write for %s\n", path);
    return false;
  }
  return true;
}

bool SDCardManager::ensureDirectoryExists(const char* path) {
  if (!initialized) {
    if (Serial) Serial.println("SDCardManager: not initialized; cannot create directory");
    return false;
  }

  if (vol().exists(path)) {
    FsFile dir = vol().open(path);
    if (dir && dir.isDirectory()) {
      dir.close();
      return true;
    }
    dir.close();
  }

  if (vol().mkdir(path)) {
    return true;
  }
  if (Serial) Serial.printf("Failed to create directory: %s\n", path);
  return false;
}

bool SDCardManager::openFileForRead(const char* moduleName, const char* path, FsFile& file) {
  file = vol().open(path, O_RDONLY);
  if (!file) {
    if (Serial) Serial.printf("[%lu] [%s] Failed to open file for reading: %s\n", millis(), moduleName, path);
    return false;
  }
  return true;
}

bool SDCardManager::openFileForReadWithBackup(const char* path, FsFile& file) {
  if (!path) return false;
  file = vol().open(path, O_RDONLY);
  if (file) return true;
  if (!vol().exists(path)) {
    const String backup = String(path) + ".bak";
    if (backup.length() == strlen(path) + 4) {
      file = vol().open(backup.c_str(), O_RDONLY);
      if (file) return true;
    }
  }
  if (Serial) Serial.printf("[%lu] [SD] Failed to open file for reading: %s\n", millis(), path);
  return false;
}

bool SDCardManager::openFileForRead(const char* moduleName, const std::string& path, FsFile& file) {
  return openFileForRead(moduleName, path.c_str(), file);
}

bool SDCardManager::openFileForRead(const char* moduleName, const String& path, FsFile& file) {
  return openFileForRead(moduleName, path.c_str(), file);
}

bool SDCardManager::openFileForWrite(const char* moduleName, const char* path, FsFile& file) {
  file = vol().open(path, O_RDWR | O_CREAT | O_TRUNC);
  if (!file) {
    if (Serial) Serial.printf("[%lu] [%s] Failed to open file for writing: %s\n", millis(), moduleName, path);
    return false;
  }
  return true;
}

bool SDCardManager::openFileForWrite(const char* moduleName, const std::string& path, FsFile& file) {
  return openFileForWrite(moduleName, path.c_str(), file);
}

bool SDCardManager::openFileForWrite(const char* moduleName, const String& path, FsFile& file) {
  return openFileForWrite(moduleName, path.c_str(), file);
}

uint64_t SDCardManager::sdTotalBytes() const { return cachedTotalBytes; }

uint64_t SDCardManager::sdUsedBytes() {
  uint64_t usedBytes = 0;
  sdUsedBytes(usedBytes);
  return usedBytes;
}

bool SDCardManager::sdUsedBytes(uint64_t& usedBytes) {
  usedBytes = 0;
  if (!initialized) return false;
  const uint32_t now = millis();
  if (!cachedUsedBytesValid || (now - cachedUsedBytesAt) >= USED_BYTES_CACHE_TTL_MS) {
    const int32_t freeClusters = vol().freeClusterCount();
    const uint64_t clusterCount = vol().clusterCount();
    cachedUsedBytesAvailable = freeClusters >= 0;
    if (!cachedUsedBytesAvailable) {
      if (Serial) Serial.printf("[%lu] [SD] Failed to count free clusters\n", millis());
      cachedUsedBytes = 0;
    } else {
      const uint64_t cappedFree =
          (static_cast<uint64_t>(freeClusters) > clusterCount) ? clusterCount : static_cast<uint64_t>(freeClusters);
      cachedUsedBytes = (clusterCount - cappedFree) * vol().bytesPerCluster();
    }
    cachedUsedBytesValid = true;
    cachedUsedBytesAt = now;
  }
  usedBytes = cachedUsedBytes;
  return cachedUsedBytesAvailable;
}

bool SDCardManager::removeDir(const char* path) {
  auto dir = vol().open(path);
  if (!dir) {
    return false;
  }
  if (!dir.isDirectory()) {
    return false;
  }

  auto file = dir.openNextFile();
  char name[128];
  while (file) {
    String filePath = path;
    if (!filePath.endsWith("/")) {
      filePath += "/";
    }
    // SdFat yields "" for a name longer than the buffer; recursing on "dir/"
    // would reopen this directory forever.
    if (file.getName(name, sizeof(name)) == 0) return false;
    filePath += name;

    if (file.isDirectory()) {
      if (!removeDir(filePath.c_str())) {
        return false;
      }
    } else {
      if (!vol().remove(filePath.c_str())) {
        return false;
      }
    }
    file = dir.openNextFile();
  }

  return vol().rmdir(path);
}
