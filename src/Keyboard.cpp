#include "Keyboard.h"

#include <Arduino.h>
#include <BleKeyboardHost.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include <atomic>

namespace keyboard {

namespace {

struct RawReport {
  uint32_t atMs;
  uint8_t len;
  uint8_t data[9];
};

// Reports cross from the NimBLE host task to the main loop through this queue.
// 32 reports is over a second of fast typing, longer than any screen refresh.
constexpr int kQueueLen = 32;
QueueHandle_t g_reports = nullptr;
xcore::HidKeyboard g_decoder;
bool g_wasConnected = false;
// Set when a report could not be queued. A lost report may have been a key
// release, so the decoder's idea of which keys are down is no longer safe to
// repeat from.
std::atomic<bool> g_overflow{false};

void onReport(uint8_t /*reportId*/, const uint8_t* data, size_t len) {
  // Runs on the NimBLE host task: copy and return. Longer reports are not
  // keyboard reports (the decoder accepts 7 to 9 bytes), so they are dropped here.
  if (!g_reports || !data || len == 0 || len > sizeof(RawReport::data)) return;
  RawReport r;
  r.atMs = millis();
  r.len = static_cast<uint8_t>(len);
  memcpy(r.data, data, len);
  if (xQueueSend(g_reports, &r, 0) != pdTRUE) g_overflow.store(true);
}

}  // namespace

bool begin() {
  if (!g_reports) g_reports = xQueueCreate(kQueueLen, sizeof(RawReport));
  if (!g_reports) return false;
  BleHid.setReportTap(onReport);
  return BleHid.begin("XType");
}

bool end() {
  if (!BleHid.isRunning() && !BleHid.isStopping()) return true;
  const bool done = BleHid.end(1000);
  if (done) {
    if (g_reports) xQueueReset(g_reports);
    g_decoder.reset();
    g_wasConnected = false;
  }
  return done;
}

bool running() { return BleHid.isRunning(); }

void poll() {
  if (!BleHid.isRunning()) return;
  BleHid.poll();

  const bool nowConnected = BleHid.isConnected();
  if ((g_wasConnected && !nowConnected) || g_overflow.exchange(false)) {
    // Link lost or reports dropped: forget which keys are down (this also stops
    // auto-repeat). The next report re-establishes the state.
    xQueueReset(g_reports);
    g_decoder.reset();
  }
  g_wasConnected = nowConnected;

  RawReport r;
  while (xQueueReceive(g_reports, &r, 0) == pdTRUE) g_decoder.feed(r.data, r.len, r.atMs);
  // Only after every queued report is decoded: a queued release must stop the
  // repeat before any repeat is generated.
  if (nowConnected) g_decoder.tick(millis());
}

bool pop(xcore::KeyEvent& ev) { return g_decoder.pop(ev); }

bool connected() { return BleHid.isRunning() && BleHid.isConnected(); }

const char* connectedName() { return connected() ? BleHid.connectedName() : ""; }

bool capsLock() { return g_decoder.capsLock(); }

}  // namespace keyboard
