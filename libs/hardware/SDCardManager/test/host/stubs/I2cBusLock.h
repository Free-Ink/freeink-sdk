#pragma once

namespace freeink {

inline int i2cLockAcquires = 0;
inline int i2cLockActive = 0;

class I2cBusLock {
 public:
  I2cBusLock() {
    ++i2cLockAcquires;
    ++i2cLockActive;
  }
  ~I2cBusLock() { --i2cLockActive; }
  I2cBusLock(const I2cBusLock&) = delete;
  I2cBusLock& operator=(const I2cBusLock&) = delete;
};

}  // namespace freeink
