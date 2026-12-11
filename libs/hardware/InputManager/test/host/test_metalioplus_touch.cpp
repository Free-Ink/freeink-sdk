#include <BoardConfig.h>
#include <InputManager.h>
#include <Wire.h>
#include <algorithm>
#include <cassert>
#include <cstdio>

static void sample(InputManager& input, bool down) {
  Wire.touch = {uint8_t(down), 0, 120, 0, 200};
  fakeNow += 10;
  input.update();
}

int main() {
  std::fill(std::begin(gpioLevels), std::end(gpioLevels), HIGH);
  InputManager input;
  input.begin();
  assert(input.hasTouch() && input.supportsMultiTouch());
  assert(!input.touchContactPending());

  // Wake idle polling on the interrupt, before the first contact sample.
  touchIsr();
  assert(input.touchContactPending());
  Wire.failTouch = true;
  sample(input, true);
  assert(!input.isTouchPressed());
  Wire.failTouch = false;
  sample(input, true);  // INT is high, with no second interrupt.
  assert(input.isTouchPressed() && input.touchContactPending());
  sample(input, true);
  sample(input, false);
  float nx, ny;
  assert(input.wasTouchTap(nx, ny));
  assert(!input.touchContactPending());
  assert(nx > 0.16f && nx < 0.17f && ny > 0.82f && ny < 0.83f);

  const auto point = [&](uint16_t x, uint16_t y, uint8_t event, uint8_t id = 0) {
    Wire.touch = {1, uint8_t((event << 6) | (x >> 8)), uint8_t(x),
                  uint8_t((id << 4) | (y >> 8)), uint8_t(y)};
    fakeNow += 10;
    input.update();
  };
  // The FT6336U has historically sent bursts of one-frame contacts.
  for (uint16_t x : {350u, 402u, 496u, 560u}) {
    point(x, 423, 0);
    sample(input, false);
    assert(!input.wasTouchTap(nx, ny));
  }

  // A real quick stationary touch has a matching, explicit lift.
  point(120, 200, 0, 3);
  point(122, 201, 1, 3);
  assert(input.wasTouchTap(nx, ny) && !input.touchContactPending());

  // Keep final movement even when the only moved sample is the lift frame.
  // Portrait rightward motion becomes decreasing native y on Metalio Plus.
  float nx2, ny2;
  point(300, 423, 0, 4);
  point(490, 424, 1, 4);
  assert(input.wasSwipe(nx, ny, nx2, ny2) && ny2 < ny && !input.wasTouchTap(nx, ny));
  sample(input, false);
  assert(!input.wasSwipe(nx, ny, nx2, ny2) && !input.wasTouchTap(nx, ny));

  // A release for another contact is not evidence of a completed touch.
  point(350, 423, 0, 2);
  point(500, 423, 1, 3);
  assert(!input.wasSwipe(nx, ny, nx2, ny2) && !input.wasTouchTap(nx, ny));

  // Missing the interrupt entirely must not disable an otherwise valid tap.
  sample(input, true);
  sample(input, true);
  sample(input, false);
  assert(input.wasTouchTap(nx, ny));

  // A held-low INT also wakes the idle loop without a captured edge.
  gpioLevels[BoardConfig::ACTIVE.touch.irq] = LOW;
  assert(input.touchContactPending());
  gpioLevels[BoardConfig::ACTIVE.touch.irq] = HIGH;
  const auto bezelSample = [&](uint16_t x) {
    Wire.touch = {1, static_cast<uint8_t>(x >> 8), static_cast<uint8_t>(x), 6,
                  64};
    fakeNow += 20;
    input.update();
  };
#if defined(FREEINK_METALIO_PLUS_FRONT_PAGE_KEYS) &&                           \
    FREEINK_METALIO_PLUS_FRONT_PAGE_KEYS
  constexpr auto previous = InputManager::BTN_LEFT;
  constexpr auto next = InputManager::BTN_RIGHT;
#else
  constexpr auto previous = InputManager::BTN_UP;
  constexpr auto next = InputManager::BTN_DOWN;
#endif
  bezelSample(200);
  bezelSample(200);
  assert(input.capacitivePageButtonMask() == (1u << previous));
  assert(input.isPressed(previous));
  assert(!input.isTouchPressed() && !input.wasHomeKeyPressed());
  sample(input, false);
  sample(input, false);
  assert(input.wasReleased(previous));
  bezelSample(300);
  bezelSample(300);
  assert(input.capacitivePageButtonMask() == (1u << next));
  assert(input.isPressed(next));
  sample(input, false);
  sample(input, false);
  assert(input.wasReleased(next));

  // Screen-to-bezel motion must not press Home, Previous, or Next, even
  // if the controller keeps reporting a key long enough to debounce it.
  for (const uint16_t keyX : {100u, 200u, 300u}) {
    point(200, 1140, 0);
    point(200, 1210, 2);
    for (int i = 0; i < 10; ++i) {
      bezelSample(keyX);
      assert(input.isTouchPressed());
      assert(!input.capacitivePageButtonMask());
      assert(!input.wasHomeKeyPressed() && !input.wasHomeKeyTapped() && !input.wasHomeKeyLongPressed());
    }
    sample(input, false);
    assert(input.wasSwipe(nx, ny, nx2, ny2) && nx2 > nx);
    assert(!input.wasTouchTap(nx, ny) && !input.wasHomeKeyTapped());
    assert(!input.wasReleased(previous) && !input.wasReleased(next));
  }

  // No usable motion on the screen: crossing (even just on an explicit lift)
  // must not turn the original screen contact into a tap or a button press.
  for (const bool explicitLift : {false, true}) {
    point(200, 1210, 0, 3);
    point(200, 1210, 2, 3);
    if (explicitLift) {
      point(200, 1600, 1, 3);
    } else {
      bezelSample(200);
      sample(input, false);
    }
    assert(!input.wasTouchTap(nx, ny) && !input.wasSwipe(nx, ny, nx2, ny2));
    assert(!input.capacitivePageButtonMask());
  }

  // Volume Up and the bezel Previous key can be held at the same time.
  Wire.expander[1] &= ~1u;
  bezelSample(200);
  bezelSample(200);
  assert(input.isPressed(InputManager::BTN_UP));
  assert(input.isPressed(previous));
  sample(input, false);
  sample(input, false);
  assert(!input.capacitivePageButtonMask());
  assert(input.isPressed(InputManager::BTN_UP));
#if defined(FREEINK_METALIO_PLUS_FRONT_PAGE_KEYS) &&                           \
    FREEINK_METALIO_PLUS_FRONT_PAGE_KEYS
  assert(input.wasReleased(previous));
#endif
  Wire.expander[1] |= 1u;
  fakeNow += 20; // Expander sampling is throttled independently.
  sample(input, false);
  sample(input, false);
  assert(input.wasReleased(InputManager::BTN_UP));

  bezelSample(100);
  assert(input.wasHomeKeyPressed());
  assert(!input.isPressed(previous) && !input.isPressed(next));
  sample(input, false);
  assert(input.wasHomeKeyTapped());
  std::puts("Metalio Plus IRQ recovery, idle wake, tap mapping and "
            "single-sample taps passed");
}
