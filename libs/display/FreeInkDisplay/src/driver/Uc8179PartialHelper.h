#pragma once

#include <cstdint>
#include <cstring>

#include "../bus/EpdBus.h"
#include "PanelDriver.h"

namespace freeink {

struct Uc8179PartialRegs {
  uint16_t hrst = 0;
  uint16_t hred = 0;
  uint16_t vrst = 0;
  uint16_t vred = 0;
  bool empty = true;
};

inline Uc8179PartialRegs computeUc8179PartialRegs(int16_t x, int16_t y, int16_t w, int16_t h,
                                                   uint16_t panelW, uint16_t panelH) {
  if (w <= 0 || h <= 0 || panelW == 0 || panelH == 0) return {};

  int32_t x0 = x < 0 ? 0 : x;
  int32_t y0 = y < 0 ? 0 : y;
  int32_t x1 = static_cast<int32_t>(x) + w;
  int32_t y1 = static_cast<int32_t>(y) + h;
  if (x1 > panelW) x1 = panelW;
  if (y1 > panelH) y1 = panelH;
  if (x0 >= x1 || y0 >= y1) return {};

  x0 &= ~7;
  x1 = (x1 + 7) & ~7;
  if (x1 > panelW) x1 = panelW & ~7;
  if (x0 >= x1) return {};

  Uc8179PartialRegs regs;
  regs.hrst = static_cast<uint16_t>(x0);
  regs.hred = static_cast<uint16_t>(x1 - 1);
  regs.vrst = static_cast<uint16_t>(y0);
  regs.vred = static_cast<uint16_t>(y1 - 1);
  regs.empty = false;
  return regs;
}

struct Uc8179WindowPlan {
  bool ready = false;
  bool legacy = false;
  bool prevDma = true;
  bool usePartial = false;
  bool sendOld = false;
  uint16_t x0Byte = 0;
  uint16_t y0 = 0;
  uint16_t widthBytes = 0;
  uint16_t rows = 0;
};

template <typename WaveformEnum, typename InitFn>
inline Uc8179WindowPlan prepareUc8179Window(EpdBus& bus, const uint8_t* fb, int16_t x, int16_t y, int16_t w,
                                            int16_t h, uint16_t panelW, uint16_t panelH, RefreshMode mode,
                                            bool partialEnabled, WaveformEnum& currentMode, bool& isScreenOn,
                                            InitFn&& initControllerFn) {
  Uc8179WindowPlan plan;
  if (!fb) return plan;

  if (!partialEnabled) {
    const uint8_t tssetLegacy = 0x5A;
    bus.cmdData(0xE5, &tssetLegacy, 1);
    plan.prevDma = bus.isDmaEnabled();
    bus.setDmaEnabled(false);
    plan.legacy = true;
    plan.ready = true;
    return plan;
  }

  const Uc8179PartialRegs regs = computeUc8179PartialRegs(x, y, w, h, panelW, panelH);
  if (regs.empty) return plan;

  uint8_t rawTemp = 0x19;
  bus.readHalfDuplex(0x40, &rawTemp, 1);
  const int8_t tempC = static_cast<int8_t>(rawTemp);

  const WaveformEnum targetMode =
      (mode == RefreshMode::Full || tempC < 15) ? WaveformEnum::OtpFull : WaveformEnum::FastPartial;
  const bool modeChanged = (currentMode != targetMode);
  if (modeChanged) {
    if (isScreenOn) {
      bus.cmd(0x02);  // CMD_POWER_OFF
      bus.waitBusy("8179_mode_POF");
      isScreenOn = false;
    }
    bus.reset();
    initControllerFn(bus);
    currentMode = targetMode;
  }

  const bool isFullField = (regs.hrst == 0 && regs.hred == (panelW - 1) &&
                            regs.vrst == 0 && regs.vred == (panelH - 1));
  plan.usePartial = (targetMode == WaveformEnum::FastPartial) && !isFullField;
  plan.sendOld = modeChanged;

  const uint8_t tssetVal = (targetMode == WaveformEnum::FastPartial) ? 0x6E : 0x5A;
  bus.cmdData(0xE5, &tssetVal, 1);

  if (plan.usePartial) {
    bus.cmd(0x91);
    const uint8_t winBytes[9] = {
        static_cast<uint8_t>(regs.hrst >> 8), static_cast<uint8_t>(regs.hrst & 0xFF),
        static_cast<uint8_t>(regs.hred >> 8), static_cast<uint8_t>(regs.hred & 0xFF),
        static_cast<uint8_t>(regs.vrst >> 8), static_cast<uint8_t>(regs.vrst & 0xFF),
        static_cast<uint8_t>(regs.vred >> 8), static_cast<uint8_t>(regs.vred & 0xFF),
        0x01,
    };
    bus.cmdData(0x90, winBytes, sizeof(winBytes));
    plan.x0Byte = regs.hrst >> 3;
    plan.y0 = regs.vrst;
    plan.widthBytes = static_cast<uint16_t>((regs.hred - regs.hrst + 1) >> 3);
    plan.rows = static_cast<uint16_t>(regs.vred - regs.vrst + 1);
  }

  plan.ready = true;
  return plan;
}

inline void writeUc8179WindowPlane(EpdBus& bus, uint8_t cmd, const uint8_t* p, uint16_t h, uint16_t wb,
                                   uint16_t tresH, const Uc8179WindowPlan& plan) {
  bus.cmd(cmd);
  if (plan.usePartial) {
    const uint16_t flippedY0 =
        (h >= static_cast<uint16_t>(plan.y0 + plan.rows))
            ? static_cast<uint16_t>(h - (plan.y0 + plan.rows))
            : 0u;
    bus.writeWindow2D(p, wb, plan.x0Byte, flippedY0, plan.widthBytes, plan.rows, true);
  } else {
    bus.writeWindow2D(p, wb, 0, 0, wb, h, true);
    if (tresH > h) {
      uint8_t pad[128];
      const uint16_t padWb = wb <= sizeof(pad) ? wb : static_cast<uint16_t>(sizeof(pad));
      memset(pad, 0xFF, padWb);
      auto txn = bus.beginTxn();
      for (uint16_t py = h; py < tresH; ++py) {
        txn.writeBytes(pad, padWb);
      }
    }
  }
}

inline void finishUc8179Window(EpdBus& bus, const Uc8179WindowPlan& plan) {
  if (plan.legacy) {
    bus.setDmaEnabled(plan.prevDma);
    bus.cmd(0x12);
    bus.waitBusy("8179_legacy_window");
    return;
  }
  bus.cmd(0x12);
  bus.waitBusy("8179_partial");
  if (plan.usePartial) {
    bus.cmd(0x92);
  }
}

}  // namespace freeink
