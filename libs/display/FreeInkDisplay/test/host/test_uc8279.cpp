#include <cassert>
#include <iostream>
#include <vector>
#include "driver/Uc8279Driver.h"
#include "lut/Uc8279X3Luts.h"

// Net source frames (VSH minus VSL) a pixel gets from one LUT row. These are
// counts from the table bytes, not a measurement of panel charge.
static long netFrames(const std::vector<uint8_t>& row) {
  long net = 0;
  for (size_t g = 0; g + 5 <= row.size(); g += 7)
    for (size_t k = 1; k <= 4; ++k) {
      const long frames = row[g + k] & 0x3F;
      net += row[g] * ((row[g + k] >> 6) == 1 ? frames : (row[g + k] >> 6) == 2 ? -frames : 0);
    }
  return net;
}

// Net frames for bit `mask` of plane byte 0 over DRFs [from, end).
static long ledger(const freeink::EpdBus& bus, size_t from, uint8_t mask) {
  long net = 0;
  for (size_t i = from; i < bus.drfs.size(); ++i) {
    const auto& r = bus.drfs[i];
    const bool o = r.oldByte & mask, n = r.newByte & mask;  // 1 = white
    net += netFrames(r.rows[o && n ? 1 : n ? 2 : o ? 3 : 4]);
  }
  return net;
}

int main() {
  using namespace freeink;
  // V6.5.5 includes the control tail of the fifth group even with zero drive durations.
  for (const auto& row : kUc8279X3_Xth4) {
    assert(row[28] == 1 && row[33] == 1 && row[34] == 1);
    for (unsigned i = 29; i < 33; ++i) assert(row[i] == 0);
  }
  constexpr size_t n = 792 / 8 * 528;
  EpdBus bus;
  Uc8279Driver driver;
  std::vector<uint8_t> bw(n, 0x88), lsb(n, 0xAA), msb(n, 0xCC);
  assert(driver.grayscaleCapabilities(GrayscaleMode::Absolute).supported());
  assert(driver.grayscaleCapabilities().stripUploads && !driver.grayscaleCapabilities().asyncBase);
  driver.begin(bus);
  driver.displayGrayscaleBase(bus, bw.data(), RefreshMode::Half, false);
  driver.copyGrayscaleLsb(bus, lsb.data());
  driver.copyGrayscaleMsb(bus, msb.data());
  // Inputs are passed unchanged regardless of gray-pixel coverage.
  assert(bus.oldPlane == lsb && bus.newPlane == msb);
  driver.displayGray(bus, bw.data(), false, nullptr, false);
  assert(bus.rawRegisters == std::vector<uint8_t>({0x20, 0x23, 0x22, 0x21, 0x24}));
  assert(bus.lastBank == std::vector<uint8_t>(kUc8279X3_XtfAa[0], kUc8279X3_XtfAa[0] + 49));

  for (bool turnOff : {false, true}) {
    driver.displayGrayscaleBase(bus, bw.data(), RefreshMode::Half, false);
    driver.copyGrayscaleLsb(bus, lsb.data());
    driver.copyGrayscaleMsb(bus, msb.data());
    driver.displayGray(bus, bw.data(), turnOff, nullptr, true);
    assert(bus.rawRegisters == std::vector<uint8_t>({0x20, 0x24, 0x22, 0x23, 0x21}));
    assert(bus.lastBank == std::vector<uint8_t>(kUc8279X3_Xth4[0], kUc8279X3_Xth4[0] + 49));
    // Cleanup must not clear the required physical rebase after an absolute pass.
    driver.cleanupGrayscaleBuffers(bus, bw.data());
    driver.display(bus, bw.data(), nullptr, RefreshMode::Fast, true);
    assert(bus.oldPlane == bw && bus.newPlane == bw);
    assert(bus.lastBwBank == std::vector<uint8_t>(kUc8279X3_BwGc[0]+1, kUc8279X3_BwGc[0]+43));
  }
  for (auto fallback : {RefreshMode::Half, RefreshMode::Fast}) {
    const auto before = bus.refreshes;
    driver.beginGrayscale(bus, bw.data(), GrayscaleMode::Direct, fallback, false);
    driver.copyGrayscaleLsb(bus, lsb.data());
    driver.copyGrayscaleMsb(bus, msb.data());
    assert(bus.refreshes == before);
    assert(bus.oldPlane == lsb && bus.newPlane == msb);
    driver.displayGray(bus, bw.data(), false, nullptr, true);
    assert(bus.refreshes == before + 1);
    assert(bus.lastBank == std::vector<uint8_t>(kUc8279X3_Xth4[0], kUc8279X3_Xth4[0] + 49));
    driver.cleanupGrayscaleBuffers(bus, bw.data());
    driver.display(bus, bw.data(), nullptr, RefreshMode::Fast, true);
    assert(bus.oldPlane == bw && bus.newPlane == bw);
  }
  driver.deepSleep(bus);
  driver.begin(bus);
  driver.display(bus, bw.data(), nullptr, RefreshMode::Fast, false);
  assert(bus.oldPlane == bw && bus.newPlane == bw);

  // B/W paints without a binary OLD frame (cold, or over a Direct gray image)
  // must not leave net DC. Bit 7 of the page is black ink, bit 0 white paper.
  {
    EpdBus b;
    Uc8279Driver d;
    std::vector<uint8_t> page(n, 0x0F);
    d.begin(b);
    d.display(b, page.data(), nullptr, RefreshMode::Full, false);
    assert(ledger(b, 0, 0x80) == 0 && ledger(b, 0, 0x01) == 0);
    const size_t trips = b.drfs.size();
    for (int trip = 0; trip < 6; ++trip) {
      d.beginGrayscale(b, page.data(), GrayscaleMode::Direct, RefreshMode::Half, false);
      d.copyGrayscaleLsb(b, lsb.data());
      d.copyGrayscaleMsb(b, msb.data());
      d.displayGray(b, page.data(), true, nullptr, true);
      const auto before = b.refreshes;
      d.display(b, page.data(), nullptr, RefreshMode::Full, false);
      assert(b.refreshes == before + 1 && b.newPlane == page);
    }
    assert(ledger(b, trips, 0x80) == 0 && ledger(b, trips, 0x01) == 0);
  }
  std::cout << "PASS: UC8279 overlay/absolute LUT mapping, unchanged planes, cleanup, wake and DC-neutral rebase\n";
}
