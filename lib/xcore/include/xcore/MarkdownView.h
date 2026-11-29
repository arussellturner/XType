// Read-only rendered view of a Markdown text, laid out in pages (the Markdown
// help page). Parsing is md::Parser's; a position in the rendered document is a
// byte offset plus the inline style bits in force there, so memory use is a few
// bytes per page regardless of how long a paragraph is.
#pragma once
#include <cstddef>
#include <cstdint>

#include "xcore/Canvas.h"
#include "xcore/Font.h"
#include "xcore/Markdown.h"
#include "xcore/TextBuffer.h"

namespace xcore {

class MarkdownView {
 public:
  explicit MarkdownView(const TextBuffer& buffer) : buf_(buffer), parser_(buffer) {}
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
  using Pos = md::Pos;

  bool pushPage(const Pos& p);
  // Lays out one page starting at `start`; draws it when canvas is non-null.
  // Returns false if the document ends on this page, else sets `next`.
  bool layoutPage(const Pos& start, Canvas* canvas, int x0, int y0, Pos* next);

  const TextBuffer& buf_;
  md::Parser parser_;
  int sizeIndex_ = 2;
  int width_ = 0;
  int height_ = 0;

  Pos* pages_ = nullptr;  // start position of each known page
  int pageCount_ = 0;
  int pageCap_ = 0;
  int page_ = 0;
  bool lastPageKnown_ = false;
};

}  // namespace xcore
