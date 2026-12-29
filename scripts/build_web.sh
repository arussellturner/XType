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

cp -p "$X3_BOOT" "$OUT/x3/bootloader.bin"
cp -p "$X3_APP"  "$OUT/x3/XType.bin"

cp -p "$X4_BOOT" "$OUT/x4/bootloader.bin"
cp -p "$X4_APP"  "$OUT/x4/XType.bin"
cp -p "$X4_CP"   "$OUT/x4/CrossPoint-XType.bin"

cp -p "$X4C_BOOT" "$OUT/x4c/bootloader.bin"
cp -p "$X4C_APP"  "$OUT/x4c/XType-x4c.bin"
cp -p "$X4C_CP"   "$OUT/x4c/CrossPoint-XType-x4c.bin"

if [ "$UPDATE_X4PRO" -eq 1 ] || [ ! -f "$OUT/x4pro/bootloader.bin" ] || [ ! -f "$OUT/x4pro/XType-x4pro.bin" ] || [ ! -f "$OUT/x4pro/CrossPoint-XType-x4pro.bin" ]; then
  for f in "$PRO_BOOT" "$PRO_APP" "$PRO_CP"; do
    [ -f "$f" ] || { echo "Missing required X4 Pro build artifact: $f" >&2; exit 1; }
  done
  cp -p "$PRO_BOOT" "$OUT/x4pro/bootloader.bin"
  cp -p "$PRO_APP"  "$OUT/x4pro/XType-x4pro.bin"
  cp -p "$PRO_CP"   "$OUT/x4pro/CrossPoint-XType-x4pro.bin"
fi

if [ -f "$ROOT/docs/XType-Guide.pdf" ]; then
  cp -p "$ROOT/docs/XType-Guide.pdf" "$OUT/XType-Guide.pdf"
fi

if [ -d "$ROOT/dist/beta" ]; then
  mkdir -p "$OUT/beta"
  for bf in "$ROOT/dist/beta"/*.bin; do
    [ -f "$bf" ] || continue
    cp -p "$bf" "$OUT/beta/"
  done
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
CP_RAW="$(git -C "$ROOT/.cache/crosspoint-reader" describe --tags --abbrev=0 2>/dev/null || echo "2.1.0rc")"
CP_VERSION="v${CP_RAW#v}"
PART_STANDALONE_ISO="$(git -C "$ROOT" log -1 --format=%cI -- partitions_standalone.csv 2>/dev/null || true)"
PART_DUAL_ISO="$(git -C "$ROOT" log -1 --format=%cI -- partitions_dual.csv 2>/dev/null || true)"

"$PY" - "$OUT" "$COMMIT" "$CP_VERSION" "$PART_STANDALONE_ISO" "$PART_DUAL_ISO" "$ROOT" <<'PYEOF'
import hashlib, json, os, struct, subprocess, sys
from datetime import datetime

out_dir, commit, cp_version, part_standalone_iso, part_dual_iso, root = sys.argv[1:7]
manifest_path = os.path.join(out_dir, "manifest.json")

prev_by_path = {}
prev = {}
if os.path.exists(manifest_path):
    try:
        prev = json.load(open(manifest_path))
        for dev in prev.get("devices", {}).values():
            for info in dev.get("files", {}).values():
                if isinstance(info, dict) and info.get("path"):
                    prev_by_path[info["path"]] = info
    except Exception:
        pass

def entry(rel_path, version=None, fallback_iso=None, beta=False):
    full = os.path.join(out_dir, rel_path)
    data = open(full, "rb").read()
    sha = hashlib.sha256(data).hexdigest()
    manifest_rel = f"firmware/{rel_path}"
    prev_info = prev_by_path.get(manifest_rel)
    if prev_info and prev_info.get("sha256") == sha and prev_info.get("updatedDate") and prev_info.get("updatedAt"):
        updated_at = prev_info["updatedAt"]
        updated_date = prev_info["updatedDate"]
    elif fallback_iso:
        dt = datetime.fromisoformat(fallback_iso).astimezone()
        updated_at = dt.isoformat(timespec="seconds")
        updated_date = dt.strftime("%Y-%m-%d")
    else:
        dt = datetime.fromtimestamp(os.path.getmtime(full)).astimezone()
        updated_at = dt.isoformat(timespec="seconds")
        updated_date = dt.strftime("%Y-%m-%d")
    if version is None:
        # An image that has not changed keeps the version it was released as
        # (which may carry a counter: see the release label below).
        if prev_info and prev_info.get("sha256") == sha and prev_info.get("version"):
            version = prev_info["version"]
        else:
            version = f"v{updated_date.replace('-', '.')}{'-beta' if beta else ''}"
    return {
        "path": manifest_rel,
        "size": len(data),
        "sha256": sha,
        "version": version,
        "updatedDate": updated_date,
        "updatedAt": updated_at,
    }

def check_app(rel_path, max_bytes=0x640000):
    full = os.path.join(out_dir, rel_path)
    data = open(full, "rb").read()
    if len(data) < 40 or data[:1] != b"\xE9" or struct.unpack_from("<I", data, 32)[0] != 0xABCD5432:
        sys.exit(f"Invalid ESP32 app image: {full}")
    if len(data) > max_bytes:
        sys.exit(f"App image exceeds 0x{max_bytes:x} slot: {full} ({len(data)} bytes)")

# Every XType image published must carry the built-in Google sign-in
# credentials: one built without them (from a checkout with no config.json)
# starts and types as usual, and then cannot sync. They are in the image masked
# as scripts/gen_oauth_defaults.py masks them, so that is what is looked for.
def oauth_config():
    candidates = [os.path.join(root, "config.json")]
    try:
        common = subprocess.run(
            ["git", "-C", root, "rev-parse", "--path-format=absolute", "--git-common-dir"],
            capture_output=True, text=True, timeout=10,
        )
        if common.returncode == 0 and os.path.basename(common.stdout.strip()) == ".git":
            candidates.append(os.path.join(os.path.dirname(common.stdout.strip()), "config.json"))
    except (OSError, subprocess.SubprocessError):
        pass
    for path in candidates:
        if os.path.isfile(path):
            cfg = json.load(open(path))
            return (str(cfg.get("google_client_id") or "").strip(), str(cfg.get("google_client_secret") or "").strip())
    return ("", "")

def oauth_mask(value):
    return bytes(b ^ ((0x5A + i * 0x1F) & 0xFF) for i, b in enumerate(value.encode("utf-8")))

client_id = os.environ.get("XTYPE_GOOGLE_CLIENT_ID", oauth_config()[0]).strip()
client_secret = os.environ.get("XTYPE_GOOGLE_CLIENT_SECRET", oauth_config()[1]).strip()
if client_id and client_secret:
    for app in ("x3/XType.bin", "x4/XType.bin", "x4c/XType-x4c.bin", "x4pro/XType-x4pro.bin"):
        data = open(os.path.join(out_dir, app), "rb").read()
        if oauth_mask(client_id) not in data or oauth_mask(client_secret) not in data:
            sys.exit(
                f"REFUSING to publish {app}: it was built without the built-in Google sign-in credentials "
                "(or with others than config.json's), and could not sync. Rebuild it in a checkout that has "
                "config.json and look for 'Built-in Google OAuth defaults: configured' in the build output."
            )
    print("All four XType images carry the built-in Google sign-in credentials.")
else:
    print("Note: no config.json with a Google client id and secret, so the images were not checked for them.",
          file=sys.stderr)

beta_manifest_entries = []
beta_cfg_path = os.path.join(root, "web", "beta_releases.json")
if os.path.isfile(beta_cfg_path):
    beta_items = json.load(open(beta_cfg_path))
    for item in beta_items:
        rel = f"beta/{item['file']}"
        full = os.path.join(out_dir, rel)
        if not os.path.isfile(full):
            sys.exit(f"Missing beta firmware binary referenced by web/beta_releases.json: {full}")
        check_app(rel, 0x640000)
        if client_id and client_secret:
            bdata = open(full, "rb").read()
            if oauth_mask(client_id) not in bdata or oauth_mask(client_secret) not in bdata:
                sys.exit(f"REFUSING to publish beta {rel}: missing built-in Google sign-in credentials.")
        info = entry(rel, version=item["version"])
        beta_manifest_entries.append({
            "id": item["id"],
            "device": item["device"],
            "version": item["version"],
            "date": item.get("date") or info["updatedDate"],
            "title": item["title"],
            "notes": item.get("notes", ""),
            "path": info["path"],
            "size": info["size"],
            "sha256": info["sha256"],
        })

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

x3_files = {
    "bootloader": entry("x3/bootloader.bin", version="IDF 5.5.5"),
    "partitions_standalone": entry("partitions_standalone.bin", version="Layout v1", fallback_iso=part_standalone_iso),
    "partitions_dual": entry("partitions_dual.bin", version="Layout v1", fallback_iso=part_dual_iso),
    "xtype": entry("x3/XType.bin"),
    "crosspoint": entry("x4/CrossPoint-XType.bin", version=cp_version),
}
x4_files = {
    "bootloader": entry("x4/bootloader.bin", version="IDF 5.5.5"),
    "partitions_standalone": entry("partitions_standalone.bin", version="Layout v1", fallback_iso=part_standalone_iso),
    "partitions_dual": entry("partitions_dual.bin", version="Layout v1", fallback_iso=part_dual_iso),
    "xtype": entry("x4/XType.bin"),
    "crosspoint": entry("x4/CrossPoint-XType.bin", version=cp_version),
}
x4c_files = {
    "bootloader": entry("x4c/bootloader.bin", version="IDF 5.5.5"),
    "partitions_standalone": entry("partitions_standalone.bin", version="Layout v1", fallback_iso=part_standalone_iso),
    "partitions_dual": entry("partitions_dual.bin", version="Layout v1", fallback_iso=part_dual_iso),
    "xtype": entry("x4c/XType-x4c.bin", beta=True),
    "crosspoint": entry("x4c/CrossPoint-XType-x4c.bin", version=cp_version),
}
x4pro_files = {
    "bootloader": entry("x4pro/bootloader.bin", version="IDF 5.5.5"),
    "partitions_standalone": entry("partitions_standalone.bin", version="Layout v1", fallback_iso=part_standalone_iso),
    "partitions_dual": entry("partitions_dual.bin", version="Layout v1", fallback_iso=part_dual_iso),
    "xtype": entry("x4pro/XType-x4pro.bin"),
    "crosspoint": entry("x4pro/CrossPoint-XType-x4pro.bin", version=cp_version),
}

latest_xtype_date = max(
    f["xtype"]["updatedDate"] for f in (x3_files, x4_files, x4c_files, x4pro_files)
)

# A version is the date of the release, vYYYY.MM.DD, and a counter after it
# for a second or later release on the same day: v2026.12.12, v2026.12.12.2.
# Every XType image that changed in a release carries that release's version;
# one that did not change keeps the version it was released as.
changed = [
    f["xtype"]
    for f in (x3_files, x4_files, x4c_files, x4pro_files)
    if (prev_by_path.get(f["xtype"]["path"]) or {}).get("sha256") != f["xtype"]["sha256"]
]
release = int(prev.get("release") or 1) if prev else 0
if changed:
    release = release + 1 if prev.get("updatedDate") == latest_xtype_date else 1
    label = f"v{latest_xtype_date.replace('-', '.')}" + (f".{release}" if release > 1 else "")
    for info in changed:
        info["version"] = label + ("-beta" if info["version"].endswith("-beta") else "")
        info["updatedDate"] = latest_xtype_date
    release_version = label
else:
    release_version = prev.get("version") or f"v{latest_xtype_date.replace('-', '.')}"

manifest = {
    "version": release_version,
    "release": max(release, 1),
    "updatedDate": latest_xtype_date,
    "crosspointVersion": cp_version,
    "commit": commit,
    "builtAt": datetime.now().astimezone().isoformat(timespec="seconds"),
    "devices": {
        "x3": {
            "name": "Xteink X3",
            "chip": "ESP32-C3",
            "flashSize": "16MB",
            "version": x3_files["xtype"]["version"],
            "updatedDate": x3_files["xtype"]["updatedDate"],
            "crosspointVersion": x3_files["crosspoint"]["version"],
            "crosspointUpdatedDate": x3_files["crosspoint"]["updatedDate"],
            "files": x3_files,
        },
        "x4": {
            "name": "Xteink X4 v1 (USB-C)",
            "chip": "ESP32-C3",
            "flashSize": "16MB",
            "version": x4_files["xtype"]["version"],
            "updatedDate": x4_files["xtype"]["updatedDate"],
            "crosspointVersion": x4_files["crosspoint"]["version"],
            "crosspointUpdatedDate": x4_files["crosspoint"]["updatedDate"],
            "files": x4_files,
        },
        "x4c": {
            "name": 'Xteink X4 v2 ("Classic")',
            "chip": "ESP32-S3",
            "flashSize": "16MB",
            "beta": True,
            "version": x4c_files["xtype"]["version"],
            "updatedDate": x4c_files["xtype"]["updatedDate"],
            "crosspointVersion": x4c_files["crosspoint"]["version"],
            "crosspointUpdatedDate": x4c_files["crosspoint"]["updatedDate"],
            "files": x4c_files,
        },
        "x4pro": {
            "name": "Xteink X4 Pro",
            "chip": "ESP32-S3",
            "flashSize": "16MB",
            "version": x4pro_files["xtype"]["version"],
            "updatedDate": x4pro_files["xtype"]["updatedDate"],
            "crosspointVersion": x4pro_files["crosspoint"]["version"],
            "crosspointUpdatedDate": x4pro_files["crosspoint"]["updatedDate"],
            "files": x4pro_files,
        },
    },
    "betas": beta_manifest_entries,
}

with open(manifest_path, "w") as f:
    json.dump(manifest, f, indent=2)
    f.write("\n")

print(f"Built {manifest_path} ({manifest['version']}, commit {commit})")
PYEOF
