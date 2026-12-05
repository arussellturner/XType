#include "xcore/HidKeyboard.h"

#include <cstring>

namespace xcore {

namespace {

// HID keyboard usages 0x04..0x38 on a US layout.
constexpr char kBase[] = {
    'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'i', 'j', 'k', 'l', 'm', 'n', 'o', 'p', 'q', 'r', 's', 't',
    'u', 'v', 'w', 'x', 'y', 'z', '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', 0 /*Enter*/, 0 /*Esc*/,
    0 /*Backspace*/, 0 /*Tab*/, ' ', '-', '=', '[', ']', '\\', 0 /*non-US #*/, ';', '\'', '`', ',', '.', '/'};
constexpr char kShift[] = {
    'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T',
    'U', 'V', 'W', 'X', 'Y', 'Z', '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', 0, 0,
    0, 0, ' ', '_', '+', '{', '}', '|', 0, ':', '"', '~', '<', '>', '?'};
static_assert(sizeof(kBase) == 0x39 - 0x04, "usage table must cover 0x04..0x38");
static_assert(sizeof(kShift) == sizeof(kBase), "tables must match");

// Keypad usages 0x54..0x63 (NumLock assumed on).
constexpr char kKeypad[] = {'/', '*', '-', '+', 0 /*Enter*/, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '.'};

constexpr uint8_t kUsageCapsLock = 0x39;
constexpr uint8_t kModCtrl = 0x11;
constexpr uint8_t kModShift = 0x22;
constexpr uint8_t kModAlt = 0x44;
constexpr uint8_t kModGui = 0x88;

bool isErrorCode(uint8_t usage) { return usage >= 0x01 && usage <= 0x03; }

bool isRepeatableKey(Key key) {
  switch (key) {
    case Key::Backspace:
    case Key::Delete:
    case Key::Left:
    case Key::Right:
    case Key::Up:
    case Key::Down:
    case Key::PageUp:
    case Key::PageDown:
      return true;
    default:
      return false;
  }
}

bool contains(const uint8_t keys[6], uint8_t usage) {
  for (int i = 0; i < 6; ++i) {
    if (keys[i] == usage) return true;
  }
  return false;
}

// Finds the modifier byte and the six key slots of a keyboard report. False for
// reports of any other shape (media keys, mouse reports, ...).
bool splitReport(const uint8_t* data, size_t len, uint8_t& mods, const uint8_t*& keys) {
  if (!data) return false;
  if (len == 8) {  // [mods][reserved][6 keys]
    mods = data[0];
    keys = data + 2;
  } else if (len == 9) {  // [report id][mods][reserved][6 keys]
    mods = data[1];
    keys = data + 3;
  } else if (len == 7) {  // [mods][6 keys]
    mods = data[0];
    keys = data + 1;
  } else {
    return false;
  }
  return true;
}

}  // namespace

bool HidKeyboard::reportHasKey(const uint8_t* data, size_t len, uint8_t usage) {
  uint8_t mods;
  const uint8_t* keys;
  return usage != 0 && splitReport(data, len, mods, keys) && contains(keys, usage);
}

bool HidKeyboard::reportHasAnyKey(const uint8_t* data, size_t len) {
  uint8_t mods;
  const uint8_t* keys;
  if (!splitReport(data, len, mods, keys)) return false;
  for (int i = 0; i < 6; ++i) {
    if (keys[i] != 0) return true;
  }
  return false;
}

void HidKeyboard::purgeRepeats() {
  if (tail_ == head_) return;
  int write = tail_;
  for (int idx = tail_; idx != head_; idx = (idx + 1) % kQueueLen) {
    if (queue_[idx].repeat) continue;
    queue_[write] = queue_[idx];
    write = (write + 1) % kQueueLen;
  }
  head_ = write;
}

void HidKeyboard::cancelRepeat() {
  repeatUsage_ = 0;
  purgeRepeats();
}

void HidKeyboard::holdRepeat(uint32_t nowMs) {
  if (!repeatUsage_) return;
  // Only ever later: a key held off before its first repeat still waits out the delay.
  const uint32_t next = nowMs + kRepeatIntervalMs;
  if (static_cast<int32_t>(next - repeatNextMs_) > 0) repeatNextMs_ = next;
}

void HidKeyboard::reset() {
  std::memset(prev_, 0, sizeof(prev_));
  mods_ = 0;
  repeatUsage_ = 0;
  head_ = tail_ = 0;
  // Caps Lock is a toggle the user set deliberately; keep it across reconnects.
}

bool HidKeyboard::anyKeyHeld() const {
  for (int i = 0; i < 6; ++i) {
    if (prev_[i]) return true;
  }
  return false;
}

void HidKeyboard::push(const KeyEvent& ev) {
  const int next = (head_ + 1) % kQueueLen;
  if (next == tail_) return;  // full: drop the newest rather than corrupt the queue
  queue_[head_] = ev;
  head_ = next;
}

bool HidKeyboard::pop(KeyEvent& out) {
  if (tail_ == head_) return false;
  out = queue_[tail_];
  tail_ = (tail_ + 1) % kQueueLen;
  return true;
}

bool HidKeyboard::translate(uint8_t usage, uint8_t mods, KeyEvent& ev) const {
  ev = KeyEvent{};
  ev.ctrl = mods & (kModCtrl | kModGui);
  ev.alt = mods & kModAlt;
  ev.shift = mods & kModShift;
  switch (usage) {
    case 0x28:
    case 0x58:
      ev.key = Key::Enter;
      return true;
    case 0x29:
      ev.key = Key::Escape;
      return true;
    case 0x2A:
      ev.key = Key::Backspace;
      return true;
    case 0x2B:
      ev.key = Key::Tab;
      return true;
    case 0x4C:
      ev.key = Key::Delete;
      return true;
    case 0x4A:
      ev.key = Key::Home;
      return true;
    case 0x4B:
      ev.key = Key::PageUp;
      return true;
    case 0x4D:
      ev.key = Key::End;
      return true;
    case 0x4E:
      ev.key = Key::PageDown;
      return true;
    case 0x4F:
      ev.key = Key::Right;
      return true;
    case 0x50:
      ev.key = Key::Left;
      return true;
    case 0x51:
      ev.key = Key::Down;
      return true;
    case 0x52:
      ev.key = Key::Up;
      return true;
    default:
      break;
  }
  char ch = 0;
  if (usage >= 0x04 && usage <= 0x38) {
    const int i = usage - 0x04;
    const bool letter = usage <= 0x1D;
    // Caps Lock affects letters only; Shift then gives lowercase again.
    const bool upper = letter ? (ev.shift != caps_) : ev.shift;
    ch = upper ? kShift[i] : kBase[i];
    // Shortcuts are matched on the unshifted key so Ctrl+S works with Caps Lock on.
    if (ev.ctrl || ev.alt) ch = kBase[i];
  } else if (usage >= 0x54 && usage <= 0x63) {
    ch = kKeypad[usage - 0x54];
  }
  if (ch == 0) return false;
  ev.key = Key::Char;
  ev.ch = ch;
  return true;
}

void HidKeyboard::feed(const uint8_t* data, size_t len, uint32_t nowMs) {
  uint8_t mods;
  const uint8_t* keys;
  if (!splitReport(data, len, mods, keys)) return;
  // Rollover overflow: the keyboard cannot report its real state. Keep ours.
  for (int i = 0; i < 6; ++i) {
    if (isErrorCode(keys[i])) return;
  }

  // Some keyboards put modifier keys (Left Ctrl 0xE0 .. Right GUI 0xE7) in the
  // key slots instead of (or in addition to) the modifier byte. Fold them into
  // `mods` so Cmd/Ctrl/Alt work consistently across every BLE keyboard.
  for (int i = 0; i < 6; ++i) {
    if (keys[i] >= 0xE0 && keys[i] <= 0xE7) mods |= static_cast<uint8_t>(1u << (keys[i] - 0xE0));
  }

  if (std::memcmp(prev_, keys, sizeof(prev_)) != 0 || mods != mods_) purgeRepeats();
  mods_ = mods;
  // Some keyboards report a key that is not pressed when a modifier and an
  // arrow key go down together (a "ghost" from the key matrix; seen: Ctrl+Left
  // arriving as L and Left, Ctrl+Right as Page Up and Right). The ghost comes in
  // the very report that brings the arrow. So when, with a modifier held, one
  // report brings an arrow key and other new keys with it, only the arrow
  // counts. The others are still remembered as down, so they are not taken as
  // presses later either.
  auto isArrow = [](uint8_t usage) { return usage >= 0x4F && usage <= 0x52; };
  auto isModUsage = [](uint8_t usage) { return usage >= 0xE0 && usage <= 0xE7; };
  bool newArrow = false;
  int newKeys = 0;
  for (int i = 0; i < 6; ++i) {
    if (keys[i] == 0 || isModUsage(keys[i]) || contains(prev_, keys[i])) continue;
    ++newKeys;
    if (isArrow(keys[i])) newArrow = true;
  }
  const bool arrowsOnly = mods != 0 && newArrow && newKeys > 1;
  for (int i = 0; i < 6; ++i) {
    const uint8_t usage = keys[i];
    if (usage == 0 || isModUsage(usage) || contains(prev_, usage)) continue;
    if (arrowsOnly && !isArrow(usage)) continue;
    if (usage == kUsageCapsLock) {
      caps_ = !caps_;
      continue;
    }
    KeyEvent ev;
    if (!translate(usage, mods, ev)) continue;
    push(ev);
    // Only navigation/erase keys auto-repeat; printable characters never
    // auto-repeat so a missed key-up notification can never spam text.
    if (!isRepeatableKey(ev.key) || (ev.key == Key::Char && (ev.ctrl || ev.alt))) {
      repeatUsage_ = 0;
    } else {
      repeatUsage_ = usage;
      repeatStartMs_ = nowMs;
      repeatNextMs_ = nowMs + kRepeatDelayMs;
    }
  }
  if (repeatUsage_ && !contains(keys, repeatUsage_)) repeatUsage_ = 0;  // released
  std::memcpy(prev_, keys, sizeof(prev_));
}

void HidKeyboard::tick(uint32_t nowMs) {
  if (!repeatUsage_) return;
  if (nowMs - repeatStartMs_ > kRepeatMaxMs) {
    repeatUsage_ = 0;
    return;
  }
  // Signed distance so millis() wrap-around is harmless.
  if (static_cast<int32_t>(nowMs - repeatNextMs_) < 0) return;
  // Never stack repeats behind unconsumed keys, and never burst multiple repeats.
  if (head_ != tail_) {
    repeatNextMs_ = nowMs + kRepeatIntervalMs;
    return;
  }
  KeyEvent ev;
  if (!translate(repeatUsage_, mods_, ev) || !isRepeatableKey(ev.key) || (ev.key == Key::Char && (ev.ctrl || ev.alt))) {
    repeatUsage_ = 0;
    return;
  }
  ev.repeat = true;
  push(ev);
  repeatNextMs_ = nowMs + kRepeatIntervalMs;
}

}  // namespace xcore
