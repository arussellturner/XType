#include "xcore/HidKeyboard.h"

#include <cstring>

#include "xcore/Font.h"
#include "xcore/KeyLayout.h"

namespace xcore {

namespace {

// Keypad usages 0x54..0x63 (NumLock assumed on).
constexpr char kKeypad[] = {'/', '*', '-', '+', 0 /*Enter*/, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '.'};

constexpr uint8_t kUsageCapsLock = 0x39;
constexpr uint8_t kModCtrl = 0x11;
constexpr uint8_t kModShift = 0x22;
constexpr uint8_t kModAlt = 0x44;
constexpr uint8_t kModGui = 0x88;
constexpr uint8_t kModLeftAlt = 0x04;
constexpr uint8_t kModRightAlt = 0x40;

void setChar(KeyEvent& ev, uint16_t cp) {
  ev.key = Key::Char;
  ev.cp = cp;
  ev.ch = cp < 0x80 ? static_cast<char>(cp) : 0;
}

// The character a shortcut is matched on (Ctrl+S, Ctrl+Shift+1): the letter or
// sign the key types unshifted in this layout, so that Ctrl+Z is the key marked
// Z on a German keyboard and Ctrl+A the key marked A on a French one.
char shortcutChar(const KeyLayout& lay, int row, uint8_t usage) {
  // The digit keys count as their digits everywhere, also where the digits
  // need Shift (French) or the keys type letters (Czech).
  if (usage >= 0x1E && usage <= 0x27) return "1234567890"[usage - 0x1E];
  uint16_t c = lay.keys[row][kLevelBase];
  if (c >= 'A' && c <= 'Z') c = static_cast<uint16_t>(c - 'A' + 'a');
  if (c == '+') c = '=';  // the shortcut for "larger" is Ctrl with the = / + key
  if (c > 0x20 && c < 0x7F) return static_cast<char>(c);
  // The key types no plain character of its own here (an accented letter, a
  // dead key): it counts as the key in the same place of a US keyboard.
  const uint16_t us = keyLayout(0).keys[row][kLevelBase];
  return us < 0x7F ? static_cast<char>(us) : 0;
}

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
  dead_ = 0;
  // Caps Lock is a toggle the user set deliberately; keep it across reconnects.
}

void HidKeyboard::setLayout(int index) {
  layout_ = (index >= 0 && index < keyLayoutCount()) ? index : 0;
  dead_ = 0;
}

size_t keyEventUtf8(const KeyEvent& ev, char out[4]) {
  if (ev.key != Key::Char) return 0;
  const uint32_t cp = ev.cp ? ev.cp : static_cast<uint8_t>(ev.ch);
  if (cp == 0) return 0;
  return utf8Put(cp, out);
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

bool HidKeyboard::translate(uint8_t usage, uint8_t mods, KeyEvent& ev, uint16_t* deadOut) const {
  if (deadOut) *deadOut = 0;
  const KeyLayout& lay = keyLayout(layout_);
  ev = KeyEvent{};
  ev.ctrl = mods & (kModCtrl | kModGui);
  // On layouts with AltGr, Right Alt is the third-level shift, never a
  // shortcut modifier (Left Alt remains a shortcut modifier).
  ev.alt = mods & (lay.altGr ? kModLeftAlt : kModAlt);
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
  const int row = layoutKeyIndex(usage);
  if (row >= 0) {
    const uint16_t* cells = lay.keys[row];
    // AltGr is Right Alt, or Ctrl and Alt together (as Windows has it). On
    // layouts with AltGr it selects the third-level character and never falls
    // through to fire a Ctrl/Alt shortcut when a key has no third character.
    const bool rightAlt = mods & kModRightAlt;
    const bool ctrlAlt = (mods & kModCtrl) && (mods & kModLeftAlt);
    if (lay.altGr && (rightAlt || ctrlAlt) && !(mods & kModGui)) {
      const uint16_t cell = cells[ev.shift ? kLevelAltGrShift : kLevelAltGr];
      if (!cell) return false;
      ev.ctrl = false;
      ev.alt = false;
      if (isDeadKey(cell)) {
        if (deadOut) *deadOut = cell;
        return false;
      }
      setChar(ev, cell);
      return true;
    }
    if (ev.ctrl || ev.alt) {
      // Shortcuts are matched on the unshifted key so Ctrl+S works with Caps Lock on.
      const char c = shortcutChar(lay, row, usage);
      if (c == 0) return false;
      setChar(ev, static_cast<uint8_t>(c));
      return true;
    }
    // Caps Lock: the layout says what it does to each key (letters only on a
    // US keyboard, where Shift then gives lowercase again; the digits too on a
    // French one).
    const uint16_t cell = cells[(caps_ ? kLevelCaps : kLevelBase) + (ev.shift ? 1 : 0)];
    if (isDeadKey(cell)) {
      if (deadOut) *deadOut = cell;
      return false;
    }
    if (cell == 0) return false;
    setChar(ev, cell);
    return true;
  }
  if (usage >= 0x54 && usage <= 0x63) {
    const char ch = kKeypad[usage - 0x54];
    if (ch == 0) return false;
    setChar(ev, static_cast<uint8_t>(ch));
    return true;
  }
  return false;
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
    uint16_t dead = 0;
    const bool typed = translate(usage, mods, ev, &dead);
    if (dead) {
      // A dead key types nothing yet: its accent goes on the next letter. Two
      // in a row type both accents on their own.
      if (dead_) {
        const uint16_t both[2] = {dead_, dead};
        for (const uint16_t d : both) {
          const uint16_t alone = deadKeySpacing(d);
          if (!alone) continue;
          KeyEvent accent;
          setChar(accent, alone);
          push(accent);
        }
        dead_ = 0;
      } else {
        dead_ = dead;
      }
      repeatUsage_ = 0;
      continue;
    }
    if (!typed) continue;
    if (dead_) {
      const uint16_t held = dead_;
      dead_ = 0;
      if (ev.key == Key::Char && !ev.ctrl && !ev.alt) {
        const uint16_t made = deadKeyCompose(held, ev.cp);
        const uint16_t alone = deadKeySpacing(held);
        if (made) {
          setChar(ev, made);  // "^" then "e": "ê"
        } else if (ev.cp == ' ') {
          if (!alone) continue;
          setChar(ev, alone);  // then a space: the accent on its own
        } else if (alone) {
          KeyEvent accent = ev;  // a letter that takes no such accent: both, one after the other
          setChar(accent, alone);
          push(accent);
        }
      } else if (ev.key == Key::Backspace) {
        // Takes back the accent, and nothing else.
        repeatUsage_ = 0;
        continue;
      }
      // Any other key: the accent is forgotten.
    }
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
