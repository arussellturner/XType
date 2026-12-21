#!/bin/sh
# Builds and runs the host tests for lib/xcore with sanitizers enabled.
# Usage: tests/host/run.sh
set -eu
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="$ROOT/.pio/host"
mkdir -p "$OUT"

CXX="${CXX:-clang++}"
FLAGS="-std=c++20 -O1 -g -Wall -Wextra -Wshadow -Wconversion -Wno-sign-conversion -fsanitize=address,undefined -fno-sanitize-recover=undefined -I$ROOT/lib/xcore/include -I$ROOT/lib/BleKeyboardHost/include"

# Font sources are large and never change between runs; compile them once.
FONT_OBJ="$OUT/fonts.o"
NEWEST_FONT="$(ls -t "$ROOT"/lib/xcore/src/fonts/*.cpp | head -1)"
if [ ! -f "$FONT_OBJ" ] || [ "$NEWEST_FONT" -nt "$FONT_OBJ" ]; then
  cat "$ROOT"/lib/xcore/src/fonts/*.cpp > "$OUT/fonts_all.cpp"
  $CXX -std=c++20 -O1 -I"$ROOT/lib/xcore/include" -c "$OUT/fonts_all.cpp" -o "$FONT_OBJ"
fi

# shellcheck disable=SC2086
$CXX $FLAGS "$ROOT"/lib/xcore/src/*.cpp "$ROOT/tests/host/test_core.cpp" "$FONT_OBJ" -o "$OUT/test_core"
"$OUT/test_core"
