// Host tests for the BLE HID host (src/BleKeyboardHost.cpp) against the fake
// NimBLE stack in this directory. No radio: these check the host's own state
// machine, report decode and teardown order, not on-air behaviour.

#include "ConnParamsPolicy.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <atomic>
#include <chrono>
#include <initializer_list>
#include <thread>
#include <vector>

#include "BleRemoteProfiles.h"
#include "fake_ble.h"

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

using fakeble::host;

constexpr const char* kRemote = "AA:BB:CC:DD:EE:01";
constexpr const char* kSecondRemote = "AA:BB:CC:DD:EE:02";

// HID 1.11 Appendix B.1 boot keyboard: modifiers, reserved byte, six key bytes.
constexpr uint8_t kKeyboardMap[] = {
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01,              // Generic Desktop, Keyboard, Collection
    0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7,              //   Keyboard page, modifier usages
    0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08,  //   8 x 1 bit
    0x81, 0x02,                                      //   Input: modifiers
    0x95, 0x01, 0x75, 0x08, 0x81, 0x03,              //   Input: reserved byte
    0x19, 0x00, 0x29, 0x65, 0x25, 0x65,              //   key usages 0..0x65
    0x75, 0x08, 0x95, 0x06, 0x81, 0x00,              //   Input: six key bytes
    0xC0,                                            // End Collection
};

// The same keyboard (report 1) plus a Consumer Control report (report 2), as
// many page turners and keyboards with media keys describe themselves.
constexpr uint8_t kKeyboardConsumerMap[] = {
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, 0x01,  // Keyboard collection, Report ID 1
    0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7,              //   Keyboard page, modifier usages
    0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08,  //   8 x 1 bit
    0x81, 0x02,                                      //   Input: modifiers
    0x95, 0x01, 0x75, 0x08, 0x81, 0x03,              //   Input: reserved byte
    0x19, 0x00, 0x29, 0x65, 0x25, 0x65,              //   key usages 0..0x65
    0x75, 0x08, 0x95, 0x06, 0x81, 0x00,              //   Input: six key bytes
    0xC0,                                            // End Collection
    0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x85, 0x02,  // Consumer Control collection, Report ID 2
    0x19, 0x00, 0x2A, 0xFF, 0x03, 0x26, 0xFF, 0x03,  //   usages and logical range 0..0x3FF
    0x75, 0x10, 0x95, 0x01, 0x81, 0x00,              //   Input: one 16-bit usage
    0xC0,                                            // End Collection
};

int g_inputReport = -1;

void serveRemote(const uint8_t* map, size_t len) {
  const int mapChar = fakeble::addCharacteristic(0x2A4B, true, false, false);
  fakeble::setValue(mapChar, map, len);
  g_inputReport = fakeble::addInputReport();
}

void sendKeys(uint8_t usage) {
  const uint8_t report[8] = {0, 0, usage, 0, 0, 0, 0, 0};
  fakeble::notify(g_inputReport, report, sizeof report);
}

int drainKeys(uint8_t* lastKeycode = nullptr) {
  int count = 0;
  freeink::KeyEvent ev;
  while (host().popKey(ev)) {
    ++count;
    if (lastKeycode != nullptr) *lastKeycode = ev.keycode;
  }
  return count;
}

bool waitConnected(uint32_t timeoutMs = 2000) {
  for (uint32_t i = 0; i < timeoutMs; ++i) {
    if (host().isConnected()) return fakeble::waitForWorkerIdle();
    vTaskDelay(0);
  }
  return false;
}

void testKeyboardPressIsOneKeyEvent() {
  fakeble::resetWorld();
  serveRemote(kKeyboardMap, sizeof kKeyboardMap);
  CHECK(fakeble::beginHost());
  CHECK(fakeble::connectTo(kRemote));

  sendKeys(0x4B);  // Page Up down
  freeink::KeyEvent ev;
  CHECK(host().popKey(ev));
  CHECK(ev.keycode == 0x4B);
  CHECK(ev.special == freeink::SpecialKey::PageUp);
  sendKeys(0);  // released
  CHECK(!host().popKey(ev));
}

// A peer that returns nothing for a search for the HID service UUID (Flic) still
// connects: listing all its services finds it.
void testHidFoundByListingWhenUuidSearchFails() {
  fakeble::resetWorld();
  serveRemote(kKeyboardMap, sizeof kKeyboardMap);
  fakeble::failServiceSearchByUuid(true);
  CHECK(fakeble::beginHost());
  CHECK(fakeble::connectTo(kRemote));
}

// A peer that is pairing or being discovered sits in a NimBLE wait that only a
// disconnect ends (cancelConnect() covers the GAP connect alone). end() must not
// delete the connection task inside that wait: NimBLE later completes the wait
// on a task handle that no longer exists.
void testEndDuringPairingDoesNotDeleteTaskInsideNimble(fakeble::Stage stage) {
  fakeble::resetWorld();
  serveRemote(kKeyboardMap, sizeof kKeyboardMap);
  CHECK(fakeble::beginHost());
  fakeble::holdAt(stage);
  CHECK(host().connect(kRemote));
  CHECK(fakeble::waitUntilHeld(stage));

  const unsigned long start = fakeble::clockMs();
  host().end();
  const unsigned long elapsed = fakeble::clockMs() - start;

  CHECK(!fakeble::taskDeletedWhileHeld());
  CHECK(elapsed < 2000);  // the 8.5 s connect wait is for a GAP cancel, not for this
  CHECK(!host().isRunning());
}

// Scanning from a settings screen cancels a pending reconnect. A reconnect that
// is already pairing must end too, instead of holding the caller for the whole
// connect wait and leaving the attempt running beside the scan.
void testScanCancelsReconnectThatIsPairing() {
  fakeble::resetWorld();
  serveRemote(kKeyboardMap, sizeof kKeyboardMap);
  CHECK(fakeble::beginHost());
  fakeble::holdAt(fakeble::Stage::Security);
  CHECK(host().connect(kRemote));
  CHECK(fakeble::waitUntilHeld(fakeble::Stage::Security));

  const unsigned long start = fakeble::clockMs();
  host().startScan(5000);
  const unsigned long elapsed = fakeble::clockMs() - start;

  CHECK(elapsed < 2000);
  CHECK(host().isScanning());
  CHECK(fakeble::waitForWorkerIdle(200));  // the attempt is over, not still pairing
}

// disconnect() is what a settings "Disconnect" row calls. Auto-reconnect must
// not bring the remote straight back 4 s later; an explicit connect(), a new
// begin(), or a link the peer dropped turn it back on.
void testDisconnectIsNotUndoneByAutoReconnect() {
  fakeble::resetWorld();
  serveRemote(kKeyboardMap, sizeof kKeyboardMap);
  CHECK(fakeble::beginHost());
  CHECK(fakeble::connectTo(kRemote));
  CHECK(host().pairedCount() == 1);

  host().disconnect();
  CHECK(!host().isConnected());
  fakeble::advanceMillis(5000);
  host().poll();
  CHECK(!host().isConnecting());
  CHECK(fakeble::connectCalls() == 1);

  // An explicit connect works and re-arms auto-reconnect.
  CHECK(fakeble::connectTo(kRemote));
  fakeble::peerDisconnect();
  fakeble::advanceMillis(5000);
  host().poll();
  CHECK(host().isConnecting());
  CHECK(waitConnected());

  // Bluetooth off and on again also re-arms it.
  host().disconnect();
  host().end();
  CHECK(fakeble::beginHost());
  fakeble::advanceMillis(5000);
  host().poll();
  CHECK(host().isConnecting());
  CHECK(waitConnected());
}

// Remotes that stream a held key send the same keyboard report again while the
// button is down. On a device whose report map also has a Consumer page, the
// generic fallback read that repeat as a new press: two page turns per press.
void testStreamedHeldKeyIsOnePress() {
  fakeble::resetWorld();
  serveRemote(kKeyboardConsumerMap, sizeof kKeyboardConsumerMap);
  CHECK(fakeble::beginHost());
  CHECK(fakeble::connectTo(kRemote));

  sendKeys(0x51);  // Down arrow pressed
  sendKeys(0x51);  // still held
  sendKeys(0x51);  // still held
  sendKeys(0);     // released
  CHECK(drainKeys() == 1);

  // A keyboard-shaped frame with no key in its key slots still reaches the
  // generic path, as before (here a vendor code in the reserved byte).
  const uint8_t vendor[8] = {0, 0x05, 0, 0, 0, 0, 0, 0};
  const uint8_t idle[8] = {0};
  fakeble::notify(g_inputReport, vendor, sizeof vendor);
  fakeble::notify(g_inputReport, idle, sizeof idle);
  uint8_t code = 0;
  CHECK(drainKeys(&code) == 1);
  CHECK(code == 0x05);
}

// A link that drops while a key is down (remote asleep, out of range) never
// sends that key's release. The next session's first press of the same key
// must still be a press.
void testKeyHeldAcrossLinkDropIsPressedAgain() {
  fakeble::resetWorld();
  serveRemote(kKeyboardMap, sizeof kKeyboardMap);
  CHECK(fakeble::beginHost());
  CHECK(fakeble::connectTo(kRemote));

  sendKeys(0x4E);  // Page Down, link drops before the release frame
  CHECK(drainKeys() == 1);
  fakeble::peerDisconnect();
  for (int i = 0; i < 10; ++i) {
    fakeble::advanceMillis(1000);
    host().poll();
  }
  CHECK(waitConnected());

  sendKeys(0x4E);
  uint8_t code = 0;
  CHECK(drainKeys(&code) == 1);
  CHECK(code == 0x4E);
  sendKeys(0);
}

// The host keeps its own 24-entry scan table. NimBLE's result list is not read
// anywhere, so every advertiser it keeps there is heap the reader cannot use.
void testScanKeepsNoAdvertiserInNimble() {
  fakeble::resetWorld();
  CHECK(fakeble::beginHost());
  host().startScan(5000);
  char addr[18];
  for (int i = 0; i < 10; ++i) {
    std::snprintf(addr, sizeof addr, "AA:BB:CC:00:00:%02X", i);
    fakeble::advertise(addr, "Remote");
  }
  CHECK(host().deviceCount() == 10);
  CHECK(fakeble::retainedScanResults() == 0);
}

void testConnectedAddressFollowsTheLink() {
  fakeble::resetWorld();
  serveRemote(kKeyboardMap, sizeof kKeyboardMap);
  CHECK(fakeble::beginHost());
  CHECK(std::strcmp(host().connectedAddr(), "") == 0);
  CHECK(fakeble::connectTo(kRemote));
  CHECK(std::strcmp(host().connectedAddr(), kRemote) == 0);
  fakeble::peerDisconnect();
  CHECK(std::strcmp(host().connectedAddr(), "") == 0);
}

void testEndCancelsAPairingWaitBeforeDeletingTheTask() {
  fakeble::resetWorld();
  serveRemote(kKeyboardMap, sizeof kKeyboardMap);
  CHECK(fakeble::beginHost());
  fakeble::holdAt(fakeble::Stage::Security);
  CHECK(host().connect(kRemote));
  CHECK(fakeble::waitUntilHeld(fakeble::Stage::Security));

  CHECK(host().end(1000));
  CHECK(!fakeble::taskDeletedWhileHeld());
  CHECK(!host().isStopping());
  CHECK(!fakeble::clientExists());
  CHECK(!NimBLEDevice::isInitialized());
}

void testEndLeavesAStuckTaskAloneAndFinishesLater() {
  fakeble::resetWorld();
  serveRemote(kKeyboardMap, sizeof kKeyboardMap);
  CHECK(fakeble::beginHost());
  fakeble::holdStubbornlyAt(fakeble::Stage::Connect);
  CHECK(host().connect(kRemote));
  CHECK(fakeble::waitUntilHeld(fakeble::Stage::Connect));

  CHECK(!host().end(0));
  CHECK(!host().isRunning());
  CHECK(host().isStopping());
  CHECK(!host().end(100));
  CHECK(host().isStopping());
  CHECK(fakeble::clientExists());
  CHECK(NimBLEDevice::isInitialized());
  CHECK(!fakeble::taskDeletedWhileHeld());
  CHECK(!fakeble::beginHost());  // nothing may re-initialize under the live task

  fakeble::releaseHold();
  CHECK(host().end(1000));
  CHECK(!host().isStopping());
  CHECK(!fakeble::clientExists());
  CHECK(!NimBLEDevice::isInitialized());
  CHECK(!fakeble::taskDeletedWhileHeld());
  CHECK(fakeble::beginHost());
  CHECK(host().end());
}

void testEndWaitsForTheClientToFinishDisconnecting() {
  fakeble::resetWorld();
  serveRemote(kKeyboardMap, sizeof kKeyboardMap);
  CHECK(fakeble::beginHost());
  CHECK(fakeble::connectTo(kRemote));

  fakeble::lingerOnDisconnect();
  CHECK(!host().end(0));
  CHECK(!host().isConnected());
  CHECK(host().isStopping());
  CHECK(fakeble::clientExists());
  CHECK(NimBLEDevice::isInitialized());
  CHECK(!host().end(50));
  CHECK(fakeble::clientExists());

  fakeble::finishDisconnect();
  CHECK(host().end(0));
  CHECK(!fakeble::clientExists());
  CHECK(!NimBLEDevice::isInitialized());
  CHECK(!host().isStopping());
}

// end() runs on more than one task in an app (main loop and render task). A
// second end() that lands while one is inside the teardown must not tear down
// alongside it, and must not report "stopped" while the stack is still up.
void testSecondEndDuringTeardownReportsStillStopping() {
  fakeble::resetWorld();
  serveRemote(kKeyboardMap, sizeof kKeyboardMap);
  CHECK(fakeble::beginHost());
  CHECK(fakeble::connectTo(kRemote));

  fakeble::holdNextDeinit();
  std::atomic<bool> firstDone{false};
  std::atomic<bool> firstResult{false};
  std::thread first([&] {
    firstResult = host().end(1000);
    firstDone = true;
  });
  CHECK(fakeble::waitUntilDeinitHeld());

  CHECK(!host().end(0));
  CHECK(!host().end(1000));
  CHECK(host().isStopping());
  CHECK(!host().isRunning());
  CHECK(NimBLEDevice::isInitialized());
  CHECK(!firstDone.load());

  fakeble::releaseDeinit();
  first.join();
  CHECK(firstResult.load());
  CHECK(fakeble::maxTeardownOverlap() == 1);
  CHECK(!host().isStopping());
  CHECK(!NimBLEDevice::isInitialized());
  CHECK(host().end(0));
}

// Two tasks retrying end(0) through a link that takes a while to close, as the
// main loop and a render task do around a chapter build with a remote connected.
// Whichever sees true must see the stack fully down; the teardown never overlaps.
void testTwoTasksRetryingEndNeverOverlap() {
  constexpr int kRounds = 25;
  constexpr int kMaxTries = 20000;
  int tornStops = 0;
  int stuck = 0;
  size_t overlap = 0;
  for (int round = 0; round < kRounds; ++round) {
    fakeble::resetWorld();
    serveRemote(kKeyboardMap, sizeof kKeyboardMap);
    CHECK(fakeble::beginHost());
    CHECK(fakeble::connectTo(kRemote));
    fakeble::lingerOnDisconnect();
    fakeble::stallTeardown(2);

    std::atomic<int> torn{0};
    std::atomic<int> gaveUp{0};
    auto retry = [&] {
      for (int tries = 0; tries < kMaxTries; ++tries) {
        if (host().end(0)) {
          if (NimBLEDevice::isInitialized() || fakeble::clientExists() || host().isStopping()) ++torn;
          return;
        }
        std::this_thread::sleep_for(std::chrono::microseconds(50));
      }
      ++gaveUp;
    };
    std::thread loopTask(retry);
    std::thread renderTask(retry);
    std::this_thread::sleep_for(std::chrono::milliseconds(round % 5));
    fakeble::finishDisconnect();
    loopTask.join();
    renderTask.join();
    tornStops += torn.load();
    stuck += gaveUp.load();
    if (fakeble::maxTeardownOverlap() > overlap) overlap = fakeble::maxTeardownOverlap();
  }
  CHECK(overlap == 1);
  CHECK(tornStops == 0);
  CHECK(stuck == 0);
  fakeble::resetWorld();
}

// Both remotes bonded, nothing connected, every later connect failing, and the
// connect log cleared: the start of a reader visit with the remotes switched off.
void bondTwoRemotesThenSwitchThemOff() {
  fakeble::resetWorld();
  serveRemote(kKeyboardMap, sizeof kKeyboardMap);
  CHECK(fakeble::beginHost());
  CHECK(fakeble::connectTo(kRemote));
  host().disconnect();
  CHECK(fakeble::connectTo(kSecondRemote));
  host().disconnect();
  CHECK(host().pairedCount() == 2);
  CHECK(host().end());
  fakeble::failConnects(true);
  CHECK(fakeble::beginHost());
  const size_t before = fakeble::connectAddresses().size();
  CHECK(before == 2);
}

// One poll, then wait for the connection task to finish what it started.
void pollOnce() {
  host().poll();
  CHECK(fakeble::waitForWorkerIdle());
}

size_t attemptsAt(const char* addr) {
  size_t n = 0;
  const std::vector<std::string> all = fakeble::connectAddresses();
  for (size_t i = 2; i < all.size(); ++i) n += all[i] == addr ? 1 : 0;
  return n;
}

// Pairing from the scan list after the scan ended, while the default turn over the bonds still
// dials a remote that is away: the app's connect ends that attempt and goes ahead.
void testConnectEndsAReconnectInFlight() {
  bondTwoRemotesThenSwitchThemOff();
  fakeble::failConnects(false);
  fakeble::holdAt(fakeble::Stage::Connect);
  for (int i = 0; i < 3 && !host().isConnecting(); ++i) {  // the default turn waits out its backoff
    fakeble::advanceMillis(4001);
    host().poll();
  }
  CHECK(fakeble::waitUntilHeld(fakeble::Stage::Connect));
  CHECK(host().connect(kSecondRemote));
  CHECK(waitConnected());
  CHECK(std::strcmp(host().connectedAddr(), kSecondRemote) == 0);
}

// The attempt in flight already has its link and is pairing. Ending it leaves the client
// disconnecting for a while, and NimBLE refuses to connect until that is over.
void testConnectWaitsForTheClientAfterEndingAPairing() {
  bondTwoRemotesThenSwitchThemOff();
  fakeble::failConnects(false);
  fakeble::holdAt(fakeble::Stage::Security);
  for (int i = 0; i < 3 && !host().isConnecting(); ++i) {
    fakeble::advanceMillis(4001);
    host().poll();
  }
  CHECK(fakeble::waitUntilHeld(fakeble::Stage::Security));
  fakeble::lingerOnDisconnect();
  std::thread peer([] {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    fakeble::finishDisconnect();
  });
  const bool started = host().connect(kSecondRemote);
  peer.join();
  CHECK(started);
  CHECK(waitConnected());
  CHECK(std::strcmp(host().connectedAddr(), kSecondRemote) == 0);
}

void testSelectedPeerIsTheOnlyOneRetriedSixTimes() {
  bondTwoRemotesThenSwitchThemOff();
  CHECK(host().armSelectedPeerReconnect(kSecondRemote));
  pollOnce();
  CHECK(attemptsAt(kSecondRemote) == 1);  // at once, not after the first backoff
  fakeble::advanceMillis(3999);
  pollOnce();
  CHECK(attemptsAt(kSecondRemote) == 1);
  for (int i = 0; i < 12; ++i) {
    fakeble::advanceMillis(4000);
    pollOnce();
  }
  CHECK(attemptsAt(kSecondRemote) == 6);
  CHECK(attemptsAt(kRemote) == 0);  // no fallback to the other bond
}

void testSelectedPlanStartsNothingAfterItsWindow() {
  bondTwoRemotesThenSwitchThemOff();
  CHECK(host().armSelectedPeerReconnect(kSecondRemote));
  pollOnce();
  fakeble::advanceMillis(120000);
  pollOnce();
  CHECK(attemptsAt(kSecondRemote) == 1);
  CHECK(attemptsAt(kRemote) == 0);
}

void testArmIsRefusedWhenItCannotApply() {
  bondTwoRemotesThenSwitchThemOff();
  CHECK(!host().armSelectedPeerReconnect(nullptr));
  CHECK(!host().armSelectedPeerReconnect("AA:BB"));
  CHECK(!host().armSelectedPeerReconnect("AA:BB:CC:DD:EE:99"));  // not bonded
  host().startScan(1000);
  CHECK(!host().armSelectedPeerReconnect(kSecondRemote));
  CHECK(host().isScanning());
  host().stopScan();
  CHECK(host().armSelectedPeerReconnect(kSecondRemote));
  CHECK(!host().armSelectedPeerReconnect(kSecondRemote));  // one plan at a time

  fakeble::failConnects(false);
  CHECK(fakeble::connectTo(kRemote));
  CHECK(!host().armSelectedPeerReconnect(kSecondRemote));
  CHECK(host().isConnected());
}

void testConnectAndDisconnectCancelThePlan() {
  bondTwoRemotesThenSwitchThemOff();
  CHECK(host().armSelectedPeerReconnect(kSecondRemote));
  CHECK(host().connect(kRemote));
  CHECK(fakeble::waitForWorkerIdle());
  fakeble::advanceMillis(4001);
  pollOnce();
  // The default turn over the bonds again (first bond first), not the plan.
  CHECK(attemptsAt(kSecondRemote) == 0);
  CHECK(attemptsAt(kRemote) == 2);

  bondTwoRemotesThenSwitchThemOff();
  CHECK(host().armSelectedPeerReconnect(kSecondRemote));
  host().disconnect();
  fakeble::advanceMillis(4001);
  pollOnce();
  CHECK(attemptsAt(kSecondRemote) == 0);
  CHECK(attemptsAt(kRemote) == 0);  // disconnect() also pauses auto-reconnect
}

void testSelectedPeerThatDropsGetsAFreshPlan() {
  bondTwoRemotesThenSwitchThemOff();
  fakeble::failConnects(false);
  CHECK(host().armSelectedPeerReconnect(kSecondRemote));
  pollOnce();
  CHECK(host().isConnected());
  CHECK(std::strcmp(host().connectedAddr(), kSecondRemote) == 0);
  fakeble::advanceMillis(200000);  // long past the first plan's window
  fakeble::peerDisconnect();
  fakeble::advanceMillis(4000);
  pollOnce();
  CHECK(host().isConnected());
  CHECK(attemptsAt(kSecondRemote) == 2);
  CHECK(attemptsAt(kRemote) == 0);
}

// --- Bonded pick (armBondedReconnect) ----------------------------------------------

// Two bonded remotes, both off, the bonded pick armed; connects succeed again.
void armPickWithTwoRemotesOff(freeink::PickPolicy policy, const char* priority) {
  bondTwoRemotesThenSwitchThemOff();
  fakeble::failConnects(false);
  CHECK(host().armBondedReconnect(policy, priority));
  pollOnce();
}

void testBondedPickTakesTheRemoteSwitchedOn() {
  armPickWithTwoRemotesOff(freeink::PickPolicy::First, nullptr);
  CHECK(host().isScanning());
  CHECK(!fakeble::scanIsActive());                              // passive: no wait for a scan response
  CHECK(fakeble::scanFiltersDuplicates());                      // one report per advertiser and scan
  CHECK(attemptsAt(kRemote) + attemptsAt(kSecondRemote) == 0);  // nothing dialled blind
  fakeble::advertise(kSecondRemote, "");
  pollOnce();
  CHECK(host().isConnected());
  CHECK(std::strcmp(host().connectedAddr(), kSecondRemote) == 0);
  CHECK(attemptsAt(kRemote) == 0);
  CHECK(!host().isScanning());
  CHECK(host().deviceCount() == 0);  // a bond heard here is not a pairing candidate
}

void testBondedPickIgnoresPeersThatAreNotBonded() {
  armPickWithTwoRemotesOff(freeink::PickPolicy::First, nullptr);
  fakeble::advertise("AA:BB:CC:DD:EE:99", "Keyboard");
  pollOnce();
  CHECK(!host().isConnected());
  CHECK(fakeble::connectAddresses().size() == 2);
  CHECK(host().deviceCount() == 0);
}

// The case reported with two remotes: the one used last is away, the other is on.
void testBondedPickSwitchesToTheOtherRemoteAfterADrop() {
  armPickWithTwoRemotesOff(freeink::PickPolicy::Priority, kRemote);
  fakeble::advertise(kRemote, "");
  pollOnce();
  CHECK(std::strcmp(host().connectedAddr(), kRemote) == 0);
  fakeble::peerDisconnect();
  pollOnce();
  CHECK(host().isScanning());
  fakeble::advertise(kSecondRemote, "");
  fakeble::advanceMillis(3000);
  pollOnce();
  CHECK(host().isConnected());
  CHECK(std::strcmp(host().connectedAddr(), kSecondRemote) == 0);
}

void testPriorityWaitsForItsRemoteThenTakesAnother() {
  armPickWithTwoRemotesOff(freeink::PickPolicy::Priority, kRemote);
  fakeble::advertise(kSecondRemote, "");
  pollOnce();
  fakeble::advanceMillis(2999);
  pollOnce();
  CHECK(!host().isConnected());
  fakeble::advanceMillis(1);
  pollOnce();
  CHECK(std::strcmp(host().connectedAddr(), kSecondRemote) == 0);

  armPickWithTwoRemotesOff(freeink::PickPolicy::Priority, kRemote);
  fakeble::advertise(kSecondRemote, "");
  fakeble::advertise(kRemote, "");
  pollOnce();
  CHECK(std::strcmp(host().connectedAddr(), kRemote) == 0);
  CHECK(attemptsAt(kSecondRemote) == 0);
}

void testBondedPickWaitsAfterAFailedConnect() {
  armPickWithTwoRemotesOff(freeink::PickPolicy::First, nullptr);
  fakeble::failConnects(true);
  fakeble::advertise(kRemote, "");
  pollOnce();
  CHECK(attemptsAt(kRemote) == 1);
  pollOnce();
  fakeble::advertise(kRemote, "");
  fakeble::advanceMillis(3999);
  pollOnce();
  CHECK(attemptsAt(kRemote) == 1);
  fakeble::advertise(kRemote, "");
  fakeble::advanceMillis(1);
  pollOnce();
  CHECK(attemptsAt(kRemote) == 2);
}

// A remote that fails to connect is not kept as the pick: the other one can win next.
void testBondedPickMovesOnFromARemoteThatFailed() {
  armPickWithTwoRemotesOff(freeink::PickPolicy::First, nullptr);
  fakeble::failConnects(true);
  fakeble::advertise(kRemote, "");
  pollOnce();
  CHECK(attemptsAt(kRemote) == 1);
  fakeble::failConnects(false);
  pollOnce();
  fakeble::advertise(kSecondRemote, "");
  fakeble::advanceMillis(4000);
  pollOnce();
  CHECK(std::strcmp(host().connectedAddr(), kSecondRemote) == 0);
}

// A bond that keeps failing (its side lost the keys) is dropped for the window, so it
// cannot starve the remote that works.
void testBondedPickDropsARemoteThatFailsTwice() {
  armPickWithTwoRemotesOff(freeink::PickPolicy::First, nullptr);
  fakeble::failSecurity(true);
  for (int i = 0; i < 2; ++i) {
    fakeble::advertise(kRemote, "");
    pollOnce();
    pollOnce();
    fakeble::advanceMillis(4000);
  }
  CHECK(attemptsAt(kRemote) == 2);
  // The other remote is heard (its connect times out, which does not count).
  fakeble::failSecurity(false);
  fakeble::failConnects(true);
  fakeble::advertise(kSecondRemote, "");
  pollOnce();
  pollOnce();
  CHECK(attemptsAt(kSecondRemote) == 1);
  fakeble::failConnects(false);
  fakeble::advanceMillis(4000);
  fakeble::advertise(kRemote, "");
  pollOnce();
  CHECK(attemptsAt(kRemote) == 2);  // skipped: another remote is around
  fakeble::advertise(kSecondRemote, "");
  pollOnce();
  CHECK(std::strcmp(host().connectedAddr(), kSecondRemote) == 0);
  // A fresh window (after this link drops) gives the first remote its turns back.
  fakeble::peerDisconnect();
  pollOnce();
  fakeble::advertise(kRemote, "");
  pollOnce();
  CHECK(std::strcmp(host().connectedAddr(), kRemote) == 0);
}

// With no other remote heard, the one that failed keeps its turns: skipping it would
// only leave nothing to connect.
void testTheOnlyRemoteHeardIsNotSkipped() {
  armPickWithTwoRemotesOff(freeink::PickPolicy::First, nullptr);
  fakeble::failSecurity(true);
  for (int i = 0; i < 2; ++i) {
    fakeble::advertise(kRemote, "");
    pollOnce();
    pollOnce();
    fakeble::advanceMillis(4000);
  }
  fakeble::failSecurity(false);
  fakeble::advertise(kRemote, "");
  pollOnce();
  CHECK(attemptsAt(kRemote) == 3);
  CHECK(std::strcmp(host().connectedAddr(), kRemote) == 0);
}

// Connect timeouts (a remote still waking, or busy with a phone) do not shut out the
// only remote: it keeps its turns.
void testConnectTimeoutsDoNotShutOutARemote() {
  armPickWithTwoRemotesOff(freeink::PickPolicy::First, nullptr);
  fakeble::failConnects(true);
  for (int i = 0; i < 3; ++i) {
    fakeble::advertise(kRemote, "");
    pollOnce();
    pollOnce();
    fakeble::advanceMillis(4000);
  }
  fakeble::failConnects(false);
  fakeble::advertise(kRemote, "");
  pollOnce();
  CHECK(attemptsAt(kRemote) == 4);
  CHECK(std::strcmp(host().connectedAddr(), kRemote) == 0);
}

// A refused plan leaves the bonded pick armed.
void testRefusedSelectedPlanKeepsTheBondedPick() {
  armPickWithTwoRemotesOff(freeink::PickPolicy::First, nullptr);
  CHECK(!host().armSelectedPeerReconnect("AA:BB:CC:DD:EE:99"));  // not bonded
  CHECK(host().isScanning());
  fakeble::advertise(kSecondRemote, "");
  pollOnce();
  CHECK(std::strcmp(host().connectedAddr(), kSecondRemote) == 0);
}

void testSavedBondIsReadWithoutTheRadio() {
  fakeble::resetWorld();
  freeink::PairedHidDevice dev;
  CHECK(!host().firstSavedBond(dev));
  bondTwoRemotesThenSwitchThemOff();
  CHECK(host().end());
  CHECK(host().firstSavedBond(dev));
  CHECK(std::strcmp(dev.addr, kRemote) == 0);
  CHECK(fakeble::beginHost());
  host().forget(kRemote);
  CHECK(host().firstSavedBond(dev));
  CHECK(std::strcmp(dev.addr, kSecondRemote) == 0);
}

void testBondedPickIsRefusedOrCancelled() {
  fakeble::resetWorld();
  CHECK(!host().armBondedReconnect(freeink::PickPolicy::First, nullptr));  // before begin()
  CHECK(fakeble::beginHost());
  CHECK(!host().armBondedReconnect(freeink::PickPolicy::First, nullptr));  // no bonds

  // Refused during the app's own scan, which it does not take over.
  bondTwoRemotesThenSwitchThemOff();
  host().startScan(1000);
  CHECK(!host().armBondedReconnect(freeink::PickPolicy::First, nullptr));
  fakeble::advertise(kRemote, "Remote");
  CHECK(host().deviceCount() == 1);
  host().stopScan();

  // A scan the app starts is a pairing scan again.
  armPickWithTwoRemotesOff(freeink::PickPolicy::First, nullptr);
  host().startScan(1000);
  CHECK(fakeble::scanIsActive());
  CHECK(!fakeble::scanFiltersDuplicates());  // names ride in later reports
  fakeble::advertise(kRemote, "Remote");
  pollOnce();
  CHECK(!host().isConnected());
  CHECK(host().deviceCount() == 1);

  armPickWithTwoRemotesOff(freeink::PickPolicy::First, nullptr);
  host().disconnect();
  pollOnce();
  CHECK(!host().isScanning());

  armPickWithTwoRemotesOff(freeink::PickPolicy::First, nullptr);
  CHECK(host().end());
  CHECK(fakeble::beginHost());
  pollOnce();
  CHECK(!host().isScanning());
}

void testBondedPickSkipsABondThatCannotConnect() {
  armPickWithTwoRemotesOff(freeink::PickPolicy::First, nullptr);
  fakeble::advertise(kRemote, "", /*connectable=*/false);
  pollOnce();
  CHECK(!host().isConnected());
  CHECK(fakeble::connectAddresses().size() == 2);
}

void testBondedPickScansAgainOnlyInsideItsWindow() {
  armPickWithTwoRemotesOff(freeink::PickPolicy::First, nullptr);
  fakeble::endScan();
  pollOnce();
  CHECK(host().isScanning());  // a timed-out scan starts again
  fakeble::advanceMillis(120000);
  fakeble::endScan();
  pollOnce();
  CHECK(!host().isScanning());  // no scan after the window: the app's idle stop can run
  fakeble::advertise(kRemote, "");
  pollOnce();
  CHECK(!host().isConnected());
}

void testBondedPickDropOpensAFreshWindow() {
  armPickWithTwoRemotesOff(freeink::PickPolicy::First, nullptr);
  fakeble::advertise(kRemote, "");
  pollOnce();
  CHECK(host().isConnected());
  fakeble::advanceMillis(200000);
  fakeble::peerDisconnect();
  pollOnce();
  CHECK(host().isScanning());
}

void testBondedPickArmedWhileLinkedWaitsForTheDrop() {
  bondTwoRemotesThenSwitchThemOff();
  fakeble::failConnects(false);
  CHECK(fakeble::connectTo(kRemote));
  const size_t dialled = fakeble::connectAddresses().size();
  CHECK(host().armBondedReconnect(freeink::PickPolicy::First, nullptr));
  pollOnce();
  CHECK(!host().isScanning());
  CHECK(fakeble::connectAddresses().size() == dialled);
  fakeble::peerDisconnect();
  pollOnce();
  CHECK(host().isScanning());
  fakeble::advertise(kSecondRemote, "");
  pollOnce();
  CHECK(std::strcmp(host().connectedAddr(), kSecondRemote) == 0);
}

void testForgetWhileBondedPickWaits() {
  armPickWithTwoRemotesOff(freeink::PickPolicy::Priority, kRemote);
  fakeble::advertise(kSecondRemote, "");
  host().forget(kSecondRemote);
  fakeble::advanceMillis(3000);
  pollOnce();
  CHECK(!host().isConnected());  // the forgotten remote is not dialled
  CHECK(fakeble::connectAddresses().size() == 2);

  // Forgetting the priority remote leaves the pick as First.
  armPickWithTwoRemotesOff(freeink::PickPolicy::Priority, kRemote);
  host().forget(kRemote);
  fakeble::advertise(kSecondRemote, "");
  pollOnce();
  CHECK(std::strcmp(host().connectedAddr(), kSecondRemote) == 0);
}

void testPriorityThatIsNotBondedActsAsFirst() {
  armPickWithTwoRemotesOff(freeink::PickPolicy::Priority, "AA:BB:CC:DD:EE:99");
  fakeble::advertise(kSecondRemote, "");
  pollOnce();
  CHECK(std::strcmp(host().connectedAddr(), kSecondRemote) == 0);
}

void testSelectedPlanAndBondedPickReplaceEachOther() {
  armPickWithTwoRemotesOff(freeink::PickPolicy::First, nullptr);
  CHECK(host().isScanning());
  CHECK(host().armSelectedPeerReconnect(kSecondRemote));  // its own scan does not refuse it
  CHECK(!host().isScanning());
  fakeble::advertise(kRemote, "");
  pollOnce();
  CHECK(attemptsAt(kRemote) == 0);
  CHECK(attemptsAt(kSecondRemote) == 1);
}

// --- Raw button edges ------------------------------------------------------------

// A remote with no readable Report Map and one Input report declaring `reportId`.
int connectBareRemote(uint8_t reportId) {
  fakeble::resetWorld();
  const int in = fakeble::addInputReport(reportId);
  CHECK(fakeble::beginHost());
  CHECK(fakeble::connectTo(kRemote));
  return in;
}

void frame(int in, std::initializer_list<uint8_t> bytes) {
  const std::vector<uint8_t> data(bytes);
  fakeble::notify(in, data.data(), data.size());
}

std::vector<freeink::RawButtonEvent> drainRaw() {
  std::vector<freeink::RawButtonEvent> edges;
  freeink::RawButtonEvent ev;
  while (host().popRawButton(ev)) edges.push_back(ev);
  return edges;
}

void testRawEdgeNamesTheReportAndTheByte() {
  const int in = connectBareRemote(3);
  freeink::RawButtonEvent ev;
  CHECK(!host().popRawButton(ev));
  frame(in, {0x00, 0x02, 0x00});
  frame(in, {0x00, 0x00, 0x00});
  const std::vector<freeink::RawButtonEvent> edges = drainRaw();
  CHECK(edges.size() == 2);
  if (edges.size() != 2) return;
  CHECK(edges[0].pressed);
  CHECK(edges[0].code() == 0x030102u);
  CHECK(edges[0].keycode == 0x02);  // what the key decode read from the same frame
  CHECK(!edges[1].pressed);
  CHECK(edges[1].code() == 0x030102u);
  CHECK(!edges[1].wasRest);
  freeink::KeyEvent key;
  CHECK(host().popKey(key) && key.keycode == 0x02);  // the key path is unchanged
}

void testKeyboardModifierByteIsNotTheButton() {
  fakeble::resetWorld();
  serveRemote(kKeyboardMap, sizeof kKeyboardMap);
  CHECK(fakeble::beginHost());
  CHECK(fakeble::connectTo(kRemote));
  frame(g_inputReport, {0x02, 0, 0x04, 0, 0, 0, 0, 0});  // Shift + A
  frame(g_inputReport, {0x02, 0, 0, 0, 0, 0, 0, 0});     // A up, Shift still down
  frame(g_inputReport, {0, 0, 0, 0, 0, 0, 0, 0});
  const std::vector<freeink::RawButtonEvent> edges = drainRaw();
  CHECK(edges.size() == 2);
  if (edges.size() != 2) return;
  CHECK(edges[0].pressed && edges[0].code() == 0x000204u);
  CHECK(edges[0].keycode == 0x04 && edges[0].mods == 0x02);
  CHECK(!edges[1].pressed && edges[1].code() == 0x000204u);
}

// A keyboard map with no modifier keys: a bare key array, as the Flic Duo sends
// ("4F 00 .." for Right Arrow). Byte 0 is the key.
void testBareKeyArrayReadsByteZeroAsAKey() {
  // The Flic Duo's own Report Map: four 16-bit key slots, no modifier byte.
  constexpr uint8_t kBareKeyArrayMap[] = {
      0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, 0x01,  // Generic Desktop, Keyboard, Report ID 1
      0x75, 0x10, 0x95, 0x04, 0x15, 0x00, 0x25, 0xFF,  //   4 x 16 bits
      0x05, 0x07, 0x19, 0x00, 0x29, 0xFF,              //   Keyboard page, usages 0..0xFF
      0x81, 0x00,                                      //   Input: key array
      0xC0,                                            // End Collection
  };
  fakeble::resetWorld();
  const int mapChar = fakeble::addCharacteristic(0x2A4B, true, false, false);
  fakeble::setValue(mapChar, kBareKeyArrayMap, sizeof kBareKeyArrayMap);
  const int in = fakeble::addInputReport(1);
  const int other = fakeble::addInputReport(2);  // the Flic also has one its map does not describe
  CHECK(fakeble::beginHost());
  CHECK(fakeble::connectTo(kRemote));
  frame(in, {0x4F, 0, 0, 0, 0, 0, 0, 0});  // Right Arrow, slot 1
  frame(in, {0, 0, 0, 0, 0, 0, 0, 0});

  freeink::KeyEvent ev;
  CHECK(host().popKey(ev) && ev.keycode == 0x4F && ev.special == freeink::SpecialKey::Right && ev.mods == 0);
  const std::vector<freeink::RawButtonEvent> edges = drainRaw();
  CHECK(edges.size() == 2);
  if (edges.size() != 2) return;
  CHECK(edges[0].pressed && edges[0].value == 0x4F && edges[0].byteIndex == 0 && edges[0].reportId == 1);
  CHECK(!edges[1].pressed && edges[1].value == 0x4F);

  frame(in, {0, 0, 0, 0, 0, 0, 0x50, 0});  // Left Arrow, slot 4
  frame(in, {0, 0, 0, 0, 0, 0, 0, 0});
  CHECK(host().popKey(ev) && ev.keycode == 0x50);
  frame(in, {0, 0x4F, 0, 0, 0, 0, 0, 0});  // 0x4F00 and 0x014F: above the map's
  frame(in, {0, 0, 0, 0, 0, 0, 0, 0});     // logical maximum, so not keys
  frame(in, {0x4F, 0x01, 0, 0, 0, 0, 0, 0});
  frame(in, {0, 0, 0, 0, 0, 0, 0, 0});
  CHECK(!host().popKey(ev));

  // Only the map's report id and length are bare keys; others keep the boot decode.
  drainRaw();
  frame(other, {0x4F, 0, 0, 0, 0, 0, 0, 0});
  frame(other, {0, 0, 0, 0, 0, 0, 0, 0});
  frame(in, {0x4F, 0, 0, 0, 0, 0, 0});
  frame(in, {0, 0, 0, 0, 0, 0, 0});
  CHECK(!host().popKey(ev));
  CHECK(drainRaw().empty());
}

// A map with a second Input (here a consumer array after the keyboard array) is
// not a bare key array: byte 0 of its keyboard report is not read as a key.
void testMapWithSecondInputKeepsBootDecode() {
  constexpr uint8_t kCompositeMap[] = {
      0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, 0x01,  // Keyboard, Report ID 1
      0x75, 0x10, 0x95, 0x04, 0x15, 0x00, 0x25, 0xFF,  //   4 x 16 bits (the Flic's report)
      0x05, 0x07, 0x19, 0x00, 0x29, 0xFF, 0x81, 0x00,  //   Input: key array
      0xC0,                                            // End Collection
      0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x85, 0x02,  // Consumer Control, Report ID 2
      0x75, 0x10, 0x95, 0x04, 0x15, 0x00, 0x26, 0xFF,  //   4 x 16 bits
      0x03, 0x19, 0x00, 0x2A, 0xFF, 0x03, 0x81, 0x00,  //   Input: usage array
      0xC0,                                            // End Collection
  };
  fakeble::resetWorld();
  const int mapChar = fakeble::addCharacteristic(0x2A4B, true, false, false);
  fakeble::setValue(mapChar, kCompositeMap, sizeof kCompositeMap);
  const int in = fakeble::addInputReport(1);
  CHECK(fakeble::beginHost());
  CHECK(fakeble::connectTo(kRemote));
  frame(in, {0x4F, 0, 0, 0, 0, 0, 0, 0});
  frame(in, {0, 0, 0, 0, 0, 0, 0, 0});
  freeink::KeyEvent ev;
  CHECK(!host().popKey(ev));
}

// The same keyboard with a vendor status byte declared ahead of its keys (an Input
// that is not a key array): byte 0 stays the boot layout's modifier byte.
void testKeyboardWithOtherInputsKeepsBootLayout() {
  constexpr uint8_t kStatusByteMap[] = {
      0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x75, 0x08, 0x95, 0x02,  // Keyboard, 2 x 8 bits
      0x81, 0x01,                                                  //   Input: constant
      0x95, 0x06, 0x05, 0x07, 0x19, 0x00, 0x29, 0xFF, 0x81, 0x00,  //   Input: 6 keys
      0xC0,
  };
  fakeble::resetWorld();
  serveRemote(kStatusByteMap, sizeof kStatusByteMap);
  CHECK(fakeble::beginHost());
  CHECK(fakeble::connectTo(kRemote));
  frame(g_inputReport, {0x07, 0, 0x4F, 0, 0, 0, 0, 0});  // status 0x07, Right Arrow
  freeink::KeyEvent ev;
  CHECK(host().popKey(ev) && ev.keycode == 0x4F);
  CHECK(!host().popKey(ev));  // no phantom key 0x07
}

void testStreamedHoldIsOnePressAndOneRelease() {
  const int in = connectBareRemote(3);
  unsigned long lastFrameMs = 0;
  for (int i = 0; i < 6; ++i) {
    frame(in, {0x00, 0x02, 0x00});
    lastFrameMs = fakeble::clockMs();
    fakeble::advanceMillis(40);
    host().poll();
  }
  CHECK(drainRaw().size() == 1);  // the press only, while the frames keep coming
  fakeble::advanceMillis(200);
  host().poll();
  const std::vector<freeink::RawButtonEvent> edges = drainRaw();
  CHECK(edges.size() == 1);
  if (edges.size() != 1) return;
  CHECK(!edges[0].pressed);
  CHECK(edges[0].atMs == lastFrameMs);  // dated by the last frame, when it came up
}

void testSilentHoldKeepsItsReleaseForTheReleaseFrame() {
  const int in = connectBareRemote(3);
  frame(in, {0x00, 0x02, 0x00});
  fakeble::advanceMillis(1000);
  host().poll();
  CHECK(drainRaw().size() == 1);  // still held: one frame per edge, no stream
  frame(in, {0x00, 0x00, 0x00});
  const std::vector<freeink::RawButtonEvent> edges = drainRaw();
  CHECK(edges.size() == 1 && !edges[0].pressed);
}

void testPressOnlyFramesAfterSilenceAreNewPresses() {
  const int in = connectBareRemote(6);
  for (int i = 0; i < 3; ++i) {
    frame(in, {0x01});
    fakeble::advanceMillis(400);
    host().poll();
  }
  int presses = 0;
  int releases = 0;
  for (const freeink::RawButtonEvent& e : drainRaw()) {
    CHECK(e.code() == 0x060001u);
    (e.pressed ? presses : releases)++;
  }
  CHECK(presses == 3);
  CHECK(releases == 2);  // the third is still open
}

void testStatusByteAtConnectIsFlaggedAsTheRest() {
  // A remote whose idle frame is "10 00 00": its first frame reads as a press
  // against the zero guess until the next frame shows it was the rest.
  const int in = connectBareRemote(0);
  frame(in, {0x10, 0x00, 0x00});
  frame(in, {0x10, 0x02, 0x00});
  frame(in, {0x10, 0x00, 0x00});
  const std::vector<freeink::RawButtonEvent> edges = drainRaw();
  CHECK(edges.size() == 4);
  if (edges.size() != 4) return;
  CHECK(edges[0].pressed && edges[0].code() == 0x000010u);
  CHECK(!edges[1].pressed && edges[1].code() == 0x000010u && edges[1].wasRest);
  CHECK(edges[2].pressed && edges[2].code() == 0x000102u);
  CHECK(!edges[3].pressed && edges[3].code() == 0x000102u && !edges[3].wasRest);
}

void testFullRingDropsWholePressesNeverAReleaseAlone() {
  const int in = connectBareRemote(3);
  for (int i = 0; i < 9; ++i) {
    frame(in, {0x00, 0x02, 0x00});
    frame(in, {0x00, 0x00, 0x00});
  }
  std::vector<freeink::RawButtonEvent> edges = drainRaw();
  CHECK(edges.size() == 16);  // eight taps; the ninth is dropped whole
  for (size_t i = 0; i < edges.size(); ++i) CHECK(edges[i].pressed == (i % 2 == 0));

  // One slot free: a press would fit, its release would not, so the press stays out.
  for (int i = 0; i < 8; ++i) {
    frame(in, {0x00, 0x02, 0x00});
    frame(in, {0x00, 0x00, 0x00});
  }
  freeink::RawButtonEvent first;
  CHECK(host().popRawButton(first) && first.pressed);
  frame(in, {0x00, 0x02, 0x00});
  frame(in, {0x00, 0x00, 0x00});
  edges = drainRaw();
  CHECK(edges.size() == 15);
  CHECK(!edges.empty() && !edges.back().pressed);
}

void testAxisGamepadButtonComesAsOneTapNamedByItsZone() {
  const int in = connectBareRemote(0);
  frame(in, {0x13, 0xD0, 0x07, 0xD0, 0x07});  // pressed, axes still centred
  frame(in, {0x13, 0xD0, 0x07, 0x84, 0x03});  // axis 2 ramped low
  frame(in, {0x12, 0xD0, 0x07, 0x84, 0x03});  // released: the decoder reads the zone
  const std::vector<freeink::RawButtonEvent> edges = drainRaw();
  CHECK(edges.size() == 2);
  if (edges.size() != 2) return;
  CHECK(edges[0].pressed && edges[0].code() == 0xFFFF43u && edges[0].keycode == 0x43);
  CHECK(!edges[1].pressed && edges[1].code() == 0xFFFF43u);
}

void testNextLinkStartsWithNoButtonHeld() {
  const int in = connectBareRemote(3);
  frame(in, {0x00, 0x02, 0x00});
  fakeble::peerDisconnect();
  CHECK(fakeble::connectTo(kRemote));
  frame(in, {0x00, 0x02, 0x00});
  const std::vector<freeink::RawButtonEvent> edges = drainRaw();
  CHECK(edges.size() == 2);
  for (const freeink::RawButtonEvent& e : edges) CHECK(e.pressed);
}

}  // namespace

void testRemoteButtonProfiles() {
  using namespace freeink;
  CHECK(remoteButtonProfileIndex(nullptr) == -1);
  CHECK(remoteButtonProfileIndex("") == -1);
  CHECK(remoteButtonProfileIndex("Other") == -1);
  const int free3 = remoteButtonProfileIndex("Free3-R");
  CHECK(free3 >= 0);
  const auto &third = kRemoteButtonProfiles[free3];
  CHECK(third.count == 2);
  CHECK(third.buttons[0].code == 0x000102 &&
        third.buttons[0].key == RemoteKey::PageDown);
  CHECK(third.buttons[1].code == 0x000008 &&
        third.buttons[1].key == RemoteKey::PageUp);
  CHECK(third.buttons[0].anyReport && third.buttons[1].anyReport);
  const int boox = remoteButtonProfileIndex("BOOX Keypage");
  CHECK(boox >= 0);
  const auto &keys = kRemoteButtonProfiles[boox];
  CHECK(keys.count == 4);
  const uint32_t codes[] = {0x030002, 0x030001, 0x030004, 0x030008};
  for (size_t i = 0; i < 4; ++i) {
    CHECK(keys.buttons[i].code == codes[i]);
    CHECK(keys.buttons[i].key ==
          (i % 2 == 0 ? RemoteKey::Right : RemoteKey::Left));
    CHECK(!keys.buttons[i].anyReport);
  }
}

// A remote that naps between presses (a Free2 on its Kobo/PC firmware) asks for
// latency 10 and a 6 s timeout: the interval and latency are taken, the timeout is
// the host's 8 s.
void testPeerConnParamsAcceptedWithHostTimeout() {
  freeink::ConnParamsRequest free2{16, 24, 10, 600};
  CHECK(freeink::acceptPeerConnParams(free2));
  CHECK(free2.itvlMin == 16 && free2.itvlMax == 24 && free2.latency == 10);
  CHECK(free2.supervisionTimeout == freeink::kHostSupervisionTimeout);
  freeink::ConnParamsRequest longer{16, 24, 10, 2000};
  CHECK(freeink::acceptPeerConnParams(longer));
  CHECK(longer.supervisionTimeout == 2000);
  freeink::ConnParamsRequest beyondSpec{16, 24, 10, 5000};
  CHECK(freeink::acceptPeerConnParams(beyondSpec));
  CHECK(beyondSpec.supervisionTimeout == freeink::kMaxSupervisionTimeout);
  freeink::ConnParamsRequest edge{freeink::kMinInterval, freeink::kMaxAcceptedInterval,
                                  freeink::kMaxAcceptedLatency, 0};
  CHECK(freeink::acceptPeerConnParams(edge));
}

// Outside the bounds the request is refused and left as it came.
void testPeerConnParamsOutOfBoundsRejected() {
  freeink::ConnParamsRequest slow{80, 400, 0, 800};  // a 500 ms interval
  CHECK(!freeink::acceptPeerConnParams(slow));
  CHECK(slow.itvlMax == 400 && slow.supervisionTimeout == 800);
  freeink::ConnParamsRequest sleepy{16, 24, 100, 600};
  CHECK(!freeink::acceptPeerConnParams(sleepy));
  CHECK(sleepy.supervisionTimeout == 600);
  freeink::ConnParamsRequest inverted{24, 16, 0, 800};
  CHECK(!freeink::acceptPeerConnParams(inverted));
  freeink::ConnParamsRequest tooFast{4, 8, 0, 800};
  CHECK(!freeink::acceptPeerConnParams(tooFast));
}

// A full BLE keyboard exposing Boot Keyboard Input (0x2A22) receives Boot Protocol
// notifications in the 8-byte boot layout alongside any 0x2A4D reports.
void testBootKeyboardPreferredAndDecoded() {
  fakeble::resetWorld();
  const int bootIdx = fakeble::addCharacteristic(0x2A22, false, false, true);
  fakeble::addInputReport(1);
  CHECK(fakeble::beginHost());
  CHECK(fakeble::connectTo("11:22:33:44:55:66"));

  const uint8_t pressA[8] = {0x02, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00};  // Shift + 'a'
  const uint8_t release[8] = {0};
  CHECK(fakeble::notify(bootIdx, pressA, sizeof pressA));
  freeink::KeyEvent ev{};
  CHECK(fakeble::host().popKey(ev));
  CHECK(ev.keycode == 0x04 && ev.mods == 0x02);
  CHECK(fakeble::notify(bootIdx, release, sizeof release));
  CHECK(!fakeble::host().popKey(ev));
}

// An NKRO keyboard whose Report Map declares a 1-bit-per-key bitmap on Usage Page 0x07
// (e.g. Logitech MX Keys S) decodes modifiers and active key usages from Report Protocol.
void testNkroBitmapReportMapDecoded() {
  fakeble::resetWorld();
  // Report ID 1: 8-bit modifier byte (0xE0..0xE7) + 120-bit key bitmap (usage 0x00..0x77).
  const uint8_t reportMap[] = {
      0x05, 0x01,  // Usage Page (Generic Desktop)
      0x09, 0x06,  // Usage (Keyboard)
      0xA1, 0x01,  // Collection (Application)
      0x85, 0x01,  //   Report ID (1)
      0x05, 0x07,  //   Usage Page (Keyboard/Keypad)
      0x19, 0xE0,  //   Usage Minimum (0xE0)
      0x29, 0xE7,  //   Usage Maximum (0xE7)
      0x75, 0x01,  //   Report Size (1)
      0x95, 0x08,  //   Report Count (8)
      0x81, 0x02,  //   Input (Data, Var, Abs)
      0x19, 0x00,  //   Usage Minimum (0x00)
      0x29, 0x77,  //   Usage Maximum (0x77)
      0x75, 0x01,  //   Report Size (1)
      0x95, 0x78,  //   Report Count (120) -> 15 bytes
      0x81, 0x02,  //   Input (Data, Var, Abs)
      0xC0         // End Collection
  };
  const int mapIdx = fakeble::addCharacteristic(0x2A4B, true, false, false);
  fakeble::setValue(mapIdx, reportMap, sizeof reportMap);
  const int repIdx = fakeble::addInputReport(1);
  CHECK(fakeble::beginHost());
  CHECK(fakeble::connectTo("22:33:44:55:66:77"));

  uint8_t report[16] = {0};
  report[0] = 0x01;       // Left Ctrl
  report[1 + (0x04 / 8)] |= (1u << (0x04 % 8));  // usage 0x04 ('a')
  CHECK(fakeble::notify(repIdx, report, sizeof report));
  freeink::KeyEvent ev{};
  CHECK(fakeble::host().popKey(ev));
  CHECK(ev.keycode == 0x04 && ev.mods == 0x01);

  uint8_t release[16] = {0};
  CHECK(fakeble::notify(repIdx, release, sizeof release));
  CHECK(!fakeble::host().popKey(ev));
}

// activePairingPasskey() exposes a pending pairing PIN without consuming it, and clears
// once pairing succeeds or the link drops.
void testActivePairingPasskeyLifecycle() {
  fakeble::resetWorld();
  fakeble::addInputReport(1);
  CHECK(fakeble::beginHost());
  CHECK(fakeble::host().activePairingPasskey() == 0);
  fakeble::host().onPairingPasskey(654321);
  CHECK(fakeble::host().activePairingPasskey() == 654321);
  CHECK(fakeble::host().activePairingPasskey() == 654321);  // non-consuming
  CHECK(fakeble::connectTo("33:44:55:66:77:88"));
  CHECK(fakeble::host().activePairingPasskey() == 0);       // cleared on link up
}

// Split-report NKRO keyboards (modifiers on report 1, key bitmap on report 2 with no
// modifier byte) must carry the active Shift modifier into the NKRO key event.
void testSplitReportShiftWithNkroBitmap() {
  fakeble::resetWorld();
  const uint8_t reportMap[] = {
      0x05, 0x01, 0x09, 0x06, 0xA1, 0x01,
      0x85, 0x01,  // Report ID 1: 8-byte boot-style modifier + 6 keys
      0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
      0x75, 0x08, 0x95, 0x01, 0x81, 0x01,
      0x19, 0x00, 0x29, 0x65, 0x75, 0x08, 0x95, 0x06, 0x81, 0x00,
      0x85, 0x02,  // Report ID 2: NKRO 120-bit bitmap with NO modifier byte
      0x05, 0x07, 0x19, 0x00, 0x29, 0x77, 0x75, 0x01, 0x95, 0x78, 0x81, 0x02,
      0xC0,
  };
  const int mapIdx = fakeble::addCharacteristic(0x2A4B, true, false, false);
  fakeble::setValue(mapIdx, reportMap, sizeof reportMap);
  const int rep1 = fakeble::addInputReport(1);
  const int rep2 = fakeble::addInputReport(2);
  CHECK(fakeble::beginHost());
  CHECK(fakeble::connectTo("44:55:66:77:88:99"));

  // Hold Left Shift on report 1 -> no spurious key event emitted.
  const uint8_t shiftDown[8] = {0x02, 0, 0, 0, 0, 0, 0, 0};
  CHECK(fakeble::notify(rep1, shiftDown, sizeof shiftDown));
  freeink::KeyEvent ev{};
  CHECK(!fakeble::host().popKey(ev));

  // Press 'a' (0x04) on report 2 -> inherits Left Shift (0x02) -> 'A'.
  uint8_t nkroA[15] = {0};
  nkroA[0x04 / 8] |= (1u << (0x04 % 8));
  CHECK(fakeble::notify(rep2, nkroA, sizeof nkroA));
  CHECK(fakeble::host().popKey(ev));
  CHECK(ev.keycode == 0x04 && ev.mods == 0x02 && ev.ch == 'A');
}

int main() {
  testPeerConnParamsAcceptedWithHostTimeout();
  testPeerConnParamsOutOfBoundsRejected();
  testBootKeyboardPreferredAndDecoded();
  testNkroBitmapReportMapDecoded();
  testActivePairingPasskeyLifecycle();
  testSplitReportShiftWithNkroBitmap();
  testRemoteButtonProfiles();
  testKeyboardPressIsOneKeyEvent();
  testHidFoundByListingWhenUuidSearchFails();
  testEndDuringPairingDoesNotDeleteTaskInsideNimble(fakeble::Stage::Security);
  testEndDuringPairingDoesNotDeleteTaskInsideNimble(fakeble::Stage::Discovery);
  testScanCancelsReconnectThatIsPairing();
  testDisconnectIsNotUndoneByAutoReconnect();
  testStreamedHeldKeyIsOnePress();
  testScanKeepsNoAdvertiserInNimble();
  testKeyHeldAcrossLinkDropIsPressedAgain();
  testConnectedAddressFollowsTheLink();
  testEndCancelsAPairingWaitBeforeDeletingTheTask();
  testEndLeavesAStuckTaskAloneAndFinishesLater();
  testEndWaitsForTheClientToFinishDisconnecting();
  testSecondEndDuringTeardownReportsStillStopping();
  testTwoTasksRetryingEndNeverOverlap();
  testConnectEndsAReconnectInFlight();
  testConnectWaitsForTheClientAfterEndingAPairing();
  testSelectedPeerIsTheOnlyOneRetriedSixTimes();
  testSelectedPlanStartsNothingAfterItsWindow();
  testArmIsRefusedWhenItCannotApply();
  testConnectAndDisconnectCancelThePlan();
  testSelectedPeerThatDropsGetsAFreshPlan();
  testBondedPickTakesTheRemoteSwitchedOn();
  testBondedPickIgnoresPeersThatAreNotBonded();
  testBondedPickSwitchesToTheOtherRemoteAfterADrop();
  testPriorityWaitsForItsRemoteThenTakesAnother();
  testBondedPickWaitsAfterAFailedConnect();
  testBondedPickMovesOnFromARemoteThatFailed();
  testBondedPickDropsARemoteThatFailsTwice();
  testTheOnlyRemoteHeardIsNotSkipped();
  testConnectTimeoutsDoNotShutOutARemote();
  testRefusedSelectedPlanKeepsTheBondedPick();
  testSavedBondIsReadWithoutTheRadio();
  testBondedPickIsRefusedOrCancelled();
  testBondedPickSkipsABondThatCannotConnect();
  testBondedPickScansAgainOnlyInsideItsWindow();
  testBondedPickDropOpensAFreshWindow();
  testBondedPickArmedWhileLinkedWaitsForTheDrop();
  testForgetWhileBondedPickWaits();
  testPriorityThatIsNotBondedActsAsFirst();
  testSelectedPlanAndBondedPickReplaceEachOther();
  testRawEdgeNamesTheReportAndTheByte();
  testKeyboardModifierByteIsNotTheButton();
  testBareKeyArrayReadsByteZeroAsAKey();
  testKeyboardWithOtherInputsKeepsBootLayout();
  testMapWithSecondInputKeepsBootDecode();
  testStreamedHoldIsOnePressAndOneRelease();
  testSilentHoldKeepsItsReleaseForTheReleaseFrame();
  testPressOnlyFramesAfterSilenceAreNewPresses();
  testStatusByteAtConnectIsFlaggedAsTheRest();
  testFullRingDropsWholePressesNeverAReleaseAlone();
  testAxisGamepadButtonComesAsOneTapNamedByItsZone();
  testNextLinkStartsWithNoButtonHeld();
  fakeble::resetWorld();

  std::printf("%d checks, %d failed\n", checksRun, checksFailed);
  std::fflush(stdout);
  // Skip static destructors: a connection task the host deleted inside a NimBLE
  // wait is parked on purpose and must not see its fakes torn down.
  std::_Exit(checksFailed == 0 ? 0 : 1);
}
