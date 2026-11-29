#include "xcore/MarkdownView.h"

#include <cstdlib>

#include "xcore/FontData.h"

namespace xcore {

namespace {

enum : uint8_t { kBold = 1, kItalic = 2, kCode = 4, kStrike = 8, kLink = 16 };
enum : uint8_t { kInFence = 1 };
enum class Kind : uint8_t { Para, Heading, Bullet, Ordered, Task, Quote, Rule, CodeLine, FenceMarker, Blank };

// Memo slots for hasCloser().
enum { kSlotBold = 0, kSlotItalic = 1, kSlotCode = 2, kSlotStrike = 3, kSlotCount = 4 };

constexpr int kTabSpaces = 4;
constexpr size_t kMaxLinkSpan = 512;  // bytes of "[text](url)" searched for a link
constexpr int kFenceGapPx = 6;
constexpr size_t kNone = static_cast<size_t>(-1);

bool isAlnum(char c) {
  const auto u = static_cast<unsigned char>(c);
  return u >= 0x80 || (u >= '0' && u <= '9') || (u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z');
}
bool isPunct(char c) {
  const auto u = static_cast<unsigned char>(c);
  return (u >= 0x21 && u <= 0x2F) || (u >= 0x3A && u <= 0x40) || (u >= 0x5B && u <= 0x60) || (u >= 0x7B && u <= 0x7E);
}
bool isBlank(char c) { return c == ' ' || c == '\t'; }

}  // namespace

struct MarkdownView::Block {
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

struct MarkdownView::Token {
  uint32_t cp = 0;
  uint8_t style = 0;
  bool eol = false;
};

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
  closerBlock_ = kNone;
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

const Font& MarkdownView::fontFor(const Block& b, uint8_t style) const {
  if (b.kind == Kind::CodeLine || (style & kCode)) return monoFace(b.sizeIdx);
  const bool bold = b.bold || (style & kBold);
  const bool italic = style & kItalic;
  return face(bold ? (italic ? Face::BoldItalic : Face::Bold) : (italic ? Face::Italic : Face::Regular), b.sizeIdx);
}

MarkdownView::Block MarkdownView::parseBlock(size_t lineStart, bool inFence) const {
  Block b;
  const size_t size = buf_.size();
  size_t le = lineStart;
  while (le < size && buf_.at(le) != '\n') ++le;
  size_t ce = le;
  if (ce > lineStart && buf_.at(ce - 1) == '\r') --ce;
  b.lineStart = lineStart;
  b.lineEnd = le;
  b.contentEnd = ce;
  b.contentStart = lineStart;
  b.sizeIdx = sizeIndex_;
  const int unit = kSizePx[sizeIndex_];

  size_t i = lineStart;
  int spaces = 0;
  while (i < ce && isBlank(buf_.at(i))) {
    spaces += buf_.at(i) == '\t' ? kTabSpaces : 1;
    ++i;
  }
  auto at = [&](size_t k) -> char { return k < ce ? buf_.at(k) : '\0'; };

  const bool fence = (at(i) == '`' && at(i + 1) == '`' && at(i + 2) == '`') ||
                     (at(i) == '~' && at(i + 1) == '~' && at(i + 2) == '~');
  if (fence) {
    b.kind = Kind::FenceMarker;
    return b;
  }
  if (inFence) {
    b.kind = Kind::CodeLine;
    b.indent = unit / 2;
    return b;
  }
  if (i == ce) {
    b.kind = Kind::Blank;
    return b;
  }

  const char c = at(i);
  if (c == '#') {
    size_t n = 0;
    while (at(i + n) == '#') ++n;
    if (n <= 6 && (i + n == ce || at(i + n) == ' ')) {
      b.kind = Kind::Heading;
      b.level = static_cast<uint8_t>(n);
      b.bold = true;
      b.sizeIdx = sizeIndex_ + (n == 1 ? 2 : n == 2 ? 1 : 0);
      size_t s = i + n;
      while (s < ce && at(s) == ' ') ++s;
      b.contentStart = s;
      return b;
    }
  }
  if (c == '>') {
    b.kind = Kind::Quote;
    b.indent = unit;
    b.contentStart = i + 1 + (at(i + 1) == ' ' ? 1 : 0);
    return b;
  }
  if (c == '-' || c == '*' || c == '_') {
    // Thematic break: three or more of the same marker and nothing else.
    size_t n = 0;
    bool only = true;
    for (size_t k = i; k < ce; ++k) {
      if (at(k) == c) {
        ++n;
      } else if (!isBlank(at(k))) {
        only = false;
        break;
      }
    }
    if (only && n >= 3) {
      b.kind = Kind::Rule;
      return b;
    }
  }
  // Nesting level from leading spaces: both the 2-space and the 4-space
  // conventions give one level per step (2 or 4 -> 1, 6 or 8 -> 2, ...).
  const int depth = (spaces + 2) / 4 > 5 ? 5 : (spaces + 2) / 4;
  if ((c == '-' || c == '*' || c == '+') && at(i + 1) == ' ') {
    b.depth = static_cast<uint8_t>(depth);
    b.markerX = depth * unit;
    b.indent = b.markerX + unit;
    b.contentStart = i + 2;
    b.kind = Kind::Bullet;
    if (at(i + 2) == '[' && at(i + 4) == ']' && (at(i + 5) == ' ' || i + 5 == ce)) {
      const char m = at(i + 3);
      if (m == ' ' || m == 'x' || m == 'X') {
        b.kind = Kind::Task;
        b.checked = m != ' ';
        b.contentStart = (i + 6 <= ce) ? i + 6 : ce;
      }
    }
    return b;
  }
  if (c >= '0' && c <= '9') {
    size_t n = 0;
    while (n < 9 && at(i + n) >= '0' && at(i + n) <= '9') ++n;
    const char d = at(i + n);
    if ((d == '.' || d == ')') && at(i + n + 1) == ' ') {
      b.kind = Kind::Ordered;
      b.depth = static_cast<uint8_t>(depth);
      b.markerStart = i;
      b.markerLen = n + 1;
      b.contentStart = i + n + 2;
      const Font& f = face(Face::Regular, sizeIndex_);
      int w = f.advance(' ');
      for (size_t k = 0; k < b.markerLen; ++k) w += f.advance(static_cast<unsigned char>(at(i + k)));
      b.markerX = depth * unit;
      b.indent = b.markerX + w;
      return b;
    }
  }
  b.kind = Kind::Para;
  b.contentStart = i;
  return b;
}

bool MarkdownView::linkAhead(const Block& b, size_t from) const {
  // `from` is just past '['. Accept "text](url)" within a bounded distance.
  const size_t limit = (b.contentEnd - from > kMaxLinkSpan) ? from + kMaxLinkSpan : b.contentEnd;
  size_t i = from;
  while (i < limit && buf_.at(i) != ']') ++i;
  if (i + 1 >= limit || buf_.at(i + 1) != '(') return false;
  for (size_t k = i + 2; k < limit; ++k) {
    if (buf_.at(k) == ')') return true;
  }
  return false;
}

bool MarkdownView::hasCloser(const Block& b, size_t from, char marker, int run, int slot) {
  if (closerBlock_ != b.lineStart) {
    closerBlock_ = b.lineStart;
    for (int s = 0; s < kSlotCount; ++s) {
      noCloserFrom_[s] = kNone;
      hitFrom_[s] = kNone;
      hitAt_[s] = 0;
    }
  }
  if (noCloserFrom_[slot] != kNone && from >= noCloserFrom_[slot]) return false;
  if (hitFrom_[slot] != kNone && from >= hitFrom_[slot] && from < hitAt_[slot]) return true;
  for (size_t i = from; i + run <= b.contentEnd; ++i) {
    if (buf_.at(i) != marker) continue;
    if (run == 2 && buf_.at(i + 1) != marker) continue;
    if (marker != '`') {
      if (i == from || isBlank(buf_.at(i - 1))) continue;  // a closer must follow text
      if (marker == '_' && i + run < b.contentEnd && isAlnum(buf_.at(i + run))) continue;
    }
    hitFrom_[slot] = from;
    hitAt_[slot] = i;
    return true;
  }
  if (noCloserFrom_[slot] == kNone || from < noCloserFrom_[slot]) noCloserFrom_[slot] = from;
  return false;
}

MarkdownView::Token MarkdownView::nextToken(Pos& p, const Block& b) {
  Token t;
  const size_t end = b.contentEnd;
  auto emit = [&](void) {
    char tmp[4];
    const size_t avail = end - p.off < sizeof(tmp) ? end - p.off : sizeof(tmp);
    const size_t n = buf_.copy(p.off, avail, tmp);
    size_t i = 0;
    t.cp = utf8Next(tmp, n, i);
    t.style = p.style;
    p.off += static_cast<uint32_t>(i);
    return t;
  };

  while (p.off < end) {
    const char c = buf_.at(p.off);
    if (b.kind == Kind::CodeLine) return emit();
    const char n1 = p.off + 1 < end ? buf_.at(p.off + 1) : '\0';

    if (p.style & kCode) {
      if (c == '`') {
        p.style = static_cast<uint8_t>(p.style & ~kCode);
        ++p.off;
        continue;
      }
      return emit();
    }
    if (c == '\\' && isPunct(n1)) {
      ++p.off;
      return emit();
    }
    if (c == '`') {
      if (hasCloser(b, p.off + 1, '`', 1, kSlotCode)) {
        p.style |= kCode;
        ++p.off;
        continue;
      }
      return emit();
    }
    if (c == '*' || c == '_') {
      const char prev = p.off > b.contentStart ? buf_.at(p.off - 1) : ' ';
      const bool intraword = c == '_' && isAlnum(prev);
      if (n1 == c) {
        const char n2 = p.off + 2 < end ? buf_.at(p.off + 2) : '\0';
        if (p.style & kBold) {
          p.style = static_cast<uint8_t>(p.style & ~kBold);
          p.off += 2;
          continue;
        }
        if (!intraword && n2 != '\0' && !isBlank(n2) && hasCloser(b, p.off + 2, c, 2, kSlotBold)) {
          p.style |= kBold;
          p.off += 2;
          continue;
        }
      }
      if (p.style & kItalic) {
        const bool canClose = !isBlank(prev) && !(c == '_' && isAlnum(n1));
        if (canClose) {
          p.style = static_cast<uint8_t>(p.style & ~kItalic);
          ++p.off;
          continue;
        }
      } else if (!intraword && n1 != '\0' && !isBlank(n1) && hasCloser(b, p.off + 1, c, 1, kSlotItalic)) {
        p.style |= kItalic;
        ++p.off;
        continue;
      }
      return emit();
    }
    if (c == '~' && n1 == '~') {
      if (p.style & kStrike) {
        p.style = static_cast<uint8_t>(p.style & ~kStrike);
        p.off += 2;
        continue;
      }
      if (hasCloser(b, p.off + 2, '~', 2, kSlotStrike)) {
        p.style |= kStrike;
        p.off += 2;
        continue;
      }
      return emit();
    }
    if (c == '[' && !(p.style & kLink) && linkAhead(b, p.off + 1)) {
      p.style |= kLink;
      ++p.off;
      continue;
    }
    if (c == ']' && (p.style & kLink)) {
      p.style = static_cast<uint8_t>(p.style & ~kLink);
      ++p.off;
      if (p.off < end && buf_.at(p.off) == '(') {
        while (p.off < end && buf_.at(p.off) != ')') ++p.off;
        if (p.off < end) ++p.off;
      }
      continue;
    }
    return emit();
  }
  t.eol = true;
  t.style = p.style;
  return t;
}

MarkdownView::Pos MarkdownView::breakLine(const Pos& start, const Block& b, int width, Pos* drawEnd) {
  Pos p = start;
  Pos brk;
  bool haveBreak = false;
  bool placed = false;
  int x = 0;
  for (;;) {
    const Pos before = p;
    const Token t = nextToken(p, b);
    if (t.eol) {
      *drawEnd = before;
      return p;
    }
    const Font& f = fontFor(b, t.style);
    const int adv = t.cp == '\t' ? kTabSpaces * f.advance(' ') : (t.cp < 0x20 ? 0 : f.advance(t.cp));
    if (t.cp == ' ' && b.kind != Kind::CodeLine) {
      x += adv;  // spaces hang past the margin and allow a break after them
      brk = p;
      haveBreak = true;
      placed = true;
      continue;
    }
    if (x + adv > width && placed) {
      *drawEnd = haveBreak ? brk : before;
      return *drawEnd;
    }
    x += adv;
    placed = true;
  }
}

void MarkdownView::drawLine(Canvas& canvas, const Pos& start, const Pos& end, const Block& b, int x, int baseline,
                            int maxX) {
  Pos p = start;
  while (p.off < end.off) {
    const Token t = nextToken(p, b);
    if (t.eol) break;
    const Font& f = fontFor(b, t.style);
    const int adv = t.cp == '\t' ? kTabSpaces * f.advance(' ') : (t.cp < 0x20 ? 0 : f.advance(t.cp));
    if (t.cp > 0x20 && x < maxX) canvas.drawGlyph(f, x, baseline, t.cp);
    int decoW = adv;
    if (x + decoW > maxX) decoW = maxX - x;
    if (decoW > 0) {
      if (t.style & kStrike) canvas.fillRect(x, baseline - f.px * 3 / 10, decoW, f.px >= 30 ? 2 : 1);
      if (t.style & kLink) canvas.hline(x, baseline + 3, decoW);
    }
    x += adv;
  }
}

void MarkdownView::drawMarker(Canvas& canvas, const Block& b, int x0, int top, int baseline) {
  (void)top;
  const Font& f = face(Face::Regular, sizeIndex_);
  const int unit = kSizePx[sizeIndex_];
  switch (b.kind) {
    case Kind::Bullet:
      canvas.drawGlyph(f, x0 + b.markerX + unit / 4, baseline, 0x2022);
      break;
    case Kind::Ordered: {
      int x = x0 + b.markerX;
      for (size_t k = 0; k < b.markerLen; ++k) {
        x = canvas.drawGlyph(f, x, baseline, static_cast<unsigned char>(buf_.at(b.markerStart + k)));
      }
      break;
    }
    case Kind::Task: {
      const int s = unit * 6 / 10;
      const int bx = x0 + b.markerX + unit / 8;
      const int by = baseline - s;
      canvas.drawRect(bx, by, s, s);
      canvas.drawRect(bx + 1, by + 1, s - 2, s - 2);
      if (b.checked) canvas.fillRect(bx + 4, by + 4, s - 8, s - 8);
      break;
    }
    default:
      break;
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
    const Block b = parseBlock(lineStart, inFence);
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
        const Pos after = breakLine(p, b, width_ - b.indent, &drawEnd);
        if (canvas) {
          const int top = y0 + y;
          const int baseline = top + bf.ascent;
          if (p.off == b.contentStart) drawMarker(*canvas, b, x0, top, baseline);
          if (b.kind == Kind::Quote) canvas->fillRect(x0 + 2, top, 3, lineH);
          drawLine(*canvas, p, drawEnd, b, x0 + b.indent, baseline, x0 + width_);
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
