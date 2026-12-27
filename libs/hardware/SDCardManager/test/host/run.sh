#!/bin/sh
set -eu
cd "$(dirname "$0")"
BUILD_DIR=$(mktemp -d "${TMPDIR:-/tmp}/freeink-sd-stream.XXXXXX")
trap 'rm -rf "$BUILD_DIR"' EXIT
c++ -std=c++17 -Wall -Wextra -Werror ${CXXFLAGS:-} \
  -Istubs -I../../include test_stream.cpp ../../src/SDCardManager.cpp \
  -o "$BUILD_DIR/test_stream"
"$BUILD_DIR/test_stream"
c++ -std=c++17 -Wall -Wextra -Werror ${CXXFLAGS:-} -DUSE_BLOCK_DEVICE_INTERFACE=1 \
  -Istubs -I../../include test_stream.cpp ../../src/SDCardManager.cpp \
  -o "$BUILD_DIR/test_raw"
"$BUILD_DIR/test_raw"
c++ -std=c++17 -Wall -Wextra -Werror ${CXXFLAGS:-} -DFREEINK_SD_SDMMC=1 -DUSE_BLOCK_DEVICE_INTERFACE=1 \
  -Istubs -I../../include test_sdmmc.cpp ../../src/SDCardManager.cpp \
  -o "$BUILD_DIR/test_sdmmc"
"$BUILD_DIR/test_sdmmc"
c++ -std=c++17 -Wall -Wextra -Werror ${CXXFLAGS:-} -DFREEINK_SD_SDMMC=1 -DUSE_BLOCK_DEVICE_INTERFACE=1   -Istubs -I../../include test_sdmmc_device.cpp ../../src/SdmmcBlockDevice.cpp   -o "$BUILD_DIR/test_sdmmc_device"
"$BUILD_DIR/test_sdmmc_device"
c++ -std=c++17 -Wall -Wextra -Werror ${CXXFLAGS:-} test_read_ahead.cpp -o "$BUILD_DIR/test_read_ahead"
"$BUILD_DIR/test_read_ahead"
c++ -std=c++17 -Wall -Wextra -Werror ${CXXFLAGS:-} \
  -Istubs -I../../include test_startup_error.cpp ../../src/SDCardManager.cpp \
  -o "$BUILD_DIR/test_startup_error"
"$BUILD_DIR/test_startup_error"
c++ -std=c++17 -Wall -Wextra -Werror ${CXXFLAGS:-} \
  -Istubs -I../../include test_write.cpp ../../src/SDCardManager.cpp \
  -o "$BUILD_DIR/test_write"
"$BUILD_DIR/test_write"
c++ -std=c++17 -Wall -Wextra -Werror ${CXXFLAGS:-} -DFREEINK_DEVICE_EEGO_A4=1 \
  -Istubs -I../../include test_eego.cpp ../../src/SDCardManager.cpp \
  -o "$BUILD_DIR/test_eego"
# Stock profile, attempt that acknowledges (0 = none), expected SD switch.
"$BUILD_DIR/test_eego" 2 0 1
"$BUILD_DIR/test_eego" 1 0 0
"$BUILD_DIR/test_eego" 1 5 1
"$BUILD_DIR/test_eego" -1 1 1
"$BUILD_DIR/test_eego" -1 0 0
"$BUILD_DIR/test_eego" 99 0 0
