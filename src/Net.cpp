#include "Net.h"

#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include <WiFi.h>
#include <esp_sntp.h>
#include <time.h>

#include <algorithm>

// Mozilla root store compiled into the ESP-IDF mbedTLS component.
extern const uint8_t x509_crt_bundle_start[] asm("_binary_x509_crt_bundle_start");
extern const uint8_t x509_crt_bundle_end[] asm("_binary_x509_crt_bundle_end");

namespace net {

namespace {

constexpr uint16_t kHttpTimeoutMs = 20000;
constexpr time_t kPlausibleEpoch = 1700000000;  // Nov 2023: any real clock is later

NetworkClientSecure* g_client = nullptr;
HTTPClient* g_http = nullptr;

bool ensureClient() {
  if (!g_client) {
    g_client = new NetworkClientSecure();
    // Never setInsecure(): OAuth tokens travel over this connection.
    g_client->setCACertBundle(x509_crt_bundle_start, static_cast<size_t>(x509_crt_bundle_end - x509_crt_bundle_start));
  }
  if (!g_http) {
    g_http = new HTTPClient();
    g_http->setReuse(true);
    g_http->setTimeout(kHttpTimeoutMs);
    g_http->setConnectTimeout(kHttpTimeoutMs);
  }
  return g_client && g_http;
}

bool beginRequest(const String& url, const String& bearer, const char* contentType) {
  if (!ensureClient()) return false;
  if (!g_http->begin(*g_client, url)) return false;
  if (bearer.length()) g_http->addHeader("Authorization", "Bearer " + bearer);
  if (contentType && *contentType) g_http->addHeader("Content-Type", contentType);
  return true;
}

Response finish(int status) {
  Response r;
  r.status = status;
  if (status > 0) r.body = g_http->getString();
  g_http->end();
  return r;
}

}  // namespace

std::vector<Network> scan() {
  std::vector<Network> out;
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  const int n = WiFi.scanNetworks();
  for (int i = 0; i < n; ++i) {
    Network net;
    net.ssid = WiFi.SSID(i).c_str();
    net.rssi = WiFi.RSSI(i);
    net.open = WiFi.encryptionType(i) == WIFI_AUTH_OPEN;
    if (net.ssid.empty()) continue;  // hidden networks cannot be picked from a list
    auto same = std::find_if(out.begin(), out.end(), [&](const Network& o) { return o.ssid == net.ssid; });
    if (same == out.end()) {
      out.push_back(std::move(net));
    } else if (net.rssi > same->rssi) {
      *same = std::move(net);
    }
  }
  WiFi.scanDelete();
  std::sort(out.begin(), out.end(), [](const Network& a, const Network& b) { return a.rssi > b.rssi; });
  return out;
}

ConnectResult connect(const std::string& ssid, const std::string& password, uint32_t timeoutMs, CancelFn cancel) {
  WiFi.persistent(false);  // credentials live in our own NVS namespace
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(ssid.c_str(), password.empty() ? nullptr : password.c_str());
  const uint32_t start = millis();
  ConnectResult failure = ConnectResult::Timeout;
  while (millis() - start < timeoutMs) {
    const wl_status_t st = WiFi.status();
    if (st == WL_CONNECTED) return ConnectResult::Connected;
    // Remember the most specific failure seen, but keep waiting: the driver
    // retries, and the first attempt after power-up often fails spuriously.
    if (st == WL_NO_SSID_AVAIL) failure = ConnectResult::NotFound;
    if (st == WL_CONNECT_FAILED) failure = ConnectResult::WrongPassword;
    if (cancel && cancel()) {
      off();
      return ConnectResult::Cancelled;
    }
    delay(100);
  }
  off();
  return failure;
}

bool connected() { return WiFi.status() == WL_CONNECTED; }

void off() {
  closeConnections();
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
}

bool syncClock(const char* tz, bool haveTrustedTime, uint32_t timeoutMs, CancelFn cancel, bool* fresh,
               bool* cancelled) {
  if (fresh) *fresh = false;
  if (cancelled) *cancelled = false;
  // Restart SNTP so retries send a fresh query right away instead of waiting on
  // any earlier backoff.
  if (esp_sntp_enabled()) esp_sntp_stop();
  configTzTime(tz, "time.google.com", "pool.ntp.org");
  // With a trusted time already (good enough for certificate checks) the
  // correction is given a moment to arrive but does not hold the sync up.
  const uint32_t limit = haveTrustedTime && timeoutMs > 2500 ? 2500 : timeoutMs;
  const uint32_t start = millis();
  while (millis() - start < limit) {
    if (sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED) {
      if (fresh) *fresh = true;
      return true;
    }
    if (cancel && cancel()) {
      if (cancelled) *cancelled = true;
      return false;
    }
    delay(100);
  }
  return haveTrustedTime;
}

Response request(const char* method, const String& url, const String& bearer, const char* contentType,
                 const String& body) {
  if (!beginRequest(url, bearer, contentType)) return Response{-1, String()};
  // HTTPClient takes a mutable pointer but does not modify the payload.
  return finish(g_http->sendRequest(method, reinterpret_cast<uint8_t*>(const_cast<char*>(body.c_str())), body.length()));
}

Response upload(const char* method, const String& url, const String& bearer, const char* contentType, FsFile& file,
                size_t size) {
  if (!beginRequest(url, bearer, contentType)) return Response{-1, String()};
  if (size == 0) return finish(g_http->sendRequest(method, static_cast<uint8_t*>(nullptr), 0));
  return finish(g_http->sendRequest(method, &file, size));
}

void closeConnections() {
  if (g_http) g_http->end();
  if (g_client) g_client->stop();
  delete g_http;
  delete g_client;
  g_http = nullptr;
  g_client = nullptr;
}

}  // namespace net
