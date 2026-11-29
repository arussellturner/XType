#include "xcore/TouchKeyboard.h"

#include <cctype>
#include <cstring>

#include "xcore/Ui.h"

namespace xcore::ui {
namespace {

enum class KeyKind : uint8_t {
  Char,
  Shift,
  Backspace,
  ToNumbers,
  ToSymbols,
  ToLetters,
  Space,
  Enter,
  Left,
  Right,
  Tab,
  Hide,
};

struct OskKey {
  KeyKind kind;
  char ch;
  const char* label;
  int weight;
};

constexpr int kRowCount = 4;
constexpr int kMaxKeysPerRow = 10;

struct OskRow {
  int count;
  int sideInsetWeight;  // extra half-key padding on left/right (total weight stays 100)
  OskKey keys[kMaxKeysPerRow];
};

constexpr OskKey chKey(char c) { return {KeyKind::Char, c, nullptr, 10}; }

const OskRow kLettersRows[kRowCount] = {
    {10, 0, {chKey('q'), chKey('w'), chKey('e'), chKey('r'), chKey('t'), chKey('y'), chKey('u'), chKey('i'), chKey('o'), chKey('p')}},
    {9, 5, {chKey('a'), chKey('s'), chKey('d'), chKey('f'), chKey('g'), chKey('h'), chKey('j'), chKey('k'), chKey('l')}},
    {9, 0, {{KeyKind::Shift, 0, nullptr, 15}, chKey('z'), chKey('x'), chKey('c'), chKey('v'), chKey('b'), chKey('n'), chKey('m'), {KeyKind::Backspace, 0, nullptr, 15}}},
    {6, 0, {{KeyKind::ToNumbers, 0, "123", 16}, chKey(','), {KeyKind::Space, ' ', "Space", 36}, chKey('.'), {KeyKind::Enter, 0, nullptr, 16}, {KeyKind::Hide, 0, nullptr, 12}}},
};

const OskRow kNumbersRows[kRowCount] = {
    {10, 0, {chKey('1'), chKey('2'), chKey('3'), chKey('4'), chKey('5'), chKey('6'), chKey('7'), chKey('8'), chKey('9'), chKey('0')}},
    {10, 0, {chKey('-'), chKey('/'), chKey(':'), chKey(';'), chKey('('), chKey(')'), chKey('$'), chKey('&'), chKey('@'), chKey('"')}},
    {9, 0, {{KeyKind::ToSymbols, 0, "#+=", 15}, chKey('.'), chKey(','), chKey('?'), chKey('!'), chKey('\''), chKey('#'), chKey('*'), {KeyKind::Backspace, 0, nullptr, 15}}},
    {6, 0, {{KeyKind::ToLetters, 0, "ABC", 16}, {KeyKind::Left, 0, nullptr, 10}, {KeyKind::Space, ' ', "Space", 36}, {KeyKind::Right, 0, nullptr, 10}, {KeyKind::Enter, 0, nullptr, 16}, {KeyKind::Hide, 0, nullptr, 12}}},
};

const OskRow kSymbolsRows[kRowCount] = {
    {10, 0, {chKey('['), chKey(']'), chKey('{'), chKey('}'), chKey('#'), chKey('%'), chKey('^'), chKey('*'), chKey('+'), chKey('=')}},
    {10, 0, {chKey('_'), chKey('\\'), chKey('|'), chKey('~'), chKey('<'), chKey('>'), chKey('`'), chKey('!'), chKey('?'), chKey('"')}},
    {9, 0, {{KeyKind::ToNumbers, 0, "123", 15}, chKey('.'), chKey(','), chKey(';'), chKey(':'), chKey('\''), chKey('@'), chKey('$'), {KeyKind::Backspace, 0, nullptr, 15}}},
    {6, 0, {{KeyKind::ToLetters, 0, "ABC", 16}, {KeyKind::Tab, 0, "Tab", 10}, {KeyKind::Space, ' ', "Space", 36}, chKey('_'), {KeyKind::Enter, 0, nullptr, 16}, {KeyKind::Hide, 0, nullptr, 12}}},
};

const OskRow* rowsFor(TouchKeyboard::Layer layer) {
  switch (layer) {
    case TouchKeyboard::Layer::Letters:
      return kLettersRows;
    case TouchKeyboard::Layer::Numbers:
      return kNumbersRows;
    case TouchKeyboard::Layer::Symbols:
      return kSymbolsRows;
  }
  return kLettersRows;
}

struct Metrics {
  int padX;
  int topPad;
  int botPad;
  int rowH;
  int gapY;
  int gapX;
};

Metrics metricsFor(const Canvas& c) {
  if (c.isPortrait()) return {6, 6, 6, 63, 6, 4};
  return {8, 6, 6, 50, 5, 5};
}

struct KeyRect {
  int x;
  int y;
  int w;
  int h;
  const OskKey* key;
};

int computeRowRects(const Canvas& c, TouchKeyboard::Layer layer, int row, int kbTop, KeyRect out[kMaxKeysPerRow]) {
  const Metrics m = metricsFor(c);
  const OskRow& r = rowsFor(layer)[row];
  const int y = kbTop + 1 + m.topPad + row * (m.rowH + m.gapY);
  const int usableW = c.width() - 2 * m.padX;
  const int gapsW = (r.count - 1) * m.gapX;
  const int totalKeyW = usableW - gapsW;

  // sideInsetWeight is applied equally before the first and after the last key (out of 100 total weight).
  const int insetPx = (totalKeyW * r.sideInsetWeight) / 100;
  const int rowKeySpace = totalKeyW - 2 * insetPx;
  int rowWeight = 0;
  for (int i = 0; i < r.count; ++i) rowWeight += r.keys[i].weight;

  int x = m.padX + insetPx;
  int remW = rowKeySpace;
  int remWeight = rowWeight;
  for (int i = 0; i < r.count; ++i) {
    const int kw = (i + 1 == r.count) ? remW : (remW * r.keys[i].weight) / remWeight;
    out[i] = {x, y, kw, m.rowH, &r.keys[i]};
    x += kw + m.gapX;
    remW -= kw;
    remWeight -= r.keys[i].weight;
  }
  return r.count;
}

void drawBitmask(Canvas& c, int x, int y, int w, int h, const uint32_t* rows, bool black) {
  for (int r = 0; r < h; ++r) {
    for (int col = 0; col < w; ++col) {
      if (rows[r] & (1u << (w - 1 - col))) c.pixel(x + col, y + r, black);
    }
  }
}

void drawShiftGlyph(Canvas& c, int cx, int cy, TouchKeyboard::Shift s, bool black) {
  // Up-pointing block arrow: triangle head + stem; extra bar underneath when Caps.
  for (int r = 0; r < 7; ++r) {
    c.hline(cx - r, cy - 8 + r, 2 * r + 1, black);
  }
  c.fillRect(cx - 3, cy - 1, 7, 7, black);
  if (s == TouchKeyboard::Shift::Caps) {
    c.fillRect(cx - 5, cy + 8, 11, 2, black);
  }
}

void drawBackspaceGlyph(Canvas& c, int cx, int cy, bool black) {
  // Compact delete badge: pointed left + cross inside, 18 x 13.
  constexpr int kW = 18;
  constexpr int kH = 13;
  constexpr uint32_t kRows[kH] = {
      0x03FFF, 0x07FFF, 0x0E003, 0x1C423, 0x38663, 0x703C3, 0xE0183,
      0x703C3, 0x38663, 0x1C423, 0x0E003, 0x07FFF, 0x03FFF,
  };
  drawBitmask(c, cx - kW / 2, cy - kH / 2, kW, kH, kRows, black);
}

void drawReturnGlyph(Canvas& c, int cx, int cy, bool black) {
  // Return arrow (↩), 18 x 13.
  constexpr int kW = 18;
  constexpr int kH = 13;
  constexpr uint32_t kRows[kH] = {
      0x03000, 0x07000, 0x0F000, 0x1FFF0, 0x3FFF8, 0x1FFFC, 0x0F00E,
      0x0700E, 0x0300E, 0x0000E, 0x01FFC, 0x01FF8, 0x00000,
  };
  drawBitmask(c, cx - kW / 2, cy - kH / 2, kW, kH, kRows, black);
}

void drawHideGlyph(Canvas& c, int cx, int cy, bool black) {
  // Small keyboard frame + downward triangle beneath it.
  c.drawRect(cx - 8, cy - 8, 17, 9, black);
  for (int col = 0; col < 4; ++col) {
    c.fillRect(cx - 5 + col * 3, cy - 5, 2, 2, black);
  }
  c.fillRect(cx - 4, cy - 2, 9, 1, black);
  for (int r = 0; r < 5; ++r) {
    c.hline(cx - (4 - r), cy + 4 + r, 2 * (4 - r) + 1, black);
  }
}

void drawArrowGlyph(Canvas& c, int cx, int cy, bool left, bool black) {
  for (int i = 0; i < 6; ++i) {
    const int x = left ? (cx - 3 + i) : (cx + 3 - i);
    c.vline(x, cy - i, 2 * i + 1, black);
  }
}

char effectiveChar(const OskKey& key, TouchKeyboard::Shift shift) {
  if (shift != TouchKeyboard::Shift::Off && key.ch >= 'a' && key.ch <= 'z') {
    return static_cast<char>(key.ch - 'a' + 'A');
  }
  return key.ch;
}

}  // namespace

void TouchKeyboard::reset() {
  layer_ = Layer::Letters;
  shift_ = Shift::Off;
}

int TouchKeyboard::height(const Canvas& c) const {
  const Metrics m = metricsFor(c);
  return 1 + m.topPad + kRowCount * m.rowH + (kRowCount - 1) * m.gapY + m.botPad;
}

void TouchKeyboard::draw(Canvas& c) const {
  const int kbH = height(c);
  const int kbTop = c.height() - kbH;
  c.fillRect(0, kbTop, c.width(), kbH, false);
  c.hline(0, kbTop, c.width(), true);

  const Font& charFont = uiFont();
  const Font& labelFont = smallFont();

  for (int row = 0; row < kRowCount; ++row) {
    KeyRect rects[kMaxKeysPerRow];
    const int n = computeRowRects(c, layer_, row, kbTop, rects);
    for (int i = 0; i < n; ++i) {
      const KeyRect& kr = rects[i];
      const OskKey& k = *kr.key;
      const bool shiftActive = (k.kind == KeyKind::Shift && shift_ != Shift::Off);
      const bool enterKey = (k.kind == KeyKind::Enter);
      const bool inverted = shiftActive || enterKey;

      if (inverted) {
        c.fillRect(kr.x, kr.y, kr.w, kr.h, true);
      } else {
        c.drawRect(kr.x, kr.y, kr.w, kr.h, true);
      }

      const bool fg = !inverted;
      const int cx = kr.x + kr.w / 2;
      const int cy = kr.y + kr.h / 2;

      switch (k.kind) {
        case KeyKind::Char: {
          char s[2] = {effectiveChar(k, shift_), '\0'};
          const int tw = charFont.textWidth(s);
          const int base = cy + (charFont.ascent - charFont.descent) / 2;
          c.drawText(charFont, cx - tw / 2, base, s, fg);
          break;
        }
        case KeyKind::Shift:
          drawShiftGlyph(c, cx, cy, shift_, fg);
          break;
        case KeyKind::Backspace:
          drawBackspaceGlyph(c, cx, cy, fg);
          break;
        case KeyKind::Enter:
          drawReturnGlyph(c, cx, cy, fg);
          break;
        case KeyKind::Hide:
          drawHideGlyph(c, cx, cy, fg);
          break;
        case KeyKind::Left:
          drawArrowGlyph(c, cx, cy, true, fg);
          break;
        case KeyKind::Right:
          drawArrowGlyph(c, cx, cy, false, fg);
          break;
        case KeyKind::ToNumbers:
        case KeyKind::ToSymbols:
        case KeyKind::ToLetters:
        case KeyKind::Space:
        case KeyKind::Tab: {
          const int tw = labelFont.textWidth(k.label);
          const int base = cy + (labelFont.ascent - labelFont.descent) / 2;
          c.drawText(labelFont, cx - tw / 2, base, k.label, fg);
          break;
        }
      }
    }
  }
}

OskResult TouchKeyboard::hitTest(const Canvas& c, int x, int y) {
  const int kbTop = top(c);
  if (x < 0 || x >= c.width() || y < kbTop || y >= c.height()) return {};

  const Metrics m = metricsFor(c);
  const int firstRowY = kbTop + 1 + m.topPad;
  const int rowStride = m.rowH + m.gapY;
  int row = (y - firstRowY) / rowStride;
  if (row < 0) row = 0;
  if (row >= kRowCount) row = kRowCount - 1;

  KeyRect rects[kMaxKeysPerRow];
  const int n = computeRowRects(c, layer_, row, kbTop, rects);
  int chosen = -1;
  for (int i = 0; i < n; ++i) {
    const int leftEdge = (i == 0) ? 0 : rects[i].x - m.gapX / 2;
    const int rightEdge = (i + 1 == n) ? c.width() : rects[i].x + rects[i].w + (m.gapX + 1) / 2;
    if (x >= leftEdge && x < rightEdge) {
      chosen = i;
      break;
    }
  }
  if (chosen < 0) return {};

  const OskKey& k = *rects[chosen].key;
  switch (k.kind) {
    case KeyKind::Char:
    case KeyKind::Space: {
      const char ch = (k.kind == KeyKind::Space) ? ' ' : effectiveChar(k, shift_);
      if (shift_ == Shift::Once && layer_ == Layer::Letters) shift_ = Shift::Off;
      return {OskAction::Char, ch};
    }
    case KeyKind::Shift:
      if (shift_ == Shift::Off) {
        shift_ = Shift::Once;
      } else if (shift_ == Shift::Once) {
        shift_ = Shift::Caps;
      } else {
        shift_ = Shift::Off;
      }
      return {OskAction::StateChanged, 0};
    case KeyKind::Backspace:
      return {OskAction::Backspace, 0};
    case KeyKind::ToNumbers:
      layer_ = Layer::Numbers;
      return {OskAction::StateChanged, 0};
    case KeyKind::ToSymbols:
      layer_ = Layer::Symbols;
      return {OskAction::StateChanged, 0};
    case KeyKind::ToLetters:
      layer_ = Layer::Letters;
      return {OskAction::StateChanged, 0};
    case KeyKind::Enter:
      return {OskAction::Enter, 0};
    case KeyKind::Tab:
      return {OskAction::Tab, 0};
    case KeyKind::Left:
      return {OskAction::Left, 0};
    case KeyKind::Right:
      return {OskAction::Right, 0};
    case KeyKind::Hide:
      return {OskAction::Hide, 0};
  }
  return {};
}

}  // namespace xcore::ui
