// Bluetooth keyboard: connection management (FreeInk BLE HID host) plus XType's
// own report decoding (xcore::HidKeyboard).
#pragma once
#include <cstdint>

#include "xcore/HidKeyboard.h"

namespace keyboard {

// Starts the BLE stack; previously paired keyboards reconnect on their own.
// Returns false if Bluetooth could not be started.
bool begin();
// Stops the BLE stack and frees its memory (used while syncing over Wi-Fi).
// Returns false if it has not finished shutting down yet; call again.
bool end();
bool running();

// Call every loop pass: drives reconnection, decodes reports, runs auto-repeat.
void poll();
bool pop(xcore::KeyEvent& ev);

bool connected();
const char* connectedName();  // "" when not connected
bool capsLock();

}  // namespace keyboard
