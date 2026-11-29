// Editing view over a TextBuffer: cursor movement, word wrap and
// e-paper-friendly scrolling. It lays the note out in one of two ways: plain
// (the Markdown source in one font) or rendered (Markdown shown as it reads,
// while it is typed).
//
// Scrolling is page-like on purpose: every scroll is a whole-screen change on
// e-paper. When the cursor leaves the screen the view moves by half a page, so
// half a screenful of typing follows before the next move and the half that
// stays gives the context.
#pragma once
#include <cstddef>
#include <cstdint>

#include "xcore/Canvas.h"
#include "xcore/Font.h"
#include "xcore/Markdown.h"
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
  explicit Editor(TextBuffer& buffer) : buf_(buffer), parser_(buffer) {}

  // Layout parameters; call one of these before use and whenever the font or
  // the screen changes.
  //
  // Plain: the text as typed, in one font, `rows` lines to a screen.
  void setLayout(const Font* font, int width, int rows);
  // Rendered: headings, bold, lists and the rest drawn as they read, in a text
  // area `height` px tall. The line the cursor is on shows its markup as typed
  // (styled the way it will read), so the cursor always sits on a character
  // that is there to see; every other line hides its markup. sizeIndex is the
  // body size (0 = XS .. 4 = XL).
  void setLiveLayout(int sizeIndex, int width, int height);
  bool live() const { return live_; }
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
  // Half a page: the view moves, as far as the note goes, and the cursor moves
  // with it, keeping its place on the screen. Once the start or the end of the
  // note is in view, only the cursor moves.
  void pageUp();
  void pageDown();
  void docStart();
  void docEnd();
  // Moves the cursor to the character nearest to `(relX, relY)` relative to
  // the text area origin. Returns true if the cursor position changed.
  bool tap(int relX, int relY);

  // Draws the visible lines with the top-left of the text area at (x, y), and
  // the cursor unless showCursor is false. Returns true if this draw scrolled
  // the view (the caller may prefer a cleaner refresh for a whole-screen change).
  bool draw(Canvas& canvas, int x, int y, bool showCursor = true);

  size_t wordCount() const;

  // The view moves half a page at a time, and always sits a whole number of
  // half pages below the start of the note (a page is one screen: `rows` lines
  // in the plain layout, the height of the text area in the rendered one).
  // This is that number: 0 at the start, 1 after the first move down, and so
  // on, so page 1 is 0, page 1 1/2 is 1, page 2 is 2.
  int halfPage() const { return halfPage_; }

  // --- Line model of the plain layout (public for tests) ---------------------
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
  void movePage(int dir);
  void liveMovePage(int dir);
  void afterEdit();
  bool ensureVisible();
  void snapTop();

  // Rendered layout. A VLine is one visual line of it.
  struct VLine;
  void liveFill(VLine& line) const;
  VLine liveFirst(size_t para, bool reveal) const;  // first visual line of the block starting at para
  bool liveNextInBlock(VLine& line) const;
  bool liveNext(VLine& line, size_t revealPara) const;
  bool livePrev(VLine& line, size_t revealPara) const;
  VLine liveLineContaining(size_t offset, size_t revealPara) const;
  int liveXOf(const VLine& line, size_t offset) const;
  size_t liveOffsetAtX(const VLine& line, int x) const;
  void liveMoveVertical(int lines);
  bool liveEnsureVisible();
  void liveDrawLine(Canvas& canvas, const VLine& line, int x0, int y, bool showCursor) const;
  bool liveDraw(Canvas& canvas, int x0, int y0, bool showCursor);

  TextBuffer& buf_;
  mutable md::Parser parser_;  // remembers closing marks and fences between calls
  bool live_ = false;
  int height_ = 0;  // rendered layout: px of text area
  const Font* font_ = nullptr;
  int width_ = 0;
  int rows_ = 1;
  size_t cursor_ = 0;
  size_t top_ = 0;
  int halfPage_ = 0;       // how many half pages top_ is below the start of the note
  bool realign_ = false;   // top_ may be off the half-page grid (new layout, new text)
  bool viewMoved_ = false; // Page Up/Down moved the view; the next draw reports it as a scroll
  int preferredX_ = -1;  // remembered column for consecutive up/down moves
};

}  // namespace xcore
