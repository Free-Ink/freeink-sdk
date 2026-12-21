// Declaration stub of SdFat 2.3's SdFat.h for tools/test/build_matrix.py (compiles, never links). It declares
// the part of FsVolume, FsFile and FsBlockDeviceInterface the SDK's public headers use, with SdFat's own
// signatures (src/FsLib/FsVolume.h, src/FsLib/FsFile.h, src/common/FsBlockDeviceInterface.h); SdFat is SdFs,
// as in SdFat's default SDFAT_FILE_TYPE 3.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "Arduino.h"

typedef int oflag_t;
typedef uint32_t Sector_t;
#define O_RDONLY 0X00
#define O_WRONLY 0X01
#define O_RDWR 0X02
#define O_APPEND 0X08
#define O_CREAT 0x10
#define O_TRUNC 0x20
#define O_EXCL 0x40

class FsBlockDeviceInterface {
 public:
  virtual ~FsBlockDeviceInterface() {}
  virtual void end() {}
  virtual bool isBusy() = 0;
  virtual bool readSector(Sector_t sector, uint8_t *dst) = 0;
  virtual bool readSectors(Sector_t sector, uint8_t *dst, size_t ns) = 0;
  virtual Sector_t sectorCount() = 0;
  virtual bool syncDevice() = 0;
  virtual bool writeSector(Sector_t sector, const uint8_t *src) = 0;
  virtual bool writeSectors(Sector_t sector, const uint8_t *src, size_t ns) = 0;
};

class FsVolume;

class FsFile : public Stream {
 public:
  FsFile();
  FsFile(const char *path, oflag_t oflag = O_RDONLY);
  operator bool() const;
  int available() override;
  bool close();
  uint64_t curPosition() const;
  uint64_t fileSize() const;
  void flush() override;
  size_t getName(char *name, size_t len);
  bool isDir() const;
  bool isOpen() const;
  bool open(const char *path, oflag_t oflag = O_RDONLY);
  FsFile openNextFile(oflag_t oflag = O_RDONLY);
  int peek() override;
  int read() override;
  int read(void *buf, size_t count);
  bool seek(uint64_t pos);
  bool seekCur(int64_t offset);
  bool seekSet(uint64_t pos);
  uint64_t size() const;
  bool sync();
  bool truncate(uint64_t length);
  size_t write(uint8_t b) override;
  size_t write(const void *buf, size_t count);
  using Print::write;
};

class FsVolume {
 public:
  FsVolume();
  bool begin(FsBlockDeviceInterface *blockDev, bool setCwv = true, uint8_t part = 1, uint32_t volStart = 0);
  void end();
  bool exists(const char *path);
  uint32_t clusterCount() const;
  uint32_t bytesPerCluster() const;
  int32_t freeClusterCount() const;
  bool mkdir(const char *path, bool pFlag = true);
  FsFile open(const char *path, oflag_t oflag = O_RDONLY);
  bool remove(const char *path);
  bool rename(const char *oldPath, const char *newPath);
  bool rmdir(const char *path);
};

class SdSpiConfig {
 public:
  SdSpiConfig(uint8_t cs, uint8_t opt, uint32_t maxSpeed);
};

class SdCardInterface : public FsBlockDeviceInterface {};

class SdFs : public FsVolume {
 public:
  bool begin(SdSpiConfig spiConfig);
  SdCardInterface *card();
};
typedef SdFs SdFat;
