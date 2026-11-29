// Touch-friendly 4-row onscreen keyboard for capacitive displays (X4 Pro).
// Pure drawing + hit-testing over Canvas; works in all four orientations and
// covers the full printable ASCII range (letters, digits, and symbols).
#pragma once
#include <cstdint>

#include "xcore/Canvas.h"

namespace xcore::ui {

enum class OskAction : uint8_t {
  None,
  Char,
  Backspace,
  Enter,
  Tab,
  Left,
  Right,
  Hide,
  StateChanged,  // shift/caps or symbol layer changed without emitting a character
};

struct OskResult {
  OskAction action = OskAction::None;
  char ch = 0;
};

class TouchKeyboard {
 public:
  enum class Layer : uint8_t { Letters, Numbers, Symbols };
  enum class Shift : uint8_t { Off, Once, Caps };

  void reset();
  Layer layer() const { return layer_; }
  Shift shift() const { return shift_; }
  void setLayer(Layer l) { layer_ = l; }
  void setShift(Shift s) { shift_ = s; }

  int height(const Canvas& c) const;
  int top(const Canvas& c) const { return c.height() - height(c); }

  void draw(Canvas& c) const;
  OskResult hitTest(const Canvas& c, int x, int y);

 private:
  Layer layer_ = Layer::Letters;
  Shift shift_ = Shift::Off;
};

}  // namespace xcore::ui
