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
  bool answer;  // read back on request (see the guard below), not sent by the keyboard unasked
  uint8_t data[9];
};

// --- Guard on auto-repeat --------------------------------------------------------
//
// A keyboard reports a key going down and a key coming up, and nothing in
// between; while a key is held, XType types the repeats itself. If the report
// of the release never arrives -- the link stalls, the keyboard is switched off
// or runs flat with a key down -- XType would go on typing that key on its own,
// for the eight seconds the link takes to be declared lost or longer, and
// nothing pressed could stop it, because nothing pressed arrives either.
//
// So while a key is repeating, the keyboard is asked every kAskEveryMs to send
// back its key report (a GATT read). Repeating goes on only while it has been
// heard from, by answer or by report, within kSilenceMs. Its answer is also
// used: once an answer has shown a held key as held (so this keyboard keeps the
// report current), an answer that shows the repeating key up is taken as the
// release that never came.
constexpr uint32_t kAskEveryMs = 150;
constexpr uint32_t kSilenceMs = 450;
std::atomic<uint32_t> g_lastReportMs{0};
uint32_t g_lastAskMs = 0;
bool g_canAsk = true;       // false: this link cannot be asked, so silence proves nothing
bool g_heldOff = false;
bool g_answersCurrent = false;
RepeatGuard g_guard;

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
  r.answer = false;
  memcpy(r.data, data, len);
  g_lastReportMs.store(r.atMs);
  if (xQueueSend(g_reports, &r, 0) != pdTRUE) g_overflow.store(true);
}

void onAnswer(uint8_t /*reportId*/, const uint8_t* data, size_t len) {
  // Also on the NimBLE host task. An answer that cannot be queued is simply
  // lost: it is asked for again in a moment.
  if (!g_reports || !data || len == 0 || len > sizeof(RawReport::data)) return;
  RawReport r;
  r.atMs = millis();
  r.len = static_cast<uint8_t>(len);
  r.answer = true;
  memcpy(r.data, data, len);
  xQueueSend(g_reports, &r, 0);
}

}  // namespace

bool begin() {
  if (!g_reports) g_reports = xQueueCreate(kQueueLen, sizeof(RawReport));
  if (!g_reports) return false;
  BleHid.setReportTap(onReport);
  BleHid.setAnswerTap(onAnswer);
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
  if (g_wasConnected != nowConnected) {
    // What was learnt about a keyboard holds for that connection only.
    g_answersCurrent = false;
    g_canAsk = true;
    g_heldOff = false;
  }
  g_wasConnected = nowConnected;

  RawReport r;
  while (xQueueReceive(g_reports, &r, 0) == pdTRUE) {
    if (!r.answer) {
      g_decoder.feed(r.data, r.len, r.atMs);
      continue;
    }
    const uint8_t held = g_decoder.repeatingUsage();
    if (!held) continue;
    if (xcore::HidKeyboard::reportHasKey(r.data, r.len, held)) {
      g_answersCurrent = true;
    } else if (g_answersCurrent) {
      // The key is up and its release never arrived. Decoding the answer like a
      // report brings every key's state up to date, not only this one's.
      g_decoder.feed(r.data, r.len, r.atMs);
      ++g_guard.released;
      Serial.println("[kb] key released according to the keyboard's answer; its release report never came");
    }
  }
  // Only after every queued report is decoded: a queued release must stop the
  // repeat before any repeat is generated.
  if (!nowConnected) return;
  const uint32_t now = millis();
  if (!g_decoder.repeatingUsage()) {
    g_heldOff = false;
    return;
  }
  if (now - g_lastAskMs >= kAskEveryMs) {
    g_lastAskMs = now;
    const int asked = BleHid.requestInputReport();
    if (asked > 0) ++g_guard.asked;
    g_canAsk = asked >= 0;
  }
  bool heard = true;
  if (g_canAsk) {
    uint32_t last = g_lastReportMs.load();
    const uint32_t answer = BleHid.lastAnswerMs();
    if (answer != 0 && static_cast<int32_t>(answer - last) > 0) last = answer;
    heard = now - last <= kSilenceMs;
  }
  if (heard) {
    g_heldOff = false;
    g_decoder.tick(now);
  } else {
    g_decoder.holdRepeat(now);
    if (!g_heldOff) {
      g_heldOff = true;
      ++g_guard.heldOff;
      Serial.println("[kb] keyboard not answering: auto-repeat held off");
    }
  }
}

RepeatGuard repeatGuard() {
  RepeatGuard g = g_guard;
  g.answerMs = BleHid.lastAnswerLatencyMs();
  g.answersCurrent = g_answersCurrent;
  return g;
}

int askNow() { return BleHid.requestInputReport(); }

bool pop(xcore::KeyEvent& ev) { return g_decoder.pop(ev); }

bool connected() { return BleHid.isRunning() && BleHid.isConnected(); }

const char* connectedName() { return connected() ? BleHid.connectedName() : ""; }

bool capsLock() { return g_decoder.capsLock(); }

}  // namespace keyboard
