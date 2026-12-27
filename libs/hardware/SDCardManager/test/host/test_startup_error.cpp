#include <BoardConfig.h>
#include <SDCardManager.h>

#include <cassert>
#include <cstdio>

int main() {
  SDCardManager manager;
  using Error = SDCardManager::StartupError;

  fakeSd::cardBeginFails = true;
  fakeSd::cardErrorCode = SD_CARD_ERROR_CMD0;
  assert(!manager.begin());
  assert(manager.startupError() == Error::CardNotDetected);

  fakeSd::cardErrorCode = 2;
  assert(!manager.begin());
  assert(manager.startupError() == Error::CardCommunicationFailure);

  fakeSd::cardErrorCode = 0;
  assert(!manager.begin());
  assert(manager.startupError() == Error::Unknown);

  fakeSd::cardBeginFails = false;
  fakeSd::volumeBeginFails = true;
  fakeSd::cardErrorCode = 0;
  assert(!manager.begin());
  assert(manager.startupError() == Error::VolumeMountFailed);

  fakeSd::cardErrorCode = 1;
  assert(!manager.begin());
  assert(manager.startupError() == Error::CardCommunicationFailure);

  fakeSd::volumeBeginFails = false;
  assert(manager.begin());
  assert(manager.startupError() == Error::None);

  // Unswitched rails keep a single init attempt so missing cards fail fast.
  BoardConfig::ACTIVE.sd.powerEnable = -1;
  fakeSd::cardBeginCalls = 0;
  fakeSd::cardBeginFails = true;
  fakeSd::cardErrorCode = SD_CARD_ERROR_CMD0;
  assert(!manager.begin());
  assert(fakeSd::cardBeginCalls == 1);

  // Switched rails (e.g. X3 GPIO13) retry cold-powered cards up to 3 attempts.
  BoardConfig::ACTIVE.sd.powerEnable = 13;
  fakeSd::cardBeginCalls = 0;
  fakeSd::cardBeginFails = false;
  fakeSd::cardBeginFailAttempts = 2;
  assert(manager.begin());
  assert(fakeSd::cardBeginCalls == 3);
  assert(manager.startupError() == Error::None);

  fakeSd::cardBeginCalls = 0;
  fakeSd::cardBeginFails = true;
  assert(!manager.begin());
  assert(fakeSd::cardBeginCalls == 3);
  assert(manager.startupError() == Error::CardNotDetected);

  std::puts("SD startup error classification tests passed");
}
