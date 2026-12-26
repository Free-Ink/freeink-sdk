// Picco TMA525C (Parade PIP): mode check, bootloader launch, touch decode, lift-off.
#include <InputManager.h>
#include <Logging.h>
#include <Wire.h>

#include <cassert>
#include <cmath>
#include <cstdio>
#include <initializer_list>

static std::vector<uint8_t> touchReport(uint16_t x, uint16_t y, uint8_t event, uint8_t count = 1) {
  return {17, 0, 0x01, 0, 0, count, 0, 0x00, static_cast<uint8_t>(event << 5), static_cast<uint8_t>(x),
          static_cast<uint8_t>(x >> 8), static_cast<uint8_t>(y), static_cast<uint8_t>(y >> 8), 0, 0, 0, 0};
}

struct Finger {
  uint8_t id;
  uint16_t x, y;
  uint8_t event = 0;
};

static std::vector<uint8_t> contacts(std::initializer_list<Finger> fingers) {
  std::vector<uint8_t> report(7 + fingers.size() * 10, 0);
  report[0] = static_cast<uint8_t>(report.size());
  report[2] = 1;
  report[5] = static_cast<uint8_t>(fingers.size());
  unsigned offset = 7;
  for (const auto& f : fingers) {
    report[offset + 1] = f.id | (f.event << 5);
    report[offset + 2] = f.x & 0xff;
    report[offset + 3] = f.x >> 8;
    report[offset + 4] = f.y & 0xff;
    report[offset + 5] = f.y >> 8;
    offset += 10;
  }
  return report;
}

static void send(InputManager& input, std::vector<uint8_t> report) {
  Wire.push(report);
  fakeNow += 20;
  input.update();
}

static bool rotated(InputManager& input) {
  float degrees, x, y;
  unsigned long duration;
  return input.wasMultiTouchRotation(degrees, x, y, duration);
}

static void rotatePair(InputManager& input) {
  send(input, contacts({{7, 240, 300}, {3, 240, 500}}));
  const auto snapshot = input.getTouchSnapshot();
  assert(snapshot.count == 2 && snapshot.reportedCount == 2 && snapshot.idsStable);
  assert(snapshot.points[0].id == 7 && snapshot.points[1].id == 3);
  assert(!input.wasTouchPressed());  // two fingers never become a single tap
  // Reverse record order while preserving IDs, then turn the pair 90 degrees.
  send(input, contacts({{3, 340, 400}, {7, 140, 400}}));
}

static void checkTapRefinement() {
  InputManager input;
  float x, y, ex, ey;
  input.begin();
  assert(Wire.distanceWrites == 0);  // Different panel profile.
  Wire.maxContacts = 2;
  Wire.stockDistance = 12;
  input.begin();
  assert(Wire.distanceWrites == 0);
  Wire.stockDistance = 30;
  auto checkRecovery = [&] {
    const auto wakes = Wire.wakeCommands;
    const auto writes = Wire.distanceWrites;
    const auto resets = Wire.resets;
    input.begin();
    assert(Wire.resets == resets + 2);  // Initial probe, then one recovery pulse.
    assert(Wire.wakeCommands == wakes + 2 && Wire.distance == 30 && input.supportsMultiTouch());
    assert(Wire.distanceWrites == writes + 1);
    send(input, touchReport(100, 200, 0));
    send(input, touchReport(115, 200, 2));
    send(input, contacts({}));
    assert(input.wasTouchTap(x, y) && std::lround(y * 479) == 99);
  };
  Wire.rejectDistance = true;
  checkRecovery();  // Acknowledged, but the readback still says 30.
  Wire.rejectDistance = false;
  const auto validAck = Wire.distanceAck;
  Wire.distanceAck[5] = 0x0B;
  checkRecovery();  // Acknowledgment for the wrong parameter.
  Wire.distanceAck.clear();
  checkRecovery();  // Write accepted, acknowledgment lost.
  Wire.distanceAck = validAck;
  input.begin();
  assert(Wire.distance == 1);

  // A slow host can leave a short tap's lift just beyond the 16-report budget.
  send(input, touchReport(100, 200, 0));
  for (int i = 1; i <= 16; ++i) Wire.push(touchReport(100 + i, 200, 2));
  Wire.push(touchReport(116, 200, 3));
  fakeNow += 550;
  input.update();
  assert(Wire.reports.size() == 1 && !input.wasTouchLongPress(x, y));
  input.update();
  assert(input.wasTouchTap(x, y) && !input.wasTouchLongPress(x, y));

  // A dropout at the end of a batch must not split one contact into two taps.
  for (int slot : {15, 16}) {
    for (int i = 1; i < slot; ++i) Wire.push(touchReport(100 + i, 200, i == 1 ? 0 : 2));
    Wire.push(contacts({}));
    Wire.push(touchReport(116, 200, 2));
    Wire.push(touchReport(116, 200, 3));
    input.update();
    assert(input.isTouchPressed() && !input.wasTouchReleased() && !input.wasTouchTap(x, y));
    input.update();
    assert(!input.wasTouchPressed() && input.wasTouchTap(x, y) && std::lround(y * 479) == 115);
  }

  // A genuine lift in slot 16 still gets both confirmation waits in this poll.
  for (int i = 1; i < 16; ++i) Wire.push(touchReport(100 + i, 200, i == 1 ? 0 : 2));
  Wire.push(touchReport(115, 200, 3));
  const auto beforeLift = fakeNow;
  input.update();
  assert(input.wasTouchTap(x, y) && fakeNow - beforeLift == 2);

  // A stuck-low IRQ with no reports must not block a real long press.
  send(input, touchReport(100, 200, 0));
  Wire.forceIrqLow = true;
  Wire.sync();
  fakeNow += 550;
  input.update();
  assert(input.wasTouchLongPress(x, y));
  Wire.forceIrqLow = false;
  send(input, contacts({}));

  auto point = [&](int dx, int dy, uint16_t tick) {
    auto report = touchReport(100 + dx, 200 + dy, input.isTouchPressed() ? 2 : 0);
    report[3] = tick & 255;
    report[4] = tick >> 8;
    send(input, report);
  };
  auto tap = [&](int expected) {
    send(input, touchReport(100, 200, 3));
    assert(input.wasTouchTap(x, y) && std::lround(y * 479) == 99 + expected);
    assert(!input.wasSwipe(x, y, ex, ey));
  };
  unsigned long heldMs;
  point(0, 0, 65530);
  fakeNow += 70;  // send() advances another 20 ms.
  point(10, 0, 84);
  assert(input.isTouchTapCandidate(x, y, heldMs) && heldMs == 90 && std::lround(y * 479) == 109);
  point(15, -12, 194);  // 200 controller ticks including wrap.
  point(20, 0, 195);
  assert(input.isTouchTapCandidate(x, y, heldMs) && heldMs == 130 && std::lround(y * 479) == 114);
  assert(input.getTouchPoint().y == 99 && input.getTouchSnapshot().points[0].point.y == 99);
  tap(15);
  assert(std::lround(x * 799) == 612);  // Both axes come from the same settled sample.
  assert(!input.isTouchTapCandidate(x, y, heldMs));
  for (int dx : {29, 30, 59}) {
    point(0, 0, 0);
    point(10, 0, 10);
    point(dx, 0, 20);
    tap(dx < 30 ? dx : 0);
  }
  point(0, 0, 0);
  point(10, 0, 10);
  point(18, 24, 210);  // Radial crossing after the selection window.
  point(2, 0, 220);
  assert(input.getTouchPoint().y == 101);
  assert(input.isTouchTapCandidate(x, y, heldMs) && std::lround(y * 479) == 99);
  tap(0);
  point(0, 0, 0);
  point(20, 0, 10);
  point(60, 0, 20);
  send(input, touchReport(160, 200, 3));
  assert(!input.wasTouchTap(x, y) && input.wasSwipe(x, y, ex, ey));
  assert(std::lround(y * 479) == 99 && std::lround(ey * 479) == 159);
  // Even when a poll drains several reports, the press anchors the drag at
  // touch-down. The long press uses the last sample within 200 ticks.
  Wire.push(touchReport(100, 200, 0));
  auto settled = touchReport(115, 200, 2);
  settled[3] = 200;
  send(input, settled);
  assert(input.wasTouchPressedAt(x, y) && std::lround(y * 479) == 99);
  point(29, 0, 201);
  fakeNow += 510;
  input.update();
  assert(input.wasTouchLongPress(x, y) && std::lround(y * 479) == 114);
  // Keep the hold alive through a full controller clock cycle. Tick zero
  // must not reopen refinement, even though it matches the down tick.
  for (unsigned elapsed = 1024; elapsed <= 65536; elapsed += 1024) {
    fakeNow += 1024 - 20;  // send() adds 20 ms.
    point(4, 0, static_cast<uint16_t>(elapsed));
    input.update();
    assert(input.isTouchPressed());
  }
  assert(input.isTouchTapCandidate(x, y, heldMs) && std::lround(y * 479) == 114);
  input.suppressTouchContact();
  assert(!input.isTouchTapCandidate(x, y, heldMs));
  send(input, contacts({}));
  assert(!input.wasTouchTap(x, y));

  // A filtered edge ghost can appear or disappear without changing the tap
  // candidate's identity or moving the drag origin.
  send(input, contacts({{1, 475, 200}, {0, 100, 200}}));
  assert(input.wasTouchPressedAt(x, y) && std::lround(y * 479) == 99);
  point(12, 0, 30);
  tap(12);

  point(0, 0, 0);
  send(input, contacts({{0, 115, 200, 2}, {1, 475, 200}}));
  assert(input.getTouchSnapshot().count == 1 && input.getTouchPoint().y == 99);
  assert(input.isTouchTapCandidate(x, y, heldMs) && std::lround(y * 479) == 114);
  tap(15);

  // The surviving finger must still match the original ID and movement guard.
  point(0, 0, 0);
  send(input, contacts({{0, 475, 200, 2}, {1, 115, 200}}));
  send(input, contacts({}));
  assert(!input.wasTouchTap(x, y));
  point(0, 0, 0);
  send(input, contacts({{1, 475, 200}, {0, 130, 200, 2}}));
  assert(input.getTouchPoint().y == 129);
  point(12, 0, 30);
  tap(0);

  // A lift alongside a live contact is not a filtered ghost.
  point(0, 0, 0);
  send(input, contacts({{0, 115, 200, 2}, {1, 475, 200, 3}}));
  point(12, 0, 30);
  tap(0);

  point(0, 0, 0);
  point(10, 0, 10);
  send(input, contacts({{0, 110, 200}, {1, 200, 300}}));
  send(input, contacts({}));
  assert(!input.wasTouchTap(x, y));
  Wire = WireStub{};
  Wire.sync();
}

// One contact record as the controller sends it, with its clock: 1 down, 2 moved, 3 lift.
static std::vector<uint8_t> stamped(uint8_t id, uint16_t x, uint16_t y, uint8_t event, uint16_t tick) {
  auto report = contacts({{id, x, y, event}});
  report[3] = tick & 255;
  report[4] = tick >> 8;
  return report;
}

// A poll that comes late finds a tap's lift and the next tap's reports in one queue.
static void checkTapsReadInOneGo() {
  for (const bool refining : {false, true}) {
    InputManager input;
    Wire.maxContacts = refining ? 2 : 1;
    Wire.stockDistance = 30;
    input.begin();
    float x, y;
    // Polls until the queue is read and one pass more; the taps reported, by the first tap's screen y and the last's.
    auto poll = [&](float& firstY, float& lastY) {
      int taps = 0;
      for (int i = 0; i < 5; ++i) {
        fakeNow += 10;
        input.update();
        assert(!input.wasTouchLongPress(x, y));
        if (!input.wasTouchTap(x, y)) continue;
        if (taps++ == 0) firstY = y;
        lastY = y;
      }
      assert(!input.isTouchPressed());
      return taps;
    };
    float firstY = 0, lastY = 0;
    struct Second {
      uint8_t id;
      uint16_t x;
    };
    // The same finger number or a new one, on the same spot or elsewhere.
    for (const Second second : {Second{0, 100}, Second{1, 100}, Second{0, 160}, Second{1, 300}}) {
      // Clock values that also run over the 16-bit end between lift and touch.
      for (const uint16_t start : {uint16_t(1000), uint16_t(65436)}) {
        const auto at = [&](int t) { return static_cast<uint16_t>(start + t); };
        Wire.push(stamped(0, 100, 200, 1, at(0)));
        Wire.push(stamped(0, 101, 200, 3, at(60)));
        Wire.push(stamped(second.id, second.x, 200, 1, at(140)));
        Wire.push(stamped(second.id, second.x, 200, 3, at(200)));
        assert(poll(firstY, lastY) == 2);
        assert(std::lround(firstY * 479) == 99 && std::lround(lastY * 479) == second.x - 1);

        // The first tap's touch was read in time, only its lift was not.
        send(input, stamped(0, 100, 200, 1, at(0)));
        Wire.push(stamped(0, 100, 200, 3, at(60)));
        Wire.push(stamped(second.id, second.x, 200, 1, at(140)));
        Wire.push(stamped(second.id, second.x, 200, 3, at(200)));
        assert(poll(firstY, lastY) == 2);
      }
    }
    // Three taps, and one whose lift is still to come.
    for (int i = 0; i < 3; ++i) {
      Wire.push(stamped(0, 100, 200, 1, 1000 + 150 * i));
      Wire.push(stamped(0, 100, 200, 3, 1060 + 150 * i));
    }
    assert(poll(firstY, lastY) == 3);
    Wire.push(stamped(0, 100, 200, 1, 1000));
    Wire.push(stamped(0, 100, 200, 3, 1060));
    Wire.push(stamped(0, 100, 200, 1, 1140));
    fakeNow += 10;
    input.update();
    assert(input.wasTouchTap(x, y));
    fakeNow += 10;
    input.update();
    assert(input.wasTouchPressed() && input.isTouchPressed() && !input.wasTouchTap(x, y));
    send(input, stamped(0, 100, 200, 3, 1200));
    assert(input.wasTouchTap(x, y));

    // A contact that is back within a few ticks is the same touch: a dropout, not a second tap.
    Wire.push(stamped(0, 100, 200, 1, 1000));
    Wire.push(stamped(0, 100, 200, 3, 1060));
    Wire.push(stamped(0, 100, 200, 2, 1068));
    Wire.push(stamped(0, 100, 200, 3, 1100));
    assert(poll(firstY, lastY) == 1);
  }
}

// Exercise the actual FT6336U fallback through the same public SDK entry
// point as the original Picco controller. Coordinates are raw portrait.
static void ftFrame(InputManager& input, unsigned count, std::initializer_list<Finger> fingers, bool irq = true) {
  Wire.ftFrame.assign(11, 0xff);
  Wire.ftFrame[0] = static_cast<uint8_t>(count);
  unsigned offset = 1;
  for (const auto& f : fingers) {
    assert(offset + 3 < Wire.ftFrame.size());
    Wire.ftFrame[offset] = static_cast<uint8_t>((f.event << 6) | (f.x >> 8));
    Wire.ftFrame[offset + 1] = static_cast<uint8_t>(f.x);
    Wire.ftFrame[offset + 2] = static_cast<uint8_t>((f.id << 4) | (f.y >> 8));
    Wire.ftFrame[offset + 3] = static_cast<uint8_t>(f.y);
    offset += 6;
  }
  gpioLevels[11] = irq ? LOW : HIGH;
  fakeNow += 60;
  input.update();
}

static void checkFt6336() {
  Wire = WireStub{};
  Wire.tmaPresent = false;
  Wire.ftPresent = true;
  Wire.sync();
  InputManager input;
  input.begin();
  assert(input.hasTouch() && input.supportsMultiTouch());
  assert(Wire.ftWrites.size() >= 3);
  float x, y, ex, ey, scale;
  uint8_t n;
  unsigned long duration;

  ftFrame(input, 1, {{1, 100, 200}});
  const auto point = input.getTouchPoint();
  assert(point.valid && point.x == 200 && point.y == 379);
  assert(input.getTouchSnapshot().count == 1 && input.wasTouchPressed());
  ftFrame(input, 0, {}, false);
  assert(input.wasTouchTap(x, y));
  ftFrame(input, 1, {{1, 100, 200}});
  ftFrame(input, 1, {{1, 100, 400, 2}}, false);
  ftFrame(input, 0, {}, false);
  assert(input.wasSwipe(x, y, ex, ey));

  // Four directions, stable IDs despite reordered records, on first lift.
  for (auto delta : {std::pair<int, int>{100, 0}, {-100, 0}, {0, 100}, {0, -100}}) {
    ftFrame(input, 2, {{1, 180, 300}, {5, 280, 400}});
    assert(input.getTouchSnapshot().count == 2 && !input.wasTouchPressed());
    const auto a = Finger{1, static_cast<uint16_t>(180 + delta.first), static_cast<uint16_t>(300 + delta.second), 2};
    const auto b = Finger{5, static_cast<uint16_t>(280 + delta.first), static_cast<uint16_t>(400 + delta.second), 2};
    ftFrame(input, 2, {b, a}, false);
    // The lifted record can occupy slot one; slot two still reports a live finger.
    ftFrame(input, 1, {{a.id, a.x, a.y, 1}, b}, false);
    assert(input.wasMultiTouchSwipe(n, x, y, ex, ey, duration) && n == 2);
    if (delta.first) assert((ey - y) * delta.first < 0);
    if (delta.second) assert((ex - x) * delta.second > 0);
    assert(!input.wasSwipe(x, y, ex, ey) && !input.wasTouchTap(x, y));
    ftFrame(input, 0, {}, false);
    assert(!input.wasMultiTouchSwipe(n, x, y, ex, ey, duration) && !input.wasTouchTap(x, y));
  }
  // Pinch, spread and both rotations; the gesture engine is identical to TMA.
  for (bool spread : {false, true}) {
    ftFrame(input, 2,
            spread ? std::initializer_list<Finger>{{1, 200, 400}, {5, 280, 400}}
                   : std::initializer_list<Finger>{{1, 140, 400}, {5, 340, 400}});
    ftFrame(input, 2,
            spread ? std::initializer_list<Finger>{{1, 140, 400, 2}, {5, 340, 400, 2}}
                   : std::initializer_list<Finger>{{1, 200, 400, 2}, {5, 280, 400, 2}});
    ftFrame(input, 0, {}, false);
    assert(input.wasMultiTouchPinch(scale, x, y, duration) && ((scale > 1) == spread));
    assert(!input.wasTouchTap(x, y) && !input.wasSwipe(x, y, ex, ey));
  }
  for (bool cw : {false, true}) {
    ftFrame(input, 2, {{1, 140, 400}, {5, 340, 400}});
    ftFrame(input, 2,
            cw ? std::initializer_list<Finger>{{1, 240, 300, 2}, {5, 240, 500, 2}}
               : std::initializer_list<Finger>{{1, 240, 500, 2}, {5, 240, 300, 2}});
    ftFrame(input, 0, {}, false);
    assert(input.wasMultiTouchRotation(scale, x, y, duration) && std::abs(scale) > 45);
    assert(!input.wasTouchTap(x, y) && !input.wasSwipe(x, y, ex, ey));
  }
  // Staggered contact while stationary; late join after movement must not fire.
  for (bool late : {false, true}) {
    ftFrame(input, 1, {{1, 140, 300}});
    if (late) ftFrame(input, 1, {{1, 140, 400, 2}});
    ftFrame(input, 2, {{1, 140, 400, 2}, {5, 340, 400}});
    ftFrame(input, 2, {{1, 140, 600, 2}, {5, 340, 600, 2}});
    ftFrame(input, 0, {}, false);
    assert(input.wasMultiTouchSwipe(n, x, y, ex, ey, duration) != late);
    assert(!input.wasTouchTap(x, y));
  }
  // Replacement IDs and bad count/duplicate/out-of-range reports cannot
  // complete a stale two-finger gesture or trigger a single-finger action.
  for (unsigned fault = 0; fault < 4; ++fault) {
    ftFrame(input, 2, {{1, 140, 300}, {5, 340, 300}});
    ftFrame(input, 2, {{1, 140, 500, 2}, {5, 340, 500, 2}});
    if (fault == 0) ftFrame(input, 2, {{1, 140, 500, 2}, {1, 340, 500, 2}});
    if (fault == 1) ftFrame(input, 2, {{1, 140, 500, 2}, {6, 340, 500, 2}});
    if (fault == 2) ftFrame(input, 2, {{1, 140, 500, 2}});
    if (fault == 3) ftFrame(input, 2, {{1, 140, 500, 2}, {5, 340, 900, 2}});
    ftFrame(input, 0, {}, false);
    assert(!input.wasMultiTouchSwipe(n, x, y, ex, ey, duration) && !input.wasTouchTap(x, y));
  }
  // Long press remains a one-contact gesture and uses the same thresholds.
  ftFrame(input, 1, {{3, 120, 210}});
  fakeNow += 650;
  ftFrame(input, 1, {{3, 120, 210, 2}}, false);
  assert(input.wasTouchLongPress(x, y));
  input.suppressTouchContact();
  ftFrame(input, 0, {}, false);
  assert(!input.wasTouchTap(x, y));
  // Broken I2C reads cannot manufacture release gestures.
  ftFrame(input, 2, {{1, 140, 300}, {5, 340, 300}});
  ftFrame(input, 2, {{1, 140, 500, 2}, {5, 340, 500, 2}});
  Wire.ftReadFails = true;
  fakeNow += 150;
  input.update();
  assert(!input.isTouchPressed() && !input.wasMultiTouchSwipe(n, x, y, ex, ey, duration));
  Wire.ftReadFails = false;
  ftFrame(input, 0, {}, false);
  ftFrame(input, 1, {{3, 120, 210}});
  ftFrame(input, 0, {}, false);
  assert(input.wasTouchTap(x, y));
  assert(input.prepareForDeepSleep() && Wire.ftSleep && !input.hasTouch());
  input.begin();
  assert(input.hasTouch() && input.supportsMultiTouch());
  Wire.ftPresent = false;
  input.begin();
  assert(!input.hasTouch() && !input.supportsMultiTouch());
  std::puts("Picco FT6336U fallback and multi-touch passed");
}

int main() {
  // Bootloader at power-up: the driver must send launch-app with the PIP CRC.
  gpioLevels[2] = gpioLevels[5] = gpioLevels[9] = gpioLevels[21] = gpioLevels[6] = 1;
  onTouchReset = [] {
    ++Wire.resets;
    Wire.distance = Wire.stockDistance;
  };
  checkTapRefinement();
  Wire.maxContacts = 2;  // Exercise the gesture suite with refinement enabled.
  Wire.mode = 0xFF;
  Wire.sync();
  InputManager in;
  // A held wake button with a stale level interrupt must be disarmed before pinMode.
  gpioLevels[2] = 0;
  powerInterruptEnabled = true;
  in.begin();
  assert(!powerInterruptEnabled);
  gpioLevels[2] = 1;
  assert(in.hasTouch() && in.supportsMultiTouch());
  assert(Wire.touchAwake && Wire.wakeCommands == 1);
  bool launched = false;
  for (const auto& w : Wire.writes)
    if (w.size() == 13 && w[7] == 0x3B) {
      launched = true;
      assert(w[10] == 0x20 && w[11] == 0xC7 && w[12] == 0x17);  // CRC-16/CCITT-FALSE(01 3B 00 00) = 0xC720
    }
  assert(launched);

  // Finger down at raw (100, 200): stock orientation (480-100, 800-200) = (380, 600),
  // swapXY onto the 800x480 panel frame -> (600, 380), flipY (hardware-confirmed) -> (600, 99).
  Wire.push(touchReport(100, 200, 0));
  fakeNow += 20;
  in.update();
  assert(in.wasTouchPressed() && in.isTouchPressed());
  auto p = in.getTouchPoint();
  assert(p.valid && p.x == 600 && p.y == 99);

  // Lift-off record releases.
  Wire.push(touchReport(100, 200, 3));
  fakeNow += 20;
  in.update();
  assert(!in.isTouchPressed() && in.wasTouchReleased());

  // A still finger may stop producing reports: the touch stays down and long
  // press fires; only a missed lift-off is released, after the safety net.
  Wire.push(touchReport(240, 400, 0));
  fakeNow += 20;
  in.update();
  assert(in.isTouchPressed());
  bool longPress = false;
  for (int i = 0; i < 30; ++i) {
    fakeNow += 20;
    in.update();
    float nx, ny;
    longPress |= in.wasTouchLongPress(nx, ny);
  }
  assert(in.isTouchPressed() && longPress);
  fakeNow += 3100;
  in.update();
  assert(!in.isTouchPressed());
  // Complete contacts and stable IDs feed the existing SDK rotation recognizer.
  rotatePair(in);
  send(in, contacts({}));
  float degrees, cx, cy;
  unsigned long duration;
  assert(in.wasMultiTouchRotation(degrees, cx, cy, duration));
  assert(std::abs(degrees + 90.0f) < 0.1f);
  assert(cx > 0.49f && cx < 0.51f && cy > 0.49f && cy < 0.51f);
  float sx, sy, ex, ey;
  uint8_t n;
  assert(!in.wasTouchTap(cx, cy) && !in.wasSwipe(sx, sy, ex, ey));
  assert(!in.wasMultiTouchSwipe(n, sx, sy, ex, ey, duration));
  in.update();
  assert(!rotated(in));

  // First-finger lift finalizes once, even when a lift record precedes the
  // remaining live contact. A later all-up frame cannot emit it again.
  rotatePair(in);
  send(in, contacts({{7, 140, 400, 3}, {3, 340, 400, 2}}));
  assert(rotated(in) && in.getTouchSnapshot().count == 1);
  send(in, contacts({}));
  assert(!rotated(in));
  assert(!in.wasTouchTap(cx, cy) && !in.wasSwipe(sx, sy, ex, ey));

  // One finger lifting as another lands must not turn the gap between them
  // into a single-finger swipe, tap, or long press. Fresh contacts still work.
  send(in, contacts({{7, 100, 200}}));
  send(in, contacts({{7, 100, 200, 3}, {3, 100, 600}}));
  send(in, contacts({}));
  assert(!in.wasSwipe(sx, sy, ex, ey) && !in.wasTouchTap(cx, cy) && !rotated(in));
  in.update();
  send(in, contacts({{3, 100, 600}}));
  send(in, contacts({}));
  assert(in.wasTouchTap(cx, cy));
  in.update();

  // Missing lift-off times out without inventing a completed rotation.
  rotatePair(in);
  fakeNow += 3100;
  in.update();
  assert(!in.isTouchPressed() && !rotated(in) && in.getTouchSnapshot().count == 0);
  in.update();

  // Truncated reports, duplicate IDs, and out-of-range points cancel a turn.
  for (unsigned fault = 0; fault < 4; ++fault) {
    rotatePair(in);
    auto broken = contacts({{7, 140, 400}, {3, 340, 400}});
    if (fault == 0) {
      broken.resize(17);
      broken[0] = 17;
    }  // declares two, carries one
    if (fault == 1) broken[18] = 7;  // duplicate track ID
    if (fault == 2) {
      broken[9] = 0xff;
      broken[10] = 0xff;
    }
    if (fault == 3) broken[5] = 5;  // over the bounded contact capacity
    send(in, broken);
    send(in, contacts({}));
    assert(!rotated(in));
    in.update();
  }

  // Real panel capability decides whether settings can expose multi-touch.
  for (unsigned scenario = 0; scenario < 4; ++scenario) {
    Wire.maxContacts = 1;
    Wire.replySysinfo = scenario != 1;
    Wire.sysinfoLength = scenario == 2 ? 50 : 51;
    Wire.sysinfoCommand = scenario == 3 ? 3 : 2;
    InputManager single;
    const auto start = fakeNow;
    single.begin();
    assert(single.hasTouch() && !single.supportsMultiTouch());
    assert(fakeNow - start < 1000);  // bounded probe, touch still available
    send(single, contacts({{0, 100, 200}}));
    send(single, contacts({}));
    assert(single.wasTouchTap(cx, cy));
  }
  // Ordinary touch reports and unrelated replies must not hide the power ACK.
  Wire = WireStub{};
  Wire.beforeWakeReply = {touchReport(100, 200, 0), {5, 0, 0xF0, 1, 8}, {5, 0, 0xF0, 0, 9}};
  Wire.sync();
  InputManager interleaved;
  const auto errorsBeforeWake = loggedErrors;
  interleaved.begin();
  assert(Wire.touchAwake && Wire.wakeCommands == 1);
  assert(loggedErrors == errorsBeforeWake && interleaved.supportsMultiTouch());
  assert(!interleaved.wasTouchPressed());  // Startup reports never become UI input.
  send(interleaved, touchReport(100, 200, 0));
  assert(interleaved.wasTouchPressed());

  // A missing/bad ACK is bounded and logged, but an already-awake panel stays usable.
  for (unsigned fault = 0; fault < 8; ++fault) {
    Wire = WireStub{};
    Wire.touchAwake = true;
    if (fault == 0) Wire.wakeWriteFails = true;
    if (fault == 1 || fault == 7) Wire.wakeReply.clear();
    if (fault == 2) Wire.wakeReply = {4, 0, 0xF0, 0};
    if (fault == 3) Wire.wakeReply = {5, 0, 0x1F, 0, 8};
    if (fault == 4) Wire.wakeReply = {5, 0, 0xF0, 1, 8};
    if (fault == 5) Wire.wakeReply = {5, 0, 0xF0, 0, 9};
    if (fault == 6) {
      Wire.wakeReply.assign(129, 0);  // An oversized pending report cannot spin forever.
      Wire.wakeReply[0] = 129;
    }
    Wire.forceIrqLow = fault == 7;
    Wire.sync();
    InputManager fallback;
    const auto start = fakeNow;
    const auto errors = loggedErrors;
    fallback.begin();
    assert(fakeNow - start < 1200 && loggedErrors > errors);
    assert(Wire.wakeCommands == 1 && fallback.hasTouch());
    // Drop the intentionally malformed oversized report before normal input.
    Wire.reports.clear();
    Wire.sync();
    send(fallback, touchReport(100, 200, 0));
    assert(fallback.wasTouchPressed());
  }

  // Every initialization, including wake after sleep, explicitly powers touch on.
  Wire = WireStub{};
  Wire.sync();
  InputManager resumed;
  resumed.begin();
  assert(Wire.touchAwake && Wire.wakeCommands == 1);
  assert(resumed.prepareForDeepSleep() && !resumed.hasTouch() && !Wire.touchAwake);
  resumed.begin();
  assert(resumed.hasTouch() && Wire.touchAwake && Wire.wakeCommands == 2);
  send(resumed, touchReport(100, 200, 0));
  assert(resumed.wasTouchPressed());

  // Do not send an application-mode power command to an unrecognized controller mode.
  Wire = WireStub{};
  Wire.mode = 0x12;
  Wire.sync();
  InputManager unknown;
  unknown.begin();
  assert(!unknown.hasTouch() && Wire.wakeCommands == 0);

  // Stock parity (build 3882): drain, lift confirmation, oversized reports, edge ghosts.
  {
    Wire = WireStub{};
    Wire.sync();
    InputManager in2;
    in2.begin();
    Wire.reports.clear();
    Wire.sync();
    float tx, ty;

    // An oversized report is consumed, not left asserting INT forever.
    std::vector<uint8_t> big(200, 0);
    big[0] = 200;
    big[2] = 0x01;
    Wire.push(big);
    Wire.push(touchReport(100, 200, 0));
    fakeNow += 20;
    in2.update();
    assert(Wire.reports.empty() && in2.wasTouchPressed());
    send(in2, contacts({}));
    in2.update();

    // Down and up queued together are drained in one poll: the tap is not late.
    Wire.push(touchReport(100, 200, 0));
    Wire.push(contacts({}));
    fakeNow += 20;
    in2.update();
    assert(Wire.reports.empty() && in2.wasTouchTap(tx, ty));
    in2.update();

    // A one-report dropout mid-press is not a release (no double tap).
    Wire.push(touchReport(100, 200, 0));
    Wire.push(contacts({}));
    Wire.push(touchReport(102, 201, 0));
    fakeNow += 20;
    in2.update();
    assert(in2.isTouchPressed() && !in2.wasTouchReleased());
    send(in2, contacts({}));
    assert(!in2.isTouchPressed() && in2.wasTouchTap(tx, ty));
    in2.update();

    // A ghost at the edge on the finger's row collapses to one touch: a tap still works.
    send(in2, contacts({{1, 240, 400}, {2, 470, 405}}));
    assert(in2.getTouchSnapshot().count == 1 && in2.isTouchPressed());
    send(in2, contacts({}));
    assert(in2.wasTouchTap(tx, ty));
  }

  checkTapsReadInOneGo();
  std::puts("Picco TMA525C touch and power-on initialization passed");
  checkFt6336();
}
