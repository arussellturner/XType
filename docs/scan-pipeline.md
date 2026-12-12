# X4 Pro: quick updates as short scans

Status: **the X4 Pro's default; no other device has it.** Refresh times were
measured on an X4 Pro (UC8179) with `xt scanbench`, and scans timed in a short
session of use; long writing, and the battery, have not been. Timings below are
marked "measured" where they are; the rest are sums of measured refresh times
and an allowance for the work around them. **Settings → Typing refresh →
One-step** switches back to the single refresh.

## Where it comes from

[InkBoy](https://github.com/kuslota/InkBoy) runs a Game Boy at about 30 updates
a second on a 200x200 e-paper panel behind an SSD1681 controller
([how it works](https://github.com/kuslota/InkBoy/blob/main/docs/how-it-works.md)),
using the per-pixel driving of [PaperBoy](https://gitlab.com/zephray/paperboy).
What it does, and what XType already did or now does on the X4 Pro's UC8179:

| InkBoy | XType on the X4 Pro |
| --- | --- |
| Drive only the pixels that need it; hold the rest | Already so: the quick waveform drives a pixel only where the controller's old and new images differ |
| Power the panel's rails once, keep them up between updates | Already so (dropped after 1.5 s idle) |
| A drive budget per pixel, kept in software, spent over several short scans | **New**: `lib/xcore` `DrivePlan`, 4 bits a pixel |
| A waveform one frame long, repeated | **Adapted**: scans of 4 frames or more (see "The catch") |
| A new image takes priority; a change restarts only its own pixels | **New**: a change joins the next scan while earlier changes are still being driven |
| Budget is spent only by scans that were delivered | **New** |
| Retargeting: a pixel turned back mid-way is driven from where it got to | **New**: driven back as far as it had come plus a margin, not for a whole budget |
| A last all-hold scan once everything has arrived | **New**, as a rewrite of the controller's old image (needed before any other kind of refresh) |
| BUSY handled by interrupt, short transfers | **New** for scans: woken by BUSY's edge instead of polling every 1-2 ms; the new image is sent only when it changed |
| Four-shade grayscale from partial doses, calibrated by camera | Not attempted |
| A command whitelist that excludes the controller's one-time-programmable memory | XType's own driver code sends only named commands, none of which programs that memory; there is no build-time check |

## How a keystroke goes out

Before: one refresh of 12 frames at the panel's fastest frame rate, about 97 ms
(measured), during which nothing else can start.

Now:

1. `hw::show()` gives every pixel that changed a budget of 12 frames and runs
   one scan of 4 frames: 47.5 ms of refresh (measured), about 55 ms in all. The
   letter is on the screen, lighter than it will be.
2. `hw::idle()`, which the app calls while it waits for input, runs the scan
   that finishes it: the remaining 8 frames, 68.6 ms of refresh (measured).
3. A key typed in between is drawn and joins the next scan, which is again a
   short one; the scan after that finishes both.
4. When nothing has budget left, the controller's old image is rewritten to
   match what is shown. The settle pass and the rails-off timer run as before.

So a lone keystroke shows sooner (about 55 ms against 97) and is fully driven
later (about 125 ms against 97). Whether that trade reads as faster is for the
eye to judge on the device; `xt scan 0` removes the short first scan, and
`xt scan 6` lengthens it.

Page turns still use the panel's own partial waveform. If one arrives while
pixels are still being driven, they are handed over to it rather than waited
for.

## The catch on this controller

InkBoy's scan, one active frame on its SSD1681, takes about 20 ms. A UC8179
refresh costs five frame times on top of the frames it drives, so a run of
single-frame scans would spend 32 ms a scan for 5 ms of drive. The scans here
are therefore fewer and longer, and the budget is counted in frames, not scans.

`xt scanbench` on the X4 Pro (refreshes that drive nothing, best of three,
8x8 window unless said, frame-rate setting 0x0F):

| Waveform | Refresh |
| --- | --- |
| 0 frames | 26.47 ms |
| 1 frame | 31.73 ms |
| 2 frames | 37.02 ms |
| 4 frames | 47.54 ms |
| 8 frames | 68.60 ms |
| 12 frames | 89.65 ms |
| 4 frames as four phases, or as one frame repeated four times | 47.53 ms |
| 7 frames as seven groups of one | 63.33 ms |
| 12 frames as six groups of two | 89.65 ms |
| 1 frame, the other groups' repeat counts set to 1 | 31.76 ms |
| 1 frame, whole panel | 90.17 ms |
| 12 frames, whole panel | 148.10 ms |
| 1 frame at 50 Hz (0x06) | 122.27 ms |
| 4 frames at 50 Hz (0x06) | 183.33 ms |

What that says:

- A frame is 5.27 ms at 0x0F and 20.35 ms at 0x06, whatever the window.
- The overhead is 26.5 ms at 0x0F and 101.9 ms at 0x06: five frame times at
  either rate. It is the same for every layout of the waveform, so there is
  nothing to gain by spreading the frames over groups, phases or repeats.
- A whole-panel refresh costs about 58 ms more than one of a small window. That
  is what the hold every 16th update pays, in either mode. How the cost grows
  between an 8x8 window and the whole panel (with rows, columns or area) has
  not been measured.

Not yet tried: whether a register other than the waveform accounts for the five
frames (the power-off sequence setting `PFS` is 3 frames here, for one).

In use on the device (`xt pipe`, two stretches of ordinary typing and moving
about, measured):

| Updates | Scans | With the whole-panel hold | Mean scan | Of which refresh | Mean frames |
| --- | --- | --- | --- | --- | --- |
| 140 | 261 | 5 | 59.6 ms | 56.7 ms | 5.4 |
| 120 | 214 | 12 | 71.3 ms | 61.5 ms | 5.9 |

That is 106 to 110 ms of refresh per update, against about 93 ms for single
refreshes (89.6 ms, and the hold's extra 58 ms every 16th).

## Battery

Not measured: the device was on USB throughout, and there is no current
reading to compare. What differs between the two modes, while typing only:

- The panel spends 13 to 18% longer refreshing per update (the figures above).
  The frames that drive pixels are the same 12; the extra is the five-frame
  overhead of the second scan, during which nothing is driven.
- Nothing else. Both lower the CPU clock while a refresh runs (240 to 80 MHz
  with a keyboard connected; down and back takes 0.23 ms, measured), keep the
  rails up for 1.5 s after the last update, and run the same settle pass. The
  first build of the scans left the clock alone during a refresh; that was a
  guess about its cost, and wrong.

Idle and asleep the two are the same code.

## Settings and console

On the X4 Pro, **Settings → Typing refresh** switches between **Two-step** (the
scans) and **One-step** (single refreshes, as before). It is saved with the
other settings (`typingRefresh` in the settings file) and applied at start-up.
Other devices do not show the row, and their builds never set the scans up.

```
xt pipe            settings, and scan timings since last asked
xt pipe 0|1        single refreshes (as before) | short scans, until restart
xt scansave 0|1    leave the CPU clock alone | lower it while a scan's refresh runs
xt scan F [M O R]  F frames in a change's first scan (0: none), longest scan M,
                   overdrive allowed O, turn-back margin R
xt lut N           the budget per pixel in frames (up to 15 for scans)
xt scanbench       time refreshes that drive nothing; nothing shows
xt replay K G      type K keys G ms apart; xt replaystat says how late they ran
```

Each scan logs a line: frames, pixels driven and left, window, and where the
time went (compare, plan, setup, send, drive, after), in microseconds.

## To settle on a device

- Scan times end to end: `xt pipe` after some typing gives the mean.
- How the refresh overhead grows with the window, and whether a register
  setting accounts for the five frames.
- By eye: darkness and evenness of text against `xt pipe 0`; ghosting where the
  caret has been; greying of unchanged paper over a long run of typing (scans
  are refreshes too, and there are now about two per keystroke: the hold every
  16th update may need to come more often).
- `xt replay 200 80` in both modes, for how late keys run when typed faster
  than the screen.
