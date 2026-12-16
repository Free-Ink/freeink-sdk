// CW2017 fuel gauge (Xteink X4 Pro, X4 Classic) against a model gauge: each board gets
// the battery profile of its own cell, and a gauge that already holds it is left alone.
#include <algorithm>
#include <array>
#include <cstdio>
#include <numeric>
#include <string>
#include <vector>

#include "../../src/BatteryMonitor.cpp"

namespace {

int checksRun = 0;
int checksFailed = 0;

#define CHECK(condition)                                               \
  do {                                                                 \
    ++checksRun;                                                       \
    if (!(condition)) {                                                \
      ++checksFailed;                                                  \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #condition); \
    }                                                                  \
  } while (0)

std::string hex(const unsigned v) {
  char b[8];
  std::snprintf(b, sizeof(b), "%02X", v);
  return b;
}

// Running, at 57 %, with the given profile resident and marked as loaded.
struct FakeGauge {
  std::array<uint8_t, 0x100> regs{};
  std::vector<std::string> writes;  // "reg=value"
  int failReadOf = -1;

  explicit FakeGauge(const uint8_t* profile = CW2017_BATINFO_X4PRO) {
    regs[CW2017_REG_VERSION] = 0x0D;
    regs[CW2017_REG_VCELL_H] = 0x30;
    regs[CW2017_REG_SOC] = 57;
    regs[CW2017_REG_SOC_ALERT] = CW2017_UPDATE_FLAG;
    std::copy(profile, profile + CW2017_BATINFO_SIZE, regs.begin() + CW2017_REG_BATINFO);
  }
  bool holds(const uint8_t* profile) const {
    return std::equal(profile, profile + CW2017_BATINFO_SIZE, regs.begin() + CW2017_REG_BATINFO);
  }
};
FakeGauge gauge;

// The upload: the profile byte by byte, the update flag, then the soft reset.
std::vector<std::string> uploadOf(const uint8_t* profile) {
  std::vector<std::string> w;
  for (unsigned i = 0; i < CW2017_BATINFO_SIZE; ++i) w.push_back(hex(0x10 + i) + "=" + hex(profile[i]));
  for (const char* tail : {"0B=80", "08=F0", "08=30", "08=00"}) w.push_back(tail);
  return w;
}

}  // namespace

bool hostI2cWrite(uint8_t addr, const std::vector<uint8_t>& bytes) {
  if (addr != 0x63) return false;
  if (bytes.size() == 2) {
    gauge.regs[bytes[0]] = bytes[1];
    gauge.writes.push_back(hex(bytes[0]) + "=" + hex(bytes[1]));
  }
  return true;
}

bool hostI2cRead(uint8_t addr, uint8_t reg, uint8_t* out, size_t length) {
  if (addr != 0x63 || reg == gauge.failReadOf) return false;
  for (size_t i = 0; i < length; ++i) out[i] = gauge.regs[(reg + i) & 0xFF];
  return true;
}

int main() {
  using BoardConfig::Cw2017Cell;
  static_assert(BoardConfig::XTEINK_X4_PRO.batteryGauge.gaugeType == BoardConfig::GaugeType::Cw2017);
  static_assert(BoardConfig::XTEINK_X4_PRO.batteryGauge.cw2017Cell == Cw2017Cell::X4Pro);
  static_assert(BoardConfig::XTEINK_X4_CLASSIC.batteryGauge.gaugeType == BoardConfig::GaugeType::Cw2017);
  static_assert(BoardConfig::XTEINK_X4_CLASSIC.batteryGauge.gaugeAddr == 0x63);
  static_assert(BoardConfig::XTEINK_X4_CLASSIC.batteryGauge.chargerAddr == 0);
  static_assert(BoardConfig::XTEINK_X4_CLASSIC.batteryGauge.cw2017Cell == Cw2017Cell::X4Classic);

  // A mistyped byte still gives a working gauge with a wrong percentage, so pin the sums.
  CHECK(std::accumulate(CW2017_BATINFO_X4PRO, CW2017_BATINFO_X4PRO + 80, 0u) == 8578);
  CHECK(std::accumulate(CW2017_BATINFO_X4CLASSIC, CW2017_BATINFO_X4CLASSIC + 80, 0u) == 8021);

  // A read that fails is no mismatch: nothing is written, and a later try succeeds. First,
  // because the monitor keeps "initialized" for the rest of the run once a try succeeded.
  BoardConfig::ACTIVE = BoardConfig::XTEINK_X4_CLASSIC;
  gauge = FakeGauge(CW2017_BATINFO_X4PRO);
  gauge.failReadOf = CW2017_REG_BATINFO;
  hostMillis = 5000;
  uint16_t pct = 0;
  CHECK(!BatteryMonitor().readPercentageChecked(pct));
  CHECK(gauge.writes.empty());

  // An X4 Classic whose gauge holds the X4 Pro's profile (its factory firmware and ours
  // before this table) gets its own, once.
  gauge.failReadOf = -1;
  hostMillis += CW2017_INIT_RETRY_MS;
  CHECK(BatteryMonitor().readPercentageChecked(pct) && pct == 57);
  CHECK(gauge.writes == uploadOf(CW2017_BATINFO_X4CLASSIC));
  CHECK(gauge.holds(CW2017_BATINFO_X4CLASSIC));
  gauge.writes.clear();
  CHECK(BatteryMonitor().readPercentageChecked(pct) && pct == 57);
  CHECK(gauge.writes.empty());

  struct Case {
    const BoardConfig::BoardProfile& board;
    const uint8_t* resident;
    const uint8_t* expected;
  };
  const Case cases[] = {
      {BoardConfig::XTEINK_X4_CLASSIC, CW2017_BATINFO_X4CLASSIC, CW2017_BATINFO_X4CLASSIC},
      {BoardConfig::XTEINK_X4_CLASSIC, CW2017_BATINFO_X4PRO, CW2017_BATINFO_X4CLASSIC},
      {BoardConfig::XTEINK_X4_PRO, CW2017_BATINFO_X4PRO, CW2017_BATINFO_X4PRO},
      {BoardConfig::XTEINK_X4_PRO, CW2017_BATINFO_X4CLASSIC, CW2017_BATINFO_X4PRO},
  };
  for (const Case& c : cases) {
    BoardConfig::ACTIVE = c.board;
    gauge = FakeGauge(c.resident);
    CHECK(cw2017EnsureProfile(0x63));
    CHECK(gauge.holds(c.expected));
    CHECK(gauge.writes == (c.resident == c.expected ? std::vector<std::string>{} : uploadOf(c.expected)));

    // The right bytes without the update flag are not in use yet: loaded again.
    gauge = FakeGauge(c.expected);
    gauge.regs[CW2017_REG_SOC_ALERT] = 0;
    CHECK(cw2017EnsureProfile(0x63));
    CHECK(gauge.writes == uploadOf(c.expected));
  }

  std::printf("%d/%d CW2017 checks passed\n", checksRun - checksFailed, checksRun);
  return checksFailed == 0 ? 0 : 1;
}
