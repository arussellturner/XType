// Bluetooth keyboard: connection management (FreeInk BLE HID host) plus XType's
// own report decoding (xcore::HidKeyboard).
#pragma once
#include <cstdint>

#include "xcore/HidKeyboard.h"

namespace keyboard {

// Starts the BLE stack; previously paired keyboards reconnect on their own.
// Pass `priorityAddr` (e.g. the keyboard connected before Wi-Fi sync) to prefer
// reconnecting to that keyboard first. Returns false if Bluetooth could not start.
bool begin(const char* priorityAddr = nullptr);
// Stops the BLE stack and frees its memory (used while syncing over Wi-Fi).
// Returns false if it has not finished shutting down yet; call again.
bool end();
bool running();
bool hasPairedDevices();

// Call every loop pass: drives reconnection, decodes reports, runs auto-repeat.
void poll();
bool pop(xcore::KeyEvent& ev);
// Diagnostics: log every report the keyboard sends and every key it becomes
// ("xt keylog 1" on the console). Off by default: it puts what is typed in the log.
void setKeyLog(bool on);
void cancelRepeat();

bool connected();
const char* connectedName();  // "" when not connected
const char* connectedAddr();  // "" when not connected
bool capsLock();
// The keyboard layout: an index for xcore::keyLayout() (0 = US English).
void setLayout(int index);
int layout();

// Counters for the guard on auto-repeat (see Keyboard.cpp), since the start.
struct RepeatGuard {
  uint32_t asked = 0;        // times the keyboard was asked whether it is still there
  uint32_t heldOff = 0;      // times repeating was stopped because it did not answer
  uint32_t released = 0;     // times its answer showed a key up whose release never arrived
  uint32_t answerMs = 0;     // how long its latest answer took
  bool answersCurrent = false;  // its answers have been seen to show the keys as they are
};
RepeatGuard repeatGuard();
// Asks once now, whether or not a key is held: 1 asked, 0 still waiting, -1 cannot.
int askNow();
void dumpTrace();
bool reconnect();

}  // namespace keyboard
