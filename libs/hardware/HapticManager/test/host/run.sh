#!/bin/sh
set -eu
cd "$(dirname "$0")"
# Same include dirs PlatformIO gets from BoardConfig (board_includes.py).
BOARD_INC=$(python3 ../../../BoardConfig/test/host/include_flags.py)
BUILD_DIR=$(mktemp -d "${TMPDIR:-/tmp}/freeink-haptic.XXXXXX")
trap 'rm -rf "$BUILD_DIR"' EXIT
for mode in enabled disabled absent; do
  case "$mode" in
    enabled) FLAGS="-DFREEINK_DEVICE_METALIO_EINK4=1" ;;
    disabled) FLAGS="-DFREEINK_DEVICE_METALIO_EINK4=1 -DFREEINK_CAP_HAPTIC=0" ;;
    absent) FLAGS="-DFREEINK_DEVICE_X4=1" ;;
  esac
  c++ -std=c++17 -Wall -Wextra -Werror -Wno-unused-parameter $FLAGS \
    -Istubs -I../../../InputManager/test/host/metalio_stubs \
    -I../../include $BOARD_INC -I../../../InputManager/include \
    test_haptic.cpp ../../src/HapticManager.cpp ../../../InputManager/src/InputManager.cpp -o "$BUILD_DIR/$mode"
  "$BUILD_DIR/$mode"
  if [ "$mode" = enabled ]; then "$BUILD_DIR/$mode" mutex-fail; fi
done
c++ -std=c++17 -Wall -Wextra -Werror -Wno-unused-parameter -DFREEINK_DEVICE_METALIO_EINK4_PLUS=1 \
  -Istubs -I../../../InputManager/test/host/metalio_stubs -I../../include $BOARD_INC \
  test_metalioplus.cpp ../../src/HapticManager.cpp -o "$BUILD_DIR/plus"
"$BUILD_DIR/plus"
