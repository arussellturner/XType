#include "xcore/Editor.h"

namespace xcore {

namespace {
constexpr int kTabSpaces = 4;
constexpr int kCursorWidth = 2;

bool isWordByte(char c) {
  // Bytes >= 0x80 are parts of non-ASCII letters; treat them as word characters.
  const auto u = static_cast<unsigned char>(c);
  return u >= 0x80 || (u >= '0' && u <= '9') || (u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z') || u == '\'' ||
         u == '_';
}
}  // namespace

void Editor::setLayout(const Font* font, int width, int rows) {
  font_ = font;
  width_ = width;
  rows_ = rows < 1 ? 1 : rows;
  preferredX_ = -1;
  // Line breaks moved, so the old top may no longer start a line.
  top_ = lineContaining(top_ > buf_.size() ? buf_.size() : top_).start;
}

int Editor::lineAdvance() const { return font_->lineHeight + font_->px / 8; }

void Editor::reset(size_t cursor) {
  cursor_ = cursor > buf_.size() ? buf_.size() : cursor;
  // A saved cursor can land inside a multi-byte character if the file changed
  // underneath it; back up to the start of that character.
  int guard = 0;
  while (cursor_ > 0 && cursor_ < buf_.size() && (static_cast<unsigned char>(buf_.at(cursor_)) & 0xC0) == 0x80 &&
         guard++ < 3) {
    --cursor_;
  }
  top_ = 0;
  preferredX_ = -1;
  ensureVisible();
}

uint32_t Editor::codepointAt(size_t offset, size_t* len) const {
  char tmp[4];
  const size_t n = buf_.copy(offset, sizeof(tmp), tmp);
  size_t i = 0;
  const uint32_t cp = utf8Next(tmp, n, i);
  *len = i;
  return cp;
}

int Editor::advanceOf(uint32_t cp) const {
  if (cp == '\t') return kTabSpaces * font_->advance(' ');
  if (cp < 0x20) return 0;
  return font_->advance(cp);
}

size_t Editor::prevChar(size_t offset) const {
  size_t j = offset - 1;
  int steps = 0;
  while (j > 0 && steps < 3 && (static_cast<unsigned char>(buf_.at(j)) & 0xC0) == 0x80) {
    --j;
    ++steps;
  }
  size_t len = 0;
  codepointAt(j, &len);
  return (j + len == offset) ? j : offset - 1;
}

size_t Editor::nextChar(size_t offset) const {
  size_t len = 0;
  codepointAt(offset, &len);
  return offset + len;
}

size_t Editor::paraStart(size_t offset) const {
  while (offset > 0 && buf_.at(offset - 1) != '\n') --offset;
  return offset;
}

Line Editor::lineAt(size_t lineStart) const {
  Line line;
  line.start = lineStart;
  const size_t size = buf_.size();
  size_t i = lineStart;
  int x = 0;
  size_t breakAt = 0;  // offset just past the last run of spaces; 0 = none yet
  while (i < size) {
    if (buf_.at(i) == '\n') {
      line.end = i;
      line.hard = true;
      return line;
    }
    size_t len = 0;
    const uint32_t cp = codepointAt(i, &len);
    const int adv = advanceOf(cp);
    if (cp == ' ') {
      // Spaces never force a wrap: they hang past the margin, and the line may
      // break after them.
      x += adv;
      i += len;
      breakAt = i;
      continue;
    }
    if (x + adv > width_ && i > lineStart) {
      line.end = (breakAt > lineStart) ? breakAt : i;  // no space on the line: break mid-word
      return line;
    }
    x += adv;
    i += len;
  }
  line.end = size;
  line.last = true;
  return line;
}

bool Editor::nextLine(Line& line) const {
  if (line.last) return false;
  line = lineAt(line.next());
  return true;
}

bool Editor::prevLine(Line& line) const {
  if (line.start == 0) return false;
  Line cur = lineAt(paraStart(line.start - 1));
  while (cur.next() != line.start) {
    if (cur.last) break;  // defensive: line.start was not a real line start
    cur = lineAt(cur.next());
  }
  line = cur;
  return true;
}

Line Editor::lineContaining(size_t offset) const {
  Line line = lineAt(paraStart(offset));
  for (;;) {
    if (line.last) return line;
    // The newline position belongs to a hard line; the wrap position of a soft
    // line belongs to the line after it.
    if (line.hard ? offset <= line.end : offset < line.end) return line;
    line = lineAt(line.next());
  }
}

size_t Editor::lastCursorSlot(const Line& line) const {
  if (line.hard || line.last || line.end == line.start) return line.end;
  return prevChar(line.end);
}

int Editor::xOfOffset(const Line& line, size_t offset) const {
  int x = 0;
  size_t i = line.start;
  while (i < offset && i < line.end) {
    size_t len = 0;
    x += advanceOf(codepointAt(i, &len));
    i += len;
  }
  return x;
}

size_t Editor::offsetAtX(const Line& line, int x) const {
  const size_t limit = lastCursorSlot(line);
  int cx = 0;
  size_t i = line.start;
  while (i < limit) {
    size_t len = 0;
    const int adv = advanceOf(codepointAt(i, &len));
    if (cx + adv / 2 >= x) break;  // nearer to the left edge of this character
    cx += adv;
    i += len;
  }
  return i;
}

// --- Editing ----------------------------------------------------------------

void Editor::afterEdit() {
  preferredX_ = -1;
  // An edit can pull a word up onto the line above the top of the screen, so
  // the stored top may no longer begin a line.
  top_ = lineContaining(top_ > buf_.size() ? buf_.size() : top_).start;
}

bool Editor::insert(const char* text, size_t len) {
  if (len == 0 || !buf_.insert(cursor_, text, len)) return false;
  cursor_ += len;
  afterEdit();
  return true;
}

bool Editor::backspace() {
  if (cursor_ == 0) return false;
  const size_t p = prevChar(cursor_);
  buf_.erase(p, cursor_ - p);
  cursor_ = p;
  afterEdit();
  return true;
}

bool Editor::del() {
  if (cursor_ >= buf_.size()) return false;
  buf_.erase(cursor_, nextChar(cursor_) - cursor_);
  afterEdit();
  return true;
}

bool Editor::deleteWordBack() {
  if (cursor_ == 0) return false;
  const size_t from = cursor_;
  wordLeft();
  buf_.erase(cursor_, from - cursor_);
  afterEdit();
  return true;
}

// --- Movement ---------------------------------------------------------------

void Editor::left() {
  if (cursor_ > 0) cursor_ = prevChar(cursor_);
  preferredX_ = -1;
}

void Editor::right() {
  if (cursor_ < buf_.size()) cursor_ = nextChar(cursor_);
  preferredX_ = -1;
}

void Editor::wordLeft() {
  while (cursor_ > 0 && !isWordByte(buf_.at(cursor_ - 1))) --cursor_;
  while (cursor_ > 0 && isWordByte(buf_.at(cursor_ - 1))) --cursor_;
  preferredX_ = -1;
}

void Editor::wordRight() {
  const size_t size = buf_.size();
  while (cursor_ < size && isWordByte(buf_.at(cursor_))) ++cursor_;
  while (cursor_ < size && !isWordByte(buf_.at(cursor_))) ++cursor_;
  preferredX_ = -1;
}

void Editor::moveVertical(int lines) {
  Line line = lineContaining(cursor_);
  if (preferredX_ < 0) preferredX_ = xOfOffset(line, cursor_);
  bool moved = false;
  for (int n = lines; n > 0 && nextLine(line); --n) moved = true;
  for (int n = lines; n < 0 && prevLine(line); ++n) moved = true;
  if (moved) cursor_ = offsetAtX(line, preferredX_);
}

void Editor::up() { moveVertical(-1); }
void Editor::down() { moveVertical(1); }
void Editor::pageUp() { moveVertical(-(rows_ > 1 ? rows_ - 1 : 1)); }
void Editor::pageDown() { moveVertical(rows_ > 1 ? rows_ - 1 : 1); }

void Editor::lineStart() {
  cursor_ = lineContaining(cursor_).start;
  preferredX_ = -1;
}

void Editor::lineEnd() {
  cursor_ = lastCursorSlot(lineContaining(cursor_));
  preferredX_ = -1;
}

void Editor::docStart() {
  cursor_ = 0;
  preferredX_ = -1;
}

void Editor::docEnd() {
  cursor_ = buf_.size();
  preferredX_ = -1;
}

// --- View -------------------------------------------------------------------

bool Editor::ensureVisible() {
  const Line target = lineContaining(cursor_);
  if (target.start >= top_) {
    Line line = lineAt(top_);
    bool more = true;
    for (int row = 0; row < rows_ && more; ++row) {
      if (line.start == target.start) return false;  // already on screen
      more = nextLine(line);
    }
    Line t = target;
    if (more && line.start == target.start) {
      // The cursor moved one line past the bottom (typing, or Down): restart
      // with one line of context above it, so a whole screenful of typing
      // follows before the next scroll.
      if (rows_ > 2) prevLine(t);
    } else {
      // A jump (opening a note at its saved position, a new font size, Ctrl+End):
      // show the text leading up to the cursor, with room below to keep writing.
      for (int back = rows_ * 2 / 3; back > 0 && prevLine(t); --back) {
      }
    }
    top_ = t.start;
    return true;
  }
  // Above the screen: show the cursor line near the bottom, with the lines that
  // precede it filling the screen.
  Line t = target;
  for (int back = rows_ > 2 ? rows_ - 2 : 0; back > 0 && prevLine(t); --back) {
  }
  top_ = t.start;
  return true;
}

bool Editor::draw(Canvas& canvas, int x0, int y0, bool showCursor) {
  const bool scrolled = ensureVisible();
  const int advance = lineAdvance();
  Line line = lineAt(top_);
  for (int row = 0; row < rows_; ++row) {
    const int top = y0 + row * advance;
    const int baseline = top + font_->ascent;
    int x = 0;
    int cursorX = -1;
    size_t i = line.start;
    while (i < line.end) {
      if (i == cursor_) cursorX = x;
      size_t len = 0;
      const uint32_t cp = codepointAt(i, &len);
      if (cp >= 0x20 && cp != ' ' && x < width_) canvas.drawGlyph(*font_, x0 + x, baseline, cp);
      x += advanceOf(cp);
      i += len;
    }
    const bool cursorHere = cursor_ == line.end ? (line.hard || line.last) : cursorX >= 0;
    if (cursor_ == line.end && cursorHere) cursorX = x;
    if (showCursor && cursorHere) {
      // Spaces can hang past the right margin; keep the cursor on screen there.
      if (cursorX > width_ - kCursorWidth) cursorX = width_ - kCursorWidth;
      // One pixel left of the pen position, so the bar sits between characters
      // instead of on the next glyph's left edge.
      canvas.fillRect(x0 + cursorX - 1, top, kCursorWidth, font_->lineHeight);
    }
    if (!nextLine(line)) break;
  }
  return scrolled;
}

size_t Editor::wordCount() const {
  size_t words = 0;
  bool inWord = false;
  const size_t size = buf_.size();
  for (size_t i = 0; i < size; ++i) {
    const char c = buf_.at(i);
    const bool space = c == ' ' || c == '\n' || c == '\t' || c == '\r';
    if (!space && !inWord) ++words;
    inWord = !space;
  }
  return words;
}

}  // namespace xcore
