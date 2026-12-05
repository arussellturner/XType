#include "xcore/RichText.h"

#include <cstdio>

#include "xcore/FontData.h"
#include "xcore/Util.h"

namespace xcore::rt {

namespace {
constexpr int kTabSpaces = 4;
}  // namespace

void Parser::setSize(int sizeIndex) {
  if (sizeIndex < 0) sizeIndex = 0;
  if (sizeIndex >= kNumBodySizes) sizeIndex = kNumBodySizes - 1;
  sizeIndex_ = sizeIndex;
}

const Font& Parser::fontFor(const Block& b, uint8_t style) const {
  if (style & kCode) return monoFace(b.sizeIdx);
  const bool bold = b.bold || (style & kBold);
  const bool italic = style & kItalic;
  return face(bold ? (italic ? Face::BoldItalic : Face::Bold) : (italic ? Face::Italic : Face::Regular), b.sizeIdx);
}

int Parser::advanceOf(const Block& b, const Token& t) const {
  const Font& f = fontFor(b, t.style);
  return t.cp == '\t' ? kTabSpaces * f.advance(' ') : (t.cp < 0x20 ? 0 : f.advance(t.cp));
}

// The number of the numbered item that starts at lineStart: one more than the
// count of numbered items directly above it.
int Parser::numberOf(size_t lineStart) const {
  auto prevStart = [&](size_t ls) {
    size_t s = ls - 1;  // the newline that ends the paragraph above
    while (s > 0 && buf_.at(s - 1) != '\n') --s;
    return s;
  };
  auto numbered = [&](size_t ls) { return ls < buf_.size() && buf_.at(ls) == kindCode(Kind::Numbered); };
  int n = 1;
  if (lineStart > 0) {
    size_t p = prevStart(lineStart);
    if (numbered(p)) {
      if (numRev_ == buf_.revision() && numLine_ == p) {
        n = numValue_ + 1;
      } else {
        for (;;) {
          ++n;
          if (p == 0) break;
          p = prevStart(p);
          if (!numbered(p)) break;
        }
      }
    }
  }
  numRev_ = buf_.revision();
  numLine_ = lineStart;
  numValue_ = n;
  return n;
}

Block Parser::parseBlock(size_t lineStart) const {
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
  if (lineStart >= ce || !isKindCode(buf_.at(lineStart))) return b;

  b.kind = static_cast<Kind>(buf_.at(lineStart));
  b.contentStart = lineStart + 1;
  const int unit = kSizePx[sizeIndex_];
  const Font& f = face(Face::Regular, sizeIndex_);
  switch (b.kind) {
    case Kind::Heading1:
    case Kind::Heading2:
    case Kind::Heading3:
      b.level = static_cast<uint8_t>(b.kind);
      b.bold = true;
      b.sizeIdx = sizeIndex_ + (b.level == 1 ? 2 : b.level == 2 ? 1 : 0);
      break;
    case Kind::Bullet:
      b.indent = unit;
      break;
    case Kind::Numbered: {
      b.number = numberOf(lineStart);
      char num[16];
      snprintf(num, sizeof(num), "%d.", b.number);
      b.indent = f.textWidth(num) + f.advance(' ');
      break;
    }
    case Kind::Quote: {
      const int qi = (unit * 3) / 4;
      b.indent = qi > 18 ? qi : 18;
      break;
    }
    case Kind::Rule:
    case Kind::Para:
      break;
  }
  return b;
}

Pos Parser::start(const Block& b) const {
  Pos p;
  p.off = static_cast<uint32_t>(b.contentStart);
  return p;
}

Token Parser::nextToken(Pos& p, const Block& b) const {
  Token t;
  const size_t end = b.contentEnd;
  while (p.off < end) {
    const char c = buf_.at(p.off);
    if (isStyleCode(c)) {
      p.style = styleBits(c);
      ++p.off;
      continue;
    }
    if (static_cast<unsigned char>(c) < 0x20 && c != '\t') {  // a stray control character: not shown
      ++p.off;
      continue;
    }
    char tmp[4];
    const size_t avail = end - p.off < sizeof(tmp) ? end - p.off : sizeof(tmp);
    const size_t n = buf_.copy(p.off, avail, tmp);
    size_t i = 0;
    t.cp = utf8Next(tmp, n, i);
    t.style = p.style;
    p.off += static_cast<uint32_t>(i);
    return t;
  }
  t.eol = true;
  t.style = p.style;
  return t;
}

Pos Parser::breakLine(const Pos& start, const Block& b, int width, Pos* drawEnd) const {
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
    const int adv = advanceOf(b, t);
    if (t.cp == ' ') {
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

int Parser::drawToken(Canvas& canvas, const Block& b, const Token& t, int x, int baseline, int maxX) const {
  const Font& f = fontFor(b, t.style);
  const int adv = advanceOf(b, t);
  int decoW = adv;
  if (x + decoW > maxX) decoW = maxX - x;
  if (decoW > 0 && (t.style & kCode) && t.cp != '\t') {
    const int bgTop = baseline - f.ascent + 1;
    const int bgBot = baseline + f.descent - 1;
    for (int yy = bgTop; yy <= bgBot; ++yy) {
      for (int xx = x; xx < x + decoW; ++xx) {
        if (((xx & 3) == 0 && (yy & 3) == 0) || ((xx & 3) == 2 && (yy & 3) == 2)) {
          canvas.pixel(xx, yy, true);
        }
      }
    }
  }
  if (t.cp > 0x20 && x < maxX) canvas.drawGlyph(f, x, baseline, t.cp);
  if (decoW > 0 && (t.style & kUnderline)) canvas.hline(x, baseline + 3, decoW);
  return adv;
}

void Parser::drawMarker(Canvas& canvas, const Block& b, int x0, int baseline) const {
  const Font& f = face(Face::Regular, sizeIndex_);
  if (b.kind == Kind::Bullet) {
    canvas.drawGlyph(f, x0 + kSizePx[sizeIndex_] / 4, baseline, 0x2022);
  } else if (b.kind == Kind::Numbered) {
    char num[16];
    snprintf(num, sizeof(num), "%d.", b.number);
    canvas.drawText(f, x0, baseline, num);
  }
}

}  // namespace xcore::rt
