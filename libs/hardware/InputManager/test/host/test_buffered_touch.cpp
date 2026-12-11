#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstdio>
#include <Wire.h>
#include <BoardConfig.h>
#include <freertos/queue.h>
#include <esp_heap_caps.h>
#define private public
#include <InputManager.h>
#undef private
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
#include <MetalioEInk4PlusBoard.h>
#endif

static void capture(InputManager& input, bool down, unsigned x = 120, unsigned y = 200, unsigned ms = 10,
                    unsigned event = 0, unsigned id = 0) {
  Wire.touch = {uint8_t(down), uint8_t((event << 6) | (x >> 8)), uint8_t(x), uint8_t((id << 4) | (y >> 8)), uint8_t(y)};
  fakeNow += ms;
  input.captureTouchSample();
}
static void tick(InputManager& input) { fakeNow += 10; input.update(); }
static void tap(InputManager& input) {
  capture(input, true);
  capture(input, true);
  capture(input, false);
}
static void idle(InputManager& input) {
  capture(input, false);
  for (int i=0; i<5; ++i) tick(input);
}

int main() {
  std::fill(std::begin(gpioLevels), std::end(gpioLevels), HIGH);
  InputManager input;
  input.begin();
  for (const uint32_t caps : {MALLOC_CAP_INTERNAL, MALLOC_CAP_SPIRAM}) {
    failAllocationCaps=caps;
    assert(!input.beginBufferedTouch() && !input.touchQueue);
    assert(!input.touchQueueControl && !input.touchQueueStorage && fakeHeapAllocations.empty());
  }
  failAllocationCaps=0;
  failQueueCreate=true;
  assert(!input.beginBufferedTouch() && !input.touchQueue);
  assert(fakeHeapAllocations.empty());
  failQueueCreate=false;
  // The task stub refuses creation; the allocated queue must be cleaned up.
  assert(!input.beginBufferedTouch() && !input.touchQueue && !input.touchWorkerRunning);
  assert(fakeHeapAllocations.empty());
  // Drive the real producer deterministically, without running a desktop scheduler.
  input.touchQueue=xQueueCreate(InputManager::TOUCH_QUEUE_LENGTH, sizeof(InputManager::BufferedTouchSample));
  // Idle/error-only reports must not wake the main loop every sampler tick.
  capture(input,false);
  assert(!input.touchContactPending());
  tick(input);
  Wire.failTouch=true;
  capture(input,false);
  assert(!input.touchContactPending());
  Wire.failTouch=false;
  tick(input);
  float x,y,x2,y2;
  unsigned long held;

  tap(input);
  assert(input.touchContactPending());
  fakeNow += 1200; // UI was blocked; acquisition timestamps must survive.
  tick(input);
  assert(input.wasTouchPressedAt(x,y));
  assert(input.isTouchTapCandidate(x,y,held) && held <= 10);
  assert(!input.wasTouchLongPress(x,y));
  tick(input);
  assert(input.wasTouchTap(x,y) && input.lastTouchHeldMs()==20);
  tick(input);
  assert(!input.wasTouchTap(x,y));

  tap(input); tap(input);
  unsigned taps=0;
  for(int i=0;i<6;++i) { tick(input); taps += input.wasTouchTap(x,y); }
  assert(taps==2);

  capture(input,true); capture(input,true);
  capture(input,true,120,400,50); capture(input,false,120,400);
  fakeNow+=1200;
  tick(input); tick(input);
  assert(input.wasSwipe(x,y,x2,y2) && !input.wasTouchTap(x,y));
  assert(input.lastTouchHeldMs()==70);

  capture(input,true); capture(input,true);
  for(int i=0;i<55;++i) capture(input,true);
  capture(input,false);
  tick(input); tick(input);
  assert(input.wasTouchLongPress(x,y));
  input.suppressTouchContact();
  tick(input);
  assert(!input.wasTouchTap(x,y));
  idle(input);

  // In-app suppression drops only that gesture; a following new tap still works.
  tap(input);
  tick(input);
  input.suppressTouchContact();
  tick(input);
  assert(!input.wasTouchTap(x,y));
  tap(input);
  tick(input); tick(input);
  assert(input.wasTouchTap(x,y));

  // A screen change also rejects a read that began before the discard.
  capture(input,true); capture(input,true);
  tick(input);
  const auto oldGeneration=input.touchGeneration.load();
  input.discardBufferedTouch();
  InputManager::BufferedTouchSample stale{};
  stale.ok=true; stale.generation=oldGeneration; stale.atMs=fakeNow;
  xQueueSend(input.touchQueue,&stale,0); // old idle sample must not unlock the guard
  capture(input,true); capture(input,true); capture(input,false);
  for(int i=0;i<4;++i) { tick(input); assert(!input.wasTouchTap(x,y) && !input.wasTouchPressed()); }
  tap(input); tick(input); tick(input);
  assert(input.wasTouchTap(x,y));

  input.discardBufferedTouch();
  Wire.failTouch = true;
  capture(input,false,0,0,110);
  tick(input);
  Wire.failTouch = false;
  tap(input); tick(input); tick(input);
  assert(input.wasTouchTap(x,y)); // idle NACKs must not leave the transition guard stuck

  // Overflow cancels the whole contact rather than inventing a release/tap.
  capture(input,true); capture(input,true); tick(input);
  for(unsigned i=0;i<InputManager::TOUCH_QUEUE_LENGTH+2;++i) capture(input,true);
  tick(input);
  assert(!input.isTouchPressed() && !input.wasTouchTap(x,y));
  capture(input,true); capture(input,false);
  tick(input);
  assert(!input.wasTouchTap(x,y));
  tap(input); tick(input); tick(input);
  assert(input.wasTouchTap(x,y));

  // Read errors release a previously accepted contact after the existing timeout.
  capture(input,true); capture(input,true); tick(input);
  Wire.failTouch=true;
  capture(input,true,120,200,110);
  Wire.failTouch=false;
  tick(input);
  assert(input.wasTouchReleased() && !input.isTouchPressed());
  idle(input);

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // A temporarily unreadable controller ends an already-travelled swipe.
  // If the same finger is still in contact when reads recover, its tail
  // must not be recognized as a new tap at the swipe endpoint.
  const auto timedOutSwipe = [&] {
    capture(input, true, 300, 423, 10, 0, 4);
    capture(input, true, 490, 424, 30, 2, 4);
    Wire.failTouch = true;
    capture(input, false, 0, 0, 110);
    Wire.failTouch = false;
    tick(input);
    tick(input);
    assert(input.wasSwipe(x, y, x2, y2) && !input.wasTouchTap(x, y));
  };
  timedOutSwipe();
  capture(input, true, 490, 424, 10, 2, 4);
  capture(input, true, 491, 424, 10, 1, 4);
  tick(input);
  tick(input);
  assert(!input.wasTouchTap(x, y) &&
         "the tail of the swipe was routed as a new tap");
  for (const bool observedIdle : {false, true}) {
    // A fresh down works even if the controller never reports the old lift.
    idle(input);
    timedOutSwipe();
    if (observedIdle)
      idle(input);
    // An idle report also lets a genuine new tap recover from a missed down.
    capture(input, true, 490, 424, 10, observedIdle ? 2 : 0, 4);
    capture(input, true, 490, 424, 10, 1, 4);
    tick(input);
    tick(input);
    assert(input.wasTouchTap(x, y) &&
           "a new contact at the same point must still tap");
  }
  idle(input);
#endif

  const unsigned homeY=BoardConfig::isMetalioEInk4Plus() ? 1600 : 900;
  capture(input,true,100,homeY); capture(input,false);
  tick(input); assert(input.wasHomeKeyPressed());
  tick(input); assert(input.wasHomeKeyTapped());
  assert(input.touchFrameTime() == input.bufferedTouchAt);
  capture(input,true,100,homeY);
  capture(input,true,100,homeY,710); capture(input,false);
  tick(input); tick(input); assert(input.wasHomeKeyLongPressed());
  tick(input); assert(!input.wasHomeKeyTapped());

  // Buffered bezel-key pulses survive the physical-button debounce.
  capture(input, true, 240, homeY);
  capture(input, false);
  unsigned presses = 0, releases = 0;
#if defined(FREEINK_METALIO_PLUS_FRONT_PAGE_KEYS) &&                           \
    FREEINK_METALIO_PLUS_FRONT_PAGE_KEYS
  constexpr auto plusPrevious = InputManager::BTN_LEFT;
#else
  constexpr auto plusPrevious = InputManager::BTN_UP;
#endif
  const auto key =
      BoardConfig::isMetalioEInk4Plus() ? plusPrevious : InputManager::BTN_DOWN;
  for (int i = 0; i < 6; ++i) {
    tick(input);
    presses += input.wasPressed(key);
    releases += input.wasReleased(key);
  }
  assert(presses == 1 && releases == 1 && !input.isPressed(key));
  capture(input, true, 240, homeY);
  capture(input, false);
  input.update();
  fakeNow+=5; input.update();
  assert(!input.wasPressed(key));
  fakeNow+=1; input.update();
  assert(input.wasPressed(key));
  input.update(); // start release debounce
  fakeNow+=5; input.update();
  assert(!input.wasReleased(key));
  fakeNow+=1; input.update();
  assert(input.wasReleased(key));

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // A phantom burst must not become multiple turns after a blocked render.
  for (unsigned i = 0; i < 5; ++i) {
    capture(input, true, 350 + 45 * i, 423);
    capture(input, false);
  }
  fakeNow += 1200;
  for (unsigned i = 0; i < 10; ++i) {
    tick(input);
    assert(!input.wasTouchTap(x, y) && !input.wasSwipe(x, y, x2, y2));
  }
  // The queued lift is still part of the original contact when the UI catches
  // up. Treat its endpoint as motion, not as a second touch or a tap.
  const auto lift = [&](unsigned x, unsigned y) {
    Wire.touch = {1, uint8_t(0x40 | (x >> 8)), uint8_t(x), uint8_t(y >> 8), uint8_t(y)};
    fakeNow += 10;
    input.captureTouchSample();
  };
  capture(input, true, 300, 423);
  lift(490, 424);
  fakeNow += 1200;
  tick(input);
  assert(input.wasTouchPressed() && input.isTouchPressed());
  tick(input);
  assert(input.wasTouchReleased() && input.wasSwipe(x, y, x2, y2) && y2 < y && !input.wasTouchTap(x, y));
  tick(input);
  assert(!input.wasSwipe(x, y, x2, y2) && !input.wasTouchTap(x, y));
  capture(input, true);
  lift(120, 201);
  tick(input);
  tick(input);
  assert(input.wasTouchTap(x, y));
  // A slow redraw can queue both an edge drag and its bezel reports. Replay
  // the screen swipe exactly once, with no virtual page or Home events.
  for (const unsigned keyX : {100u, 200u, 300u}) {
    idle(input);
    capture(input, true, 200, 1140);
    capture(input, true, 200, 1210);
    capture(input, true, keyX, 1600);
    capture(input, true, keyX, 1600);
    capture(input, false);
    fakeNow += 1200;
    unsigned swipes = 0;
    for (int i = 0; i < 8; ++i) {
      tick(input);
      swipes += input.wasSwipe(x, y, x2, y2);
      assert(!input.capacitivePageButtonMask() && !input.wasTouchTap(x, y));
      assert(!input.wasHomeKeyPressed() && !input.wasHomeKeyTapped());
    }
    assert(swipes == 1 && x2 > x);
  }

  const auto two = [&](unsigned ax, unsigned ay, unsigned bx, unsigned by, unsigned secondId = 1,
                       unsigned firstEvent = 0, unsigned secondEvent = 0, unsigned reportedCount = 2) {
    Wire.touch = {uint8_t(reportedCount),
                  uint8_t((firstEvent << 6) | (ax >> 8)),
                  uint8_t(ax),
                  uint8_t(ay >> 8),
                  uint8_t(ay),
                  0,
                  0,
                  uint8_t((secondEvent << 6) | (bx >> 8)),
                  uint8_t(bx),
                  uint8_t((secondId << 4) | (by >> 8)),
                  uint8_t(by)};
    fakeNow += 10;
    input.captureTouchSample();
  };
  for (int gesture=0; gesture<3; ++gesture) {
    idle(input);
    two(120,200,300,200); two(120,200,300,200);
    if (gesture==0) two(60,200,360,200);  // spread
    if (gesture==1) two(210,110,210,290); // rotate
    if (gesture==2) two(120,300,300,300); // two-finger swipe
    capture(input,false);
    fakeNow+=1200;
    tick(input); tick(input);
    float value;
    uint8_t count;
    assert(!input.wasTouchTap(x,y));
    if (gesture==0) assert(input.wasMultiTouchPinch(value,x,y,held) && value>1.6f);
    if (gesture==1) assert(input.wasMultiTouchRotation(value,x,y,held) && (value>80 || value< -80));
    if (gesture==2) assert(input.wasMultiTouchSwipe(count,x,y,x2,y2,held) && count==2);
    assert(held==30); // Gesture tracking now starts on the first sample.
  }
  // A real twist can briefly spread beyond the nominal scale band before
  // ending at its original spacing. A sustained spread must still veto it.
  for (const bool heldSpread : {false, true}) {
    for (const bool clockwise : {false, true}) {
      idle(input);
      two(120, 200, 300, 200);
      two(90, 200, 330, 200);
      if (heldSpread) fakeNow += 90;
      two(210, clockwise ? 110 : 290, 210, clockwise ? 290 : 110);
      capture(input, false);
      fakeNow += 1200;  // Timing must come from the buffered raw reports.
      tick(input);
      tick(input);
      float degrees;
      assert(input.wasMultiTouchRotation(degrees, x, y, held) == !heldSpread);
      if (!heldSpread) assert(clockwise ? degrees > 80 : degrees < -80);
      float scale;
      uint8_t count;
      assert(!input.wasMultiTouchPinch(scale, x, y, held));
      assert(!input.wasMultiTouchSwipe(count, x, y, x2, y2, held));
      assert(!input.wasSwipe(x, y, x2, y2) && !input.wasTouchTap(x, y));
      tick(input);
      assert(!input.wasMultiTouchRotation(degrees, x, y, held));
    }
  }

  enum class TwoFingerAction { None, Rotate, Pinch, Swipe };
  const auto expectTwoFinger = [&](TwoFingerAction action, bool positive = true) {
    // A busy reader does not see these events until well after lift.
    fakeNow += 1200;
    unsigned rotations = 0, pinches = 0, swipes = 0;
    for (int i = 0; i < 8; ++i) {
      tick(input);
      float rotation, scale;
      uint8_t count;
      if (input.wasMultiTouchRotation(rotation, x, y, held)) {
        ++rotations;
        assert(positive ? rotation >= 17 : rotation <= -17);
      }
      if (input.wasMultiTouchPinch(scale, x, y, held)) {
        ++pinches;
        assert(positive ? scale >= 1.2f : scale <= 0.8f);
      }
      swipes += input.wasMultiTouchSwipe(count, x, y, x2, y2, held);
      assert(!input.wasSwipe(x, y, x2, y2) && !input.wasTouchTap(x, y));
    }
    assert(rotations == (action == TwoFingerAction::Rotate));
    assert(pinches == (action == TwoFingerAction::Pinch));
    assert(swipes == (action == TwoFingerAction::Swipe));
  };

  for (const int sign : {-1, 1}) {
    // A gentle 18-degree twist with nearly constant spacing, including a
    // pivot around one stationary finger, should no longer be ignored.
    for (const bool pivot : {false, true}) {
      idle(input);
      two(120, 200, 300, 200);
      if (pivot) {
        two(120, 200, 291, 200 + sign * 56);
        // One original contact lifting is enough to complete the gesture.
        capture(input, true, 120, 200);
      } else {
        two(124, 200 - sign * 28, 296, 200 + sign * 28);
      }
      capture(input, false);
      expectTwoFinger(TwoFingerAction::Rotate, sign > 0);
    }

    // Real rotation has angular evidence while the finger spacing is
    // imperfect: 23..29% wider for >100 ms, gradually reaching ~30 degrees.
    idle(input);
    two(120, 200, 300, 200);
    for (unsigned sample = 0; sample < 13; ++sample) {
      const int offset = 43 + sample;
      two(103 + sample / 3, 200 - sign * offset, 317 - sample / 3, 200 + sign * offset);
      tick(input);  // Simulate normal continuous acquisition as well as delayed final consumption.
    }
    capture(input, false);
    expectTwoFinger(TwoFingerAction::Rotate, sign > 0);

    // A noisy pinch/spread is still a scale gesture. Adding a bigger twist
    // after first scaling for 100 ms preserves the existing scale veto.
    for (const bool expand : {false, true}) {
      idle(input);
      two(120, 200, 300, 200);
      const unsigned halfSpan = expand ? 116 : 64;
      two(210 - halfSpan, 200 - sign * 10, 210 + halfSpan, 200 + sign * 10);
      capture(input, false);
      expectTwoFinger(TwoFingerAction::Pinch, expand);
      idle(input);
      two(120, 200, 300, 200);
      two(210 - halfSpan, 200 - sign * 10, 210 + halfSpan, 200 + sign * 10);
      fakeNow += 105;
      two(124, 200 - sign * 28, 296, 200 + sign * 28);
      capture(input, false);
      expectTwoFinger(TwoFingerAction::None);
    }
  }

  // Both explicit lift record orders can complete a coherent twist, but the
  // lifted record itself is not a new two-contact motion sample.
  for (const bool firstSlotLifts : {false, true}) {
    for (const bool movedBeforeLift : {false, true}) {
      idle(input);
      two(120, 200, 300, 200);
      if (movedBeforeLift) two(210, 110, 210, 290);
      two(210, 110, 210, 290, 1, firstSlotLifts ? 1 : 2, firstSlotLifts ? 2 : 1);
      capture(input, false);
      expectTwoFinger(movedBeforeLift ? TwoFingerAction::Rotate : TwoFingerAction::None);
    }
  }

  // The FT6336U can put a lifted contact first while the other finger
  // continues sliding. Its tail is not a new one-finger page turn.
  for (const bool firstSlotLifts : {false, true}) {
    for (const bool clearPairSwipe : {false, true}) {
      for (const unsigned reportedCount : {1u, 2u}) {
        idle(input);
        const unsigned last = clearPairSwipe ? 350 : 230;
        two(120, 200, 300, 200);
        two(120, last, 300, last);
        two(120, last, 300, last, 1, firstSlotLifts ? 1 : 2, firstSlotLifts ? 2 : 1, reportedCount);
        const unsigned survivorX = firstSlotLifts ? 300 : 120;
        const unsigned survivorId = firstSlotLifts ? 1 : 0;
        capture(input, true, survivorX, last, 10, 2, survivorId);
        capture(input, true, survivorX, last + 105, 10, 2, survivorId);
        capture(input, true, survivorX, last + 125, 10, 1, survivorId);
        capture(input, false);
        expectTwoFinger(clearPairSwipe ? TwoFingerAction::Swipe : TwoFingerAction::None);

        // Lifting both fingers re-arms ordinary one-finger gestures.
        capture(input, true, 200, 300, 10, 0, 4);
        capture(input, true, 200, 430, 10, 1, 4);
        tick(input);
        tick(input);
        assert(input.wasSwipe(x, y, x2, y2));
        uint8_t count;
        assert(!input.wasMultiTouchSwipe(count, x, y, x2, y2, held));
      }
    }
  }

  // Translating a long way with incidental angular drift is still a swipe.
  idle(input);
  two(140, 200, 280, 200);
  two(143, 335, 277, 378);
  capture(input, false);
  expectTwoFinger(TwoFingerAction::Swipe);

  // A new ID replacing one contact can't complete a rotation, even if the
  // geometry alone would classify as a 90-degree twist.
  idle(input);
  two(120, 200, 300, 200);
  two(210, 110, 210, 290, 3);
  capture(input, false);
  expectTwoFinger(TwoFingerAction::None);
#endif
  // A queued bezel release must not turn a page after screen ownership changes.
  idle(input);
  capture(input,true,240,homeY);
  tick(input); tick(input);
  assert(input.isPressed(key));
  input.currentState |= 1u << InputManager::BTN_POWER;
  input.discardBufferedTouch();
  assert(!input.isPressed(key) && input.isPressed(InputManager::BTN_POWER));
  capture(input,false);
  tick(input);
  assert(!input.wasReleased(key));

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // Expander keys arrive through the poller's mirror: with a sampler queue,
  // update() must not read the bus at all, and the power-key query reads the
  // same mirror. Pins 8..15 live in the high byte of the 16-bit input read.
  Wire.expander[1] = static_cast<uint8_t>(~(1u << (freeink::metalioplus::PIN_VOLUME_UP - 8)));
  input.pollPlusExpanderKeys();
  const int readsBefore = Wire.expanderReads;
  tick(input); tick(input);  // two updates: the button debounce confirms the edge
  assert(input.wasPressed(InputManager::BTN_UP) && input.isPressed(InputManager::BTN_UP));
  assert(Wire.expanderReads == readsBefore);
  Wire.expander[1] = 0xFF;
  input.pollPlusExpanderKeys();
  tick(input); tick(input);
  assert(input.wasReleased(InputManager::BTN_UP) && !input.isPressed(InputManager::BTN_UP));
  Wire.expander[1] = static_cast<uint8_t>(~(1u << (freeink::metalioplus::PIN_POWER_KEY - 8)));
  input.pollPlusExpanderKeys();
  assert(input.isPowerButtonPhysicallyPressed());
  assert(Wire.expanderReads > readsBefore);  // the mirror is live: the polls read the bus
  Wire.expander[1] = 0xFF;
  fakeNow += 20;  // readPressedKeys holds its last sample for 20ms
  input.pollPlusExpanderKeys();
  assert(!input.isPowerButtonPhysicallyPressed());
#endif

  input.endBufferedTouch();
  assert(!input.touchQueue && !input.touchWorkerRunning);
  // Exercise real producer start/stop and cleanup with a desktop task; no concurrent fixture writes.
  Wire.touch = {};
  fakeTaskEnabled = true;
  assert(input.beginBufferedTouch() && input.beginBufferedTouch());
  assert(fakeHeapAllocations.size()==2);
  const auto storage=fakeHeapAllocations.at(input.touchQueueStorage);
  const auto control=fakeHeapAllocations.at(input.touchQueueControl);
  assert(storage.size==5120 && storage.caps==(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
  assert(control.size==sizeof(StaticQueue_t) && control.caps==(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
  assert(static_cast<FakeQueue*>(input.touchQueue)->storage==input.touchQueueStorage);
  for (unsigned i=0; i<100 && !uxQueueMessagesWaiting(input.touchQueue); ++i) vTaskDelay(1);
  assert(uxQueueMessagesWaiting(input.touchQueue));
  assert(input.prepareForDeepSleep());
  assert(!input.touchQueue && !input.touchWorkerRunning);
  assert(fakeHeapAllocations.empty());
  assert(input.beginBufferedTouch());
  input.endBufferedTouch();
  input.endBufferedTouch();
  assert(fakeHeapAllocations.empty());
  {
    InputManager temporary;
    temporary.begin();
    assert(temporary.beginBufferedTouch());
  }
  assert(fakeHeapAllocations.empty());
  fakeTaskEnabled = false;
  std::puts("Buffered touch: delayed taps, ordering, timestamps, gestures, overflow, discard, keys and allocation failures passed");
}
