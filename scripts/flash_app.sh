#!/bin/sh
# Development shortcut: write dist/XType.bin straight into Launcher's app slot
# over USB, instead of copying it to the SD card and installing it from Launcher.
#
# It only ever writes the app slot. Before writing anything it reads the
# partition table from the device and refuses to continue unless that table has
# Launcher-X4's layout (an ota_0 app partition at 0x650000 of at least the image
# size), so it cannot overwrite Launcher, CrossPoint's data, or a device with a
# different layout.
#
# Usage: scripts/flash_app.sh [serial-port]
set -eu
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PY="$ROOT/.tools/venv/bin/python"
BIN="$ROOT/dist/XType.bin"
APP_OFFSET=0x650000

[ -f "$BIN" ] || { echo "No $BIN. Build first: .tools/venv/bin/pio run" >&2; exit 1; }

PORT="${1:-}"
if [ -z "$PORT" ]; then
  PORT="$(ls /dev/cu.usbmodem* 2>/dev/null | head -1 || true)"
fi
[ -n "$PORT" ] || { echo "No USB serial port found. Plug in the X4 (and wake it), or pass the port." >&2; exit 1; }

ESPTOOL="$PY -m esptool"
$PY -c "import esptool" 2>/dev/null || ESPTOOL="$PY $HOME/.platformio/packages/tool-esptoolpy/esptool.py"

TABLE="$(mktemp)"
trap 'rm -f "$TABLE"' EXIT
echo "Reading the partition table from $PORT ..."
$ESPTOOL --chip esp32c3 --port "$PORT" read-flash 0x8000 0xC00 "$TABLE" >/dev/null

"$PY" - "$TABLE" "$BIN" "$APP_OFFSET" <<'EOF'
import struct, sys
table, image, want_offset = open(sys.argv[1], "rb").read(), sys.argv[2], int(sys.argv[3], 0)
import os
size = os.path.getsize(image)
found = None
for i in range(0, len(table), 32):
    entry = table[i:i + 32]
    if entry[:2] != b"\xAA\x50":
        break
    ptype, subtype, offset, length = struct.unpack_from("<BBII", entry, 2)
    label = entry[12:28].rstrip(b"\x00").decode("ascii", "replace")
    print(f"  {label:<10} type={ptype} subtype=0x{subtype:02x} offset=0x{offset:06x} size=0x{length:06x}")
    if ptype == 0 and subtype == 0x10:  # app, ota_0
        found = (offset, length)
if not found:
    sys.exit("REFUSING to flash: no ota_0 app partition in the device's partition table.")
if found[0] != want_offset:
    sys.exit(f"REFUSING to flash: ota_0 is at 0x{found[0]:x}, expected 0x{want_offset:x} (not the Launcher-X4 layout).")
if size > found[1]:
    sys.exit(f"REFUSING to flash: image is {size} bytes, the app slot holds {found[1]}.")
print(f"Layout OK: writing {size} bytes to ota_0 at 0x{found[0]:x}.")
EOF

$ESPTOOL --chip esp32c3 --port "$PORT" --baud 921600 write-flash "$APP_OFFSET" "$BIN"
echo "Done. Power-cycle the X4; Launcher starts XType after its splash screen."
