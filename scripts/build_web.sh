#!/bin/sh
# Assembles web/firmware/ and web/firmware/manifest.json for the static Web
# Serial flasher (Xteink X4 and X4 Pro).
#
# Usage: scripts/build_web.sh
set -eu

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PY="$ROOT/.tools/venv/bin/python"
if [ ! -x "$PY" ]; then
  PY="$(command -v python3)"
fi
GEN="$HOME/.platformio/packages/framework-arduinoespressif32/tools/gen_esp32part.py"

OUT="$ROOT/web/firmware"
mkdir -p "$OUT/x4" "$OUT/x4pro"

X4_BOOT="$ROOT/.pio/build/x4/bootloader.bin"
X4_APP="$ROOT/dist/XType.bin"
X4_CP="$ROOT/dist/CrossPoint-XType.bin"

PRO_BOOT="$ROOT/.pio/build/x4pro/bootloader.bin"
PRO_APP="$ROOT/dist/XType-x4pro.bin"
PRO_CP="$ROOT/dist/CrossPoint-XType-x4pro.bin"

for f in "$GEN" "$X4_BOOT" "$X4_APP" "$X4_CP" "$PRO_BOOT" "$PRO_APP" "$PRO_CP" \
         "$ROOT/partitions_standalone.csv" "$ROOT/partitions_dual.csv"; do
  [ -f "$f" ] || { echo "Missing required build artifact: $f" >&2; exit 1; }
done

"$PY" "$GEN" --flash-size 16MB "$ROOT/partitions_standalone.csv" "$OUT/partitions_standalone.bin" >/dev/null
"$PY" "$GEN" --flash-size 16MB "$ROOT/partitions_dual.csv" "$OUT/partitions_dual.bin" >/dev/null

cp "$X4_BOOT" "$OUT/x4/bootloader.bin"
cp "$X4_APP"  "$OUT/x4/XType.bin"
cp "$X4_CP"   "$OUT/x4/CrossPoint-XType.bin"

cp "$PRO_BOOT" "$OUT/x4pro/bootloader.bin"
cp "$PRO_APP"  "$OUT/x4pro/XType-x4pro.bin"
cp "$PRO_CP"   "$OUT/x4pro/CrossPoint-XType-x4pro.bin"

if [ -f "$ROOT/docs/XType-Guide.pdf" ]; then
  cp "$ROOT/docs/XType-Guide.pdf" "$OUT/XType-Guide.pdf"
fi

if command -v em++ >/dev/null 2>&1 || [ -x /opt/homebrew/bin/em++ ]; then
  "$ROOT/scripts/build_emu.sh"
elif [ ! -f "$ROOT/web/emu/xtype_emu.wasm" ]; then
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

def check_app(rel_path):
    full = os.path.join(out_dir, rel_path)
    data = open(full, "rb").read()
    if len(data) < 40 or data[:1] != b"\xE9" or struct.unpack_from("<I", data, 32)[0] != 0xABCD5432:
        sys.exit(f"Invalid ESP32 app image: {full}")
    if len(data) > 0x640000:
        sys.exit(f"App image exceeds 0x640000 slot: {full} ({len(data)} bytes)")

for app in (
    "x4/XType.bin",
    "x4/CrossPoint-XType.bin",
    "x4pro/XType-x4pro.bin",
    "x4pro/CrossPoint-XType-x4pro.bin",
):
    check_app(app)

manifest = {
    "version": commit,
    "commit": commit,
    "builtAt": datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
    "devices": {
        "x4": {
            "name": "Xteink X4",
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
