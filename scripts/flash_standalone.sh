#!/bin/sh
# Makes XType the only firmware on the X4, started directly at power-on and on
# every wake, with no Launcher in between.
#
# It writes the stock bootloader, a partition table with a single app
# (partitions_standalone.csv) and dist/XType.bin. This REPLACES Launcher-X4 and
# whatever app Launcher had installed. To go back, flash Launcher-X4 again.
#
# Left alone: the SD card (notes, settings, config.json) and the chip's settings
# storage, which keeps its place in the new table (keyboard pairing, Wi-Fi
# passwords, Google sign-in).
#
# Usage: scripts/flash_standalone.sh --replace-launcher [serial-port]
set -eu
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PY="$ROOT/.tools/venv/bin/python"
BIN="$ROOT/dist/XType.bin"
BOOT="$ROOT/.pio/build/x4/bootloader.bin"
CSV="$ROOT/partitions_standalone.csv"
GEN="$HOME/.platformio/packages/framework-arduinoespressif32/tools/gen_esp32part.py"

if [ "${1:-}" != "--replace-launcher" ]; then
  echo "This replaces Launcher-X4 (and the app installed through it) with XType alone." >&2
  echo "If that is what you want: scripts/flash_standalone.sh --replace-launcher [serial-port]" >&2
  exit 1
fi
shift

for f in "$BIN" "$BOOT"; do
  [ -f "$f" ] || { echo "No $f. Build first: .tools/venv/bin/pio run" >&2; exit 1; }
done
[ -f "$GEN" ] || { echo "No $GEN (PlatformIO's Arduino framework package)." >&2; exit 1; }

PORT="${1:-}"
if [ -z "$PORT" ]; then
  PORT="$(ls /dev/cu.usbmodem* 2>/dev/null | head -1 || true)"
fi
[ -n "$PORT" ] || { echo "No USB serial port found. Plug in the X4 (and wake it), or pass the port." >&2; exit 1; }

ESPTOOL="$PY -m esptool"
$PY -c "import esptool" 2>/dev/null || ESPTOOL="$PY $HOME/.platformio/packages/tool-esptoolpy/esptool.py"

TABLE="$(mktemp)"
trap 'rm -f "$TABLE"' EXIT
"$PY" "$GEN" --flash-size 16MB "$CSV" "$TABLE" >/dev/null

# The image must fit the app partition of the table about to be written.
"$PY" - "$CSV" "$BIN" <<'PYEOF'
import os, sys
size = os.path.getsize(sys.argv[2])
for line in open(sys.argv[1]):
    parts = [p.strip() for p in line.split("#")[0].split(",")]
    if len(parts) >= 5 and parts[1] == "app":
        offset, length = int(parts[3], 0), int(parts[4], 0)
        if offset != 0x10000:
            sys.exit(f"The app partition is at 0x{offset:x}; this script writes the app at 0x10000.")
        if size > length:
            sys.exit(f"The image is {size} bytes; the app partition holds {length}.")
        print(f"Writing the bootloader, the partition table and {size} bytes of app at 0x{offset:x}.")
        break
else:
    sys.exit("No app partition in " + sys.argv[1])
PYEOF

# shellcheck disable=SC2086
$ESPTOOL --chip esp32c3 --port "$PORT" --baud 921600 write-flash 0x0 "$BOOT" 0x8000 "$TABLE" 0x10000 "$BIN"
echo "Done. The X4 restarts into XType."
