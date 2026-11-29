# XType

A bare-bones, distraction-free writing app for the original Xteink X4
(ESP32-C3, USB-C), installed and started through
[Launcher-X4](https://github.com/juicecultus/Launcher-X4) alongside CrossPoint.

Pair a Bluetooth LE keyboard, write Markdown, and back the notes up to Google
Drive over your phone's hotspot.

## Status

Running on an X4 under Launcher-X4 (`dist/XType.bin`, about 2.7 MB of
Launcher's 6.4 MB app slot). Checked on the device over its USB console, by
reading back what the firmware drew: boot through Launcher, new note, typing,
word wrap, the rendered view, the menus, font and orientation settings,
renaming a note, autosave and reopening after a reset, **Exit to Launcher**,
and an SD-card write/verify self-test. A Bluetooth keyboard has been paired and
typed on, Wi-Fi joined, and the Google sign-in completed.

Not yet seen working: an upload to Drive, and with it the clock and the
"saved" and "synced" times. See [Not yet verified](#not-yet-verified).

## Install

1. Build `dist/XType.bin` (see [Building](#building); the file is not kept in
   the repository) and copy it to the X4's SD card (any folder).
2. Wake the X4 and press **OK** on Launcher's start screen.
3. In Launcher: **SD**, select `XType.bin`, **Install**. Launcher writes it to
   its app slot and starts it.

Launcher-X4 has a single app slot, so XType and CrossPoint take turns in it:
keep both `.bin` files on the card, and install whichever you want to use from
Launcher's SD menu. Notes, settings and the keyboard pairing survive the swap
(notes and settings are on the SD card under `/XType`; pairing, Wi-Fi passwords
and the Google sign-in are in the chip's settings storage, which Launcher's
installer does not touch: it writes only the app slot).

To get back to Launcher from XType: menu > **Exit to Launcher**, then press
**OK** when Launcher's start screen appears. If you press nothing, Launcher
starts XType again after about five seconds.

## Using it

On first start the menu opens. Pair a keyboard first (**Keyboard >
Pair a new keyboard**, with the keyboard in pairing mode); after that it
reconnects by itself. The device buttons work in every menu, so no keyboard is
needed to get that far.

In portrait, each menu labels the four front buttons along the bottom of the
screen, directly above them: Back, the OK action, Up and Down. The two side
buttons also move up and down. In the other orientations the same information
is a line of text.

| Menu item | What it does |
| --- | --- |
| New note | Asks for a name (leave it empty for "Untitled N"), then opens the note |
| *(three notes, with a note icon)* | The most recently opened notes. Under each name: its word count, when it was last saved, and when it was last synced (or "not synced") |
| All notes | Lists every note in `/XType/notes`, with the same details |
| Font settings > | Font (Serif or Sans), Font size (XS to XL), Orientation, Screen updates (see [Screen speed](#screen-speed)), and **Markdown**: two pages listing the Markdown symbols and how to switch views |
| Keyboard | Bluetooth status, pair a new keyboard, forget a paired one |
| Wi-Fi | Pick a network and type its password; remembered for syncing |
| Sync / Save | Uploads new and changed notes to Google Drive ([setup](docs/google-drive-setup.md)) |
| Exit to Launcher | Saves and returns to Launcher |

The fonts are Literata (serif) and Atkinson Hyperlegible (sans). Orientation
cycles portrait, landscape and their flipped versions.

### Power button

- **Quick press**, on any screen: redraws the screen with a clean-up refresh,
  clearing ghosting.
- **Hold** (about 0.7 s): saves and goes to sleep. Press it again to wake.

### In a note

| Key | Action |
| --- | --- |
| Esc, or the Back button | Menu |
| Ctrl+P, or the OK button | Toggle between Markdown source and the rendered view |
| Ctrl+I, or hold the OK button | Note settings: rename the note; its word count, last save and last sync |
| Ctrl+S | Save now (saving is otherwise automatic) |
| Ctrl+= / Ctrl+- | Larger / smaller text |
| Ctrl+L | Redraw the screen cleanly (clears ghosting) |
| Arrows, Home, End, Page Up/Down | Move |
| Ctrl+Left/Right, Ctrl+Backspace | Move / delete by word (Alt works too) |
| Ctrl+Home / Ctrl+End | Start / end of the note |
| Side and Left/Right buttons | Page up / down |

The Command key on Mac-style keyboards works as Ctrl. Held keys repeat.

In the rendered view: Space, Enter, arrows or the page buttons turn pages; any
other key returns to the source at the place you left it. Rendered: headings,
**bold**, *italic*, `code`, ~~strikethrough~~, links, bullet / numbered / task
lists, block quotes, rules and fenced code. Tables and images are shown as
their source text.

### Note settings and times

Hold OK (about 0.7 s) or press Ctrl+I in a note. **Rename** changes the note's
name on the card; if the note has been uploaded, the next sync renames the file
on Drive instead of uploading a second copy. **Last synced** shows the date and
time of the last upload and how many words the note had then.

The X4 has no battery-backed clock. XType sets its clock from the network at
each sync and carries it across sleep and restarts with the chip's low-power
timer, which is not precise: expect it to drift, probably by minutes a day
(not measured). If the clock has never been set, or
power was lost since, times show as "Time not known" until the next sync and
the note lists leave them out. Times are in UTC unless a time zone is set: add
`"timezone": "PST8PDT,M3.2.0,M11.1.0"` (a POSIX TZ string) to
`/XType/config.json`, or send `xt tz <string>` over USB.

### Screen speed

The X4's panel sits behind a controller chip, and every change to the screen is
one update that has to finish before the next can start. **Screen updates**,
under Font settings, chooses how each one is done:

| Setting | Time per keystroke (measured) | How |
| --- | --- | --- |
| Crisp | about 520 ms | The panel's built-in partial waveform |
| Fast (default) | about 130 ms | XType's own waveform, 6 frames |
| Fastest | about 70 ms | XType's own waveform, 3 frames |

Moving through a menu costs the same as a keystroke; a whole-screen change in
Fast takes about 250 ms. Button presses made while the screen is updating are
queued, so you can press ahead of the display.

In Fast and Fastest only the pixels that changed are driven, and only the
changed region is sent to the panel. New text appears lighter than in Crisp;
when you pause, a short settle pass darkens it. Ghosting builds up faster than
in Crisp: a quick press of the power button (or Ctrl+L in a note) clears it. The first keystroke after
a pause of more than about 8 seconds takes about 90 ms longer while the panel powers up.

### Saving

A note is written to the SD card 2.5 seconds after you stop typing, at least
every 20 seconds while you keep typing, and whenever you leave the note, sleep,
sync or exit. Each save writes a temporary file and then swaps it in, so a
power cut leaves either the previous version or the new one. If a save fails,
a message says so, the status bar shows **NOT SAVED**, XType keeps retrying,
and it will not sleep, switch notes or exit over the unsaved text without
telling you.

The device sleeps after 10 minutes without input. On waking, Launcher's start
screen shows for a few seconds and then XType reopens the note at the cursor.

## Limits

- **Keyboards**: Bluetooth LE only (the ESP32-C3 has no Bluetooth Classic
  radio), US QWERTY layout, standard 6-key reports.
- **Note size**: a note is held in memory while open, up to 48 KB (roughly
  8,000 words). That is what still fits once Wi-Fi has been used, which keeps
  about 22 KB of memory for good.
- **Characters**: typing produces ASCII. Notes that already contain accented
  Latin letters or typographic punctuation display correctly; other scripts
  show as boxes (and are preserved in the file).
- **Sync** is one-way, device to Drive.
- **Clock**: set only by a sync, approximate between syncs (see
  [Note settings and times](#note-settings-and-times)).

## Not yet verified

- Keyboards that ask for a passkey when pairing (one keyboard has been paired,
  used for typing, and reconnected by itself after restarts).
- Uploading to Drive. Sign-in has been completed from the device; the first
  upload attempt was turned away by Google because the Drive API was not yet
  enabled for the project. Creating the folder, uploading, renaming a file on
  Drive and recording sync times have therefore not run against Drive.
- The clock and every time shown, which depend on a completed sync.
- Holding the physical power button to sleep, and holding the physical OK
  button for note settings (both were triggered over the USB console only).
- Installing through Launcher's SD menu (development used USB; the result is the
  same image in the same slot).
- How the Fast and Fastest screen settings look on the panel (contrast,
  ghosting), and how often they need a clean-up refresh. Their waveform was
  written from the controller's documentation and timed on the device, but not
  judged by eye by the author.

On its first ever start on the test device, creating the `/XType` folder failed
partway and left an empty file of that name. The cause was not found: it has
not recurred, and a 25-round write/verify self-test passes. XType now removes
such a leftover and retries, verifies every save by reading it back before the
previous version is replaced, and builds SdFat with CrossPoint's fixes for the
X4's shared display/SD bus.

## Building

```sh
.tools/venv/bin/pio run            # builds dist/XType.bin
tests/host/run.sh                  # host tests (AddressSanitizer + UBSan)
tests/host/render.sh out/          # renders sample screens to PNG
.tools/venv/bin/python tools/fontgen.py   # regenerates the bitmap fonts
scripts/flash_app.sh               # optional: write the app slot over USB
.tools/venv/bin/python tools/x4.py # USB console: logs, screen dumps, test keys
```

The USB console (`src/Console.h`) accepts `xt` commands for provisioning and
testing: `xt config <id> <secret>` writes `/XType/config.json`, `xt type` and
`xt key` inject input, `xt screen` dumps the display contents, `xt sdtest N`
runs the card self-test, `xt info` reports memory and Bluetooth state, `xt tz`
sets the time zone, `xt time` shows the clock, and `xt lut N` tries a frame
count for the quick screen updates.

`scripts/flash_app.sh` reads the device's partition table first and refuses to
write unless it finds Launcher-X4's layout; it only writes the app slot.

The toolchain lives in `.tools/` (a standalone Python with PlatformIO) and
PlatformIO's packages in `~/.platformio`.

## Layout

| Path | Contents |
| --- | --- |
| `lib/xcore` | Portable core, no Arduino dependencies, host-tested |
| `src` | Device code: hardware, keyboard, storage, Wi-Fi, Drive, screens |
| `lib/BleKeyboardHost` | FreeInk's BLE HID host with one addition (see its README) |
| `freeink-sdk` | FreeInk SDK (submodule): display, buttons, SD card, power |
| `tools`, `tests`, `scripts`, `docs` | Font generator, tests, build helpers, guides |

## Credits and licences

- [FreeInk SDK](https://github.com/Free-Ink/freeink-sdk) (MIT) for the X4
  display, input, storage and Bluetooth host drivers, and
  [CrossPoint Reader](https://github.com/crosspoint-reader/crosspoint-reader)
  (MIT) as the reference for bringing the board up.
- Fonts: [Literata](https://github.com/googlefonts/literata),
  [Atkinson Hyperlegible](https://www.brailleinstitute.org/freefont/) and
  [JetBrains Mono](https://github.com/JetBrains/JetBrainsMono), all under the
  SIL Open Font License 1.1 (texts in `tools/fonts/`).
- NimBLE-Arduino, SdFat, ArduinoJson and QRCode under their own licences.
