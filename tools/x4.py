#!/usr/bin/env python3
"""Talk to XType's USB serial console (see src/Console.h).

  tools/x4.py log [seconds]            print serial output
  tools/x4.py cmd "xt info" [seconds]  send one command and print the reply
  tools/x4.py screen out.png           save what the device has drawn as a PNG
  tools/x4.py config [path]            send the Google client id/secret from a
                                       config.json (default sdcard/XType/config.json)
  tools/x4.py run STEP...              several steps over one connection; a step is
                                       "wait <seconds>", "screen <file.png>" or a console line

Run with the project's Python: .tools/venv/bin/python tools/x4.py ...
"""
import base64
import glob
import json
import sys
import time
from pathlib import Path

import serial

ROOT = Path(__file__).resolve().parent.parent


def open_port():
    ports = sorted(glob.glob("/dev/cu.usbmodem*"))
    if not ports:
        sys.exit("No /dev/cu.usbmodem* port: is the X4 plugged in and awake?")
    s = serial.Serial()
    s.port = ports[0]
    s.baudrate = 115200
    s.timeout = 0.2
    # macOS raises DTR and RTS when the port opens. Keep both raised: the chip's
    # USB bridge resets it on the "DTR low, RTS high" combination, which is what
    # lowering them one after the other passes through.
    s.dtr = True
    s.rts = True
    s.open()
    return s


def read_for(s, seconds, until=None):
    end = time.time() + seconds
    buf = b""
    while time.time() < end:
        buf += s.read(4096)
        if until and until in buf:
            break
    return buf


def take_screen(s, out):
    from PIL import Image

    s.reset_input_buffer()
    s.write(b"xt screen\n")
    raw = read_for(s, 30, until=b"\nEND").decode(errors="replace")
    if "SCREEN " not in raw or "\nEND" not in raw:
        sys.exit("No screen dump received:\n" + raw[-400:])
    body = raw[raw.index("SCREEN "):raw.index("\nEND")].splitlines()
    w, h, orientation = (int(v) for v in body[0].split()[1:4])
    data = base64.b64decode("".join(line.strip() for line in body[1:]))
    if len(data) != w * h // 8:
        sys.exit(f"Screen dump is {len(data)} bytes, expected {w * h // 8}")
    panel = Image.frombytes("1", (w, h), data)  # bit 1 = white, MSB first: PIL's convention too
    # Undo the canvas rotation so the image reads the way the user holds the device.
    rotate = {0: Image.Transpose.ROTATE_270, 1: None, 2: Image.Transpose.ROTATE_90, 3: Image.Transpose.ROTATE_180}[orientation]
    img = panel.transpose(rotate) if rotate else panel
    img.convert("L").save(out)
    print(f"[saved {out}: {img.size[0]}x{img.size[1]}, orientation {orientation}]")


def cmd_run(args):
    """One connection, several steps: 'wait 3', 'screen x.png', or any console line."""
    with open_port() as s:
        for step in args:
            if step.startswith("wait "):
                out = read_for(s, float(step[5:]))
            elif step.startswith("screen "):
                take_screen(s, step[7:])
                continue
            else:
                s.write(step.encode() + b"\n")
                out = read_for(s, 1.0)
            text = out.decode(errors="replace").strip()
            print(f"> {step}" + (("\n" + text) if text else ""))


def cmd_log(args):
    seconds = float(args[0]) if args else 10
    with open_port() as s:
        sys.stdout.write(read_for(s, seconds).decode(errors="replace"))


def cmd_cmd(args):
    seconds = float(args[1]) if len(args) > 1 else 2
    with open_port() as s:
        s.reset_input_buffer()
        s.write(args[0].encode() + b"\n")
        sys.stdout.write(read_for(s, seconds).decode(errors="replace"))


def cmd_screen(args):
    with open_port() as s:
        take_screen(s, args[0] if args else "screen.png")


def cmd_config(args):
    path = Path(args[0]) if args else ROOT / "sdcard" / "XType" / "config.json"
    cfg = json.loads(path.read_text())
    line = f"xt config {cfg['google_client_id']} {cfg['google_client_secret']}\n"
    with open_port() as s:
        s.reset_input_buffer()
        s.write(line.encode())
        print(read_for(s, 3).decode(errors="replace").strip())


def main():
    commands = {"log": cmd_log, "cmd": cmd_cmd, "screen": cmd_screen, "config": cmd_config, "run": cmd_run}
    if len(sys.argv) < 2 or sys.argv[1] not in commands:
        sys.exit(__doc__)
    commands[sys.argv[1]](sys.argv[2:])


if __name__ == "__main__":
    main()
