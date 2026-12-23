#include "Keyboard.h"

#include <Arduino.h>
#include <BleKeyboardHost.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include <atomic>
#include <cstring>

#include "Hw.h"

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
// A full refresh holds the main loop for about two seconds, and what is typed
// meanwhile (the name of a new note, the next words as the text moves on by
// half a page) waits here: 80 reports is 40 keys, more than anyone types in
// that time, and no more than the decoder's own queue of 48 events takes.
constexpr int kQueueLen = 80;
QueueHandle_t g_reports = nullptr;
xcore::HidKeyboard g_decoder;
bool g_wasConnected = false;
// Set when a report could not be queued. A lost report may have been a key
// release, so the decoder's idea of which keys are down is no longer safe to
// repeat from.
std::atomic<bool> g_overflow{false};

struct TraceEntry {
  uint32_t atMs = 0;
  uint8_t reportId = 0;
  uint8_t len = 0;
  bool answer = false;
  uint8_t data[9] = {};
};
constexpr int kTraceLen = 16;
portMUX_TYPE g_traceMux = portMUX_INITIALIZER_UNLOCKED;
TraceEntry g_trace[kTraceLen];
int g_traceHead = 0;
int g_traceCount = 0;
std::atomic<uint32_t> g_rxNotify{0};
std::atomic<uint32_t> g_rxAnswer{0};
std::atomic<uint32_t> g_rxBadLen{0};
std::atomic<uint32_t> g_rxOverflow{0};
std::atomic<uint32_t> g_disconnects{0};

void recordTrace(uint32_t atMs, uint8_t reportId, const uint8_t* data, size_t len, bool answer) {
  TraceEntry e;
  e.atMs = atMs;
  e.reportId = reportId;
  e.len = static_cast<uint8_t>(len > 255 ? 255 : len);
  e.answer = answer;
  if (data && len > 0) {
    const size_t n = len < sizeof(e.data) ? len : sizeof(e.data);
    memcpy(e.data, data, n);
  }
  portENTER_CRITICAL(&g_traceMux);
  g_trace[g_traceHead] = e;
  g_traceHead = (g_traceHead + 1) % kTraceLen;
  if (g_traceCount < kTraceLen) ++g_traceCount;
  portEXIT_CRITICAL(&g_traceMux);
}

void onReport(uint8_t reportId, const uint8_t* data, size_t len) {
  // Runs on the NimBLE host task: copy and return. Longer reports are not
  // keyboard reports (the decoder accepts 7 to 9 bytes), so they are dropped here.
  const uint32_t now = millis();
  g_rxNotify.fetch_add(1);
  recordTrace(now, reportId, data, len, false);
  if (len == 0 || len > sizeof(RawReport::data)) {
    g_rxBadLen.fetch_add(1);
    return;
  }
  if (!g_reports || !data) return;
  RawReport r;
  r.atMs = now;
  r.len = static_cast<uint8_t>(len);
  r.answer = false;
  memcpy(r.data, data, len);
  g_lastReportMs.store(r.atMs);
  if (xQueueSend(g_reports, &r, 0) != pdTRUE) {
    g_overflow.store(true);
    g_rxOverflow.fetch_add(1);
  } else {
    hw::notifyInput();
  }
}

void onAnswer(uint8_t reportId, const uint8_t* data, size_t len) {
  // Also on the NimBLE host task. An answer that cannot be queued is simply
  // lost: it is asked for again in a moment.
  const uint32_t now = millis();
  g_rxAnswer.fetch_add(1);
  recordTrace(now, reportId, data, len, true);
  if (!g_reports || !data || len == 0 || len > sizeof(RawReport::data)) return;
  RawReport r;
  r.atMs = now;
  r.len = static_cast<uint8_t>(len);
  r.answer = true;
  memcpy(r.data, data, len);
  xQueueSend(g_reports, &r, 0);
}

void onScanResult() { hw::notifyInput(); }

}  // namespace

bool begin(const char* priorityAddr) {
  if (!g_reports) g_reports = xQueueCreate(kQueueLen, sizeof(RawReport));
  if (!g_reports) return false;
  BleHid.setReportTap(onReport);
  BleHid.setAnswerTap(onAnswer);
  BleHid.setScanTap(onScanResult);
  bool ok = BleHid.begin("XType");
  if (!ok) {
    // Give the shared 2.4 GHz RF/PHY a moment after Wi-Fi teardown and retry once.
    delay(200);
    ok = BleHid.begin("XType");
  }
  hw::setBleActive(ok);
  if (ok && hasPairedDevices()) {
    const bool hasPriority = priorityAddr && *priorityAddr;
    BleHid.armBondedReconnect(hasPriority ? freeink::PickPolicy::Priority : freeink::PickPolicy::First,
                              hasPriority ? priorityAddr : nullptr);
  }
  return ok;
}

bool end() {
  if (!BleHid.isRunning() && !BleHid.isStopping()) {
    hw::setBleActive(false);
    return true;
  }
  const bool done = BleHid.end(1000);
  if (done) {
    hw::setBleActive(false);
    if (g_reports) xQueueReset(g_reports);
    g_decoder.reset();
    g_wasConnected = false;
  }
  return done;
}

bool running() { return BleHid.isRunning(); }

bool hasPairedDevices() {
  freeink::PairedHidDevice dev{};
  return BleHid.firstSavedBond(dev);
}

bool g_keyLog = false;

void poll() {
  if (!BleHid.isRunning()) return;
  BleHid.poll();

  const bool nowConnected = BleHid.isConnected();
  if (g_wasConnected && !nowConnected) g_disconnects.fetch_add(1);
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
    if (g_keyLog) {
      Serial.printf("[hid] %s", r.answer ? "answer" : "report");
      for (size_t i = 0; i < r.len; ++i) Serial.printf(" %02x", r.data[i]);
      Serial.println();
    }
    if (!r.answer) {
      g_decoder.feed(r.data, r.len, r.atMs);
      continue;
    }
    const uint8_t held = g_decoder.repeatingUsage();
    if (!held) continue;
    if (xcore::HidKeyboard::reportHasKey(r.data, r.len, held)) {
      g_answersCurrent = true;
    } else if (g_answersCurrent || xcore::HidKeyboard::reportHasAnyKey(r.data, r.len)) {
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

void dumpTrace() {
  TraceEntry entries[kTraceLen];
  int head = 0;
  int count = 0;
  portENTER_CRITICAL(&g_traceMux);
  memcpy(entries, g_trace, sizeof(entries));
  head = g_traceHead;
  count = g_traceCount;
  portEXIT_CRITICAL(&g_traceMux);

  const uint32_t now = millis();
  const uint32_t lastRx = g_lastReportMs.load();
  const uint8_t* prev = g_decoder.heldKeys();
  const char* kbName = BleHid.isConnected() ? BleHid.connectedName() : "";
  freeink::PairedHidDevice saved{};
  if ((!kbName || !kbName[0]) && BleHid.firstSavedBond(saved)) kbName = saved.name;
  Serial.printf("[kb] connected=%d name='%s' rx_notify=%u rx_answer=%u bad_len=%u overflow=%u disconnects=%u "
                "last_rx_ago=%u ms\n",
                BleHid.isConnected() ? 1 : 0, kbName ? kbName : "",
                static_cast<unsigned>(g_rxNotify.load()), static_cast<unsigned>(g_rxAnswer.load()),
                static_cast<unsigned>(g_rxBadLen.load()), static_cast<unsigned>(g_rxOverflow.load()),
                static_cast<unsigned>(g_disconnects.load()), lastRx ? static_cast<unsigned>(now - lastRx) : 0u);
  Serial.printf("[kb] decoder mods=0x%02x prev=%02x %02x %02x %02x %02x %02x repeat=0x%02x\n",
                g_decoder.modifiers(), prev[0], prev[1], prev[2], prev[3], prev[4], prev[5],
                g_decoder.repeatingUsage());
  const int start = (head - count + kTraceLen) % kTraceLen;
  for (int i = 0; i < count; ++i) {
    const TraceEntry& e = entries[(start + i) % kTraceLen];
    const uint32_t ago = now - e.atMs;
    Serial.printf("[kb] -%u ms %c id=%u len=%u:", static_cast<unsigned>(ago), e.answer ? 'A' : 'N', e.reportId,
                  e.len);
    const size_t n = e.len < sizeof(e.data) ? e.len : sizeof(e.data);
    for (size_t j = 0; j < n; ++j) Serial.printf(" %02x", e.data[j]);
    Serial.println();
  }
}

bool reconnect() {
  if (!BleHid.isRunning() || !BleHid.isConnected()) return false;
  char addr[24] = {0};
  strncpy(addr, BleHid.connectedAddr(), sizeof(addr) - 1);
  if (!addr[0]) return false;
  BleHid.disconnect();
  const uint32_t deadline = millis() + 500;
  while (BleHid.isConnected() && static_cast<int32_t>(millis() - deadline) < 0) delay(10);
  return BleHid.connect(addr);
}

bool pop(xcore::KeyEvent& ev) {
  if (!g_decoder.pop(ev)) return false;
  if (g_keyLog) {
    Serial.printf("[key] key=%d ch=%d cp=U+%04X%s%s%s%s\n", static_cast<int>(ev.key), static_cast<int>(ev.ch),
                  static_cast<unsigned>(ev.cp), ev.ctrl ? " ctrl" : "", ev.shift ? " shift" : "", ev.alt ? " alt" : "", ev.repeat ? " repeat" : "");
  }
  return true;
}

void setKeyLog(bool on) { g_keyLog = on; }

void cancelRepeat() {
  g_decoder.cancelRepeat();
  g_heldOff = false;
}

bool connected() { return BleHid.isRunning() && BleHid.isConnected(); }

const char* connectedName() { return connected() ? BleHid.connectedName() : ""; }

const char* connectedAddr() { return connected() ? BleHid.connectedAddr() : ""; }

bool capsLock() { return g_decoder.capsLock(); }

void setLayout(int index) { g_decoder.setLayout(index); }
int layout() { return g_decoder.layout(); }

}  // namespace keyboard
