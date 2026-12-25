#!/bin/sh
set -eu
cd "$(dirname "$0")"
# Same include dirs PlatformIO gets from BoardConfig (board_includes.py).
BOARD_INC=$(python3 ../../../BoardConfig/test/host/include_flags.py)
BUILD_DIR=$(mktemp -d "${TMPDIR:-/tmp}/freeink-picco-touch.XXXXXX")
trap 'rm -rf "$BUILD_DIR"' EXIT
c++ -std=c++17 -Wall -Wextra -Wno-unused-parameter \
  -DFREEINK_DEVICE_PICCO=1 -DARDUINO_USB_CDC_ON_BOOT=1 \
  -Ipicco_stubs -I../../include $BOARD_INC \
  test_picco_touch.cpp ../../src/InputManager.cpp -o "$BUILD_DIR/test_picco_touch"
"$BUILD_DIR/test_picco_touch"
