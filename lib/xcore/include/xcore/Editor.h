// Plain-text editing view over a TextBuffer: cursor movement, word wrap and
// e-paper-friendly scrolling. This is the "markdown view" (the note's source).
//
// Scrolling is page-like on purpose: every scroll is a whole-screen change on
// e-paper, so when the cursor leaves the screen the view jumps far enough that
// the next screenful of typing needs no further scrolling.
#pragma once
#include <cstddef>
#include <cstdint>

#include "xcore/Canvas.h"
#include "xcore/Font.h"
#include "xcore/TextBuffer.h"

namespace xcore {

// One visual (wrapped) line: text bytes [start, end).
struct Line {
  size_t start = 0;
  size_t end = 0;
  bool hard = false;  // ends at a '\n' located at `end`
  bool last = false;  // final line of the document
  size_t next() const { return hard ? end + 1 : end; }
};

class Editor {
 public:
  explicit Editor(TextBuffer& buffer) : buf_(buffer) {}

  // Layout parameters; call before use and whenever font or screen changes.
  void setLayout(const Font* font, int width, int rows);
  const Font* font() const { return font_; }
  int lineAdvance() const;  // pixels between baselines
  int rows() const { return rows_; }

  // Resets the view for newly loaded text; the cursor is clamped to the text and
  // snapped back to a character boundary.
  void reset(size_t cursor = 0);

  size_t cursor() const { return cursor_; }
  size_t top() const { return top_; }

  // --- Editing. Each returns true if the text changed. -----------------------
  bool insert(const char* text, size_t len);  // false when the note is full
  bool backspace();
  bool del();
  bool deleteWordBack();

  // --- Movement --------------------------------------------------------------
  void left();
  void right();
  void wordLeft();
  void wordRight();
  void up();
  void down();
  void lineStart();
  void lineEnd();
  void pageUp();
  void pageDown();
  void docStart();
  void docEnd();

  // Draws the visible lines with the top-left of the text area at (x, y), and
  // the cursor unless showCursor is false. Returns true if this draw scrolled
  // the view (the caller may prefer a cleaner refresh for a whole-screen change).
  bool draw(Canvas& canvas, int x, int y, bool showCursor = true);

  size_t wordCount() const;

  // --- Line model (public for tests and for the rendered view) --------------
  Line lineAt(size_t lineStart) const;         // lineStart must begin a visual line
  Line lineContaining(size_t offset) const;
  bool nextLine(Line& line) const;
  bool prevLine(Line& line) const;

 private:
  size_t paraStart(size_t offset) const;
  size_t prevChar(size_t offset) const;  // offset > 0
  size_t nextChar(size_t offset) const;  // offset < size
  uint32_t codepointAt(size_t offset, size_t* len) const;
  int advanceOf(uint32_t cp) const;
  int xOfOffset(const Line& line, size_t offset) const;
  size_t offsetAtX(const Line& line, int x) const;
  size_t lastCursorSlot(const Line& line) const;
  void moveVertical(int lines);
  void afterEdit();
  bool ensureVisible();

  TextBuffer& buf_;
  const Font* font_ = nullptr;
  int width_ = 0;
  int rows_ = 1;
  size_t cursor_ = 0;
  size_t top_ = 0;
  int preferredX_ = -1;  // remembered column for consecutive up/down moves
};

}  // namespace xcore
