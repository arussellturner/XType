#include "xcore/Markdown.h"

#include "xcore/FontData.h"

namespace xcore::md {

namespace {

// Memo slots for hasCloser().
enum { kSlotBold = 0, kSlotItalic = 1, kSlotCode = 2, kSlotStrike = 3, kSlotCount = 4 };

constexpr int kTabSpaces = 4;
constexpr size_t kMaxLinkSpan = 512;  // bytes of "[text](url)" searched for a link
constexpr size_t kNone = static_cast<size_t>(-1);
constexpr size_t kMaxRaw = 0xFFFF;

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

void Parser::setSize(int sizeIndex) {
  if (sizeIndex < 0) sizeIndex = 0;
  if (sizeIndex >= kNumBodySizes) sizeIndex = kNumBodySizes - 1;
  sizeIndex_ = sizeIndex;
}

const Font& Parser::fontFor(const Block& b, uint8_t style) const {
  if (b.kind == Kind::CodeLine || b.kind == Kind::FenceMarker || (style & kCode)) return monoFace(b.sizeIdx);
  const bool bold = b.bold || (style & kBold);
  const bool italic = style & kItalic;
  return face(bold ? (italic ? Face::BoldItalic : Face::Bold) : (italic ? Face::Italic : Face::Regular), b.sizeIdx);
}

int Parser::advanceOf(const Block& b, const Token& t) const {
  const Font& f = fontFor(b, t.style);
  return t.cp == '\t' ? kTabSpaces * f.advance(' ') : (t.cp < 0x20 ? 0 : f.advance(t.cp));
}

// --- Fences --------------------------------------------------------------------

bool Parser::isFenceLine(size_t lineStart) const {
  const size_t size = buf_.size();
  size_t i = lineStart;
  while (i < size && isBlank(buf_.at(i))) ++i;
  if (i + 2 >= size) return false;
  const char c = buf_.at(i);
  return (c == '`' || c == '~') && buf_.at(i + 1) == c && buf_.at(i + 2) == c;
}

bool Parser::inFenceAt(size_t lineStart) {
  const size_t size = buf_.size();
  if (lineStart > size) lineStart = size;
  if (!fenceValid_ || fenceRev_ != buf_.revision() || fenceOff_ > size) {
    fenceValid_ = true;
    fenceRev_ = buf_.revision();
    fenceOff_ = 0;
    fenceState_ = false;
  }
  // fenceOff_ always begins a line. Forwards: each line passed may be a fence.
  while (fenceOff_ < lineStart) {
    size_t e = fenceOff_;
    while (e < size && buf_.at(e) != '\n') ++e;
    if (e >= size) break;  // lineStart did not begin a line; the last line's answer is the best there is
    if (isFenceLine(fenceOff_)) fenceState_ = !fenceState_;
    fenceOff_ = e + 1;
  }
  // Backwards: undo each line passed.
  while (fenceOff_ > lineStart) {
    size_t s = fenceOff_ - 1;  // the newline that ends the line before
    while (s > 0 && buf_.at(s - 1) != '\n') --s;
    if (isFenceLine(s)) fenceState_ = !fenceState_;
    fenceOff_ = s;
  }
  return fenceState_;
}

void Parser::keepFenceBefore(size_t at) {
  fenceKept_ = false;
  if (!fenceValid_ || fenceRev_ != buf_.revision()) return;
  if (at > buf_.size()) at = buf_.size();
  // The fence state at the start of the line being changed depends only on the
  // text before it, which the change leaves alone.
  while (at > 0 && buf_.at(at - 1) != '\n') --at;
  if (fenceOff_ > at) inFenceAt(at);
  fenceKept_ = true;
}

void Parser::fenceEdited() {
  if (fenceKept_) {
    fenceRev_ = buf_.revision();
  } else {
    fenceValid_ = false;
  }
  fenceKept_ = false;
  closerBlock_ = kNone;
}

void Parser::reset() {
  fenceValid_ = false;
  fenceKept_ = false;
  closerBlock_ = kNone;
}

// --- Blocks --------------------------------------------------------------------

Block Parser::parseBlock(size_t lineStart, bool inFence) const {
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

Pos Parser::start(const Block& b, bool reveal) const {
  Pos p;
  if (!reveal) {
    p.off = static_cast<uint32_t>(b.contentStart);
    return p;
  }
  // Revealed: the whole line as typed. The block's own markup ("## ", "- ", "> ")
  // is not inline markup, and a line that is nothing but markup has no inline
  // markup at all.
  p.off = static_cast<uint32_t>(b.lineStart);
  const bool allMarkup = b.kind == Kind::Rule || b.kind == Kind::FenceMarker || b.kind == Kind::Blank;
  const size_t raw = (allMarkup ? b.contentEnd : b.contentStart) - b.lineStart;
  p.raw = static_cast<uint16_t>(raw > kMaxRaw ? kMaxRaw : raw);
  return p;
}

// --- Inline --------------------------------------------------------------------

bool Parser::linkAhead(const Block& b, size_t from) const {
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

bool Parser::hasCloser(const Block& b, size_t from, char marker, int run, int slot) {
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

Token Parser::nextToken(Pos& p, const Block& b, bool reveal) {
  Token t;
  const size_t end = b.contentEnd;
  auto emit = [&](uint8_t extra) {
    char tmp[4];
    const size_t avail = end - p.off < sizeof(tmp) ? end - p.off : sizeof(tmp);
    const size_t n = buf_.copy(p.off, avail, tmp);
    size_t i = 0;
    t.cp = utf8Next(tmp, n, i);
    t.style = static_cast<uint8_t>(p.style | extra);
    p.off += static_cast<uint32_t>(i);
    return t;
  };
  // Markup of n bytes at p.off that turns the styles in `on` on and those in
  // `off` off. Hidden: step over it. Revealed: leave it to be returned as typed,
  // in the style of the text it marks (an opening mark takes effect before it is
  // shown, a closing one after).
  auto mark = [&](size_t n, uint8_t on, uint8_t off) {
    p.style |= on;
    if (!reveal) {
      p.style = static_cast<uint8_t>(p.style & ~off);
      p.off += static_cast<uint32_t>(n);
      return;
    }
    p.raw = static_cast<uint16_t>(n > kMaxRaw ? kMaxRaw : n);
    p.flags = static_cast<uint8_t>(p.flags | (off << 1));
  };

  while (p.off < end) {
    if (p.raw) {
      const uint32_t before = p.off;
      emit(kMark);
      const uint32_t used = p.off - before;
      p.raw = static_cast<uint16_t>(used >= p.raw ? 0 : p.raw - used);
      if (p.raw == 0) {
        p.style = static_cast<uint8_t>(p.style & ~(p.flags >> 1));
        p.flags &= kInFence;
      }
      return t;
    }
    const char c = buf_.at(p.off);
    if (b.kind == Kind::CodeLine) return emit(0);
    const char n1 = p.off + 1 < end ? buf_.at(p.off + 1) : '\0';

    if (p.style & kCode) {
      if (c == '`') {
        mark(1, 0, kCode);
        continue;
      }
      return emit(0);
    }
    if (c == '\\' && isPunct(n1)) {
      if (reveal) {
        p.raw = 2;  // the backslash and the character it escapes, as typed
        continue;
      }
      ++p.off;
      return emit(0);
    }
    if (c == '`') {
      if (hasCloser(b, p.off + 1, '`', 1, kSlotCode)) {
        mark(1, kCode, 0);
        continue;
      }
      return emit(0);
    }
    if (c == '*' || c == '_') {
      const char prev = p.off > b.contentStart ? buf_.at(p.off - 1) : ' ';
      const bool intraword = c == '_' && isAlnum(prev);
      if (n1 == c) {
        const char n2 = p.off + 2 < end ? buf_.at(p.off + 2) : '\0';
        if (p.style & kBold) {
          mark(2, 0, kBold);
          continue;
        }
        if (!intraword && n2 != '\0' && !isBlank(n2) && hasCloser(b, p.off + 2, c, 2, kSlotBold)) {
          mark(2, kBold, 0);
          continue;
        }
      }
      if (p.style & kItalic) {
        const bool canClose = !isBlank(prev) && !(c == '_' && isAlnum(n1));
        if (canClose) {
          mark(1, 0, kItalic);
          continue;
        }
      } else if (!intraword && n1 != '\0' && !isBlank(n1) && hasCloser(b, p.off + 1, c, 1, kSlotItalic)) {
        mark(1, kItalic, 0);
        continue;
      }
      return emit(0);
    }
    if (c == '~' && n1 == '~') {
      if (p.style & kStrike) {
        mark(2, 0, kStrike);
        continue;
      }
      if (hasCloser(b, p.off + 2, '~', 2, kSlotStrike)) {
        mark(2, kStrike, 0);
        continue;
      }
      return emit(0);
    }
    if (c == '[' && !(p.style & kLink) && linkAhead(b, p.off + 1)) {
      mark(1, kLink, 0);
      continue;
    }
    if (c == ']' && (p.style & kLink)) {
      // The closing bracket and the "(address)" after it.
      size_t n = 1;
      if (p.off + 1 < end && buf_.at(p.off + 1) == '(') {
        size_t k = p.off + 1;
        while (k < end && buf_.at(k) != ')') ++k;
        if (k < end) ++k;
        n = k - p.off;
      }
      mark(n, 0, kLink);
      continue;
    }
    return emit(0);
  }
  t.eol = true;
  t.style = p.style;
  return t;
}

Pos Parser::breakLine(const Pos& start, const Block& b, int width, Pos* drawEnd, bool reveal) {
  Pos p = start;
  Pos brk;
  bool haveBreak = false;
  bool placed = false;
  int x = 0;
  for (;;) {
    const Pos before = p;
    const Token t = nextToken(p, b, reveal);
    if (t.eol) {
      *drawEnd = before;
      return p;
    }
    const int adv = advanceOf(b, t);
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

int Parser::drawToken(Canvas& canvas, const Block& b, const Token& t, int x, int baseline, int maxX) {
  const Font& f = fontFor(b, t.style);
  const int adv = advanceOf(b, t);
  if (t.cp > 0x20 && x < maxX) canvas.drawGlyph(f, x, baseline, t.cp);
  int decoW = adv;
  if (x + decoW > maxX) decoW = maxX - x;
  if (decoW > 0) {
    if (t.style & kStrike) canvas.fillRect(x, baseline - f.px * 3 / 10, decoW, f.px >= 30 ? 2 : 1);
    if (t.style & kLink) canvas.hline(x, baseline + 3, decoW);
  }
  return adv;
}

void Parser::drawLine(Canvas& canvas, const Pos& start, const Pos& end, const Block& b, int x, int baseline, int maxX,
                      bool reveal) {
  Pos p = start;
  while (p.off < end.off) {
    const Token t = nextToken(p, b, reveal);
    if (t.eol) break;
    x += drawToken(canvas, b, t, x, baseline, maxX);
  }
}

void Parser::drawMarker(Canvas& canvas, const Block& b, int x0, int baseline) {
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

}  // namespace xcore::md
