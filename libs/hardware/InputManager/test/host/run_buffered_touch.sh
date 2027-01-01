#!/bin/sh
set -eu
cd "$(dirname "$0")"
# Same include dirs PlatformIO gets from BoardConfig (board_includes.py).
BOARD_INC=$(python3 ../../../BoardConfig/test/host/include_flags.py)
BUILD_DIR=$(mktemp -d "${TMPDIR:-/tmp}/freeink-buffered-touch.XXXXXX")
trap 'rm -rf "$BUILD_DIR"' EXIT
for profile in METALIO_EINK4 METALIO_EINK4_PLUS METALIO_EINK4_PLUS_FRONT_KEYS; do
  DEVICE=$profile
  separate_keys=0
  if [ "$profile" = METALIO_EINK4_PLUS_FRONT_KEYS ]; then
    DEVICE=METALIO_EINK4_PLUS
    separate_keys=1
  fi
  c++ -std=c++17 -Wall -Wextra -Wno-unused-parameter -fsanitize=address,undefined -fno-sanitize-recover=all \
    -DFREEINK_DEVICE_${DEVICE}=1 -DARDUINO_USB_CDC_ON_BOOT=1 \
    -DFREEINK_METALIO_PLUS_FRONT_PAGE_KEYS="$separate_keys" \
    -Imetalio_stubs -I../../include $BOARD_INC \
    test_buffered_touch.cpp ../../src/InputManager.cpp -o "$BUILD_DIR/test_touch"
  "$BUILD_DIR/test_touch"
done
