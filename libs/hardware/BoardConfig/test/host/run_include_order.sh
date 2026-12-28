#!/bin/sh
# BoardConfig.h, I2cBusLock.h and the Metalio board headers include each other.
# Each must compile as the first include of a file.
set -eu
cd "$(dirname "$0")"
BOARD_INC=$(python3 include_flags.py)
STUBS=../../../InputManager/test/host/metalio_stubs
check() {
  printf '#include <%s>\n' "$2" | c++ -std=c++17 -Wall -Wextra -Wno-unused-parameter -fsyntax-only \
    "-DFREEINK_DEVICE_$1=1" -DARDUINO_USB_CDC_ON_BOOT=1 "-I$STUBS" $BOARD_INC -x c++ - ||
    { echo "FAIL: $2 first, $1" >&2; exit 1; }
}
check METALIO_EINK4 BoardConfig.h
check METALIO_EINK4 I2cBusLock.h
check METALIO_EINK4 MetalioEInk4Board.h
check METALIO_EINK4_PLUS BoardConfig.h
check METALIO_EINK4_PLUS I2cBusLock.h
check METALIO_EINK4_PLUS MetalioEInk4PlusBoard.h
echo "include order: OK"
