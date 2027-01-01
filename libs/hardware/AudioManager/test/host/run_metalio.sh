#!/bin/sh
# Host tests for the Metalio audio module driver.
#
# Runs for BOTH Metalio boards. They share the driver and differ only in pins,
# UART instance and which board helper owns the amplifier, so testing one of
# them proves nothing about the other.
set -eu
cd "$(dirname "$0")"
# Same include dirs PlatformIO gets from BoardConfig (board_includes.py).
BOARD_INC=$(python3 ../../../BoardConfig/test/host/include_flags.py)
BUILD_DIR=$(mktemp -d "${TMPDIR:-/tmp}/freeink-metalio-audio.XXXXXX")
trap 'rm -rf "$BUILD_DIR"' EXIT

CXX_FLAGS="-std=c++17 -Wall -Wextra -Werror -Wno-unused-parameter -Wno-unused-private-field"
INC="-Istubs -I../../../InputManager/test/host/metalio_stubs $BOARD_INC"
MGR_INC="-I../../include -I../../../Microphone/include"
SRC="../../src/AudioManager.cpp ../../../Microphone/src/Microphone.cpp"

for device in METALIO_EINK4 METALIO_EINK4_PLUS; do
  echo "--- $device ---"
  DEV="-DFREEINK_DEVICE_${device}=1"

  c++ $CXX_FLAGS $DEV $INC test_metalio_audio.cpp -o "$BUILD_DIR/audio"
  "$BUILD_DIR/audio"

  c++ $CXX_FLAGS $DEV $INC test_metalio_wiring.cpp -o "$BUILD_DIR/wiring"
  "$BUILD_DIR/wiring"

  c++ $CXX_FLAGS $DEV $INC $MGR_INC test_metalio_managers.cpp $SRC -o "$BUILD_DIR/managers"
  "$BUILD_DIR/managers"
done

# A board with the capability compiled out, and a board with no audio at all,
# must both link and report absence rather than fail to build.
echo "--- audio absent ---"
for flags in '-DFREEINK_DEVICE_METALIO_EINK4=1 -DFREEINK_CAP_AUDIO=0 -DFREEINK_CAP_MIC=0' \
             '-DFREEINK_DEVICE_METALIO_EINK4_PLUS=1 -DFREEINK_CAP_AUDIO=0 -DFREEINK_CAP_MIC=0' \
             '-DFREEINK_DEVICE_X4=1'; do
  c++ $CXX_FLAGS $flags $INC $MGR_INC test_absent.cpp $SRC -o "$BUILD_DIR/absent"
  "$BUILD_DIR/absent"
done
