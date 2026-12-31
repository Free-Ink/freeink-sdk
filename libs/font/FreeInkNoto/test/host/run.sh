#!/bin/sh
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$SCRIPT_DIR/../.." && pwd)
BUILD_DIR=$(mktemp -d "${TMPDIR:-/tmp}/freeink-noto-test.XXXXXX")
trap 'rm -rf "$BUILD_DIR"' EXIT HUP INT TERM

compile() {
  c++ -std=c++20 -O2 -Wall -Wextra -Wno-missing-field-initializers -Wno-unused-function -Wno-unused-const-variable \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I"$ROOT/include" -I"$ROOT/../FreeInkType/include" "$@"
}

for FLAGS in "" -DFREEINK_NOTO_PARTIAL=1 -DFREEINK_NOTO_SLIM=1; do
(
compile "$SCRIPT_DIR/NotoTest.cpp" $FLAGS -o "$BUILD_DIR/noto-test$FLAGS"
"$BUILD_DIR/noto-test$FLAGS"
) &
PIDS="${PIDS:-} $!"
done
for PID in $PIDS; do wait "$PID"; done

compile -Dfreeink=reference -c "$SCRIPT_DIR/CompactTest.cpp" -o "$BUILD_DIR/original.o"
compile -DFREEINK_NOTO_PARTIAL=1 -DFREEINK_NOTO_LATIN_SERIF=1 "$SCRIPT_DIR/CompactTest.cpp" \
  "$BUILD_DIR/original.o" -o "$BUILD_DIR/compact-test"
"$BUILD_DIR/compact-test"
compile -DFREEINK_NOTO_PARTIAL=1 -DFREEINK_NOTO_LATIN_SERIF=1 "$SCRIPT_DIR/MenuTest.cpp" -o "$BUILD_DIR/menu-test"
"$BUILD_DIR/menu-test"
compile -DFREEINK_NOTO_PARTIAL=1 -DFREEINK_NOTO_COMPACT=1 "$SCRIPT_DIR/NotoTest.cpp" -o "$BUILD_DIR/compact-sans"
"$BUILD_DIR/compact-sans"

if python3 -B "$ROOT/tools/han_file.py" "$BUILD_DIR/Han.inkpack" --region jp 2>"$BUILD_DIR/error"; then
  echo "The outline compiler accepted a neural family filename" >&2
  exit 1
fi
grep -Fq '.inkfont' "$BUILD_DIR/error"
test ! -e "$BUILD_DIR/Han.inkpack"
python3 -B "$ROOT/tools/han_file.py" "$BUILD_DIR/Han.inkfont" --region jp
compile "$SCRIPT_DIR/CardTest.cpp" -o "$BUILD_DIR/card-test"
"$BUILD_DIR/card-test" "$BUILD_DIR/Han.inkfont"

echo "FreeInkNoto host test: OK"
