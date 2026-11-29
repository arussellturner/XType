// Read-only rendered view of a Markdown note, laid out in pages.
//
// The renderer streams straight from the TextBuffer and keeps no per-block
// allocations: a position in the rendered document is just a byte offset plus
// the inline style bits in force there, so memory use is a few bytes per page
// regardless of how long a paragraph is.
//
// Supported: # headings, **bold**, *italic*, `code`, ~~strike~~, [links](url),
// bullet / numbered / task lists, > quotes, --- rules and ``` fenced code.
// Each source line is one block (a newline is always a line break).
#pragma once
#include <cstddef>
#include <cstdint>

#include "xcore/Canvas.h"
#include "xcore/Font.h"
#include "xcore/TextBuffer.h"

namespace xcore {

class MarkdownView {
 public:
  explicit MarkdownView(const TextBuffer& buffer) : buf_(buffer) {}
  ~MarkdownView();
  MarkdownView(const MarkdownView&) = delete;
  MarkdownView& operator=(const MarkdownView&) = delete;

  // sizeIndex is the body size (0 = XS .. 4 = XL); headings step up from it.
  void setLayout(int sizeIndex, int width, int height);

  // Paginates from the start of the note and shows the page containing
  // `offset` (normally the editor cursor). Call again after the text changes.
  void open(size_t offset);
  void close();  // frees the page table

  bool nextPage();  // false when already on the last page
  bool prevPage();  // false when already on the first page
  int page() const { return page_; }          // 0-based
  bool isLastPage() const { return lastPageKnown_ && page_ == pageCount_ - 1; }
  // Byte offset of the first source character on the current page.
  size_t pageOffset() const;

  void draw(Canvas& canvas, int x, int y);

 private:
  struct Pos {
    uint32_t off = 0;
    uint8_t style = 0;  // inline style bits in force at `off`
    uint8_t flags = 0;  // kInFence
  };
  struct Block;
  struct Token;

  bool pushPage(const Pos& p);
  // Lays out one page starting at `start`; draws it when canvas is non-null.
  // Returns false if the document ends on this page, else sets `next`.
  bool layoutPage(const Pos& start, Canvas* canvas, int x0, int y0, Pos* next);
  Block parseBlock(size_t lineStart, bool inFence) const;
  Token nextToken(Pos& p, const Block& b);
  bool hasCloser(const Block& b, size_t from, char marker, int run, int cacheSlot);
  bool linkAhead(const Block& b, size_t from) const;
  const Font& fontFor(const Block& b, uint8_t style) const;
  Pos breakLine(const Pos& start, const Block& b, int width, Pos* drawEnd);
  void drawLine(Canvas& canvas, const Pos& start, const Pos& end, const Block& b, int x, int baseline, int maxX);
  void drawMarker(Canvas& canvas, const Block& b, int x0, int top, int baseline);

  const TextBuffer& buf_;
  int sizeIndex_ = 2;
  int width_ = 0;
  int height_ = 0;

  Pos* pages_ = nullptr;  // start position of each known page
  int pageCount_ = 0;
  int pageCap_ = 0;
  int page_ = 0;
  bool lastPageKnown_ = false;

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
};

}  // namespace xcore
