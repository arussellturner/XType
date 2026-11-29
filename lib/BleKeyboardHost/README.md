# BleKeyboardHost (vendored)

Copied from the FreeInk SDK (`libs/network/BleKeyboardHost`, commit `de19f15`,
MIT, see `LICENSE`) with one addition, marked `XType addition` in the source:
`BleKeyboardHost::setReportTap()`, which hands raw HID input reports to XType's
own keyboard decoder (`lib/xcore/src/HidKeyboard.cpp`) instead of the built-in
one.

Why: the built-in decoder targets page-turner remotes. It clears its record of
held keys after 150 ms without a report, so holding one key while pressing the
next re-emits the first (typing "th" slowly yields "tth"), and it provides no
key-release information for auto-repeat.

PlatformIO prefers this copy over the SDK's because it lives in `lib/`.
