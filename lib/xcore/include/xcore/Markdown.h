// Markdown block and inline parsing, shared by the paged reading view
// (MarkdownView) and the editor's rendered mode (Editor::setLiveLayout).
//
// The parser streams straight from the TextBuffer and allocates nothing: a
// position in a line is a byte offset plus the inline style bits in force
// there.
//
// Supported: # headings, **bold**, *italic*, `code`, ~~strike~~, [links](url),
// bullet / numbered / task lists, > quotes, --- rules and ``` fenced code.
// Each source line is one block (a newline is always a line break).
//
// Tokens come in two forms. Hidden (the default) leaves the markup out, as a
// reader wants it. Revealed returns every byte of the line in order, markup
// included and styled like the text it marks, so that an offset in the text
// and a place on the screen correspond one to one: that is what the editor
// shows on the line being typed.
#pragma once
#include <cstddef>
#include <cstdint>

#include "xcore/Canvas.h"
#include "xcore/Font.h"
#include "xcore/TextBuffer.h"

namespace xcore::md {

// Token::style and Pos::style bits. kMark is set only on tokens: the character
// is markup shown as typed (revealed form).
enum : uint8_t { kBold = 1, kItalic = 2, kCode = 4, kStrike = 8, kLink = 16, kMark = 32 };
// Pos::flags. Bits 1..5 are private to the parser (styles that end once the
// closing marks being shown have been returned).
enum : uint8_t { kInFence = 1 };
enum class Kind : uint8_t { Para, Heading, Bullet, Ordered, Task, Quote, Rule, CodeLine, FenceMarker, Blank };

struct Pos {
  uint32_t off = 0;
  uint8_t style = 0;  // inline style bits in force at `off`
  uint8_t flags = 0;
  uint16_t raw = 0;   // bytes from `off` to return as they are (revealed markup)
};

struct Block {
  Kind kind = Kind::Para;
  uint8_t level = 0;  // heading level 1..6
  uint8_t depth = 0;  // list nesting
  bool checked = false;
  bool bold = false;
  int sizeIdx = 0;
  int indent = 0;        // px from the block's left edge to its text
  int markerX = 0;       // px from the block's left edge to its marker
  size_t lineStart = 0;
  size_t contentStart = 0;
  size_t contentEnd = 0;  // end of text, excluding '\r' and '\n'
  size_t lineEnd = 0;     // offset of the terminating '\n', or the text size
  size_t markerStart = 0;
  size_t markerLen = 0;   // ordered-list number, e.g. "12."
};

struct Token {
  uint32_t cp = 0;
  uint8_t style = 0;
  bool eol = false;
};

class Parser {
 public:
  explicit Parser(const TextBuffer& buffer) : buf_(buffer) {}

  // Body size (0 = XS .. 4 = XL); headings step up from it.
  void setSize(int sizeIndex);
  int size() const { return sizeIndex_; }

  // Forgets everything remembered about the text. Call when the text may have
  // changed other than through keepFenceBefore() / fenceEdited().
  void reset();

  Block parseBlock(size_t lineStart, bool inFence) const;
  // The position at which a block's tokens start, hidden or revealed.
  Pos start(const Block& b, bool reveal) const;
  Token nextToken(Pos& p, const Block& b, bool reveal = false);
  const Font& fontFor(const Block& b, uint8_t style) const;
  int advanceOf(const Block& b, const Token& t) const;  // px the token takes
  // One visual line from `start`, at most `width` px wide. Returns where the
  // next line starts (at or past b.contentEnd when the block is finished) and
  // sets drawEnd to the end of what is drawn on this one.
  Pos breakLine(const Pos& start, const Block& b, int width, Pos* drawEnd, bool reveal = false);
  void drawLine(Canvas& canvas, const Pos& start, const Pos& end, const Block& b, int x, int baseline, int maxX,
                bool reveal = false);
  // Draws one token with its strike-through or underline; returns its advance.
  int drawToken(Canvas& canvas, const Block& b, const Token& t, int x, int baseline, int maxX);
  // The bullet, number or checkbox of a list item (hidden form).
  void drawMarker(Canvas& canvas, const Block& b, int x0, int baseline);

  // Whether the line starting at lineStart lies inside a ``` fence, which
  // depends on every line before it. The answer for the last line asked about
  // is kept, and the next one worked out from there, so walking through a note
  // in either direction costs only the distance walked.
  //
  // Before changing the text at offset `at` (and nothing before it), call
  // keepFenceBefore(at); after the change, fenceEdited(). The kept answer then
  // stays usable. fenceEdited() alone, or reset(), makes the next question start
  // from the top of the note.
  bool inFenceAt(size_t lineStart);
  void keepFenceBefore(size_t at);
  void fenceEdited();

 private:
  bool hasCloser(const Block& b, size_t from, char marker, int run, int cacheSlot);
  bool linkAhead(const Block& b, size_t from) const;
  bool isFenceLine(size_t lineStart) const;

  const TextBuffer& buf_;
  int sizeIndex_ = 2;

  // Closing-marker search memo per marker kind, valid for the block starting at
  // closerBlock_. Without it, a line full of unmatched (or repeatedly matched)
  // markers would cost O(n^2) to lay out.
  //   noCloserFrom_[s]: no closer exists at or after this offset.
  //   hitFrom_/hitAt_[s]: a search from hitFrom_ found a closer at hitAt_, which
  //   also answers any query that starts in [hitFrom_, hitAt_).
  size_t closerBlock_ = static_cast<size_t>(-1);
  size_t noCloserFrom_[4] = {0, 0, 0, 0};
  size_t hitFrom_[4] = {0, 0, 0, 0};
  size_t hitAt_[4] = {0, 0, 0, 0};

  // Fence state at the start of the line at fenceOff_, for text revision fenceRev_.
  uint32_t fenceRev_ = 0;
  size_t fenceOff_ = 0;
  bool fenceState_ = false;
  bool fenceValid_ = false;
  bool fenceKept_ = false;  // keepFenceBefore() has made the answer safe across the coming edit
};

}  // namespace xcore::md
