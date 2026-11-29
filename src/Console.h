// USB serial console: provisioning and test hooks.
//
// Line commands, each starting with "xt ":
//   xt config <client_id> <client_secret>   write /XType/config.json
//   xt info                                 memory and Bluetooth state
//   xt tz <posix-tz>                        set the time zone, e.g. PST8PDT,M3.2.0,M11.1.0
//   xt time                                 show the clock
//   xt type <text>                          type text ("\n" = Enter, "\\" = backslash)
//   xt key <name>                           press a key or button (see kKeys in Console.cpp)
//   xt screen                               dump the framebuffer (base64 between SCREEN and END)
//   xt sdtest <cycles>                      SD card write/verify self-test
//   xt lut <frames>                         quick-refresh length for this session (0 = panel default)
//   xt epd                                  the display controller's status and factory settings
//   xt kb                                   ask the keyboard for its key report; dump counters & recent HID trace
//   xt kbreconnect                          disconnect and reconnect the active BLE keyboard
//   xt splash                               show the sleep screen without sleeping
//   xt replay <keys> <gap ms>               type by itself after 3 s (a letter and Backspace in turn)
//   xt replaystat                           how late the replayed keys reached the app
//   xt txwait <ms>                          how long log lines wait for the port (0 = never, the default)
//
// Anyone who can reach the USB port can already read and rewrite the whole
// flash, so the console grants nothing new.
#pragma once
#include "xcore/HidKeyboard.h"

namespace console {

// Reads pending serial input and runs complete commands. Returns true and
// fills `ev` when an injected key event is waiting.
bool poll(xcore::KeyEvent& ev);

}  // namespace console
