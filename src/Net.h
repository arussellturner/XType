// Wi-Fi and HTTPS helpers.
#pragma once
#include <Arduino.h>
#include <SdFat.h>

#include <string>
#include <vector>

namespace net {

struct Network {
  std::string ssid;
  int rssi = 0;
  bool open = false;
};

// Scans for networks (blocks for a few seconds). Strongest first, one entry per name.
std::vector<Network> scan();

// Called between waits so the caller can abort; return true to cancel.
using CancelFn = bool (*)();

enum class ConnectResult { Connected, WrongPassword, NotFound, Timeout, Cancelled };
ConnectResult connect(const std::string& ssid, const std::string& password, uint32_t timeoutMs, CancelFn cancel);
bool connected();
// Turns the radio off.
void off();

// Sets the clock from NTP (tz is a POSIX time-zone string); TLS certificate
// checks need the real date. Returns false if no time arrived and none was
// trusted before; *fresh reports whether a network time actually arrived, and
// *cancelled (if given) whether the caller's cancel check stopped it.
bool syncClock(const char* tz, bool haveTrustedTime, uint32_t timeoutMs, CancelFn cancel, bool* fresh = nullptr,
               bool* cancelled = nullptr);

struct Response {
  int status = 0;  // HTTP status, or a negative HTTPClient error code
  String body;
  bool ok() const { return status >= 200 && status < 300; }
};

// HTTPS request with server certificates verified against the built-in root
// store. `bearer` (may be empty) is sent as an Authorization header.
Response request(const char* method, const String& url, const String& bearer, const char* contentType,
                 const String& body);
// Same, with the body streamed from an open file (`size` bytes from its current position).
Response upload(const char* method, const String& url, const String& bearer, const char* contentType, FsFile& file,
                size_t size);
// Drops the kept-alive connection.
void closeConnections();

}  // namespace net
