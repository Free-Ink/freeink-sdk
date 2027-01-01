#!/bin/sh
set -eu
cd "$(dirname "$0")"
# Same include dirs PlatformIO gets from BoardConfig (board_includes.py).
BOARD_INC=$(python3 ../../../BoardConfig/test/host/include_flags.py)
BUILD_DIR=$(mktemp -d "${TMPDIR:-/tmp}/freeink-imu.XXXXXX")
trap 'rm -rf "$BUILD_DIR"' EXIT
for mode in enabled disabled; do
  # The test drives every backend by switching ACTIVE's imuType, so it keeps every driver.
  flags='-DFREEINK_DEVICE_METALIO_EINK4=1 -DFREEINK_IMU_ALL_DRIVERS=1'
  if [ "$mode" = disabled ]; then flags="$flags -DFREEINK_CAP_IMU=0"; fi
  c++ -std=c++17 -Wall -Wextra -Werror -Wno-unused-parameter -Wno-unused-private-field -Wno-unused-function -Wno-unused-const-variable $flags \
    -Istubs -I../../../InputManager/test/host/metalio_stubs \
    $BOARD_INC -I../../include test_sc7a20h.cpp ../../src/Imu.cpp -o "$BUILD_DIR/$mode"
  "$BUILD_DIR/$mode"
done
c++ -std=c++17 -Wall -Wextra -Werror -Wno-unused-parameter -Wno-unused-private-field -Wno-unused-function -Wno-unused-const-variable \
  -DFREEINK_DEVICE_PAPERMONO=1 -Istubs -I../../../InputManager/test/host/metalio_stubs \
  $BOARD_INC -I../../include test_bmi270.cpp ../../src/Imu.cpp -o "$BUILD_DIR/bmi270"
"$BUILD_DIR/bmi270"
c++ -std=c++17 -Wall -Wextra -Werror -Wno-unused-parameter -Wno-unused-private-field -Wno-unused-function -Wno-unused-const-variable \
  -DFREEINK_DEVICE_METALIO_EINK4=1 -Istubs -I../../../InputManager/test/host/metalio_stubs \
  $BOARD_INC -I../../include test_imu_gating.cpp ../../src/Imu.cpp -o "$BUILD_DIR/gating"
"$BUILD_DIR/gating"
