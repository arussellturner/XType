"""Generate build/generated/OAuthDefaults.h with masked default Google OAuth credentials.

The credentials come from config.json in the project directory (never committed).
A linked git worktree has no such file of its own, so the main checkout's is used
there: without that, a build from a worktree comes out with no credentials, and
the firmware it makes cannot sign in to Google Drive.
"""
import json
import os
import subprocess
from pathlib import Path
from typing import Optional

Import("env")  # noqa: F821  (provided by PlatformIO/SCons)

MASK_BASE = 0x5A
MASK_STEP = 0x1F


def _mask_bytes(value: str) -> list[int]:
    raw = value.encode("utf-8")
    return [b ^ ((MASK_BASE + i * MASK_STEP) & 0xFF) for i, b in enumerate(raw)]


def _format_array(values: list[int]) -> str:
    if not values:
        return "0"
    return ", ".join(f"0x{v:02x}" for v in values)


def _main_checkout(project_dir: Path) -> Optional[Path]:
    """The main working tree, if project_dir is a linked git worktree of it."""
    try:
        out = subprocess.run(
            ["git", "-C", str(project_dir), "rev-parse", "--path-format=absolute", "--git-common-dir"],
            capture_output=True,
            text=True,
            timeout=10,
        )
    except (OSError, subprocess.SubprocessError):
        return None
    if out.returncode != 0:
        return None
    common = Path(out.stdout.strip())
    if common.name != ".git":
        return None
    main = common.parent
    return None if main.resolve() == project_dir.resolve() else main


def _load_defaults(project_dir: Path) -> tuple[str, str, str]:
    client_id = ""
    client_secret = ""
    source = ""
    candidates = [project_dir / "config.json"]
    main = _main_checkout(project_dir)
    if main is not None:
        candidates.append(main / "config.json")
    for cfg_path in candidates:
        if not cfg_path.is_file():
            continue
        data = json.loads(cfg_path.read_text(encoding="utf-8"))
        client_id = str(data.get("google_client_id") or "")
        client_secret = str(data.get("google_client_secret") or "")
        source = str(cfg_path)
        break

    env_id = os.environ.get("XTYPE_GOOGLE_CLIENT_ID")
    env_secret = os.environ.get("XTYPE_GOOGLE_CLIENT_SECRET")
    if env_id is not None:
        client_id = env_id
        source = "the environment"
    if env_secret is not None:
        client_secret = env_secret
        source = "the environment"

    return client_id.strip(), client_secret.strip(), source


def _main() -> None:
    project_dir = Path(env.subst("$PROJECT_DIR"))
    build_dir = Path(env.subst("$BUILD_DIR"))
    gen_dir = build_dir / "generated"
    gen_dir.mkdir(parents=True, exist_ok=True)
    header_path = gen_dir / "OAuthDefaults.h"

    client_id, client_secret, source = _load_defaults(project_dir)
    configured = bool(client_id and client_secret)
    id_enc = _mask_bytes(client_id) if configured else []
    secret_enc = _mask_bytes(client_secret) if configured else []

    content = f"""#pragma once
#include <cstddef>
#include <cstdint>

namespace drive_defaults {{
inline constexpr uint8_t kMaskBase = 0x{MASK_BASE:02x};
inline constexpr uint8_t kMaskStep = 0x{MASK_STEP:02x};
inline constexpr size_t kClientIdLen = {len(id_enc)};
inline constexpr uint8_t kClientIdEnc[] = {{ {_format_array(id_enc)} }};
inline constexpr size_t kClientSecretLen = {len(secret_enc)};
inline constexpr uint8_t kClientSecretEnc[] = {{ {_format_array(secret_enc)} }};
}}  // namespace drive_defaults
"""

    if not header_path.is_file() or header_path.read_text(encoding="utf-8") != content:
        header_path.write_text(content, encoding="utf-8")

    env.Append(CPPPATH=[str(gen_dir)])
    if configured:
        print(f"[gen_oauth_defaults] Built-in Google OAuth defaults: configured (from {source})")
    else:
        print("[gen_oauth_defaults] Built-in Google OAuth defaults: not configured")
        print("[gen_oauth_defaults] WARNING: this firmware will have no Google sign-in of its own: sync works")
        print("[gen_oauth_defaults] WARNING: only if /XType/config.json on the SD card supplies a client id and")
        print("[gen_oauth_defaults] WARNING: secret. Put config.json in the project directory (or set")
        print("[gen_oauth_defaults] WARNING: XTYPE_GOOGLE_CLIENT_ID and XTYPE_GOOGLE_CLIENT_SECRET) and rebuild")
        print("[gen_oauth_defaults] WARNING: before flashing a device that syncs, or publishing.")


_main()
