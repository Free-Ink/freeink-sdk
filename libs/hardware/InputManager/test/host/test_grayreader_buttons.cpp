#include <BoardConfig.h>
#include <InputManager.h>

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <iterator>

int main() {
  static_assert(BoardConfig::DEFAULT_DEVICE.board == BoardConfig::Board::GrayReader);
  static_assert(BoardConfig::MAX_FRAMEBUFFER_BYTES == 78200);
  static_assert(BoardConfig::DEFAULT_DEVICE.display.busy == 44);
  std::fill(std::begin(gpioLevels), std::end(gpioLevels), HIGH);
  InputManager input;
  input.begin();

  const auto setButton = [&](int pin, int level) {
    gpioLevels[pin] = level;
    fakeNow += 10;
    input.update();
  };

  constexpr struct {
    int pin;
    uint8_t button;
  } keys[] = {{1, InputManager::BTN_BACK}, {3, InputManager::BTN_UP},   {4, InputManager::BTN_DOWN},
              {5, InputManager::BTN_LEFT}, {6, InputManager::BTN_RIGHT}};
  for (const auto& key : keys) {
    setButton(key.pin, LOW);
    assert(input.wasPressed(key.button));
    setButton(key.pin, HIGH);
    assert(input.wasReleased(key.button));
  }

  const auto sampleAfter = [&](unsigned long elapsed) {
    fakeNow += elapsed;
    input.update();
  };

  // Bounce on both edges must not generate Select before the real release.
  setButton(2, LOW);
  assert(input.isPowerButtonPhysicallyPressed());
  setButton(2, HIGH);
  assert(!input.wasReleased(InputManager::BTN_CONFIRM));
  setButton(2, LOW);
  sampleAfter(25);
  assert(!input.isPressed(InputManager::BTN_POWER));
  setButton(2, HIGH);
  assert(!input.wasReleased(InputManager::BTN_CONFIRM));
  setButton(2, LOW);
  setButton(2, HIGH);
  assert(!input.wasReleased(InputManager::BTN_CONFIRM));
  assert(input.isDebouncePending());
  sampleAfter(25);
  assert(input.wasPressed(InputManager::BTN_CONFIRM));
  assert(input.wasReleased(InputManager::BTN_CONFIRM));
  assert(!input.wasReleased(InputManager::BTN_POWER));
  assert(!input.isDebouncePending());
  sampleAfter(25);
  assert(!input.wasReleased(InputManager::BTN_CONFIRM));

  setButton(2, LOW);
  sampleAfter(25);
  sampleAfter(500);
  assert(input.wasPressed(InputManager::BTN_POWER));
  setButton(2, HIGH);
  assert(input.isPressed(InputManager::BTN_POWER));
  sampleAfter(25);
  assert(!input.wasReleased(InputManager::BTN_CONFIRM));
  assert(input.wasReleased(InputManager::BTN_POWER));
  std::puts("GrayReader navigation, Confirm click and Power hold passed");
}
