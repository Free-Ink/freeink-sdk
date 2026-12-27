#!/bin/sh
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$SCRIPT_DIR/../.." && pwd)
BUILD_DIR=$(mktemp -d "${TMPDIR:-/tmp}/freeink-noto-test.XXXXXX")
trap 'rm -rf "$BUILD_DIR"' EXIT HUP INT TERM

for FLAGS in "" -DFREEINK_NOTO_PARTIAL=1 -DFREEINK_NOTO_SLIM=1; do
(
c++ -std=c++20 -O2 -Wall -Wextra -Wno-missing-field-initializers -Wno-unused-function -Wno-unused-const-variable \
  -fsanitize=address,undefined -fno-sanitize-recover=all \
  -I"$ROOT/include" -I"$ROOT/../FreeInkType/include" "$SCRIPT_DIR/NotoTest.cpp" $FLAGS -o "$BUILD_DIR/noto-test$FLAGS"
"$BUILD_DIR/noto-test$FLAGS"
) &
PIDS="${PIDS:-} $!"
done
for PID in $PIDS; do wait "$PID"; done

echo "FreeInkNoto host test: OK"
