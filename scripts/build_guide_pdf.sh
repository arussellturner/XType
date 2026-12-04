#!/bin/sh
# Renders sample XType screens, embeds them into docs/guide.html, and prints
# docs/XType-Guide.pdf via headless Google Chrome.
#
# Usage: scripts/build_guide_pdf.sh
set -eu

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
CHROME="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome"
[ -x "$CHROME" ] || { echo "Google Chrome not found at $CHROME" >&2; exit 1; }

PY="$ROOT/.tools/venv/bin/python"
if [ ! -x "$PY" ]; then
  PY="$(command -v python3)"
fi

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

"$ROOT/tests/host/render.sh" "$WORK/screens" >/dev/null

"$PY" - "$ROOT/docs/guide.html" "$WORK/screens" "$WORK/guide.html" <<'PYEOF'
import base64, sys
html_in, screens_dir, html_out = sys.argv[1:4]
html = open(html_in, encoding="utf-8").read()
mapping = {
    "{{IMG_MENU}}": f"{screens_dir}/menu_landscape.png",
    "{{IMG_NOTE}}": f"{screens_dir}/note_landscape_size2.png",
    "{{IMG_SELECT}}": f"{screens_dir}/select_landscape_touch.png",
    "{{IMG_SLEEP}}": f"{screens_dir}/sleep_landscape.png",
    "{{IMG_HOME_TOUCH}}": f"{screens_dir}/menu_landscape_touch.png",
    "{{IMG_KEYBOARD}}": f"{screens_dir}/keyboard_landscape.png",
    "{{IMG_OSK}}": f"{screens_dir}/osk_editor_landscape.png",
    "{{IMG_LIVE}}": f"{screens_dir}/select_landscape.png",
    "{{IMG_NOTE_SETTINGS}}": f"{screens_dir}/note_settings_landscape_touch.png",
    "{{IMG_SETTINGS}}": f"{screens_dir}/settings_landscape.png",
    "{{IMG_ENTRY}}": f"{screens_dir}/entry_landscape.png",
    "{{IMG_BACKLIGHT}}": f"{screens_dir}/backlight_landscape_touch.png",
    "{{IMG_QR}}": f"{screens_dir}/qr_landscape.png",
}
for token, img_path in mapping.items():
    assert token in html, f"Missing token {token} in {html_in}"
    b64 = base64.b64encode(open(img_path, "rb").read()).decode("ascii")
    html = html.replace(token, f"data:image/png;base64,{b64}")
open(html_out, "w", encoding="utf-8").write(html)
PYEOF

OUT="$ROOT/docs/XType-Guide.pdf"
"$CHROME" \
  --headless=new \
  --disable-gpu \
  --no-sandbox \
  --no-pdf-header-footer \
  --print-to-pdf="$OUT" \
  "file://$WORK/guide.html" 2>/dev/null

[ -s "$OUT" ] || { echo "Failed to generate $OUT" >&2; exit 1; }
ls -lh "$OUT"
