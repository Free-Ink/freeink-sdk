#pragma once

// FreeInk SDK — SD card manager (singleton). Device-agnostic: it knows no board
// names. Two interchangeable backends behind one FsVolume& seam, so every op
// returns ordinary FsFile objects:
//   * SPI / SdFat (default).
//   * Native 4-bit SDMMC (FREEINK_SD_SDMMC, e.g. Silkscreen) — SdFat can't drive
//     SDIO, so a plain FsVolume is mounted on an esp-idf SDMMC block device
//     (src/SdmmcBlockDevice). Requires the build to set USE_BLOCK_DEVICE_INTERFACE=1.
// Boards whose SD rail needs more than a GPIO (e.g. an I2C PMIC) register their
// power-up via setPowerHook(); the manager calls it but stays device-agnostic.
// The public API is identical for both backends, so consumers are unchanged.
//
// Filenames are UTF-8: the library's build hook (inject_build_flags.py)
// forces SdFat's USE_UTF8_LONG_NAMES on for the whole build — without it,
// SdFat mangles any non-ASCII long filename into an unopenable path.

#include <BoardConfig.h>
#include <SdFat.h>
#include <WString.h>

#include <cstdint>
#include <string>
#include <vector>

#if FREEINK_SD_SDMMC
namespace freeink {
class SdmmcBlockDevice;  // native esp-idf SDMMC block device (src/SdmmcBlockDevice.h)
}
#endif

class SDCardManager {
 public:
  enum class StartupError : uint8_t {
    None,
    // The card did not answer its reset/initialization command.
    CardNotDetected,
    // A sector read or other card communication failed.
    CardCommunicationFailure,
    // The card was readable, but no supported FAT/exFAT volume mounted.
    VolumeMountFailed,
    // Initialization failed without enough evidence to classify the cause.
    Unknown,
  };

  SDCardManager();
  bool begin();
  StartupError startupError() const { return startupError_; }
  bool ready() const;
  // Returns the total card capacity in bytes. Cached at begin(); 0 if not mounted.
  uint64_t sdTotalBytes() const;
  // Returns used space in bytes, cached with a 20-second TTL (freeClusterCount
  // scans the FAT and is too slow to call on every frame). 0 if not mounted or
  // the cluster count cannot be determined.
  uint64_t sdUsedBytes();
  // Checked form: false if unmounted or the FAT scan failed; usedBytes is then 0.
  bool sdUsedBytes(uint64_t& usedBytes);
  std::vector<String> listFiles(const char* path = "/", int maxFiles = 200);
  // Read the entire file at `path` into a String. If the main path is missing,
  // convenience reads fall back to the reserved `.bak` sibling without changing
  // either file. An existing main file always takes precedence. Returns an empty
  // string on failure, including when the file is larger than 50,000 bytes.
  String readFile(const char* path);
  // Low-memory helpers:
  // Stream the file contents to a `Print` (e.g. `Serial`, or any `Print`-derived object).
  // Returns true only when every byte is accepted by `out`. Retries positive
  // short writes; returns false on a stalled write, read error, or premature EOF.
  // Uses the `.bak` fallback described by readFile() when the main path is missing.
  // On failure, `out` may already contain a prefix of the file.
  bool readFileToStream(const char* path, Print& out, size_t chunkSize = 256);
  // Read up to `bufferSize-1` bytes into `buffer`, null-terminating it. Returns bytes read.
  // Uses the `.bak` fallback described by readFile() when the main path is missing.
  size_t readFileToBuffer(const char* path, char* buffer, size_t bufferSize, size_t maxBytes = 0);
  // Write a string to `path` on the SD card, replacing any existing file only
  // once the new content is fully written. The .tmp and .bak siblings are
  // reserved for this API. Returns true on success.
  bool writeFile(const char* path, const String& content);
  // Ensure a directory exists, creating it if necessary. Returns true on success.
  bool ensureDirectoryExists(const char* path);

  FsFile open(const char* path, const oflag_t oflag = O_RDONLY) { return vol().open(path, oflag); }
  bool mkdir(const char* path, const bool pFlag = true) { return vol().mkdir(path, pFlag); }
  bool exists(const char* path) { return vol().exists(path); }
  bool remove(const char* path) { return vol().remove(path); }
  bool rmdir(const char* path) { return vol().rmdir(path); }
  bool rename(const char* path, const char* newPath) { return vol().rename(path, newPath); }
  // Finish an interrupted publication: keep a published file, or restore .bak if none was published.
  // Use only for paths owned by writeFile(), whose sidecars are reserved.
  bool recoverWrittenFile(const char* path);
  // Publish a closed, complete caller-owned temporary using the reserved .bak sibling.
  // The caller retains ownership of the temporary if publication fails.
  bool replaceFile(const char* tmpPath, const char* path);

  // Opens exactly `path`; it does not apply the convenience-read .bak fallback.
  bool openFileForRead(const char* moduleName, const char* path, FsFile& file);
  bool openFileForRead(const char* moduleName, const std::string& path, FsFile& file);
  bool openFileForRead(const char* moduleName, const String& path, FsFile& file);
  bool openFileForWrite(const char* moduleName, const char* path, FsFile& file);
  bool openFileForWrite(const char* moduleName, const std::string& path, FsFile& file);
  bool openFileForWrite(const char* moduleName, const String& path, FsFile& file);
  bool removeDir(const char* path);

  // Optional board hook to bring up SD-card power before the card is mounted, for
  // boards whose SD rail isn't a plain GPIO (e.g. behind an I2C PMIC). Called once
  // at the start of begin(). The board registers it from its own board-support
  // layer; the SD manager itself stays device-agnostic. Default: none.
  using PowerHook = void (*)();
  void setPowerHook(PowerHook hook) { _powerHook = hook; }

  // The raw block device (512-byte sector I/O) backing the volume, for exposing
  // the card over USB-MSC ("USB Transfer" mode). Null until begin() succeeds.
  // Do NOT touch the filesystem while the card is handed to the USB host.
  //
  // Both backends answer this: SDMMC boards hand back their native esp-idf
  // device, SPI boards hand back SdFat's own SdCard (SdCardInterface derives
  // from FsBlockDeviceInterface, so the card object IS a block device — no
  // second driver is needed for the SPI path).
  FsBlockDeviceInterface* rawBlockDevice();
  // End the FsVolume mount while keeping the block device alive for a raw
  // USB-MSC owner. The caller must reinitialize the manager (begin()) after the
  // owner releases the card. Returns null when unmounted or a checked volume
  // flush fails; a failed flush retains the firmware's mount.
  FsBlockDeviceInterface* detachFilesystemForRawAccess();
  // Call after checked file saves have drained all writers. Flushes volume
  // metadata without dropping the mount; failure leaves the card available.
  bool syncFilesystem();
#if FREEINK_SD_SDMMC
  // Stop the card for deep sleep: unmount the volume, stop the SDMMC host, and
  // float the bus pads so their pull-ups stop back-feeding the card's VDD net
  // through sleep. Idempotent; call only after all file users have stopped. A
  // deep-sleep wake resets the MCU and remounts through begin().
  bool shutdown();
#else
  // SPI/SdFat boards: sleep either cuts power entirely (C3 Xteink) or gates the
  // SD rail in powerDownRailsForSleep(); there is no host to stop.
  bool shutdown() { return !initialized || syncFilesystem(); }
#endif

  static SDCardManager& getInstance() { return instance; }

 private:
  static SDCardManager instance;

  bool initialized = false;
  StartupError startupError_ = StartupError::Unknown;
  PowerHook _powerHook = nullptr;

  static constexpr uint32_t USED_BYTES_CACHE_TTL_MS = 20000;
  uint64_t cachedTotalBytes = 0;
  uint64_t cachedUsedBytes = 0;
  uint32_t cachedUsedBytesAt = 0;
  bool cachedUsedBytesValid = false;
  bool cachedUsedBytesAvailable = false;

  bool openFileForReadWithBackup(const char* path, FsFile& file);

  // All filesystem ops route through one FsVolume& so the backend is swappable.
  // SPI boards: `sd` (SdFs is-a FsVolume). SDMMC boards: a bare FsVolume mounted
  // on a native esp-idf block device — both hand back ordinary FsFile objects.
#if FREEINK_SD_SDMMC
  FsVolume _vol;
  freeink::SdmmcBlockDevice* _dev = nullptr;  // owned, created in begin()
  FsVolume& vol() { return _vol; }
#else
  SdFat sd;
  FsVolume& vol() { return sd; }
#endif
};

#define SdMan SDCardManager::getInstance()
