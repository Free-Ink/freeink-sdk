// The production SdmmcBlockDevice over a fake ESP-IDF card (stubs/sdmmc_cmd.h).
#include <esp_heap_caps.h>
#include <esp_memory_utils.h>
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
  alignas(4) uint8_t sector[512];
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

  // Aligned DMA-capable multi-sector reads bypass the bounce buffer and preserve the read-ahead window.
  alignas(4) uint8_t directBuf[40 * 512];
  fakeSdmmc::dmaCapable = true;
  fakeSdmmc::reads = 0;
  assert(device.readSectors(100, directBuf, 40));
  assert(fakeSdmmc::reads == 1 && fakeSdmmc::lastReadDst == directBuf && fakeSdmmc::lastReadCount == 40);
  assert(directBuf[0] == 100 && directBuf[39 * 512] == 139);
  // Sector 50 is still in the read-ahead window seeded at 49 above.
  fakeSdmmc::reads = 0;
  assert(device.readSector(50, sector) && sector[0] == 50);
  assert(fakeSdmmc::reads == 0);

  // Aligned DMA-capable multi-sector writes also bypass the bounce buffer.
  fakeSdmmc::writes = 0;
  assert(device.writeSectors(200, directBuf, 40));
  assert(fakeSdmmc::writes == 1 && fakeSdmmc::lastWriteSrc == directBuf && fakeSdmmc::lastWriteCount == 40);

  // Non-DMA (PSRAM) multi-sector transfers bounce in 16 KiB (32-sector) bursts.
  fakeSdmmc::dmaCapable = false;
  fakeSdmmc::reads = 0;
  assert(device.readSectors(120, directBuf, 40));
  assert(fakeSdmmc::reads == 2 && fakeSdmmc::lastReadDst != directBuf && fakeSdmmc::lastReadCount == 8);
  assert(directBuf[0] == 120 && directBuf[39 * 512] == 159);
  fakeSdmmc::writes = 0;
  assert(device.writeSectors(220, directBuf, 40));
  assert(fakeSdmmc::writes == 2 && fakeSdmmc::lastWriteSrc != directBuf && fakeSdmmc::lastWriteCount == 8);

  // Unaligned DMA-capable buffers also bounce safely instead of passing unaligned addresses to SDMMC.
  fakeSdmmc::dmaCapable = true;
  alignas(4) uint8_t unalignedBacking[2 * 512 + 4];
  uint8_t* unalignedDst = unalignedBacking + 1;
  fakeSdmmc::reads = 0;
  assert(device.readSectors(180, unalignedDst, 2));
  assert(fakeSdmmc::reads == 1 && fakeSdmmc::lastReadDst != unalignedDst);
  assert(unalignedDst[0] == 180 && unalignedDst[512] == 181);

  // SDCardManager::begin() tells a card that stops answering from a volume that does not mount by this flag, and
  // SdFat mounts through single-sector reads, the ones the read-ahead serves.
  fakeSdmmc::readsFail = true;
  assert(!device.readSector(100, sector));
  assert(device.hadReadError());

  device.clearReadError();
  alignas(4) uint8_t sectors[2 * 512];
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

  // Tight DMA heap falls back cleanly from the 16 KiB bounce buffer to the 4 KiB read-ahead minimum.
  fakeSdmmc::readsFail = false;
  fakeSdmmc::failMallocAbove = 4096;
  assert(device.begin(BoardConfig::ACTIVE.sdmmc));
  fakeSdmmc::dmaCapable = false;
  fakeSdmmc::reads = 0;
  assert(device.readSectors(140, directBuf, 16));
  assert(fakeSdmmc::reads == 2 && fakeSdmmc::lastReadCount == 8);
  assert(directBuf[0] == 140 && directBuf[15 * 512] == 155);
  fakeSdmmc::failMallocAbove = 0;
  fakeSdmmc::dmaCapable = true;

  device.end();
  puts("SDMMC block device read-ahead, direct-DMA, burst, and read-error tests passed");
  return 0;
}
