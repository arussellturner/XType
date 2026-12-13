#pragma once

#include <string>

#include "xcore/Editor.h"
#include "xcore/HidKeyboard.h"

namespace xcore {

// Modal Vi key handler layered over Editor.
// When disabled or in Insert mode (for non-Escape keys), handleKey() returns
// handled=false so the host app's normal key bindings run unchanged.
class ViMode {
 public:
  enum class Mode { Normal, Insert, Visual };

  struct Result {
    bool handled = false;
    bool edited = false;
    bool full = false;
  };

  Mode mode() const { return mode_; }
  const char* modeName() const;
  void reset(Mode m = Mode::Normal);

  Result handleKey(const KeyEvent& ev, Editor& ed, std::string& clipboard);

 private:
  Mode mode_ = Mode::Normal;
  char pendingOp_ = 0;  // 'd', 'c', 'y', 'g', or 0
  int count_ = 0;

  int takeCount();
  void clearPending();
  bool applyMotion(char m, Editor& ed, bool select);
};

}  // namespace xcore
