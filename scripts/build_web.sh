#!/bin/sh
# Assembles web/firmware/ and web/firmware/manifest.json for the static Web
# Serial flasher (Xteink X3, X4 v1 (USB-C), X4 v2 ("Classic"), and X4 Pro).
#
# Updates X3, X4 v1, X4 v2 ("Classic"), and X4 Pro firmware and WASM emulator binaries by default
# (pass --skip-x4pro to keep an existing web/firmware/x4pro snapshot).
#
# Usage: scripts/build_web.sh [--skip-x4pro] [--update-x4pro]
set -eu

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
      echo "Unknown option: $1 (usage: scripts/build_web.sh [--skip-x4pro] [--update-x4pro])" >&2
      exit 1
      ;;
  esac
done

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PY="$ROOT/.tools/venv/bin/python"
if [ ! -x "$PY" ]; then
  PY="$(command -v python3)"
fi
GEN="$HOME/.platformio/packages/framework-arduinoespressif32/tools/gen_esp32part.py"

OUT="$ROOT/web/firmware"
mkdir -p "$OUT/x3" "$OUT/x4" "$OUT/x4c" "$OUT/x4pro"

X3_BOOT="$ROOT/.pio/build/x3/bootloader.bin"
X3_APP="$ROOT/dist/XType-x3.bin"

X4_BOOT="$ROOT/.pio/build/x4/bootloader.bin"
X4_APP="$ROOT/dist/XType.bin"
X4_CP="$ROOT/dist/CrossPoint-XType.bin"

X4C_BOOT="$ROOT/.pio/build/x4c/bootloader.bin"
X4C_APP="$ROOT/dist/XType-x4c.bin"
X4C_CP="$ROOT/dist/CrossPoint-XType-x4c.bin"

PRO_BOOT="$ROOT/.pio/build/x4pro/bootloader.bin"
PRO_APP="$ROOT/dist/XType-x4pro.bin"
PRO_CP="$ROOT/dist/CrossPoint-XType-x4pro.bin"

for f in "$GEN" "$X3_BOOT" "$X3_APP" "$X4_BOOT" "$X4_APP" "$X4_CP" \
         "$X4C_BOOT" "$X4C_APP" "$X4C_CP" \
         "$ROOT/partitions_standalone.csv" "$ROOT/partitions_dual.csv"; do
  [ -f "$f" ] || { echo "Missing required build artifact: $f" >&2; exit 1; }
done

"$PY" "$GEN" --flash-size 16MB "$ROOT/partitions_standalone.csv" "$OUT/partitions_standalone.bin" >/dev/null
"$PY" "$GEN" --flash-size 16MB "$ROOT/partitions_dual.csv" "$OUT/partitions_dual.bin" >/dev/null

cp "$X3_BOOT" "$OUT/x3/bootloader.bin"
cp "$X3_APP"  "$OUT/x3/XType.bin"

cp "$X4_BOOT" "$OUT/x4/bootloader.bin"
cp "$X4_APP"  "$OUT/x4/XType.bin"
cp "$X4_CP"   "$OUT/x4/CrossPoint-XType.bin"

cp "$X4C_BOOT" "$OUT/x4c/bootloader.bin"
cp "$X4C_APP"  "$OUT/x4c/XType-x4c.bin"
cp "$X4C_CP"   "$OUT/x4c/CrossPoint-XType-x4c.bin"

if [ "$UPDATE_X4PRO" -eq 1 ] || [ ! -f "$OUT/x4pro/bootloader.bin" ] || [ ! -f "$OUT/x4pro/XType-x4pro.bin" ] || [ ! -f "$OUT/x4pro/CrossPoint-XType-x4pro.bin" ]; then
  for f in "$PRO_BOOT" "$PRO_APP" "$PRO_CP"; do
    [ -f "$f" ] || { echo "Missing required X4 Pro build artifact: $f" >&2; exit 1; }
  done
  cp "$PRO_BOOT" "$OUT/x4pro/bootloader.bin"
  cp "$PRO_APP"  "$OUT/x4pro/XType-x4pro.bin"
  cp "$PRO_CP"   "$OUT/x4pro/CrossPoint-XType-x4pro.bin"
fi

if [ -f "$ROOT/docs/XType-Guide.pdf" ]; then
  cp "$ROOT/docs/XType-Guide.pdf" "$OUT/XType-Guide.pdf"
fi

if command -v em++ >/dev/null 2>&1 || [ -x /opt/homebrew/bin/em++ ]; then
  if [ "$UPDATE_X4PRO" -eq 1 ]; then
    "$ROOT/scripts/build_emu.sh" --update-x4pro
  else
    "$ROOT/scripts/build_emu.sh"
  fi
elif [ ! -f "$ROOT/web/emu/xtype_emu.wasm" ] || [ ! -f "$ROOT/web/emu/xtype_emu_x3.wasm" ]; then
  echo "Warning: em++ not found; web/emu/ WASM emulator was not built." >&2
fi

COMMIT="$(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null || echo dev)"

"$PY" - "$OUT" "$COMMIT" <<'PYEOF'
import hashlib, json, os, struct, sys
from datetime import datetime, timezone

out_dir, commit = sys.argv[1], sys.argv[2]

def entry(rel_path):
    full = os.path.join(out_dir, rel_path)
    data = open(full, "rb").read()
    return {
        "path": f"firmware/{rel_path}",
        "size": len(data),
        "sha256": hashlib.sha256(data).hexdigest(),
    }

def check_app(rel_path, max_bytes=0x640000):
    full = os.path.join(out_dir, rel_path)
    data = open(full, "rb").read()
    if len(data) < 40 or data[:1] != b"\xE9" or struct.unpack_from("<I", data, 32)[0] != 0xABCD5432:
        sys.exit(f"Invalid ESP32 app image: {full}")
    if len(data) > max_bytes:
        sys.exit(f"App image exceeds 0x{max_bytes:x} slot: {full} ({len(data)} bytes)")

for app, limit in (
    ("x3/XType.bin", 0x640000),
    ("x4/XType.bin", 0x640000),
    ("x4/CrossPoint-XType.bin", 0x640000),
    ("x4c/XType-x4c.bin", 0x640000),
    ("x4c/CrossPoint-XType-x4c.bin", 0x640000),
    ("x4pro/XType-x4pro.bin", 0x640000),
    ("x4pro/CrossPoint-XType-x4pro.bin", 0x640000),
):
    check_app(app, limit)

manifest = {
    "version": commit,
    "commit": commit,
    "builtAt": datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
    "devices": {
        "x3": {
            "name": "Xteink X3",
            "chip": "ESP32-C3",
            "flashSize": "16MB",
            "files": {
                "bootloader": entry("x3/bootloader.bin"),
                "partitions_standalone": entry("partitions_standalone.bin"),
                "partitions_dual": entry("partitions_dual.bin"),
                "xtype": entry("x3/XType.bin"),
                "crosspoint": entry("x4/CrossPoint-XType.bin"),
            },
        },
        "x4": {
            "name": "Xteink X4 v1 (USB-C)",
            "chip": "ESP32-C3",
            "flashSize": "16MB",
            "files": {
                "bootloader": entry("x4/bootloader.bin"),
                "partitions_standalone": entry("partitions_standalone.bin"),
                "partitions_dual": entry("partitions_dual.bin"),
                "xtype": entry("x4/XType.bin"),
                "crosspoint": entry("x4/CrossPoint-XType.bin"),
            },
        },
        "x4c": {
            "name": 'Xteink X4 v2 ("Classic")',
            "chip": "ESP32-S3",
            "flashSize": "16MB",
            "beta": True,
            "files": {
                "bootloader": entry("x4c/bootloader.bin"),
                "partitions_standalone": entry("partitions_standalone.bin"),
                "partitions_dual": entry("partitions_dual.bin"),
                "xtype": entry("x4c/XType-x4c.bin"),
                "crosspoint": entry("x4c/CrossPoint-XType-x4c.bin"),
            },
        },
        "x4pro": {
            "name": "Xteink X4 Pro",
            "chip": "ESP32-S3",
            "flashSize": "16MB",
            "files": {
                "bootloader": entry("x4pro/bootloader.bin"),
                "partitions_standalone": entry("partitions_standalone.bin"),
                "partitions_dual": entry("partitions_dual.bin"),
                "xtype": entry("x4pro/XType-x4pro.bin"),
                "crosspoint": entry("x4pro/CrossPoint-XType-x4pro.bin"),
            },
        },
    },
}

manifest_path = os.path.join(out_dir, "manifest.json")
with open(manifest_path, "w") as f:
    json.dump(manifest, f, indent=2)
    f.write("\n")

print(f"Built {manifest_path} (commit {commit})")
PYEOF
