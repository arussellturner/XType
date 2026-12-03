#!/usr/bin/env bash
# Builds the WASM emulator (unless --no-build is passed) and serves web/ on
# localhost for interactive testing.
#
# Usage: scripts/dev_emu.sh [--no-build]
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PORT="${PORT:-8080}"

if [ "${1:-}" != "--no-build" ]; then
  "$ROOT/scripts/build_emu.sh"
fi

echo ""
echo "Serving XType web flasher + emulator at:"
echo "  http://localhost:$PORT/#emulator"
echo "  http://localhost:$PORT/#flasher"
echo "Press Ctrl-C to stop."
exec python3 -m http.server "$PORT" --directory "$ROOT/web"
