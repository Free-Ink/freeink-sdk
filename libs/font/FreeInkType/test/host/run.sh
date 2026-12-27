#!/bin/sh
# Needs fontTools: run with uv, or set PYTHON to an interpreter that has it.
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$SCRIPT_DIR/../.." && pwd)
SDK_ROOT=$(CDPATH= cd -- "$ROOT/../../.." && pwd)
FONT="$SDK_ROOT/libs/book/FreeInkBook/test/fixtures/fonts/DejaVuSans.ttf"
BUILD_DIR=$(mktemp -d "${TMPDIR:-/tmp}/freeink-inktype-test.XXXXXX")
trap 'rm -rf "$BUILD_DIR"' EXIT HUP INT TERM

if [ -n "${PYTHON:-}" ]; then
  "$PYTHON" -B "$SCRIPT_DIR/make_fixture.py" "$FONT" "$BUILD_DIR"
elif command -v uv >/dev/null; then
  uv run -q --no-project --with fonttools python -B "$SCRIPT_DIR/make_fixture.py" "$FONT" "$BUILD_DIR"
else
  python3 -B "$SCRIPT_DIR/make_fixture.py" "$FONT" "$BUILD_DIR"
fi

c++ -std=c++17 -O1 -Wall -Wextra -Wno-missing-field-initializers -Wno-unused-function \
  -fsanitize=address,undefined -fno-sanitize-recover=all \
  -I"$ROOT/include" -I"$BUILD_DIR" -isystem "$SDK_ROOT/libs/font/FreeInkFont/third_party/stb" \
  "$SCRIPT_DIR/InkTypeTest.cpp" -o "$BUILD_DIR/inktype-test"
"$BUILD_DIR/inktype-test" "$FONT" "$BUILD_DIR"

echo "FreeInkType host test: OK"
