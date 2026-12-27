// The production SdmmcBlockDevice over a fake ESP-IDF card (stubs/sdmmc_cmd.h).
#include <sdmmc_cmd.h>

#include <cassert>
#include <cstdint>
#include <cstdio>

#include "../../src/SdmmcBlockDevice.h"

int main() {
  freeink::SdmmcBlockDevice device;
  assert(device.begin(BoardConfig::ACTIVE.sdmmc));
  assert(!device.hadReadError());

  // SdFat walks a folder one sector at a time: sixteen of them cost two card commands.
  uint8_t sector[512];
  fakeSdmmc::reads = 0;
  for (unsigned s = 40; s < 56; ++s) {
    assert(device.readSector(s, sector));
    assert(sector[0] == s && sector[511] == s);
  }
  assert(fakeSdmmc::reads == 2);

  // A write reuses the bounce buffer, so a sector the window held is read from the card again.
  assert(device.writeSector(48, sector));
  fakeSdmmc::reads = 0;
  assert(device.readSector(49, sector) && sector[0] == 49);
  assert(fakeSdmmc::reads == 1);
  assert(!device.hadReadError());

  // SDCardManager::begin() tells a card that stops answering from a volume that does not mount by this flag, and
  // SdFat mounts through single-sector reads, the ones the read-ahead serves.
  fakeSdmmc::readsFail = true;
  assert(!device.readSector(100, sector));
  assert(device.hadReadError());

  device.clearReadError();
  uint8_t sectors[2 * 512];
  assert(!device.readSectors(200, sectors, 2));
  assert(device.hadReadError());

  // A sector already in the read-ahead window is served without the card.
  fakeSdmmc::readsFail = false;
  device.clearReadError();
  assert(device.readSector(300, sector));
  fakeSdmmc::readsFail = true;
  assert(device.readSector(301, sector) && sector[0] == (301 & 0xFF));
  assert(!device.hadReadError());

  device.end();
  puts("SDMMC block device read-ahead and read-error tests passed");
  return 0;
}
