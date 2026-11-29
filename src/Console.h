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
