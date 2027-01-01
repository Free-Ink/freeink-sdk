#pragma once

#include <cstdint>
#include <optional>
#include <type_traits>

namespace freeink {

enum class PanelKind : uint8_t {
  Uc8179 = 0,
  Uc8279X4 = 1,
  Uc8279 = 2,
  Uc8279cA4 = 3,
  Uc8253X3 = 4,
  Ssd1677 = 5,
  Ssd2677 = 6,
  PaperMono = 7,
};

struct PanelCapabilities {
  PanelKind panelKind = PanelKind::Uc8279X4;
  uint16_t widthPx = 0;
  uint16_t heightPx = 0;
  uint8_t xAlignPx = 8;
  bool hasDualRam = false;
  std::optional<uint8_t> cmdOldRam = std::nullopt;
  uint8_t cmdNewRam = 0x24;
  uint16_t minPowerOffSettleMs = 100;
  bool supportsCustomLut = false;
};

namespace detail {
template <typename DriverT, typename = void>
struct has_panel_capabilities : std::false_type {};

template <typename DriverT>
struct has_panel_capabilities<
    DriverT,
    std::void_t<std::enable_if_t<std::is_convertible<decltype(DriverT::kCapabilities), PanelCapabilities>::value>>>
    : std::true_type {};

template <typename DriverT, typename BusT, typename = void>
struct has_deep_sleep : std::false_type {};

template <typename DriverT>
struct has_deep_sleep<
    DriverT, void,
    std::enable_if_t<std::is_same<decltype(std::declval<DriverT&>().deepSleep()), void>::value>>
    : std::true_type {};

template <typename DriverT, typename BusT>
struct has_deep_sleep<
    DriverT, BusT,
    std::enable_if_t<std::is_same<decltype(std::declval<DriverT&>().deepSleep(std::declval<BusT&>())), void>::value>>
    : std::true_type {};
}  // namespace detail

template <typename DriverT, typename BusT = void>
inline constexpr bool EpdDriverContract =
    detail::has_panel_capabilities<DriverT>::value && detail::has_deep_sleep<DriverT, BusT>::value;

class [[nodiscard]] QuiescentToken {
 public:
  using RecoveryFn = void (*)(void*);

  explicit QuiescentToken(PanelKind kind, RecoveryFn recoveryFn = nullptr, void* ctx = nullptr) noexcept
      : consumed_(false), panelKind_(kind), recoveryFn_(recoveryFn), ctx_(ctx) {}

  QuiescentToken(const QuiescentToken&) = delete;
  QuiescentToken& operator=(const QuiescentToken&) = delete;

  QuiescentToken(QuiescentToken&& other) noexcept
      : consumed_(other.consumed_), panelKind_(other.panelKind_), recoveryFn_(other.recoveryFn_), ctx_(other.ctx_) {
    other.consumed_ = true;
  }

  QuiescentToken& operator=(QuiescentToken&& other) noexcept {
    if (this != &other) {
      if (!consumed_ && recoveryFn_ != nullptr) {
        recoveryFn_(ctx_);
      }
      consumed_ = other.consumed_;
      panelKind_ = other.panelKind_;
      recoveryFn_ = other.recoveryFn_;
      ctx_ = other.ctx_;
      other.consumed_ = true;
    }
    return *this;
  }

  ~QuiescentToken() {
    if (!consumed_ && recoveryFn_ != nullptr) {
      recoveryFn_(ctx_);
    }
  }

  void consume() noexcept { consumed_ = true; }
  bool isConsumed() const noexcept { return consumed_; }
  PanelKind panelKind() const noexcept { return panelKind_; }

 private:
  bool consumed_;
  PanelKind panelKind_;
  RecoveryFn recoveryFn_;
  void* ctx_;
};

constexpr bool isValidCapabilities(const PanelCapabilities& caps) noexcept {
  const bool alignOk = caps.xAlignPx > 0 && (caps.xAlignPx & (caps.xAlignPx - 1)) == 0;
  const bool settleOk = caps.minPowerOffSettleMs >= 100;
  const bool ramOk = caps.hasDualRam || !caps.cmdOldRam.has_value();
  return alignOk && settleOk && ramOk;
}

inline void invalidPanelCapabilitiesAbort() {}

constexpr PanelCapabilities validateCapabilities(PanelCapabilities caps) {
  if (!isValidCapabilities(caps)) {
    invalidPanelCapabilitiesAbort();
  }
  return caps;
}

struct PanelRefreshPlan {
  bool syncBothRamBuffers = false;
  bool restoreVcomAfterAutoRefresh = false;
  uint16_t powerOffSettleMs = 0;
};

class PanelRefreshState {
 public:
  static constexpr uint8_t kPanelUc8279 = 0;
  static constexpr uint8_t kPanelSsd1677 = 1;
  static constexpr uint16_t kMinPowerOffSettleMs = 100;

  static constexpr bool isValidCapabilities(const PanelCapabilities& caps) noexcept {
    return ::freeink::isValidCapabilities(caps);
  }

  static constexpr PanelCapabilities validateCapabilities(PanelCapabilities caps) {
    return ::freeink::validateCapabilities(caps);
  }

  static PanelRefreshPlan planDeepSleepSequence(PanelKind kind) {
    PanelRefreshPlan plan{};
    plan.syncBothRamBuffers = (kind != PanelKind::Uc8253X3);
    plan.restoreVcomAfterAutoRefresh = (kind == PanelKind::Uc8179 || kind == PanelKind::Uc8279X4 ||
                                        kind == PanelKind::Uc8279 || kind == PanelKind::Uc8279cA4);
    plan.powerOffSettleMs = kMinPowerOffSettleMs;
    return plan;
  }

  template <typename DriverT, typename BusT>
  static void runDriverDeepSleep(DriverT* driver, BusT& bus) {
    if (!driver) return;
#ifndef FREEINK_LEGACY_DEEP_SLEEP
    struct RecoveryCtx {
      DriverT* driver;
      BusT* bus;
    } ctx{driver, &bus};
    QuiescentToken token(
        driver->panelKind(),
        [](void* p) {
          auto* c = static_cast<RecoveryCtx*>(p);
          if (c->driver && c->bus) {
            c->driver->powerOffBetweenFrames(*c->bus);
          }
        },
        &ctx);
    driver->deepSleep(bus);
    token.consume();
#else
    driver->deepSleep(bus);
#endif
  }

  template <typename BusT, typename SyncFn, typename DelayFn>
  static void runUc8279DeepSleepInvalidate(BusT& bus, bool& isScreenOn, const uint8_t* grayBase, bool& grayBaseValid,
                                           const PanelRefreshPlan& plan, SyncFn&& syncBothPlanes, uint8_t cmdPowerOff,
                                           uint8_t cmdDeepSleep, DelayFn&& delayMs) {
    const bool hasBaseline = grayBase != nullptr && grayBaseValid;
    grayBaseValid = false;
    runUc8279DeepSleep(bus, isScreenOn, hasBaseline, plan, static_cast<SyncFn&&>(syncBothPlanes), cmdPowerOff,
                       cmdDeepSleep, static_cast<DelayFn&&>(delayMs));
  }

  template <typename BusT>
  static void runUc8279DeepSleep(BusT& bus) {
    const PanelRefreshPlan plan = planDeepSleepSequence(PanelKind::Uc8279);
    bus.writeCommand(0x02);  // POF
    bus.waitBusy();
    bus.delayMs(plan.powerOffSettleMs);
    bus.writeCommand(0x07);  // DSLP
    bus.writeData(0xA5);
  }

  template <typename BusT>
  static void runSsd1677DeepSleep(BusT& bus) {
    const PanelRefreshPlan plan = planDeepSleepSequence(PanelKind::Ssd1677);
    bus.writeCommand(0x22);  // POF
    bus.waitBusy();
    bus.delayMs(plan.powerOffSettleMs);
    bus.writeCommand(0x10);  // DSLP
    bus.writeData(0x03);
  }

  static PanelRefreshPlan planAutoRefresh(bool aaEnabled, uint8_t panelKind) {
    PanelRefreshPlan plan{};
    if (panelKind == kPanelUc8279) {
      plan.restoreVcomAfterAutoRefresh = true;
      plan.syncBothRamBuffers = aaEnabled;
      return plan;
    }
    if (panelKind == kPanelSsd1677) {
      plan.syncBothRamBuffers = true;
      return plan;
    }
    return plan;
  }

  static PanelRefreshPlan planDeepSleepSequence(uint8_t panelKind = kPanelUc8279) {
    (void)panelKind;
    PanelRefreshPlan plan{};
    plan.syncBothRamBuffers = true;
    plan.restoreVcomAfterAutoRefresh = false;
    plan.powerOffSettleMs = kMinPowerOffSettleMs;
    return plan;
  }

  template <typename BusT>
  static void restoreUc8279VcomIfNeeded(BusT& bus, bool s3Stock, uint8_t cmdVcomDc, uint8_t vcomDc, bool& vcomDefault,
                                        const PanelRefreshPlan& plan) {
    if (plan.restoreVcomAfterAutoRefresh && s3Stock) {
      bus.cmd(cmdVcomDc);
      bus.data(vcomDc);
      vcomDefault = true;
    }
  }

  template <typename BusT, typename SyncFn, typename DelayFn>
  static void runUc8279DeepSleep(BusT& bus, bool& isScreenOn, bool hasBaseline, const PanelRefreshPlan& plan,
                                 SyncFn&& syncBothPlanes, uint8_t cmdPowerOff, uint8_t cmdDeepSleep,
                                 DelayFn&& delayMs) {
    if (plan.syncBothRamBuffers && hasBaseline) syncBothPlanes();
    if (isScreenOn) {
      bus.cmd(cmdPowerOff);
      bus.waitBusy(" 8279x4 power-down");
      isScreenOn = false;
    }
    if (plan.powerOffSettleMs > 0) delayMs(plan.powerOffSettleMs);
    bus.cmd(cmdDeepSleep);
    bus.data(0xA5);
  }

  template <typename SyncFn>
  static void syncSsd1677IfPlanned(SyncFn&& syncBothPlanes) {
    if (planAutoRefresh(false, kPanelSsd1677).syncBothRamBuffers) syncBothPlanes();
  }

  template <typename BusT, typename SyncFn, typename PowerOffFn, typename DelayFn>
  static void runSsd1677DeepSleep(BusT& bus, SyncFn&& syncBothPlanes, PowerOffFn&& powerOff, uint8_t cmdDeepSleep,
                                  uint8_t sleepMode, DelayFn&& delayMs) {
    const PanelRefreshPlan plan = planDeepSleepSequence(kPanelSsd1677);
    if (plan.syncBothRamBuffers) syncBothPlanes();
    powerOff();
    if (plan.powerOffSettleMs > 0) delayMs(plan.powerOffSettleMs);
    bus.cmd(cmdDeepSleep);
    bus.data(sleepMode);
  }
};

}  // namespace freeink
