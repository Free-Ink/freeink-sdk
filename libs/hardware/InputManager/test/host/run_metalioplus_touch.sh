#!/bin/sh
set -eu
cd "$(dirname "$0")"
BUILD_DIR=$(mktemp -d "${TMPDIR:-/tmp}/freeink-metalioplus-touch.XXXXXX")
trap 'rm -rf "$BUILD_DIR"' EXIT
for separate_keys in 0 1; do
  c++ -std=c++17 -Wall -Wextra -Wno-unused-parameter \
    -DFREEINK_DEVICE_METALIO_EINK4_PLUS=1 -DARDUINO_USB_CDC_ON_BOOT=1 \
    -DFREEINK_METALIO_PLUS_FRONT_PAGE_KEYS="$separate_keys" \
    -Imetalio_stubs -I../../include -I../../../BoardConfig/include \
    test_metalioplus_touch.cpp ../../src/InputManager.cpp -o "$BUILD_DIR/test_touch"
  "$BUILD_DIR/test_touch"
done
