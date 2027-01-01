#!/bin/sh
set -eu
cd "$(dirname "$0")"
# Same include dirs PlatformIO gets from BoardConfig (board_includes.py).
BOARD_INC=$(python3 ../../../BoardConfig/test/host/include_flags.py)
BUILD_DIR=$(mktemp -d "${TMPDIR:-/tmp}/freeink-picco-light.XXXXXX")
trap 'rm -rf "$BUILD_DIR"' EXIT
c++ -std=c++17 -Wall -Wextra -Werror -DFREEINK_DEVICE_PICCO=1 \
  -Istubs -I../../include $BOARD_INC \
  test_picco.cpp ../../src/FrontlightManager.cpp -o "$BUILD_DIR/test_picco"
"$BUILD_DIR/test_picco"
c++ -std=c++17 -Wall -Wextra -Werror -DFREEINK_DEVICE_METALIO_EINK4_PLUS=1 \
  -Istubs -I../../include $BOARD_INC \
  test_metalioplus.cpp ../../src/FrontlightManager.cpp -o "$BUILD_DIR/test_metalioplus"
"$BUILD_DIR/test_metalioplus"
c++ -std=c++17 -Wall -Wextra -Werror -DFREEINK_DEVICE_EEGO_A4=1 \
  -Istubs -I../../include $BOARD_INC \
  test_eego_a4.cpp ../../src/FrontlightManager.cpp -o "$BUILD_DIR/test_eego_a4"
"$BUILD_DIR/test_eego_a4"
