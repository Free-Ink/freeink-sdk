#pragma once

#include <Arduino.h>

#include "../bus/EpdBus.h"

namespace freeink {

// A host callback run once while a refresh waveform drives the panel (see
// PanelDriver::setRefreshIdleHook).
struct RefreshIdleHook {
  void (*hook)(void* ctx) = nullptr;
  void* ctx = nullptr;

  // Call right after the refresh command. BUSY takes a moment to assert; the
  // hook runs only once the waveform is confirmed running.
  void run(EpdBus& bus) {
    const auto pending = hook;
    const auto pendingCtx = ctx;
    hook = nullptr;
    ctx = nullptr;
    if (!pending) return;
    const unsigned long start = millis();
    bool running = bus.isBusy();
    while (!running && millis() - start < 100) {
      delay(1);
      running = bus.isBusy();
    }
    if (running) pending(pendingCtx);
  }

  // Ends a hook's lifetime with the display call it was set for, run or not.
  struct Scope {
    RefreshIdleHook& owner;
    ~Scope() { owner = {}; }
  };
};

}  // namespace freeink
