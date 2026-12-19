#!/usr/bin/env python3
"""Turns the keyboard layouts in tools/keyboards/ into tables for XType.

Usage: .tools/venv/bin/python tools/layoutgen.py [--report]

The layouts are the ones Windows ships, as recorded by the Unicode CLDR
project (release 43, keyboards/windows): what each key types on its own, with
Shift, with Caps Lock, and with AltGr, and which keys are "dead keys" that put
an accent on the next letter. They are what is printed on PC keyboards sold in
each country. Output: lib/xcore/src/KeyLayoutData.cpp.

A key may only type a character that every typeface has (tools/charset.py);
anything else is left out and listed by --report.
"""
import argparse
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import charset  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "tools" / "keyboards"
OUT = ROOT / "lib" / "xcore" / "src" / "KeyLayoutData.cpp"

# (id kept in the settings file, CLDR file, name in the menu). US English first:
# it is the default. The rest in the order of the menu.
LAYOUTS = [
    ("us", "en-t-k0-windows", "US English"),
    ("be", "fr-BE-t-k0-windows-var", "Belgian"),
    ("ca-fr", "fr-CA-t-k0-windows-var", "Canadian French"),
    ("hr", "sl-t-k0-windows", "Croatian, Slovenian"),
    ("cz", "cs-t-k0-windows", "Czech"),
    ("cz-qwerty", "cs-t-k0-windows-qwerty", "Czech (QWERTY)"),
    ("dk", "da-t-k0-windows", "Danish"),
    ("nl", "nl-t-k0-windows", "Dutch"),
    ("fi", "fi-t-k0-windows", "Finnish"),
    ("fr", "fr-t-k0-windows", "French"),
    ("de", "de-t-k0-windows", "German"),
    ("hu", "hu-t-k0-windows", "Hungarian"),
    ("is", "is-t-k0-windows", "Icelandic"),
    ("it", "it-t-k0-windows", "Italian"),
    ("no", "nb-t-k0-windows", "Norwegian"),
    ("pl", "pl-t-k0-windows-extended", "Polish"),
    ("pt", "pt-PT-t-k0-windows", "Portuguese"),
    ("br", "pt-t-k0-windows-var", "Portuguese (Brazil)"),
    ("ro", "ro-t-k0-windows", "Romanian"),
    ("ro-prog", "ro-t-k0-windows-extended", "Romanian (Programmers)"),
    ("sk", "sk-t-k0-windows", "Slovak"),
    ("es", "es-t-k0-windows", "Spanish"),
    ("latam", "es-419-t-k0-windows", "Spanish (Latin America)"),
    ("se", "sv-t-k0-windows", "Swedish"),
    ("ch-fr", "fr-CH-t-k0-windows", "Swiss French"),
    ("ch-de", "de-CH-t-k0-windows", "Swiss German"),
    ("tr", "tr-t-k0-windows", "Turkish"),
    ("uk", "en-GB-t-k0-windows", "UK English"),
    ("us-dvorak", "en-t-k0-windows-dvorak", "US Dvorak"),
    ("us-intl", "en-t-k0-windows-extended", "US International"),
]

# Extra AltGr characters (from XKB / Linux) for layouts where Windows leaves
# those AltGr slots empty, so writers can type guillemets and em-dashes without
# a numpad or Compose key. Only applied when the CLDR table has 0 at that slot.
ALTGR_EXTRAS = {
    "es": {"B01": "\u00AB", "B02": "\u00BB", "B08": "\u2014"},     # Z: «, X: », ,: —
    "latam": {"B01": "\u00AB", "B02": "\u00BB", "B08": "\u2014"},  # Z: «, X: », ,: —
}

# Where each key is (ISO 9995 position, as CLDR names it) -> the HID usage a
# keyboard reports for it.
_ROW_D = [0x14, 0x1A, 0x08, 0x15, 0x17, 0x1C, 0x18, 0x0C, 0x12, 0x13]  # Q W E R T Y U I O P
_ROW_C = [0x04, 0x16, 0x07, 0x09, 0x0A, 0x0B, 0x0D, 0x0E, 0x0F]        # A S D F G H J K L
_ROW_B = [0x1D, 0x1B, 0x06, 0x19, 0x05, 0x11, 0x10]                    # Z X C V B N M
ISO_TO_USAGE = {"E00": 0x35, "E11": 0x2D, "E12": 0x2E, "D11": 0x2F, "D12": 0x30, "C10": 0x33, "C11": 0x34,
                "C12": 0x31, "B00": 0x64, "B08": 0x36, "B09": 0x37, "B10": 0x38, "B11": 0x87, "A03": 0x2C}
for _i in range(10):
    ISO_TO_USAGE[f"E{_i + 1:02d}"] = 0x1E + _i
    ISO_TO_USAGE[f"D{_i + 1:02d}"] = _ROW_D[_i]
for _i in range(9):
    ISO_TO_USAGE[f"C{_i + 1:02d}"] = _ROW_C[_i]
for _i in range(7):
    ISO_TO_USAGE[f"B{_i + 1:02d}"] = _ROW_B[_i]

# Rows of the tables: HID usages 0x04..0x38, then the two keys only some
# keyboards have. Must match layoutKeyIndex() in KeyLayout.cpp.
USAGE_EXTRA = [0x64, 0x87]  # the ISO key beside left Shift; the extra key of Brazilian keyboards
KEY_COUNT = (0x38 - 0x04 + 1) + len(USAGE_EXTRA)


def key_index(usage):
    if 0x04 <= usage <= 0x38:
        return usage - 0x04
    return (0x38 - 0x04 + 1) + USAGE_EXTRA.index(usage)


# Columns of the tables. Must match KeyLevel in KeyLayout.h.
LEVELS = [frozenset(), frozenset({"shift"}), frozenset({"caps"}), frozenset({"caps", "shift"}),
          frozenset({"altR"}), frozenset({"altR", "shift"})]
LEVEL_NAMES = ["base", "shift", "caps", "caps+shift", "altgr", "altgr+shift"]

DEAD_BASE = 0xE000  # a dead key is written in the tables as this plus its number


def unescape(s):
    return re.sub(r"\\u\{([0-9A-Fa-f]+)\}", lambda m: chr(int(m.group(1), 16)), s)


def matches(modifiers, state):
    """Whether a keyMap's modifiers="..." covers the keys held in `state`."""
    if not modifiers:
        return not state
    for alt in modifiers.split():
        need, may = set(), set()
        for tok in alt.split("+"):
            (may if tok.endswith("?") else need).add(tok.rstrip("?"))
        if need <= state and state <= (need | may):
            return True
    return False


def load(file_id):
    root = ET.parse(SRC / f"{file_id}.xml").getroot()
    maps = []
    for km in root.findall("keyMap"):
        cells = {}
        for m in km.findall("map"):
            cells[m.get("iso")] = (unescape(m.get("to")), m.get("transform") == "no")
        maps.append((km.get("modifiers") or "", cells))
    transforms = {}
    for t in root.findall("transforms/transform"):
        transforms[unescape(t.get("from"))] = unescape(t.get("to"))
    return maps, transforms


def build(report=False):
    ok = charset.typeable()
    deads = {}       # (dead char, its combinations) -> number
    dead_list = []   # number -> (spacing char, {base: result})
    layouts = []
    notes = []
    for lid, file_id, name in LAYOUTS:
        maps, transforms = load(file_id)
        starts = {f[0] for f in transforms if len(f) == 2}
        for f in transforms:
            if len(f) != 2:
                notes.append(f"{lid}: combination {f!r} of {len(f)} keys left out")
        table = [[0] * len(LEVELS) for _ in range(KEY_COUNT)]
        dropped = set()
        has_altgr = False
        for li, state in enumerate(LEVELS):
            cells = next((c for mods, c in maps if matches(mods, state)), None)
            if cells is None:
                continue
            for iso, (to, plain) in cells.items():
                if iso not in ISO_TO_USAGE:
                    notes.append(f"{lid}: key at {iso} is not on a keyboard XType reads")
                    continue
                if len(to) != 1 or ord(to) < 0x20:
                    if len(to) != 1:
                        notes.append(f"{lid}: {iso} {LEVEL_NAMES[li]} types {to!r} ({len(to)} characters), left out")
                    continue
                value = 0
                if to in starts and not plain:
                    combos = {f[1]: t for f, t in transforms.items()
                              if len(f) == 2 and f[0] == to and f[1] != " " and len(t) == 1 and ord(t) in ok}
                    for f, t in transforms.items():
                        if len(f) == 2 and f[0] == to and f[1] != " " and (len(t) != 1 or ord(t) not in ok):
                            dropped.add(t)
                    spacing = transforms.get(to + " ", to)
                    if len(spacing) != 1 or ord(spacing) not in ok:
                        dropped.add(spacing)
                        spacing = "\0"
                    key = (to, spacing, tuple(sorted(combos.items())))
                    if not combos:
                        # An accent that goes on no letter XType has: the key types it outright.
                        value = ord(spacing) if spacing != "\0" else 0
                    else:
                        if key not in deads:
                            if len(dead_list) >= 0x100:
                                raise SystemExit("too many dead keys")
                            deads[key] = len(dead_list)
                            dead_list.append((spacing, combos))
                        value = DEAD_BASE + deads[key]
                elif ord(to) in ok:
                    value = ord(to)
                else:
                    dropped.add(to)
                if value:
                    table[key_index(ISO_TO_USAGE[iso])][li] = value
                    if li >= 4:
                        has_altgr = True
        # Fill in documented AltGr extras where the Windows CLDR table has none.
        for iso, ch in ALTGR_EXTRAS.get(lid, {}).items():
            idx = key_index(ISO_TO_USAGE[iso])
            if table[idx][4] == 0 and ord(ch) in ok:
                table[idx][4] = ord(ch)
                has_altgr = True
        # The key some keyboards report as "non-US #" (0x32) is the key at C12.
        table[key_index(0x32)] = list(table[key_index(0x31)])
        layouts.append({"id": lid, "name": name, "table": table, "altgr": has_altgr})
        if dropped:
            notes.append(f"{lid}: not in every typeface, left out: "
                         + " ".join(f"{c} U+{ord(c):04X}" for c in sorted(dropped) if c != "\0"))
    if report:
        for n in notes:
            print(n)
        used = set()
        for lay in layouts:
            for row in lay["table"]:
                used.update(v for v in row if v and v < DEAD_BASE)
        for spacing, combos in dead_list:
            used.add(ord(spacing))
            used.update(ord(t) for t in combos.values())
        used.discard(0)
        extra = sorted(c for c in used if c > 0xFF)
        print(f"{len(layouts)} layouts, {len(dead_list)} dead keys, "
              f"{sum(len(c) for _, c in dead_list)} combinations, {len(used)} characters typed")
        print("beyond Latin-1:", " ".join(f"{chr(c)}" for c in extra))
        unused = sorted(set(charset.CODEPOINTS) - used)
        print(f"{len([c for c in unused if c > 0xFF])} characters beyond Latin-1 in the fonts that no layout types")
    return layouts, dead_list


def emit(layouts, dead_list):
    def cell(v):
        return f"0x{v:04X}" if v else "0"

    out = [
        "// Generated by tools/layoutgen.py from tools/keyboards/ (Unicode CLDR 43, the",
        "// layouts Windows ships). Do not edit.",
        '#include "xcore/KeyLayout.h"',
        "",
        "namespace xcore {",
        "namespace {",
        "",
    ]
    for lay in layouts:
        out.append(f"const uint16_t kKeys_{lay['id'].replace('-', '_')}[kLayoutKeyCount][kKeyLevels] = {{")
        for row in lay["table"]:
            out.append("    {" + ", ".join(cell(v) for v in row) + "},")
        out.append("};")
    out.append("")
    out.append("}  // namespace")
    out.append("")
    out.append("extern const KeyLayout kKeyLayouts[] = {")
    for lay in layouts:
        out.append(f'    {{"{lay["id"]}", "{lay["name"]}", kKeys_{lay["id"].replace("-", "_")}, '
                   f'{"true" if lay["altgr"] else "false"}}},')
    out.append("};")
    out.append(f"extern const int kKeyLayoutCount = {len(layouts)};")
    out.append("")
    out.append("// What each dead key types when no letter takes its accent (0: nothing).")
    out.append("extern const uint16_t kDeadSpacing[] = {")
    out.append("    " + ", ".join(cell(ord(s)) for s, _ in dead_list) + ",")
    out.append("};")
    out.append(f"extern const int kDeadKeyCount = {len(dead_list)};")
    out.append("")
    out.append("// {dead key, the letter typed after it, what the two make}; sorted.")
    out.append("extern const DeadCombo kDeadCombos[] = {")
    count = 0
    for n, (_, combos) in enumerate(dead_list):
        row = []
        for base, result in sorted(combos.items()):
            row.append(f"{{0x{DEAD_BASE + n:04X}, 0x{ord(base):04X}, 0x{ord(result):04X}}}")
            count += 1
        for i in range(0, len(row), 4):
            out.append("    " + ", ".join(row[i:i + 4]) + ",")
    out.append("};")
    out.append(f"extern const int kDeadComboCount = {count};")
    out.append("")
    out.append("}  // namespace xcore")
    OUT.write_text("\n".join(out) + "\n")
    print(f"{OUT.relative_to(ROOT)}: {len(layouts)} layouts, {len(dead_list)} dead keys, {count} combinations")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--report", action="store_true", help="list what was left out, and write nothing")
    args = ap.parse_args()
    layouts, dead_list = build(report=args.report)
    if not args.report:
        emit(layouts, dead_list)


if __name__ == "__main__":
    main()
