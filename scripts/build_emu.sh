#!/usr/bin/env bash
# Compiles the real XType firmware UI, editor, RTF codec, bitmap fonts, and QR
# generator to WebAssembly for the interactive browser emulator (web/emu/).
#
# Usage: scripts/build_emu.sh
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
export PATH="/opt/homebrew/bin:$PATH"

command -v em++ >/dev/null 2>&1 || { echo "em++ not found (install emscripten: brew install emscripten)" >&2; exit 1; }
command -v emcc >/dev/null 2>&1 || { echo "emcc not found" >&2; exit 1; }
command -v emar >/dev/null 2>&1 || { echo "emar not found" >&2; exit 1; }

QR_DIR="$ROOT/.pio/libdeps/x4/QRCode/src"
if [ ! -d "$QR_DIR" ]; then
  QR_DIR="$ROOT/.pio/libdeps/x4pro/QRCode/src"
fi
[ -f "$QR_DIR/qrcode.c" ] || { echo "Missing QRCode dependency under .pio/libdeps (run pio pkg install or pio run -e x4 first)" >&2; exit 1; }

CACHE="$ROOT/.pio/emu"
FONT_OBJ_DIR="$CACHE/fonts"
OBJ_DIR="$CACHE/obj"
OUT_DIR="$ROOT/web/emu"
mkdir -p "$FONT_OBJ_DIR" "$OBJ_DIR" "$OUT_DIR"

CXXFLAGS=(
  -std=c++20
  -O2
  -fno-exceptions
  -Wall
  -Wno-unused-function
  -I"$ROOT/emu/shims"
  -I"$ROOT/src"
  -I"$ROOT/lib/xcore/include"
  -I"$QR_DIR"
)

CFLAGS=(
  -O2
  -I"$QR_DIR"
)

# Cache font object files (60+ large bitmap tables) so rebuilds stay fast.
FONT_ARCHIVE="$CACHE/libfonts.a"
fonts_changed=0
FONT_OBJS=()
for src in "$ROOT"/lib/xcore/src/fonts/*.cpp; do
  base="$(basename "${src%.cpp}")"
  obj="$FONT_OBJ_DIR/$base.o"
  FONT_OBJS+=("$obj")
  if [ ! -f "$obj" ] || [ "$src" -nt "$obj" ]; then
    em++ "${CXXFLAGS[@]}" -c "$src" -o "$obj"
    fonts_changed=1
  fi
done
if [ ! -f "$FONT_ARCHIVE" ] || [ "$fonts_changed" -eq 1 ]; then
  rm -f "$FONT_ARCHIVE"
  emar rcs "$FONT_ARCHIVE" "${FONT_OBJS[@]}"
fi

compile_cpp_if_needed() {
  local src="$1"
  local obj="$2"
  local force="${3:-0}"
  if [ "$force" -eq 1 ] || [ ! -f "$obj" ] || [ "$src" -nt "$obj" ]; then
    em++ "${CXXFLAGS[@]}" -c "$src" -o "$obj"
  fi
}

# Recompile core/app/emu objects if any header is newer than the newest cached header marker.
HDR_STAMP="$CACHE/headers.stamp"
hdrs_dirty=0
if [ ! -f "$HDR_STAMP" ]; then
  hdrs_dirty=1
else
  for h in "$ROOT"/src/*.h "$ROOT"/lib/xcore/include/xcore/*.h "$ROOT"/emu/shims/*.h; do
    if [ "$h" -nt "$HDR_STAMP" ]; then
      hdrs_dirty=1
      break
    fi
  done
fi

CORE_OBJS=()
for src in "$ROOT"/lib/xcore/src/*.cpp; do
  base="$(basename "${src%.cpp}")"
  obj="$OBJ_DIR/xcore_$base.o"
  CORE_OBJS+=("$obj")
  compile_cpp_if_needed "$src" "$obj" "$hdrs_dirty"
done

APP_OBJ="$OBJ_DIR/App.o"
EMU_OBJ="$OBJ_DIR/EmuPlatform.o"
QR_OBJ="$OBJ_DIR/qrcode.o"

compile_cpp_if_needed "$ROOT/src/App.cpp" "$APP_OBJ" "$hdrs_dirty"
compile_cpp_if_needed "$ROOT/emu/EmuPlatform.cpp" "$EMU_OBJ" "$hdrs_dirty"
if [ ! -f "$QR_OBJ" ] || [ "$QR_DIR/qrcode.c" -nt "$QR_OBJ" ] || [ "$hdrs_dirty" -eq 1 ]; then
  emcc "${CFLAGS[@]}" -c "$QR_DIR/qrcode.c" -o "$QR_OBJ"
fi

touch "$HDR_STAMP"

em++ -std=c++20 -O2 -fno-exceptions \
  "${CORE_OBJS[@]}" "$APP_OBJ" "$EMU_OBJ" "$QR_OBJ" "$FONT_ARCHIVE" \
  -sASYNCIFY \
  -sASYNCIFY_STACK_SIZE=65536 \
  -sMODULARIZE=1 \
  -sEXPORT_ES6=1 \
  -sEXPORT_NAME=createXTypeEmu \
  -sEXPORTED_RUNTIME_METHODS=UTF8ToString,stringToUTF8,lengthBytesUTF8 \
  -sALLOW_MEMORY_GROWTH=1 \
  -sINITIAL_MEMORY=33554432 \
  -sSTACK_SIZE=131072 \
  -sENVIRONMENT=web \
  -sFILESYSTEM=0 \
  -sEXIT_RUNTIME=0 \
  -o "$OUT_DIR/xtype_emu.js"

ls -lh "$OUT_DIR/xtype_emu.js" "$OUT_DIR/xtype_emu.wasm"
