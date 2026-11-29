#include "xcore/MarkdownView.h"

#include <cstdlib>

#include "xcore/FontData.h"

namespace xcore {

using md::Block;
using md::Kind;
using md::kInFence;

namespace {
constexpr int kFenceGapPx = 6;
}  // namespace

MarkdownView::~MarkdownView() { close(); }

void MarkdownView::close() {
  std::free(pages_);
  pages_ = nullptr;
  pageCount_ = pageCap_ = page_ = 0;
  lastPageKnown_ = false;
}

void MarkdownView::setLayout(int sizeIndex, int width, int height) {
  if (sizeIndex < 0) sizeIndex = 0;
  if (sizeIndex >= kNumBodySizes) sizeIndex = kNumBodySizes - 1;
  sizeIndex_ = sizeIndex;
  parser_.setSize(sizeIndex);
  width_ = width;
  height_ = height;
}

bool MarkdownView::pushPage(const Pos& p) {
  if (pageCount_ == pageCap_) {
    const int cap = pageCap_ ? pageCap_ * 2 : 32;
    auto* grown = static_cast<Pos*>(std::realloc(pages_, static_cast<size_t>(cap) * sizeof(Pos)));
    if (!grown) return false;  // out of memory: stop paginating, keep what we have
    pages_ = grown;
    pageCap_ = cap;
  }
  pages_[pageCount_++] = p;
  return true;
}

void MarkdownView::open(size_t offset) {
  close();
  parser_.reset();
  if (!pushPage(Pos{})) return;
  if (offset > buf_.size()) offset = buf_.size();
  // Walk forward until the page that contains `offset`.
  for (;;) {
    Pos next;
    if (!layoutPage(pages_[pageCount_ - 1], nullptr, 0, 0, &next)) {
      lastPageKnown_ = true;
      break;
    }
    if (next.off > offset) {
      // `offset` is on the page just measured; remember the following page too
      // so the first Page Down is instant.
      page_ = pushPage(next) ? pageCount_ - 2 : pageCount_ - 1;
      return;
    }
    if (!pushPage(next)) break;
  }
  page_ = pageCount_ - 1;
}

bool MarkdownView::nextPage() {
  if (pageCount_ == 0) return false;
  if (page_ + 1 < pageCount_) {
    ++page_;
    return true;
  }
  if (lastPageKnown_) return false;
  Pos next;
  if (!layoutPage(pages_[page_], nullptr, 0, 0, &next)) {
    lastPageKnown_ = true;
    return false;
  }
  if (!pushPage(next)) return false;
  ++page_;
  return true;
}

bool MarkdownView::prevPage() {
  if (page_ == 0) return false;
  --page_;
  return true;
}

size_t MarkdownView::pageOffset() const { return pageCount_ ? pages_[page_].off : 0; }

void MarkdownView::draw(Canvas& canvas, int x, int y) {
  if (pageCount_ == 0) return;
  Pos next;
  const bool more = layoutPage(pages_[page_], &canvas, x, y, &next);
  if (!more) {
    lastPageKnown_ = true;
  } else if (page_ + 1 == pageCount_) {
    pushPage(next);
  }
}

bool MarkdownView::layoutPage(const Pos& start, Canvas* canvas, int x0, int y0, Pos* next) {
  const size_t size = buf_.size();
  const Font& body = face(Face::Regular, sizeIndex_);
  const int bodyLine = body.lineHeight + body.px / 8;
  Pos pos = start;
  int y = 0;

  for (;;) {
    size_t lineStart = pos.off > size ? size : pos.off;
    while (lineStart > 0 && buf_.at(lineStart - 1) != '\n') --lineStart;
    const bool inFence = pos.flags & kInFence;
    const Block b = parser_.parseBlock(lineStart, inFence);
    const bool fresh = pos.off == lineStart;
    uint8_t flagsAfter = pos.flags;

    if (b.kind == Kind::FenceMarker || b.kind == Kind::Blank || b.kind == Kind::Rule) {
      const int h = b.kind == Kind::FenceMarker ? kFenceGapPx : b.kind == Kind::Blank ? bodyLine / 2 : bodyLine;
      if (y > 0 && y + h > height_) {
        *next = pos;
        return true;
      }
      if (canvas && b.kind == Kind::Rule) canvas->fillRect(x0, y0 + y + h / 2, width_, 2);
      y += h;
      if (b.kind == Kind::FenceMarker) flagsAfter = inFence ? 0 : kInFence;
    } else {
      const Font& bf = face(b.bold ? Face::Bold : Face::Regular, b.sizeIdx);
      const int lineH = bf.lineHeight + bf.px / 8;
      Pos p = pos;
      if (fresh) {
        p.off = static_cast<uint32_t>(b.contentStart);
        p.style = 0;
        if (b.kind == Kind::Heading && y > 0) y += bodyLine / 2;
      }
      for (;;) {
        if (y > 0 && y + lineH > height_) {
          // Page is full. A block that has not started yet resumes at its line
          // start so its marker and spacing are produced on the next page.
          *next = (fresh && p.off == b.contentStart) ? pos : p;
          return true;
        }
        Pos drawEnd;
        const Pos after = parser_.breakLine(p, b, width_ - b.indent, &drawEnd);
        if (canvas) {
          const int top = y0 + y;
          const int baseline = top + bf.ascent;
          if (p.off == b.contentStart) parser_.drawMarker(*canvas, b, x0, baseline);
          if (b.kind == Kind::Quote) canvas->fillRect(x0 + 2, top, 3, lineH);
          parser_.drawLine(*canvas, p, drawEnd, b, x0 + b.indent, baseline, x0 + width_);
        }
        y += lineH;
        if (after.off >= b.contentEnd) break;
        p = after;
      }
    }

    if (b.lineEnd >= size) return false;  // that was the last line of the note
    pos.off = static_cast<uint32_t>(b.lineEnd + 1);
    pos.style = 0;
    pos.flags = flagsAfter;
  }
}

}  // namespace xcore
