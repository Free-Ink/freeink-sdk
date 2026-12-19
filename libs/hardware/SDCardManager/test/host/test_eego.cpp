#include <BoardConfig.h>
#include <I2cBusLock.h>
#include <SDCardManager.h>
#include <Wire.h>
#include <nvs.h>
#include <cstdlib>

int main(int argc, char** argv) {
  assert(argc == 4);
  savedProfile = std::atoi(argv[1]);
  Wire.ackAt = std::atoi(argv[2]);
  const bool switched = std::atoi(argv[3]);
  SDCardManager manager;
  assert(manager.begin());
  assert(freeink::i2cLockAcquires == 1 && freeink::i2cLockActive == 0);
  assert(Wire.attempts == (Wire.ackAt ? Wire.ackAt : 5));
  assert(BoardConfig::ACTIVE.sd.powerEnable == (switched ? 6 : -1));
  assert(BoardConfig::ACTIVE.display.powerEnable == (switched ? -1 : 6));
  if (switched) assert(!BoardConfig::ACTIVE.sd.powerActiveHigh);
}
