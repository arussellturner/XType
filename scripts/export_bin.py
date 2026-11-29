"""Copy the built app image to dist/XType.bin (the file Launcher installs)."""
import shutil
from pathlib import Path

Import("env")  # noqa: F821  (provided by PlatformIO/SCons)

APP_SLOT_BYTES = 0x640000  # Launcher-X4 ota_0


def _export(source, target, env):
    src = Path(env.subst("$BUILD_DIR")) / "firmware.bin"
    out_dir = Path(env.subst("$PROJECT_DIR")) / "dist"
    out_dir.mkdir(exist_ok=True)
    pioenv = env.get("PIOENV", "x4")
    name = f"XType-{pioenv}.bin" if pioenv != "x4" else "XType.bin"
    dst = out_dir / name
    size = src.stat().st_size
    if size > APP_SLOT_BYTES:
        print(f"[export_bin] ERROR: {size} bytes exceeds Launcher's app slot ({APP_SLOT_BYTES})")
        env.Exit(1)
    data = src.read_bytes()
    if data[:1] != b"\xE9":
        print("[export_bin] ERROR: firmware.bin does not start with the ESP image magic 0xE9")
        env.Exit(1)
    # Launcher decides between "plain app" and "full flash image" by looking for
    # a partition-table magic at file offset 0x8000. A plain app image that
    # happened to carry those bytes there would be installed wrongly.
    if data[0x8000:0x8003] == b"\xAA\x50\x01":
        print("[export_bin] ERROR: bytes at 0x8000 look like a partition table; Launcher would misread this image")
        env.Exit(1)
    shutil.copyfile(src, dst)
    print(f"[export_bin] {dst} ({size} bytes, {100.0 * size / APP_SLOT_BYTES:.1f}% of app slot)")


env.AddPostAction("$BUILD_DIR/firmware.bin", _export)  # noqa: F821
