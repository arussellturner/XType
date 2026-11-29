#!/bin/sh
# Renders sample screens to PNG for visual review.
# Usage: tests/host/render.sh <output-dir>
set -eu
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="$ROOT/.pio/host"
DEST="${1:-$OUT/screens}"
mkdir -p "$OUT" "$DEST"

CXX="${CXX:-clang++}"
FONT_OBJ="$OUT/fonts.o"
NEWEST_FONT="$(ls -t "$ROOT"/lib/xcore/src/fonts/*.cpp | head -1)"
if [ ! -f "$FONT_OBJ" ] || [ "$NEWEST_FONT" -nt "$FONT_OBJ" ]; then
  cat "$ROOT"/lib/xcore/src/fonts/*.cpp > "$OUT/fonts_all.cpp"
  $CXX -std=c++20 -O1 -I"$ROOT/lib/xcore/include" -c "$OUT/fonts_all.cpp" -o "$FONT_OBJ"
fi
$CXX -std=c++20 -O1 -g -fsanitize=address,undefined -I"$ROOT/lib/xcore/include" \
  "$ROOT"/lib/xcore/src/*.cpp "$ROOT/tests/host/render.cpp" "$FONT_OBJ" -o "$OUT/render"
"$OUT/render" "$DEST"
"$ROOT/.tools/venv/bin/python" - "$DEST" <<'EOF'
import sys
from pathlib import Path
from PIL import Image
for p in sorted(Path(sys.argv[1]).glob("*.pbm")):
    Image.open(p).convert("L").save(p.with_suffix(".png"))
    p.unlink()
print("rendered", len(list(Path(sys.argv[1]).glob("*.png"))), "screens to", sys.argv[1])
EOF
