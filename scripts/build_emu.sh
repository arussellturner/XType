#!/usr/bin/env bash
# Compiles the real XType firmware UI, editor, RTF codec, bitmap fonts, and QR
# generator to WebAssembly for the interactive browser emulator (web/emu/).
#
# Builds X4/X4 Pro (800x480) and X3 (792x528) and updates xtype_emu_x4pro.{js,wasm}
# by default (pass --skip-x4pro to preserve an existing X4 Pro snapshot).
#
# Usage: scripts/build_emu.sh [--skip-x4pro] [--update-x4pro]
set -euo pipefail

UPDATE_X4PRO=1
while [ $# -gt 0 ]; do
  case "$1" in
    --update-x4pro)
      UPDATE_X4PRO=1
      shift
      ;;
    --skip-x4pro)
      UPDATE_X4PRO=0
      shift
      ;;
    *)
      echo "Unknown option: $1 (usage: scripts/build_emu.sh [--skip-x4pro] [--update-x4pro])" >&2
      exit 1
      ;;
  esac
done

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
OBJ_DIR_X3="$CACHE/obj_x3"
OUT_DIR="$ROOT/web/emu"
mkdir -p "$FONT_OBJ_DIR" "$OBJ_DIR" "$OBJ_DIR_X3" "$OUT_DIR"

# Preserve the existing tested X4 Pro WASM payload before rebuilding X4.
if [ "$UPDATE_X4PRO" -eq 0 ] && [ ! -f "$OUT_DIR/xtype_emu_x4pro.wasm" ] && [ -f "$OUT_DIR/xtype_emu.wasm" ]; then
  cp -p "$OUT_DIR/xtype_emu.js" "$OUT_DIR/xtype_emu_x4pro.js"
  cp -p "$OUT_DIR/xtype_emu.wasm" "$OUT_DIR/xtype_emu_x4pro.wasm"
fi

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

build_variant() {
  local obj_dir="$1"
  local stamp="$obj_dir/headers.stamp"
  local out_js="$2"
  shift 2
  local extra_flags=("$@")

  local hdrs_dirty=0
  if [ ! -f "$stamp" ]; then
    hdrs_dirty=1
  else
    for h in "$ROOT"/src/*.h "$ROOT"/lib/xcore/include/xcore/*.h "$ROOT"/emu/shims/*.h; do
      if [ "$h" -nt "$stamp" ]; then
        hdrs_dirty=1
        break
      fi
    done
  fi

  local core_objs=()
  for src in "$ROOT"/lib/xcore/src/*.cpp; do
    base="$(basename "${src%.cpp}")"
    obj="$obj_dir/xcore_$base.o"
    core_objs+=("$obj")
    if [ "$hdrs_dirty" -eq 1 ] || [ ! -f "$obj" ] || [ "$src" -nt "$obj" ]; then
      em++ "${CXXFLAGS[@]}" ${extra_flags[@]+"${extra_flags[@]}"} -c "$src" -o "$obj"
    fi
  done

  local app_obj="$obj_dir/App.o"
  local emu_obj="$obj_dir/EmuPlatform.o"
  local qr_obj="$obj_dir/qrcode.o"

  if [ "$hdrs_dirty" -eq 1 ] || [ ! -f "$app_obj" ] || [ "$ROOT/src/App.cpp" -nt "$app_obj" ]; then
    em++ "${CXXFLAGS[@]}" ${extra_flags[@]+"${extra_flags[@]}"} -c "$ROOT/src/App.cpp" -o "$app_obj"
  fi
  if [ "$hdrs_dirty" -eq 1 ] || [ ! -f "$emu_obj" ] || [ "$ROOT/emu/EmuPlatform.cpp" -nt "$emu_obj" ]; then
    em++ "${CXXFLAGS[@]}" ${extra_flags[@]+"${extra_flags[@]}"} -c "$ROOT/emu/EmuPlatform.cpp" -o "$emu_obj"
  fi
  if [ "$hdrs_dirty" -eq 1 ] || [ ! -f "$qr_obj" ] || [ "$QR_DIR/qrcode.c" -nt "$qr_obj" ]; then
    emcc "${CFLAGS[@]}" -c "$QR_DIR/qrcode.c" -o "$qr_obj"
  fi

  touch "$stamp"

  em++ -std=c++20 -O2 -fno-exceptions \
    "${core_objs[@]}" "$app_obj" "$emu_obj" "$qr_obj" "$FONT_ARCHIVE" \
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
    -o "$out_js"
}

build_variant "$OBJ_DIR" "$OUT_DIR/xtype_emu.js"
build_variant "$OBJ_DIR_X3" "$OUT_DIR/xtype_emu_x3.js" -DXTYPE_PANEL_W=792 -DXTYPE_PANEL_H=528 -DXTYPE_EMU_X3=1

if [ "$UPDATE_X4PRO" -eq 1 ]; then
  cp "$OUT_DIR/xtype_emu.js" "$OUT_DIR/xtype_emu_x4pro.js"
  cp "$OUT_DIR/xtype_emu.wasm" "$OUT_DIR/xtype_emu_x4pro.wasm"
fi

ls -lh "$OUT_DIR"/xtype_emu*
