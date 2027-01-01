#!/bin/sh
set -eu
cd "$(dirname "$0")"
# Same include dirs PlatformIO gets from BoardConfig (board_includes.py).
BOARD_INC=$(python3 ../../../BoardConfig/test/host/include_flags.py)
BUILD_DIR=$(mktemp -d "${TMPDIR:-/tmp}/freeink-eego.XXXXXX")
trap 'rm -rf "$BUILD_DIR"' EXIT
c++ -std=c++17 -Wall -Wextra -Werror -Wno-unused-parameter \
  -DFREEINK_DEVICE_EEGO_A4=1 -DARDUINO_USB_CDC_ON_BOOT=1 \
  -Ieego_stubs -Imetalio_stubs -I../../include $BOARD_INC \
  test_eego.cpp ../../src/InputManager.cpp -o "$BUILD_DIR/test_eego"
"$BUILD_DIR/test_eego"
