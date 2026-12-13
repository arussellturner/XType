#include "xcore/ViMode.h"

namespace xcore {

const char* ViMode::modeName() const {
  switch (mode_) {
    case Mode::Normal: return "NORMAL";
    case Mode::Insert: return "INSERT";
    case Mode::Visual: return "VISUAL";
  }
  return "NORMAL";
}

void ViMode::reset(Mode m) {
  mode_ = m;
  clearPending();
}

void ViMode::clearPending() {
  pendingOp_ = 0;
  count_ = 0;
}

int ViMode::takeCount() {
  const int n = count_ > 0 ? count_ : 1;
  count_ = 0;
  return n;
}

bool ViMode::applyMotion(char m, Editor& ed, bool select) {
  switch (m) {
    case 'h': ed.left(select); return true;
    case 'l': ed.right(select); return true;
    case 'j': ed.down(select); return true;
    case 'k': ed.up(select); return true;
    case 'w': ed.wordRight(select); return true;
    case 'b': ed.wordLeft(select); return true;
    case '0':
    case '^': ed.lineStart(select); return true;
    case '$': ed.lineEnd(select); return true;
    case 'G': ed.docEnd(select); return true;
    default: return false;
  }
}

ViMode::Result ViMode::handleKey(const KeyEvent& ev, Editor& ed, std::string& clipboard) {
  Result res;

  // Let Ctrl/Alt shortcuts (Ctrl+S, Ctrl+L, Ctrl+M, etc.) pass through to App.
  if (ev.ctrl || ev.alt) return res;

  if (mode_ == Mode::Insert) {
    if (ev.key == Key::Escape) {
      mode_ = Mode::Normal;
      clearPending();
      res.handled = true;
    }
    return res;
  }

  // Normal or Visual mode.
  if (ev.key == Key::Escape) {
    if (mode_ == Mode::Visual) ed.clearSelection();
    mode_ = Mode::Normal;
    clearPending();
    res.handled = true;
    return res;
  }

  // Arrow keys work as motions in Normal and Visual modes.
  if (ev.key == Key::Left || ev.key == Key::Right || ev.key == Key::Up || ev.key == Key::Down) {
    const bool sel = (mode_ == Mode::Visual);
    const int n = takeCount();
    clearPending();
    for (int i = 0; i < n; ++i) {
      if (ev.key == Key::Left) ed.left(sel);
      else if (ev.key == Key::Right) ed.right(sel);
      else if (ev.key == Key::Up) ed.up(sel);
      else ed.down(sel);
    }
    res.handled = true;
    return res;
  }

  if (ev.key != Key::Char) {
    res.handled = true;  // swallow unhandled non-char keys in Normal/Visual
    return res;
  }

  const char ch = static_cast<char>(ev.ch);
  res.handled = true;

  // Numeric count prefix (1-9 starts, 0 extends).
  if ((ch >= '1' && ch <= '9') || (ch == '0' && count_ > 0)) {
    if (count_ < 1000) count_ = count_ * 10 + (ch - '0');
    return res;
  }

  // Handle pending 'g' (gg -> docStart).
  if (pendingOp_ == 'g') {
    pendingOp_ = 0;
    count_ = 0;
    if (ch == 'g') ed.docStart(mode_ == Mode::Visual);
    return res;
  }

  if (mode_ == Mode::Visual) {
    if (ch == 'v') {
      ed.clearSelection();
      mode_ = Mode::Normal;
      clearPending();
      return res;
    }
    if (ch == 'g') {
      pendingOp_ = 'g';
      return res;
    }
    if (ch == 'd' || ch == 'x' || ch == 'c') {
      if (ed.hasSelection()) {
        clipboard = ed.selectedText();
        res.edited = ed.del();
      }
      ed.clearSelection();
      mode_ = (ch == 'c') ? Mode::Insert : Mode::Normal;
      clearPending();
      return res;
    }
    if (ch == 'y') {
      if (ed.hasSelection()) clipboard = ed.selectedText();
      ed.clearSelection();
      mode_ = Mode::Normal;
      clearPending();
      return res;
    }
    const int n = takeCount();
    for (int i = 0; i < n; ++i) {
      if (!applyMotion(ch, ed, true)) break;
    }
    return res;
  }

  // Normal mode with pending operator ('d', 'c', 'y').
  if (pendingOp_ != 0) {
    const char op = pendingOp_;
    pendingOp_ = 0;
    const int n = takeCount();
    if (ch == op) {
      // Linewise dd / yy / cc
      ed.lineStart(false);
      for (int i = 0; i < n; ++i) {
        ed.lineEnd(true);
        if (i + 1 < n) ed.right(true);
      }
      if (ed.hasSelection()) clipboard = ed.selectedText();
      if (op == 'd' || op == 'c') {
        res.edited = ed.del();
        if (op == 'd') ed.del();  // remove trailing newline if present
      } else {
        ed.clearSelection();
      }
      if (op == 'c') mode_ = Mode::Insert;
      return res;
    }
    for (int i = 0; i < n; ++i) {
      if (!applyMotion(ch, ed, true)) {
        ed.clearSelection();
        return res;
      }
    }
    if (ed.hasSelection()) clipboard = ed.selectedText();
    if (op == 'd' || op == 'c') res.edited = ed.del();
    else ed.clearSelection();
    if (op == 'c') mode_ = Mode::Insert;
    return res;
  }

  // Normal mode top-level commands.
  if (ch == 'g') {
    pendingOp_ = 'g';
    return res;
  }
  if (ch == 'd' || ch == 'c' || ch == 'y') {
    pendingOp_ = ch;
    return res;
  }

  const int n = takeCount();
  switch (ch) {
    case 'i':
      mode_ = Mode::Insert;
      break;
    case 'a':
      ed.right(false);
      mode_ = Mode::Insert;
      break;
    case 'I':
      ed.lineStart(false);
      mode_ = Mode::Insert;
      break;
    case 'A':
      ed.lineEnd(false);
      mode_ = Mode::Insert;
      break;
    case 'o':
      ed.lineEnd(false);
      res.edited = ed.type("\n", 1);
      res.full = !res.edited;
      if (res.edited) mode_ = Mode::Insert;
      break;
    case 'O':
      ed.lineStart(false);
      res.edited = ed.type("\n", 1);
      res.full = !res.edited;
      if (res.edited) {
        ed.up(false);
        mode_ = Mode::Insert;
      }
      break;
    case 'v':
      mode_ = Mode::Visual;
      break;
    case 'x':
      for (int i = 0; i < n; ++i) {
        if (ed.del()) res.edited = true;
      }
      break;
    case 'X':
      for (int i = 0; i < n; ++i) {
        if (ed.backspace()) res.edited = true;
      }
      break;
    case 'u':
      for (int i = 0; i < n; ++i) {
        if (ed.undo()) res.edited = true;
      }
      break;
    case 'p':
      if (!clipboard.empty()) {
        ed.right(false);
        res.edited = ed.paste(clipboard.data(), clipboard.size());
        res.full = !res.edited;
      }
      break;
    case 'P':
      if (!clipboard.empty()) {
        res.edited = ed.paste(clipboard.data(), clipboard.size());
        res.full = !res.edited;
      }
      break;
    default:
      for (int i = 0; i < n; ++i) {
        if (!applyMotion(ch, ed, false)) break;
      }
      break;
  }
  return res;
}

}  // namespace xcore
