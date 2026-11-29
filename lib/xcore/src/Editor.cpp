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

// One visual line of the rendered layout (see "Rendered layout" below).
struct Editor::VLine {
  size_t start = 0;  // text bytes [start, end); a block's first line starts where the block does
  size_t end = 0;
  bool hard = false;    // ends at the '\n' located at `end`
  bool last = false;    // final line of the document
  bool first = false;   // first visual line of its block
  bool tail = false;    // last visual line of its block
  bool reveal = false;  // markup shown as typed
  md::Pos from;         // where its tokens start
  md::Pos drawEnd;      // end of what is drawn
  md::Pos after;        // where the block's next line starts
  md::Block block;
  const Font* font = nullptr;  // the block's font: line height and cursor size
  int height = 0;  // px the line takes, `lead` included
  int lead = 0;    // px of space above the text (before a heading)
  int indent = 0;  // px from the left edge to the text
};

void Editor::setLayout(const Font* font, int width, int rows) {
  live_ = false;
  font_ = font;
  width_ = width;
  rows_ = rows < 1 ? 1 : rows;
  preferredX_ = -1;
  snapTop();  // line breaks moved, so the old top may no longer start a line
  realign_ = true;
}

void Editor::setLiveLayout(int sizeIndex, int width, int height) {
  live_ = true;
  parser_.setSize(sizeIndex);
  font_ = &face(Face::Regular, parser_.size());
  width_ = width;
  height_ = height;
  rows_ = height / lineAdvance() < 1 ? 1 : height / lineAdvance();
  preferredX_ = -1;
  snapTop();
  realign_ = true;
}

void Editor::snapTop() {
  // The layout can be set after new text is loaded and before reset(), so
  // neither the top nor the cursor is known to lie inside the text yet.
  const size_t size = buf_.size();
  const size_t t = top_ > size ? size : top_;
  top_ = live_ ? liveLineContaining(t, paraStart(cursor_ > size ? size : cursor_)).start : lineContaining(t).start;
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
  halfPage_ = 0;
  viewMoved_ = false;
  realign_ = true;
  preferredX_ = -1;
  parser_.reset();  // the text is new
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
  parser_.fenceEdited();
  // An edit can pull a word up onto the line above the top of the screen, so
  // the stored top may no longer begin a line. If so, the lines above the view
  // are no longer a whole number of half pages either.
  const size_t before = top_;
  snapTop();
  if (top_ != before) realign_ = true;
}

bool Editor::insert(const char* text, size_t len) {
  if (len == 0) return false;
  parser_.keepFenceBefore(cursor_);
  if (!buf_.insert(cursor_, text, len)) return false;
  cursor_ += len;
  afterEdit();
  return true;
}

bool Editor::backspace() {
  if (cursor_ == 0) return false;
  const size_t p = prevChar(cursor_);
  parser_.keepFenceBefore(p);
  buf_.erase(p, cursor_ - p);
  cursor_ = p;
  afterEdit();
  return true;
}

bool Editor::del() {
  if (cursor_ >= buf_.size()) return false;
  parser_.keepFenceBefore(cursor_);
  buf_.erase(cursor_, nextChar(cursor_) - cursor_);
  afterEdit();
  return true;
}

bool Editor::deleteWordBack() {
  if (cursor_ == 0) return false;
  const size_t from = cursor_;
  wordLeft();
  parser_.keepFenceBefore(cursor_);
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
  if (live_) {
    liveMoveVertical(lines);
    return;
  }
  Line line = lineContaining(cursor_);
  if (preferredX_ < 0) preferredX_ = xOfOffset(line, cursor_);
  bool moved = false;
  for (int n = lines; n > 0 && nextLine(line); --n) moved = true;
  for (int n = lines; n < 0 && prevLine(line); ++n) moved = true;
  if (moved) cursor_ = offsetAtX(line, preferredX_);
}

void Editor::up() { moveVertical(-1); }
void Editor::down() { moveVertical(1); }
void Editor::pageUp() { movePage(-1); }
void Editor::pageDown() { movePage(1); }

void Editor::movePage(int dir) {
  ensureVisible();  // settle the view the move starts from
  if (live_) {
    liveMovePage(dir);
    return;
  }
  const long half = rows_ / 2 > 0 ? rows_ / 2 : 1;
  // The cursor's line and the last line, counted from the start of the note.
  const Line cur = lineContaining(cursor_);
  if (preferredX_ < 0) preferredX_ = xOfOffset(cur, cursor_);
  long index = 0;
  long last = 0;
  for (Line line = lineAt(0);; ++last) {
    if (line.start == cur.start) index = last;
    if (!nextLine(line)) break;
  }
  // The view goes no further than the first one that shows the end of the note.
  const long maxK = last < rows_ ? 0 : (last - rows_ + half) / half;
  long k = halfPage_ + dir;
  if (k > maxK) k = maxK;
  if (k < 0) k = 0;
  // The cursor moves as far as the view does; where the view cannot move, the
  // cursor still moves half a page, towards the start or the end of the note.
  long target = index + (k != halfPage_ ? (k - halfPage_) * half : dir * half);
  if (target < k * half) target = k * half;
  if (target > k * half + rows_ - 1) target = k * half + rows_ - 1;
  if (target > last) target = last;
  if (target < 0) target = 0;
  Line line = lineAt(0);
  Line topLine = line;
  for (long i = 0; i < target || i < k * half; ++i) {
    if (!nextLine(line)) break;
    if (i + 1 == k * half) topLine = line;
    if (i + 1 == target) cursor_ = offsetAtX(line, preferredX_);
  }
  if (target == 0) cursor_ = offsetAtX(lineAt(0), preferredX_);
  if (topLine.start != top_) viewMoved_ = true;
  top_ = topLine.start;
  halfPage_ = static_cast<int>(k);
}

void Editor::lineStart() {
  cursor_ = live_ ? liveLineContaining(cursor_, paraStart(cursor_)).start : lineContaining(cursor_).start;
  preferredX_ = -1;
}

void Editor::lineEnd() {
  if (live_) {
    const VLine line = liveLineContaining(cursor_, paraStart(cursor_));
    cursor_ = line.tail ? line.end : prevChar(line.end);
  } else {
    cursor_ = lastCursorSlot(lineContaining(cursor_));
  }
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
  if (live_) return liveEnsureVisible();
  const Line target = lineContaining(cursor_);
  const bool pageMoved = viewMoved_;
  viewMoved_ = false;
  if (!realign_ && target.start >= top_) {
    Line line = lineAt(top_);
    for (int row = 0; row < rows_; ++row) {
      if (line.start == target.start) return pageMoved;  // already on screen
      if (!nextLine(line)) break;
    }
  }
  // The view has to move. It goes to a half-page boundary, counted in lines from
  // the start of the note, so this walks the note from its start: fine for the
  // rare move, too slow to do at every keystroke, which is why the check above
  // looks no further than the screen.
  const long half = rows_ / 2 > 0 ? rows_ / 2 : 1;
  long index = 0;  // the cursor's line, counted from the start of the note
  for (Line line = lineAt(0); line.start != target.start; ++index) {
    if (!nextLine(line)) break;
  }
  long k;
  if (!realign_ && target.start < top_) {
    k = index / half;  // moved up off the screen: the nearest view above
  } else {
    // Moved down off the screen, or arrived from elsewhere: the first view that
    // shows the cursor, which leaves it in the lower half with the text that
    // leads up to it above.
    k = index < rows_ ? 0 : (index - rows_ + half) / half;
  }
  realign_ = false;
  Line line = lineAt(0);
  for (long i = 0; i < k * half; ++i) {
    if (!nextLine(line)) break;
  }
  const bool moved = line.start != top_;
  top_ = line.start;
  halfPage_ = static_cast<int>(k);
  return moved || pageMoved;
}

bool Editor::tap(int relX, int relY) {
  const int x = relX < 0 ? 0 : relX;
  const size_t old = cursor_;
  if (live_) {
    const size_t rp = paraStart(cursor_);
    VLine line = liveLineContaining(top_, rp);
    VLine hit = line;
    bool pastEnd = false;
    int y = 0;
    for (;;) {
      if (relY < y + line.height) {
        hit = line;
        pastEnd = false;
        break;
      }
      hit = line;
      y += line.height;
      if (!liveNext(line, rp)) {
        pastEnd = true;
        break;
      }
      if (y + line.height > height_) break;
    }
    cursor_ = pastEnd ? hit.end : liveOffsetAtX(hit, x);
  } else {
    const int step = lineAdvance();
    int targetRow = relY < 0 ? 0 : relY / step;
    if (targetRow >= rows_) targetRow = rows_ - 1;
    Line line = lineAt(top_);
    bool pastEnd = false;
    for (int r = 0; r < targetRow; ++r) {
      if (!nextLine(line)) {
        pastEnd = true;
        break;
      }
    }
    cursor_ = pastEnd ? line.end : offsetAtX(line, x);
  }
  preferredX_ = -1;
  return cursor_ != old;
}

bool Editor::draw(Canvas& canvas, int x0, int y0, bool showCursor) {
  if (live_) return liveDraw(canvas, x0, y0, showCursor);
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

// --- Rendered layout ------------------------------------------------------------
//
// Each source line is one Markdown block, wrapped into visual lines. The block
// that holds the cursor is laid out "revealed" (its markup shown as typed);
// every other block hides its markup. Which block that is, is passed around as
// revealPara, the offset at which it starts.
//
// Three things are the same whether a block is revealed or not, so that moving
// the cursor through the text does not make it jump: an empty line is a full
// line high, a line of ``` is shown as typed, and a heading keeps its size and
// the space above it.

void Editor::liveFill(VLine& l) const {
  const md::Block& b = l.block;
  const int bodyLine = lineAdvance();
  const Font& bf = face(b.bold ? Face::Bold : Face::Regular, b.sizeIdx);
  l.font = &bf;
  l.lead = (l.first && b.kind == md::Kind::Heading && b.lineStart > 0) ? bodyLine / 2 : 0;
  l.height = l.lead + bf.lineHeight + bf.px / 8;
  l.indent = (l.reveal && b.kind != md::Kind::CodeLine) ? 0 : b.indent;
  if (!l.reveal && (b.kind == md::Kind::Blank || b.kind == md::Kind::Rule)) {
    // Nothing of the line is drawn as text.
    l.drawEnd = l.from;
    l.after = l.from;
    l.tail = true;
  } else {
    l.after = parser_.breakLine(l.from, b, width_ - l.indent, &l.drawEnd, l.reveal);
    l.tail = l.after.off >= b.contentEnd;
  }
  l.start = l.first ? b.lineStart : l.from.off;
  if (l.tail) {
    l.end = b.lineEnd;
    l.hard = b.lineEnd < buf_.size();
    l.last = !l.hard;
  } else {
    l.end = l.after.off;
    l.hard = false;
    l.last = false;
  }
}

Editor::VLine Editor::liveFirst(size_t para, bool reveal) const {
  VLine l;
  l.block = parser_.parseBlock(para, parser_.inFenceAt(para));
  l.reveal = reveal || l.block.kind == md::Kind::FenceMarker;
  l.first = true;
  l.from = parser_.start(l.block, l.reveal);
  liveFill(l);
  return l;
}

bool Editor::liveNextInBlock(VLine& l) const {
  if (l.tail) return false;
  l.from = l.after;
  l.first = false;
  liveFill(l);
  return true;
}

bool Editor::liveNext(VLine& l, size_t revealPara) const {
  if (liveNextInBlock(l)) return true;
  if (l.last) return false;
  const size_t para = l.end + 1;
  l = liveFirst(para, para == revealPara);
  return true;
}

bool Editor::livePrev(VLine& l, size_t revealPara) const {
  if (!l.first) {
    // The line of the same block whose successor is this one.
    const size_t target = l.start;
    VLine cur = liveFirst(l.block.lineStart, l.reveal);
    for (;;) {
      VLine next = cur;
      if (!liveNextInBlock(next) || next.start >= target) break;
      cur = next;
    }
    l = cur;
    return true;
  }
  if (l.start == 0) return false;
  const size_t para = paraStart(l.start - 1);
  VLine cur = liveFirst(para, para == revealPara);
  while (liveNextInBlock(cur)) {
  }
  l = cur;
  return true;
}

Editor::VLine Editor::liveLineContaining(size_t offset, size_t revealPara) const {
  const size_t para = paraStart(offset);
  VLine l = liveFirst(para, para == revealPara);
  // A wrap position belongs to the line after it; a block's last line takes
  // everything that is left, its newline included.
  while (!l.tail && offset >= l.end) liveNextInBlock(l);
  return l;
}

int Editor::liveXOf(const VLine& l, size_t offset) const {
  int x = l.indent;
  md::Pos p = l.from;
  while (p.off < l.drawEnd.off && p.off < offset) {
    const md::Token t = parser_.nextToken(p, l.block, l.reveal);
    if (t.eol) break;
    x += parser_.advanceOf(l.block, t);
  }
  return x;
}

size_t Editor::liveOffsetAtX(const VLine& l, int x) const {
  const size_t limit = l.tail ? l.end : prevChar(l.end);
  int cx = l.indent;
  md::Pos p = l.from;
  while (p.off < limit) {
    const size_t at = p.off;
    const md::Token t = parser_.nextToken(p, l.block, l.reveal);
    if (t.eol) return limit;
    const int adv = parser_.advanceOf(l.block, t);
    if (cx + adv / 2 >= x) return at;  // nearer to the left edge of this character
    cx += adv;
  }
  return limit;
}

void Editor::liveMoveVertical(int lines) {
  for (int n = lines < 0 ? -lines : lines; n > 0; --n) {
    VLine line = liveLineContaining(cursor_, paraStart(cursor_));
    if (preferredX_ < 0) preferredX_ = liveXOf(line, cursor_);
    if (lines > 0) {
      if (!liveNextInBlock(line)) {
        if (line.last) return;
        // Into the next block, laid out as it will be with the cursor in it.
        line = liveFirst(line.end + 1, true);
      }
    } else if (!line.first) {
      livePrev(line, line.block.lineStart);
    } else {
      if (line.start == 0) return;
      line = liveFirst(paraStart(line.start - 1), true);
      while (liveNextInBlock(line)) {
      }
    }
    cursor_ = liveOffsetAtX(line, preferredX_);
  }
}

bool Editor::liveEnsureVisible() {
  const size_t rp = paraStart(cursor_);
  const VLine target = liveLineContaining(cursor_, rp);
  const bool pageMoved = viewMoved_;
  viewMoved_ = false;
  if (!realign_ && target.start >= top_) {
    VLine line = liveLineContaining(top_, rp);
    int y = 0;
    for (;;) {
      if (y > 0 && y + line.height > height_) break;      // `line` is the first that does not fit
      if (line.start == target.start) return pageMoved;  // already on screen
      y += line.height;
      if (!liveNext(line, rp)) break;
    }
  }
  // The view has to move: as in the plain layout, to a half-page boundary
  // measured from the start of the note. Here a half page is half the height of
  // the text area, and the view starts with the first line at or below it.
  const long half = height_ / 2 > 0 ? height_ / 2 : 1;
  long cursorY = 0;  // top of the cursor's line, from the start of the note
  for (VLine line = liveFirst(0, rp == 0); line.start != target.start;) {
    cursorY += line.height;
    if (!liveNext(line, rp)) break;
  }
  // The view for half page k; false if the cursor's line is not wholly in it.
  size_t start = 0;
  auto holds = [&](long k) {
    VLine line = liveFirst(0, rp == 0);
    long y = 0;
    while (y < k * half) {
      const long h = line.height;
      if (!liveNext(line, rp)) return false;  // the note ends before half page k begins
      y += h;
    }
    start = line.start;
    return y <= cursorY && cursorY + target.height <= y + height_;
  };
  long k = -1;
  if (!realign_ && target.start < top_) {
    k = cursorY / half;  // moved up off the screen: the nearest view above
    if (!holds(k)) k = -1;
  } else {
    // Moved down off the screen, or arrived from elsewhere: the first view that
    // shows the cursor.
    const long first = cursorY + target.height <= height_ ? 0 : (cursorY + target.height - height_ + half - 1) / half;
    for (k = first; k <= cursorY / half && !holds(k); ++k) {
    }
    if (k > cursorY / half) k = -1;
  }
  realign_ = false;
  if (k < 0) {
    // A line taller than the space left for it: start the view at the line itself.
    k = (cursorY + half / 2) / half;
    start = target.start;
  }
  const bool moved = start != top_;
  top_ = start;
  halfPage_ = static_cast<int>(k);
  return moved || pageMoved;
}

void Editor::liveMovePage(int dir) {
  const size_t rp = paraStart(cursor_);
  const long half = height_ / 2 > 0 ? height_ / 2 : 1;
  const VLine cur = liveLineContaining(cursor_, rp);
  if (preferredX_ < 0) preferredX_ = liveXOf(cur, cursor_);
  // Where the cursor's line and the last line are, from the start of the note.
  long cursorY = 0;
  long lastY = 0;
  long lastH = 0;
  {
    long y = 0;
    for (VLine line = liveFirst(0, rp == 0);;) {
      if (line.start == cur.start) cursorY = y;
      lastY = y;
      lastH = line.height;
      y += line.height;
      if (!liveNext(line, rp)) break;
    }
  }
  // The view for half page k starts with the first line at or below k * half.
  // Finds it; false if the note ends before it.
  size_t viewStart = 0;
  long viewY = 0;
  auto viewOf = [&](long k) {
    VLine line = liveFirst(0, rp == 0);
    long y = 0;
    while (y < k * half) {
      const long h = line.height;
      if (!liveNext(line, rp)) return false;
      y += h;
    }
    viewStart = line.start;
    viewY = y;
    return true;
  };
  // The view goes no further than the first one that shows the end of the note.
  long maxK = lastY + lastH <= height_ ? 0 : (lastY + lastH - height_ + half - 1) / half;
  while (maxK < lastY / half && viewOf(maxK) && lastY + lastH > viewY + height_) ++maxK;
  long k = halfPage_ + dir;
  if (k > maxK) k = maxK;
  if (k < 0) k = 0;
  long oldY = 0;
  if (viewOf(halfPage_)) oldY = viewY;
  if (!viewOf(k)) {  // cannot happen for k <= maxK; leave the view where it is
    k = halfPage_;
    if (!viewOf(k)) return;
  }
  // The cursor moves as far as the view does; where the view cannot move, the
  // cursor still moves half a page. It goes to the line in the new view nearest
  // to that.
  const long wantY = cursorY + (k != halfPage_ ? viewY - oldY : dir * half);
  size_t best = cur.start;
  long bestDistance = -1;
  {
    long y = 0;
    for (VLine line = liveFirst(0, rp == 0);;) {
      if (y >= viewY && y + line.height <= viewY + height_) {
        const long distance = y > wantY ? y - wantY : wantY - y;
        if (bestDistance < 0 || distance < bestDistance) {
          bestDistance = distance;
          best = line.start;
        }
      }
      y += line.height;
      if (y > viewY + height_ || !liveNext(line, rp)) break;
    }
  }
  if (bestDistance >= 0) {
    // Laid out as it will be with the cursor in it: its marks showing.
    const VLine line = liveLineContaining(best, paraStart(best));
    cursor_ = liveOffsetAtX(line, preferredX_);
  }
  if (viewStart != top_) viewMoved_ = true;
  top_ = viewStart;
  halfPage_ = static_cast<int>(k);
}

void Editor::liveDrawLine(Canvas& canvas, const VLine& l, int x0, int y, bool showCursor) const {
  const md::Block& b = l.block;
  const Font& bf = *l.font;
  const int top = y + l.lead;
  const int baseline = top + bf.ascent;
  const int lineH = l.height - l.lead;
  if (!l.reveal) {
    if (b.kind == md::Kind::Rule) canvas.fillRect(x0, top + lineH / 2, width_, 2);
    if (l.first) parser_.drawMarker(canvas, b, x0, baseline);
    if (b.kind == md::Kind::Quote) canvas.fillRect(x0 + 2, top, 3, lineH);
  }
  int x = l.indent;
  int cursorX = -1;
  md::Pos p = l.from;
  while (p.off < l.drawEnd.off) {
    const size_t at = p.off;
    const md::Token t = parser_.nextToken(p, b, l.reveal);
    if (t.eol) break;
    if (at == cursor_) cursorX = x;
    x += parser_.drawToken(canvas, b, t, x0 + x, baseline, x0 + width_);
  }
  // Only the revealed block can hold the cursor, so the place found above is a
  // character that was drawn.
  const bool cursorHere = l.reveal && cursor_ >= l.start && (l.tail ? cursor_ <= l.end : cursor_ < l.end);
  if (showCursor && cursorHere) {
    if (cursorX < 0) cursorX = x;  // after the last character
    // Spaces can hang past the right margin; keep the cursor on screen there.
    if (cursorX > width_ - kCursorWidth) cursorX = width_ - kCursorWidth;
    canvas.fillRect(x0 + cursorX - 1, top, kCursorWidth, bf.lineHeight);
  }
}

bool Editor::liveDraw(Canvas& canvas, int x0, int y0, bool showCursor) {
  snapTop();  // the cursor may have moved to or from the block at the top, re-wrapping it
  const bool scrolled = liveEnsureVisible();
  const size_t rp = paraStart(cursor_);
  VLine line = liveLineContaining(top_, rp);
  int y = 0;
  for (;;) {
    if (y > 0 && y + line.height > height_) break;
    liveDrawLine(canvas, line, x0, y0 + y, showCursor);
    y += line.height;
    if (!liveNext(line, rp)) break;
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
