// BoardConfig.h first, outside the guard: it defines the flag below, and on a Metalio
// board it includes this file back through the board header. #pragma once would skip
// that nested include and leave the lock undeclared there.
#include <BoardConfig.h>

#ifndef FREEINK_I2C_BUS_LOCK_H
#define FREEINK_I2C_BUS_LOCK_H

// The main loop and the firmware's render task both use the I2C helpers (input polling there,
// the battery gauge here). Two transfers in flight at once fail with ESP_ERR_INVALID_STATE, so
// every helper holds this lock for one complete transfer. Recursive: helpers may nest.
//
// Two steps turn it on: FREEINK_BOARD_I2C_BUS_LOCK in the board header compiles it in, and
// enableI2cBusLock() starts it. Until that call it does nothing. The Metalio boards call it
// at boot (see metalio::ensureBooted() and metalioplus::ensureBooted()), EEGO A4
// before its touch controller boots in a background task, and the LilyGo T5S3 in
// BoardT5S3::beginI2C(), whose own PCA9535/TPS65185 lock is this mutex; on every other
// board it does nothing until it has been tested there.

#if defined(ESP_PLATFORM) && FREEINK_BOARD_I2C_BUS_LOCK
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#endif

namespace freeink {

#if defined(ESP_PLATFORM) && FREEINK_BOARD_I2C_BUS_LOCK
inline bool& i2cBusLockEnabled() {
  static bool enabled = false;
  return enabled;
}

// Call before any second task uses I2C.
inline void enableI2cBusLock() { i2cBusLockEnabled() = true; }

inline SemaphoreHandle_t i2cBusMutex() {
  static StaticSemaphore_t storage;
  static const SemaphoreHandle_t mutex = xSemaphoreCreateRecursiveMutexStatic(&storage);
  return mutex;
}

class I2cBusLock {
 public:
  // held_ keeps take and give paired even if the lock is enabled while this guard is alive.
  I2cBusLock() : held_(i2cBusLockEnabled()) {
    if (held_) xSemaphoreTakeRecursive(i2cBusMutex(), portMAX_DELAY);
  }
  ~I2cBusLock() {
    if (held_) xSemaphoreGiveRecursive(i2cBusMutex());
  }
  I2cBusLock(const I2cBusLock&) = delete;
  I2cBusLock& operator=(const I2cBusLock&) = delete;

 private:
  const bool held_;
};
#else
inline void enableI2cBusLock() {}

// User-provided members keep guard variables "used".
class I2cBusLock {
 public:
  I2cBusLock() {}
  ~I2cBusLock() {}
};
#endif

}  // namespace freeink

#endif  // FREEINK_I2C_BUS_LOCK_H
