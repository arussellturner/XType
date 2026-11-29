#!/bin/sh
# Development shortcut: write dist/XType.bin over USB into the app slot of a
# device that already runs XType, instead of installing it from Launcher's SD
# menu.
#
# It only ever writes the app. Before writing anything it reads the partition
# table from the device and refuses to continue unless it is one of the two
# layouts XType is installed in:
#   - Launcher-X4's: Launcher in a "test" partition and an ota_0 app slot at
#     0x650000, where the app goes;
#   - XType alone (scripts/flash_standalone.sh): one factory app at 0x10000.
# So it cannot overwrite Launcher, or a device set up some other way.
#
# Usage: scripts/flash_app.sh [serial-port]
set -eu
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PY="$ROOT/.tools/venv/bin/python"
BIN="$ROOT/dist/XType.bin"

[ -f "$BIN" ] || { echo "No $BIN. Build first: .tools/venv/bin/pio run" >&2; exit 1; }

PORT="${1:-}"
if [ -z "$PORT" ]; then
  PORT="$(ls /dev/cu.usbmodem* 2>/dev/null | head -1 || true)"
fi
[ -n "$PORT" ] || { echo "No USB serial port found. Plug in the X4 (and wake it), or pass the port." >&2; exit 1; }

ESPTOOL="$PY -m esptool"
$PY -c "import esptool" 2>/dev/null || ESPTOOL="$PY $HOME/.platformio/packages/tool-esptoolpy/esptool.py"

TABLE="$(mktemp)"
OFFSET_FILE="$(mktemp)"
trap 'rm -f "$TABLE" "$OFFSET_FILE"' EXIT
echo "Reading the partition table from $PORT ..."
# shellcheck disable=SC2086
$ESPTOOL --chip esp32c3 --port "$PORT" read-flash 0x8000 0xC00 "$TABLE" >/dev/null

"$PY" - "$TABLE" "$BIN" "$OFFSET_FILE" <<'PYEOF'
import os, struct, sys
table, image = open(sys.argv[1], "rb").read(), sys.argv[2]
size = os.path.getsize(image)
ota0 = factory = None
launcher = False
for i in range(0, len(table), 32):
    entry = table[i:i + 32]
    if entry[:2] != b"\xAA\x50":
        break
    ptype, subtype, offset, length = struct.unpack_from("<BBII", entry, 2)
    label = entry[12:28].rstrip(b"\x00").decode("ascii", "replace")
    print(f"  {label:<10} type={ptype} subtype=0x{subtype:02x} offset=0x{offset:06x} size=0x{length:06x}")
    if ptype == 0 and subtype == 0x10:  # app, ota_0
        ota0 = (offset, length)
    if ptype == 0 and subtype == 0x00:  # app, factory
        factory = (offset, length)
    if ptype == 0 and subtype == 0x20:  # app, test: Launcher-X4
        launcher = True
if launcher and ota0 and ota0[0] == 0x650000 and not factory:
    found, what = ota0, "Launcher-X4 layout, slot ota_0"
elif factory and factory[0] == 0x10000 and not launcher and not ota0:
    found, what = factory, "XType-only layout"
else:
    sys.exit("REFUSING to flash: the device's partition table is neither Launcher-X4's nor XType's own.")
if size > found[1]:
    sys.exit(f"REFUSING to flash: image is {size} bytes, the app slot holds {found[1]}.")
print(f"Layout OK ({what}): writing {size} bytes at 0x{found[0]:x}.")
open(sys.argv[3], "w").write(f"0x{found[0]:x}")
PYEOF
APP_OFFSET="$(cat "$OFFSET_FILE")"

# shellcheck disable=SC2086
$ESPTOOL --chip esp32c3 --port "$PORT" --baud 921600 write-flash "$APP_OFFSET" "$BIN"
echo "Done. The X4 restarts (under Launcher, XType starts after its splash screen)."
