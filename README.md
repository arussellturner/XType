# XType

A bare-bones, distraction-free Markdown writing firmware for the **Xteink X4**
(ESP32-C3) and **Xteink X4 Pro** (ESP32-S3), both verified on physical
hardware. Install it in your browser over USB as the sole firmware or side by side
with
[CrossPoint Reader](https://github.com/crosspoint-reader/crosspoint-reader), or
launch it through
[Launcher-X4](https://github.com/juicecultus/Launcher-X4).

- **[Web Flasher (USB in Chrome / Edge / Brave / Opera)](https://xtype.aboutrussell.com/)** — flash **XType Only** or **Dual Boot (XType + CrossPoint)** with SHA-256 & MD5 verification
- **[Architecture, User Guide & CrossPoint Dual-Boot Manual (PDF)](docs/XType-Guide.pdf)** — how it was built, keyboard & button controls, and switching between XType and CrossPoint
- **[Privacy Policy](https://xtype.aboutrussell.com/privacy.html)** · **[Terms of Service](https://xtype.aboutrussell.com/terms.html)** · **[App Branding Logo (512×512 PNG)](docs/xtype-logo.png)**

Pair a Bluetooth LE keyboard, write plain or live-rendered Markdown, scroll in
half-pages, and back notes up to Google Drive over your phone's hotspot.

## Status

Running on an Xteink X4 side by side with patched CrossPoint Reader
(`dist/XType.bin`, about 2.7 MB in `ota_0`; `dist/CrossPoint-XType.bin`, about
5.7 MB in `ota_1`); before that it ran standalone and under Launcher-X4. Checked
on the device over its USB console, by reading back what the firmware drew and
serial logs, and confirmed on hardware by the owner: starting at power-on and
after sleep, new note, typing, word wrap, plain and rendered editing, the
menus, font and orientation settings, renaming a note, autosave and reopening
after a reset, an SD-card write/verify self-test, switching from XType's menu
into CrossPoint, and switching back from CrossPoint's home screen into XType.
A Bluetooth keyboard has been paired and typed on, Wi-Fi joined, the Google
sign-in completed, and a sync run: both notes on the test device then showed a
sync time, and the clock it set survived a restart.

**Xteink X4 Pro (ESP32-S3)** images (`dist/XType-x4pro.bin` and
`dist/CrossPoint-XType-x4pro.bin`) are verified on physical X4 Pro hardware:
native SDMMC storage, CW2017 battery gauge, UC8179 quick partial-window typing
waveforms with clean menu transitions, GT911 touch menus (hidden selection bar,
dotted dividers, filled vector chevrons), touch cursor placement and swipe
half-page scrolling, on-screen touch keyboard, capacitive Home short/long-press
navigation, BLE keyboard typing, Google Drive sync, Time zone picker, and
dual-booting with CrossPoint. See [Not yet verified](#not-yet-verified) for the
few edge cases not yet exercised.

## Install

### Web Flasher (easiest — Chrome, Edge, Brave or Opera)

Open **[https://xtype.aboutrussell.com/](https://xtype.aboutrussell.com/)**:

1. Choose **Xteink X4** or **Xteink X4 Pro**. *(Before flashing an X4 Pro for
   the first time, expand **More tools** and download a **16 MB flash backup**
   first.)*
2. Choose **Dual Boot: XType + CrossPoint** or **XType Only**.
3. Plug your device in via USB-C (hold power ~1 s if asleep), click **Connect via
   USB**, verify the detected chip (`ESP32-C3` or `ESP32-S3`) and layout, and
   click **Flash**.

All firmware binaries are verified with SHA-256 before flashing and checked by
on-chip MD5 after writing; existing SD card files and NVS settings (Wi-Fi,
keyboard pairing, Google sign-in, and X4 Pro panel calibration) are preserved.

### From the command line (X4)

Build `dist/XType.bin` first (see [Building](#building); binaries are not kept
on `main`). Then choose one of three ways.

### Side by side with CrossPoint

```sh
crosspoint/build.sh
scripts/flash_dual.sh --replace-firmware dist/CrossPoint-XType.bin
```

with the X4 awake and connected over USB. This puts XType and a patched build
of CrossPoint Reader (`crosspoint/switch-to-xtype.patch`) in separate app
slots (`partitions_dual.csv`):

- XType's menu gets **Switch to CrossPoint**; CrossPoint gets **Switch to
  XType** in all five UI themes (on the home menu in Classic, Lyra, Lyra 3
  Covers, and RoundedRaff, as an `XT` tab in Cover Grid's bottom bar, and at
  the bottom of CrossPoint's top-level Settings menu).
- Whichever firmware you chose last keeps starting across sleep and power-off.
- CrossPoint's in-app OTA and SD-card firmware updates are refused in this
  build so they cannot overwrite XType; rebuild with `crosspoint/build.sh`
  and re-flash to update CrossPoint.
- Both firmwares share the chip's `nvs` storage (including Bluetooth bond
  records, so a CrossPoint BLE page-turner and XType's keyboard share the
  paired-device list).
- To force the X4 back into XType over USB at any time, run
  `scripts/flash_app.sh --start-xtype` (blanks `otadata` at `0xE000`).

The SD card is not touched, and existing XType or CrossPoint settings in `nvs`
(keyboard pairing, Wi-Fi passwords, Google sign-in, CrossPoint settings) are
kept.

### As the only firmware

```sh
scripts/flash_standalone.sh --replace-launcher
```

with the X4 awake and connected over USB. This writes a bootloader, a
partition table with a single app, and XType; it replaces Launcher-X4 and
whatever was installed through it. The X4 then starts XType directly at
power-on and when it wakes. The SD card is not touched, and a keyboard
pairing, Wi-Fi passwords and Google sign-in made under Launcher are kept.

### Through Launcher-X4

1. Copy `dist/XType.bin` to the X4's SD card (any folder).
2. Wake the X4 and press **OK** on Launcher's start screen.
3. In Launcher: **SD**, select `XType.bin`, **Install**. Launcher writes it to
   its app slot and starts it.

Launcher-X4 has a single app slot, so XType and CrossPoint take turns in it:
keep both `.bin` files on the card, and install whichever you want to use from
Launcher's SD menu. Notes, settings and the keyboard pairing survive the swap
(notes and settings are on the SD card under `/XType`; pairing, Wi-Fi passwords
and the Google sign-in are in the chip's settings storage, which Launcher's
installer does not touch: it writes only the app slot).

Under Launcher, every power-on and wake shows Launcher's start screen for
about five seconds before XType starts. Pressing **OK** during it opens
Launcher instead; restarting from Launcher's settings should start XType again
(not tried). XType's menu then has an **Exit to Launcher** item.

## Using it

On first start the menu opens. Pair a keyboard first (**Keyboard >
Pair a new keyboard**, with the keyboard in pairing mode); after that it
reconnects by itself. The device buttons work in every menu, so no keyboard is
needed to get that far.

In every orientation on the X4, each menu draws icon boxes (`↩` Back, `✓` OK, `▲` Up, `▼` Down) directly along the edge closest to the four front buttons, and both the front and side rocker buttons follow the active screen orientation automatically. On the touch-enabled X4 Pro, selection markers and physical button boxes are hidden, rows use generous touch spacing with dotted dividers and filled `▶` / `◀` vector chevrons, tapping any menu item selects it directly (with wider `◀` Back and `◀ 1/2 ▶` page controls in the heading), and an on-screen touch keyboard with letters (`Shift` / `Caps`), numbers (`123`), and full special characters (`#+=`) is available inside every note and text prompt; close it completely with its Hide key or the top-right keyboard icon, and tap that icon (or **On-screen keyboard** in Note settings) to bring it back at any time in all four orientations.

| Menu item | What it does |
| --- | --- |
| New note | Asks for a name (leave it empty for "Untitled N"), then opens the note |
| *(three notes, with a note icon)* | The most recently opened notes. Under each name: its word count, when it was last saved, and when it was last synced, as `11/28/26 9:02 PM` (or "not synced"). The text takes a further line when it does not fit on one |
| All notes | Lists every note in `/XType/notes` |
| Settings > | Font (Serif or Sans), Font size (XS to XL), Orientation, Screen updates (see [Screen speed](#screen-speed)), **Time zone** (23 global zones saved to `/XType/config.json`), and **Markdown ReadMe**: two pages listing the Markdown symbols and how to switch views |
| Keyboard | Bluetooth status, pair a new keyboard, forget a paired one |
| Wi-Fi | Pick a network and type its password; remembered for syncing |
| Sync / Save | Uploads new and changed notes to Google Drive ([setup](docs/google-drive-setup.md)) using clean-up refreshes and automatic 3× clock handshake retries |
| Exit to Launcher | Only when installed through Launcher: saves and returns to it |
| Switch to CrossPoint | Only when installed side by side with CrossPoint: saves, disconnects Bluetooth, and restarts into CrossPoint |

The fonts are Literata (serif) and Atkinson Hyperlegible (sans). Orientation
cycles portrait, landscape and their flipped versions.

### Power button

- **Quick press**, on any screen: redraws the screen with a clean-up refresh,
  clearing ghosting.
- **Hold** (about 0.7 s): saves and goes to sleep, showing the XType mark.
- **Asleep, hold** (a little under a second): wakes. A short press, or a knock
  in a bag, does nothing: the device goes straight back to sleep with the
  screen untouched. The power button stays disarmed until you let go of it
  completely, so holding past wake will not trigger sleep again right away.
  (When XType runs under Launcher, Launcher wakes first and a short press is
  enough.)

### In a note

| Key | Action |
| --- | --- |
| Esc, or the Back button | X4: Menu · X4 Pro: short press bottom Home opens/closes Note settings, long press goes straight to Home menu |
| Ctrl+P, OK button, or tap `[M↓]` / `Aa` | Switch between the plain and the rendered view (see below) |
| Ctrl+I, hold OK, or long-press note (X4 Pro) | Note settings (2×2 stats infographic + Save / Sync, Rename, On-screen keyboard toggle, Markdown ReadMe, Home screen) |
| Tap / swipe note (X4 Pro) | Tap anywhere in text to move the cursor (plain & rendered); swipe up/down or left/right to scroll half a page |
| Ctrl+S | Save now (saving is otherwise automatic) |
| Ctrl+= / Ctrl+- | Larger / smaller text |
| Ctrl+L | Redraw the screen cleanly (clears ghosting) |
| Arrows, Home, End, Page Up/Down | Move |
| Ctrl+Left/Right, Ctrl+Backspace | Move / delete by word (Alt works too) |
| Ctrl+Home / Ctrl+End | Start / end of the note |
| Side and Left/Right buttons | Half a page up / down |

The Command key on Mac-style keyboards works as Ctrl.

A keyboard only says when a key goes down and when it comes up; the repeats in
between are generated by XType. Printable keys (`Char`, `Enter`, `Tab`) never
auto-repeat — so fast double letters like "Mississippi" work normally while a
dropped "key up" packet can never print runaway text. Only `Backspace`,
`Delete`, and navigation keys repeat (at most one queued repeat per tick, capped
at 5 s, and cleared on any report change, touch, or button press). While a
repeatable key is held, XType also polls the keyboard every 150 ms via GATT and
stops repeating if no answer arrives within 450 ms.

The bar at the top of a note shows, from the right: the battery level, the
view (the Markdown mark for plain, **Aa** for rendered), and the page.

The text moves half a page at a time. When typing runs off the bottom of the
screen, the lower half of the page moves to the top and you carry on in the
middle, so the last half page stays in view; the bar then reads `Page 1-1/2`,
then `Page 2`, `Page 2-1/2`, and so on. Moving up off the top does the same in
the other direction, and Page Up / Page Down and the page buttons move half a
page too.

### Plain and rendered

A note can be shown, and written in, two ways. The OK button (or Ctrl+P)
switches between them, and the choice is remembered.

- **Plain**: the text exactly as typed, Markdown marks and all, in one font.
- **Rendered**: the Markdown at work as you type. `# Title` becomes a heading
  as soon as the space after the `#` is typed; `**bold**` turns bold when its
  closing marks are typed.

In the rendered view, the line the cursor is on shows its marks as typed, in
the style they give, so the cursor is always on a character you can see. Every
other line hides its marks: moving off a line hides them, moving onto it shows
them again. Rendered: headings, **bold**, *italic*, `code`, ~~strikethrough~~,
links, bullet / numbered / task lists, block quotes, rules and fenced code.
Tables and images are shown as their source text.

Typing costs the same in both views unless a keystroke changes how a line is
laid out (a line becoming a heading moves everything below it), in which case
more of the screen is redrawn for that one keystroke.

### Note settings and times

In a note, hold OK (about 0.7 s), press `Ctrl+I`, or on X4 Pro short-press the
bottom capacitive Home button (short-pressing again returns to the note; long-pressing
exits straight to the Home menu). A 2×2 infographic card at the top shows
**Words**, **Synced words**, **Last saved**, and **Last synced**, with clickable
items below: **Save / Sync** (starts a Google Drive sync directly from the open
note with clean-up refreshes and up to 3 handshake retries), **Rename** (the next
sync renames the Drive file instead of uploading a copy), **On-screen keyboard**
(touch devices), **Markdown ReadMe**, and **Home screen**.

The X4 has no battery-backed clock. XType sets its clock from the network at
each sync and carries it across sleep and restarts with the chip's low-power
timer, which is not precise: expect it to drift, probably by minutes a day
(not measured). If the clock has never been set, or power was lost since, times
show as "Time not known" until the next sync and the main menu leaves them out.
Times default to UTC unless configured under **Settings → Time zone** (23 global
zones saved to `/XType/config.json`) or via `xt tz <posix-tz>` over USB.

### Screen speed

The X4's and X4 Pro's panels sit behind a controller chip, and every change to
the screen is one update that has to finish before the next can start.
**Screen updates**, under Settings, chooses how each one is done:

| Setting | Time per keystroke (measured) | How |
| --- | --- | --- |
| Crisp | about 520 ms (X4 SSD1677) | The panel's built-in partial waveform |
| Fast (default) | about 130 ms (X4) / ~170 ms (X4 Pro UC8179) | XType's own waveform, 6 frames (3 on X4 Pro) |
| Fastest | about 70 ms (X4 SSD1677) | XType's own waveform, 3 frames |

On the X4 Pro (`UC8179`), typing uses direct partial-window RAM writes and
custom short waveforms (~170 ms per keystroke vs. ~670–810 ms for SDK full/window
updates), and transitioning from quick typing into any menu automatically triggers
a clearing clean-up refresh so custom typing LUTs never leave ghosting behind.

Moving through a menu costs the same as a keystroke; a whole-screen change in
Fast takes about 250 ms. Button presses made while the screen is updating are
queued, so you can press ahead of the display.

In Fast and Fastest only the pixels that changed are driven, and only the
changed region is sent to the panel. New text appears lighter than in Crisp;
when you pause, a short settle pass darkens it.

The panel can only be scanned whole, and each scan disturbs the pixels that are
not changing very slightly: a couple of hundred updates in a row (a key held
down) leave the whole screen speckled grey. So every sixteenth update also
gives the unchanged pixels one frame at the colour they already have. It takes
no longer than a plain update. The technique is the one in a panel maker's own
partial waveform (`lut_fast_metalio` in the FreeInk SDK), which does it on
every update.

Ghosting still builds up faster than in Crisp: a quick press of the power
button (or Ctrl+L in a note) clears it. The panel's power is dropped two
seconds after the last update, because a powered panel that is not being
updated fades towards grey, faster in bright light; the first keystroke after
such a pause takes about 90 ms longer while it powers up again.

### Saving

A note is written to the SD card 2.5 seconds after you stop typing, at least
every 20 seconds while you keep typing, and whenever you leave the note, sleep,
sync or exit. Each save writes a temporary file and then swaps it in, so a
power cut leaves either the previous version or the new one. If a save fails,
a message says so, the status bar shows **NOT SAVED**, XType keeps retrying,
and it will not sleep, switch notes or exit over the unsaved text without
telling you.

The device sleeps after 10 minutes without input. On waking, XType reopens the
note at the cursor.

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
- The guard on auto-repeat doing its job in a real stall. The test keyboard
  answers the question it relies on in about 45 ms, and the decoder's part is
  covered by host tests, but a stalled link could not be produced on demand.
- Renaming a note that is already on Drive (the next sync should rename the
  Drive file), and a second sync after editing a note. One sync has completed
  on the device; the files it put on Drive were not inspected by the author.
- How far the clock drifts between syncs.
- Holding the physical power button to sleep, and holding the physical OK
  button for note settings (both were triggered over the USB console only).
- Waking by a long press. Nothing but the button can wake the device, so this
  could not be run from the console at all. In case the button should read
  wrongly, the fourth press in a row wakes the device however short it is.
- Installing through Launcher's SD menu (development used USB; the result is the
  same image in the same slot).
- Sleep/wake in each dual-boot firmware keeping that firmware selected, and
  CrossPoint's refusal of in-app OTA/SD firmware updates while XType is in
  `ota_0` (both XType -> CrossPoint and CrossPoint -> XType switching have been
  verified on both X4 and X4 Pro).
- X4 Pro `EXT1` long-press wake from deep sleep and non-UC8179 X4 Pro panel
  batches (physical verification used a UC8179 X4 Pro unit; SSD1677 X4 Pro builds
  remain untested in hardware).
- Flashing via the Web Serial browser UI against physical hardware (checked in
  host `node:test` suites and Chromium UI load against `manifest.json`).
- How rendered editing looks and feels on the panel. Its layout, cursor and
  scrolling are covered by host tests, and keys sent over the USB console took
  the same time to appear as in the plain view (including the keystrokes that
  turned a line into a heading and a word bold); it has not yet been used for
  real writing.
- Whether holding the unchanged pixels every sixteenth update is enough to
  keep the screen from greying during long runs of typing in Fast and Fastest
  (its owner saw the greying without it; the change has only been timed, not
  yet seen), and how often those settings need a clean-up refresh. Their waveform was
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
.tools/venv/bin/pio run                       # builds dist/XType.bin (ESP32-C3 X4)
.tools/venv/bin/pio run -e x4pro              # builds dist/XType-x4pro.bin (ESP32-S3 X4 Pro)
crosspoint/build.sh --target all              # builds dist/CrossPoint-XType.bin and CrossPoint-XType-x4pro.bin
scripts/build_guide_pdf.sh                    # regenerates docs/XType-Guide.pdf
scripts/build_web.sh                          # assembles web/firmware/ + manifest.json
scripts/deploy_web.sh                         # publishes web/ to orphan gh-pages branch
node --test web/test.mjs                      # Web Flasher unit & manifest checks
tests/host/run.sh                             # host tests (AddressSanitizer + UBSan)
tests/host/render.sh out/                     # renders sample screens to PNG
.tools/venv/bin/python tools/fontgen.py       # regenerates the bitmap fonts
scripts/flash_app.sh [--start-xtype]          # write dist/XType.bin over USB to an X4 running XType
scripts/flash_standalone.sh                   # make XType the only X4 firmware (replaces Launcher)
scripts/flash_dual.sh --replace-firmware dist/CrossPoint-XType.bin
                                              # install XType and CrossPoint side by side on X4
.tools/venv/bin/python tools/x4.py            # USB console: logs, screen dumps, test keys
```

The USB console (`src/Console.h`) accepts `xt` commands for provisioning and
testing: `xt config <id> <secret>` writes `/XType/config.json`, `xt type` and
`xt key` inject input, `xt screen` dumps the display contents, `xt sdtest N`
runs the card self-test, `xt info` reports memory and Bluetooth state, `xt tz`
sets the time zone, `xt time` shows the clock, `xt lut N` tries a frame count
for the quick screen updates, `xt epd` reads the display controller's status
and factory settings, `xt replay` / `xt replaystat` measure how promptly keys reach the app, `xt kb`
asks the keyboard whether it is there and dumps recent raw HID reports/decoder
state, and `xt kbreconnect` drops and re-establishes the BLE link.

Log lines are never waited for: if nothing is reading the USB port they are
dropped. (Waiting for room in the port's buffer, which is the Arduino default,
froze the app for two seconds at every log line whenever the X4 was plugged
into a computer with no program reading the port. `xt txwait 100` brings that
back for testing, and `xt replay` types by itself so the port can be closed.)

`scripts/flash_app.sh` reads the device's partition table first and refuses to
write unless it finds Launcher-X4's layout, XType's own standalone layout, or
the two-slot XType + CrossPoint layout (`partitions_dual.csv`); it only writes
the app (unless `--start-xtype` is passed on a dual-boot device, which also
blanks `otadata` at `0xE000` so the device restarts into XType).

The toolchain lives in `.tools/` (a standalone Python with PlatformIO) and
PlatformIO's packages in `~/.platformio`.

## Layout

| Path | Contents |
| --- | --- |
| `lib/xcore` | Portable core, no Arduino dependencies, host-tested |
| `src` | Device code: hardware, keyboard, storage, Wi-Fi, Drive, screens |
| `lib/BleKeyboardHost` | FreeInk's BLE HID host with one addition (see its README) |
| `freeink-sdk` | FreeInk SDK (submodule): display, buttons, SD card, power |
| `crosspoint` | Reproducible CrossPoint Reader dual-boot patch and isolated build script |
| `web` | Browser Web Serial flasher (`index.html`, `app.js`, `partitions.js`, `md5.js`, `test.mjs`) |
| `partitions_dual.csv` | Two-slot partition table for XType (`ota_0`) + CrossPoint (`ota_1`) |
| `tools`, `tests`, `scripts`, `docs` | Font generator, tests, build/deploy helpers, PDF manual (`docs/XType-Guide.pdf`) |

## Credits and licences

- [FreeInk SDK](https://github.com/Free-Ink/freeink-sdk) (MIT) for the X4 / X4 Pro
  display, input, storage and Bluetooth host drivers, and
  [CrossPoint Reader](https://github.com/crosspoint-reader/crosspoint-reader)
  (MIT) as the reference for bringing the board up and for its direct
  `otadata` slot-switching logic (`src/network/OtaBootSwitch.cpp`, used in
  `src/Hw.cpp`).
- [esptool-js](https://github.com/espressif/esptool-js) (Apache-2.0) for in-browser
  Web Serial flashing in `web/`.
- Fonts: [Literata](https://github.com/googlefonts/literata),
  [Atkinson Hyperlegible](https://www.brailleinstitute.org/freefont/) and
  [JetBrains Mono](https://github.com/JetBrains/JetBrainsMono), all under the
  SIL Open Font License 1.1 (texts in `tools/fonts/`).
- NimBLE-Arduino, SdFat, ArduinoJson and QRCode under their own licences.
