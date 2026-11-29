// Host tests for the portable core. Build and run with tests/host/run.sh
// (AddressSanitizer + UBSan are on, so memory errors fail the run).
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

#include "xcore/Canvas.h"
#include "xcore/Editor.h"
#include "xcore/Font.h"
#include "xcore/FontData.h"
#include "xcore/HidKeyboard.h"
#include "xcore/Markdown.h"
#include "xcore/MarkdownView.h"
#include "xcore/TextBuffer.h"
#include "xcore/TouchKeyboard.h"
#include "xcore/Ui.h"
#include "xcore/Util.h"

using namespace xcore;

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond)                                                        \
  do {                                                                     \
    ++g_checks;                                                            \
    if (!(cond)) {                                                         \
      ++g_failures;                                                        \
      if (g_failures <= 25) std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
    }                                                                      \
  } while (0)

static std::string contents(const TextBuffer& b) {
  std::string s(b.size(), '\0');
  if (b.size()) b.copy(0, b.size(), s.data());
  return s;
}

// The text as read through span(), which is how a note is written to a file.
static std::string spans(const TextBuffer& b) {
  std::string s;
  for (size_t pos = 0;;) {
    const TextBuffer::Span sp = b.span(pos);
    if (sp.len == 0) break;
    s.append(sp.data, sp.len);
    pos += sp.len;
  }
  return s;
}

static int g_guardBudget = 0;  // blocks the grow guard will still allow
static bool budgetGuard() {
  if (g_guardBudget <= 0) return false;
  --g_guardBudget;
  return true;
}

// ---------------------------------------------------------------------------

static void testUtf8() {
  const char* s = "a\xC3\xA9\xE2\x80\x94z";  // a é — z
  const size_t len = std::strlen(s);
  size_t i = 0;
  CHECK(utf8Next(s, len, i) == 'a' && i == 1);
  CHECK(utf8Next(s, len, i) == 0xE9 && i == 3);
  CHECK(utf8Next(s, len, i) == 0x2014 && i == 6);
  CHECK(utf8Next(s, len, i) == 'z' && i == 7);
  CHECK(utf8Prev(s, 7) == 6);
  CHECK(utf8Prev(s, 6) == 3);
  CHECK(utf8Prev(s, 3) == 1);
  CHECK(utf8Prev(s, 1) == 0);

  // Malformed input: every byte must be consumed one at a time as U+FFFD.
  const char bad[] = {'\x80', '\xC3', '\xE2', '\x80', 'x', '\xF0', '\x9F'};
  i = 0;
  int n = 0;
  while (i < sizeof(bad)) {
    const size_t before = i;
    const uint32_t cp = utf8Next(bad, sizeof(bad), i);
    CHECK(i > before && i <= sizeof(bad));
    if (bad[before] != 'x') CHECK(cp == 0xFFFD);
    ++n;
  }
  CHECK(n == 7);
  // Overlong lead bytes are rejected.
  const char overlong[] = {'\xC0', '\xAF'};
  i = 0;
  CHECK(utf8Next(overlong, 2, i) == 0xFFFD && i == 1);
}

static void testFonts() {
  const Font* all[] = {&kFont_regular_20,      &kFont_bold_54,        &kFont_italic_28,         &kFont_bolditalic_39,
                       &kFont_mono_28,         &kFont_sans_regular_20, &kFont_sans_bold_54,     &kFont_sans_italic_28,
                       &kFont_sans_bolditalic_39};
  for (const Font* f : all) {
    // The ASCII fast path in Font::glyph depends on this layout.
    for (uint32_t cp = 0x20; cp <= 0x7E; ++cp) CHECK(f->glyphs[cp - 0x20].codepoint == cp);
    for (int k = 1; k < f->glyphCount; ++k) CHECK(f->glyphs[k - 1].codepoint < f->glyphs[k].codepoint);
    CHECK(f->glyph(0xE9).codepoint == 0xE9);
    CHECK(f->glyph(0x2014).codepoint == 0x2014);
    CHECK(f->glyph(0x4E2D).codepoint == 0xFFFD);  // CJK is not in the font
    CHECK(f->glyph(0x1F600).codepoint == 0xFFFD);
    CHECK(f->advance('m') > 0);
  }
  CHECK(kFont_regular_28.textWidth("ab") == kFont_regular_28.advance('a') + kFont_regular_28.advance('b'));

  // Family selection: every family/face/size exists, and out-of-range requests
  // are clamped rather than read out of bounds.
  CHECK(fontFamilyCount() == 2);
  for (int fam = -1; fam <= fontFamilyCount(); ++fam) {
    setFontFamily(fam);
    CHECK(fontFamily() >= 0 && fontFamily() < fontFamilyCount());
    CHECK(fontFamilyName(fam) != nullptr);
    for (int f = 0; f < 4; ++f) {
      for (int size = -2; size < kNumSizes + 2; ++size) {
        const Font& font = face(static_cast<Face>(f), size);
        CHECK(font.glyphCount > 100 && font.lineHeight > 0);
      }
    }
    for (int size = -2; size < kNumBodySizes + 2; ++size) CHECK(monoFace(size).glyphCount > 100);
  }
  setFontFamily(0);
  CHECK(&face(Face::Regular, 2) == &kFont_regular_28 && &face(Face::Bold, 6) == &kFont_bold_54);
  setFontFamily(1);
  CHECK(&face(Face::Regular, 2) == &kFont_sans_regular_28 && &face(Face::BoldItalic, 4) == &kFont_sans_bolditalic_39);
  setFontFamily(0);
}

static void testTextBuffer() {
  TextBuffer b;
  CHECK(b.allocate(16));
  CHECK(b.insert(0, "hello", 5));
  CHECK(b.insert(5, " world", 6));
  CHECK(contents(b) == "hello world");
  CHECK(b.insert(5, ",", 1));
  CHECK(contents(b) == "hello, world");
  CHECK(spans(b) == "hello, world");
  CHECK(!b.insert(0, "12345", 5));  // 12 + 5 > 16: refused, unchanged
  CHECK(contents(b) == "hello, world");
  CHECK(b.insert(0, "1234", 4));
  CHECK(b.size() == b.capacity());
  CHECK(!b.insert(3, "x", 1));
  b.erase(0, 4);
  b.erase(5, 100);  // clamped
  CHECK(contents(b) == "hello");
  b.erase(99, 1);  // out of range: no-op
  CHECK(contents(b) == "hello");
  char out[8];
  CHECK(b.copy(1, 3, out) == 3 && std::memcmp(out, "ell", 3) == 0);
  CHECK(b.copy(4, 10, out) == 1 && out[0] == 'o');
  CHECK(b.copy(5, 1, out) == 0);

  // Random edits against std::string.
  std::mt19937 rng(1234);
  TextBuffer f;
  CHECK(f.allocate(512));
  std::string model;
  for (int step = 0; step < 20000; ++step) {
    const int op = static_cast<int>(rng() % 3);
    if (op < 2) {
      const size_t pos = model.empty() ? 0 : rng() % (model.size() + 1);
      std::string ins(rng() % 9, 'a');
      for (auto& ch : ins) ch = static_cast<char>('a' + rng() % 26);
      const bool fits = model.size() + ins.size() <= 512;
      CHECK(f.insert(pos, ins.data(), ins.size()) == fits);
      if (fits) model.insert(pos, ins);
    } else if (!model.empty()) {
      const size_t pos = rng() % model.size();
      const size_t len = rng() % 12;
      f.erase(pos, len);
      model.erase(pos, len);
    }
    if (step % 97 == 0) {
      CHECK(contents(f) == model);
      CHECK(spans(f) == model);
      CHECK(f.size() == model.size());
    }
  }
  CHECK(contents(f) == model);

  // The same against a buffer spanning many blocks, with inserts and erases
  // that straddle block boundaries and move the gap across them.
  TextBuffer big;
  CHECK(big.allocate(5 * TextBuffer::kBlockSize + 123));
  std::string bm;
  for (int step = 0; step < 6000; ++step) {
    const int op = static_cast<int>(rng() % 5);
    if (op < 3) {
      const size_t pos = bm.empty() ? 0 : rng() % (bm.size() + 1);
      std::string ins(rng() % 3 == 0 ? rng() % 6000 : rng() % 200, 'a');
      for (auto& ch : ins) ch = static_cast<char>(rng());
      const bool fits = bm.size() + ins.size() <= big.capacity();
      CHECK(big.insert(pos, ins.data(), ins.size()) == fits);
      if (fits) bm.insert(pos, ins);
    } else if (!bm.empty()) {
      const size_t pos = rng() % bm.size();
      const size_t len = rng() % 3 == 0 ? rng() % 9000 : rng() % 300;
      big.erase(pos, len);
      bm.erase(pos, len);
    }
    CHECK(big.size() == bm.size());
    if (step % 23 == 0) {
      CHECK(contents(big) == bm);
      CHECK(spans(big) == bm);
      if (!bm.empty()) {
        const size_t i = rng() % bm.size();
        CHECK(big.at(i) == bm[i]);
        CHECK(big.span(i).len > 0 && *big.span(i).data == bm[i]);
      }
      CHECK(big.span(bm.size()).len == 0);
    }
  }
  CHECK(contents(big) == bm && spans(big) == bm);
  big.clear();
  CHECK(big.size() == 0 && big.span(0).len == 0);
  CHECK(big.insert(0, "after clear", 11) && contents(big) == "after clear");

  // Limits: capacity is clamped, and nothing is allocated before text arrives.
  TextBuffer lim;
  CHECK(!lim.allocate(0));
  CHECK(lim.allocate(10 * 1000 * 1000) && lim.capacity() == TextBuffer::kMaxCapacity);
  CHECK(!lim.insert(1, "x", 1));  // past the end
  lim.release();
  CHECK(lim.capacity() == 0 && !lim.insert(0, "x", 1));

  // Grow guard (low memory): an insert needing a block the guard refuses fails
  // and leaves the text exactly as it was, however many blocks it needed.
  TextBuffer g;
  CHECK(g.allocate(TextBuffer::kMaxCapacity));
  g.setGrowGuard(budgetGuard);
  g_guardBudget = 2;
  const std::string fill(TextBuffer::kBlockSize, 'f');
  CHECK(g.insert(0, fill.data(), fill.size()));
  CHECK(g.insert(100, fill.data(), fill.size()));
  CHECK(g_guardBudget == 0);
  const std::string before = contents(g);
  CHECK(!g.insert(50, "x", 1));
  CHECK(!g.insert(0, fill.data(), fill.size()));
  CHECK(contents(g) == before && spans(g) == before);
  g.erase(10, 20);  // room appears again without a new block
  CHECK(g.insert(5, "0123456789", 10));
  g_guardBudget = 1;
  const std::string twoBlocks(2 * TextBuffer::kBlockSize, 'g');
  const std::string before2 = contents(g);
  CHECK(!g.insert(7, twoBlocks.data(), twoBlocks.size()));  // needs two blocks, gets one
  CHECK(contents(g) == before2);
  CHECK(g.insert(7, fill.data(), fill.size() - 50));  // fits in the block it did get
  CHECK(contents(g).size() == before2.size() + fill.size() - 50);
}

// ---------------------------------------------------------------------------

// Checks the line model for the whole buffer: lines tile the text exactly,
// fit the width, and prevLine inverts nextLine.
static void checkLineModel(const Editor& ed, const TextBuffer& buf, int width) {
  const Font& f = *ed.font();
  Line line = ed.lineAt(0);
  size_t expectStart = 0;
  int guard = 0;
  for (;;) {
    CHECK(line.start == expectStart);
    CHECK(line.end >= line.start && line.end <= buf.size());
    if (line.hard) CHECK(buf.at(line.end) == '\n');
    for (size_t i = line.start; i < line.end; ++i) CHECK(buf.at(i) != '\n');

    // Width, not counting trailing spaces (they hang) — unless the line is a
    // single over-wide character.
    std::string text(line.end - line.start, '\0');
    if (!text.empty()) buf.copy(line.start, text.size(), text.data());
    size_t trimmed = text.size();
    while (trimmed > 0 && text[trimmed - 1] == ' ') --trimmed;
    int w = 0;
    int chars = 0;
    for (size_t i = 0; i < trimmed; ++chars) {
      const uint32_t cp = utf8Next(text.data(), trimmed, i);
      w += cp == '\t' ? 4 * f.advance(' ') : (cp < 0x20 ? 0 : f.advance(cp));
    }
    if (chars > 1) {
      // Interior spaces also hang if the whole tail was spaces at break time, so
      // allow width overflow only when it is attributable to spaces.
      int nonSpaceW = 0;
      for (size_t i = 0; i < trimmed;) {
        const uint32_t cp = utf8Next(text.data(), trimmed, i);
        if (cp != ' ') nonSpaceW += cp == '\t' ? 4 * f.advance(' ') : (cp < 0x20 ? 0 : f.advance(cp));
      }
      CHECK(w <= width || nonSpaceW <= width);
    }

    CHECK(ed.lineContaining(line.start).start == line.start);
    if (line.start > 0) {
      Line back = line;
      CHECK(ed.prevLine(back));
      CHECK(back.next() == line.start);
    }
    if (line.last) {
      CHECK(line.end == buf.size());
      break;
    }
    expectStart = line.next();
    CHECK(expectStart > line.start);  // progress
    CHECK(ed.nextLine(line));
    if (++guard > 200000) {
      std::printf("line walk did not terminate\n");
      CHECK(false);
      break;
    }
  }
}

static bool isBoundary(const std::string& s, size_t i) {
  return i == s.size() || (static_cast<unsigned char>(s[i]) & 0xC0) != 0x80;
}

static void testEditorBasics() {
  TextBuffer buf;
  CHECK(buf.allocate(4096));
  Editor ed(buf);
  const Font& f = kFont_regular_28;
  ed.setLayout(&f, 300, 5);
  ed.reset();

  const char* text = "The quick brown fox jumps over the lazy dog.\n\nSecond paragraph here.";
  CHECK(ed.insert(text, std::strlen(text)));
  CHECK(contents(buf) == text);
  CHECK(ed.cursor() == std::strlen(text));
  checkLineModel(ed, buf, 300);
  CHECK(ed.wordCount() == 12);

  // Empty line between paragraphs is its own (hard, empty) line.
  const size_t blank = std::string(text).find("\n\n") + 1;
  const Line bl = ed.lineContaining(blank);
  CHECK(bl.start == blank && bl.end == blank && bl.hard);

  ed.docStart();
  CHECK(ed.cursor() == 0);
  ed.wordRight();
  CHECK(ed.cursor() == 4);
  ed.lineEnd();
  const Line first = ed.lineAt(0);
  CHECK(!first.hard);                 // wrapped
  CHECK(ed.cursor() == first.end - 1);  // stays on the first line (before the hanging space)
  ed.down();
  CHECK(ed.lineContaining(ed.cursor()).start == first.next());
  ed.up();
  CHECK(ed.lineContaining(ed.cursor()).start == 0);

  // Backspace across a multi-byte character removes all of it.
  ed.docEnd();
  CHECK(ed.insert("\xE2\x80\x94", 3));
  CHECK(ed.backspace());
  CHECK(contents(buf) == text);
  ed.left();
  CHECK(ed.del());
  CHECK(contents(buf) == std::string(text).substr(0, std::strlen(text) - 1));

  CHECK(ed.deleteWordBack());  // removes "here"
  CHECK(contents(buf) == "The quick brown fox jumps over the lazy dog.\n\nSecond paragraph ");

  // Text ending in a newline has a final empty line the cursor can sit on.
  ed.docEnd();
  CHECK(ed.insert("\n", 1));
  const Line tail = ed.lineContaining(buf.size());
  CHECK(tail.start == buf.size() && tail.last && !tail.hard);

  // Scrolling. Row of the cursor's line on screen, or -1 if it is off screen.
  {
    TextBuffer lb;
    CHECK(lb.allocate(8192));
    Editor le(lb);
    const int rows = 9;
    le.setLayout(&f, 300, rows);
    le.reset();
    std::vector<uint8_t> fb(Canvas::kBufferBytes);
    Canvas canvas(fb.data());
    auto cursorRow = [&]() {
      le.draw(canvas, 0, 0);
      const size_t want = le.lineContaining(le.cursor()).start;
      Line line = le.lineAt(le.top());
      for (int r = 0; r < rows; ++r) {
        if (line.start == want) return r;
        if (!le.nextLine(line)) break;
      }
      return -1;
    };
    // Line of the note the view starts at.
    auto topLine = [&]() {
      int n = 0;
      for (Line line = le.lineAt(0); line.start != le.top(); ++n) {
        if (!le.nextLine(line)) return -1;
      }
      return n;
    };
    const int half = rows / 2;  // 4: the view moves four lines at a time
    // Typing down the screen: no move until the bottom row is passed, then the
    // view goes down half a page, leaving the cursor in the middle with the last
    // half page of text above it. Each further half page of typing does it again.
    for (int i = 0; i < rows - 1; ++i) CHECK(le.insert("x\n", 2));
    CHECK(le.top() == 0 && cursorRow() == rows - 1 && le.halfPage() == 0);
    CHECK(le.insert("x\n", 2));
    CHECK(cursorRow() == rows - half && le.halfPage() == 1 && topLine() == half);
    for (int i = 0; i < half - 1; ++i) CHECK(le.insert("x\n", 2));
    CHECK(cursorRow() == rows - 1 && le.halfPage() == 1);
    CHECK(le.insert("x\n", 2));
    CHECK(cursorRow() == rows - half && le.halfPage() == 2 && topLine() == 2 * half);
    // A jump to a far-away position lands on a half-page boundary too, with the
    // text leading up to the cursor above it.
    for (int i = 0; i < 60; ++i) CHECK(le.insert("line\n", 5));
    le.docStart();
    CHECK(cursorRow() == 0 && le.top() == 0 && le.halfPage() == 0);
    le.docEnd();
    const int endRow = cursorRow();
    const int endPage = le.halfPage();
    CHECK(endRow > rows - 1 - half && endRow <= rows - 1 && topLine() == endPage * half);
    // Reopening at a saved cursor does the same.
    le.reset(lb.size());
    CHECK(cursorRow() == endRow && le.halfPage() == endPage);
    // Near the start there are not enough lines above: the view starts at the top.
    le.reset(4);
    CHECK(le.top() == 0 && cursorRow() == 2 && le.halfPage() == 0);
    // Moving up off the top of the screen moves the view up half a page.
    le.docEnd();
    cursorRow();
    for (int i = 0; i < endRow + 1; ++i) le.up();
    CHECK(cursorRow() == half - 1 && le.halfPage() == endPage - 1 && topLine() == (endPage - 1) * half);
    // Page Up and Page Down move the view half a page and the cursor with it,
    // so it keeps its row; at the start of the note Page Up only moves the cursor.
    le.pageDown();
    CHECK(cursorRow() == half - 1 && le.halfPage() == endPage);
    le.pageUp();
    le.pageUp();
    CHECK(cursorRow() == half - 1 && le.halfPage() == endPage - 2);
    for (int i = 0; i < 100; ++i) {
      le.pageUp();
      const int r = cursorRow();
      CHECK(r >= 0 && r < rows && topLine() == le.halfPage() * half);
    }
    CHECK(le.halfPage() == 0 && le.cursor() < 4);
    // From the start, every Page Down moves the view exactly half a page, with
    // the cursor keeping its row, until the end of the note is in view; after
    // that only the cursor moves, down to the last line.
    le.docStart();
    cursorRow();
    for (int k = 1; k <= endPage; ++k) {
      le.pageDown();
      CHECK(cursorRow() == 0 && le.halfPage() == k && topLine() == k * half);
    }
    le.pageDown();
    CHECK(le.halfPage() == endPage && cursorRow() == half);
    for (int i = 0; i < 4; ++i) le.pageDown();
    CHECK(le.halfPage() == endPage && le.cursor() == lb.size());
    // And Page Up all the way back, the same.
    for (int k = endPage - 1; k >= 0; --k) {
      le.pageUp();
      CHECK(cursorRow() == endRow && le.halfPage() == k && topLine() == k * half);
    }
    for (int i = 0; i < 4; ++i) le.pageUp();
    CHECK(le.halfPage() == 0 && le.cursor() < 2);
    // A new layout puts the view back on a boundary of the new half page.
    le.docEnd();
    cursorRow();
    le.setLayout(&f, 300, 6);
    le.draw(canvas, 0, 0);
    CHECK(topLine() == le.halfPage() * 3);
    le.setLayout(&f, 300, rows);
  }

  // Full buffer: insert is refused and nothing changes.
  TextBuffer tiny;
  CHECK(tiny.allocate(4));
  Editor te(tiny);
  te.setLayout(&f, 300, 5);
  te.reset();
  CHECK(te.insert("abcd", 4));
  CHECK(!te.insert("e", 1));
  CHECK(contents(tiny) == "abcd" && te.cursor() == 4);

  // Empty document.
  TextBuffer empty;
  CHECK(empty.allocate(16));
  Editor ee(empty);
  ee.setLayout(&f, 300, 5);
  ee.reset();
  CHECK(!ee.backspace() && !ee.del() && !ee.deleteWordBack());
  ee.up();
  ee.down();
  ee.left();
  ee.right();
  ee.pageDown();
  ee.pageUp();
  ee.lineEnd();
  CHECK(ee.cursor() == 0);
  CHECK(ee.wordCount() == 0);
}

static void testEditorFuzz(bool validUtf8, uint32_t seed) {
  std::mt19937 rng(seed);
  TextBuffer buf;
  CHECK(buf.allocate(3000));
  Editor ed(buf);
  const Font* fonts[] = {&kFont_regular_20, &kFont_regular_28, &kFont_regular_39};
  int width = 452;
  int rows = 8;
  ed.setLayout(fonts[1], width, rows);
  ed.reset();
  std::string model;
  std::vector<uint8_t> fb(Canvas::kBufferBytes);
  Canvas canvas(fb.data());

  static const char* pieces[] = {"a", "b", " ", " ", " ", "\n", "word", "the ", "é", "—", "“", "\t", "W", "i", ".", "\r"};
  for (int step = 0; step < 6000; ++step) {
    const size_t before = ed.cursor();
    const int op = static_cast<int>(rng() % 24);
    if (op < 9) {
      std::string ins;
      const int n = 1 + static_cast<int>(rng() % 6);
      for (int k = 0; k < n; ++k) {
        if (!validUtf8 && rng() % 5 == 0) {
          ins.push_back(static_cast<char>(rng() % 256 ? rng() % 256 : 0x80));
          if (ins.back() == '\0') ins.back() = '\xFF';
        } else {
          ins += pieces[rng() % (sizeof(pieces) / sizeof(pieces[0]))];
        }
      }
      const bool fits = model.size() + ins.size() <= 3000;
      CHECK(ed.insert(ins.data(), ins.size()) == fits);
      if (fits) {
        model.insert(before, ins);
        CHECK(ed.cursor() == before + ins.size());
      }
    } else if (op == 9 || op == 10) {
      const bool changed = ed.backspace();
      CHECK(changed == (before > 0));
      CHECK(ed.cursor() <= before);
      model.erase(ed.cursor(), before - ed.cursor());
      if (validUtf8 && changed) CHECK(before - ed.cursor() <= 3);
    } else if (op == 11) {
      const size_t sizeBefore = buf.size();
      const bool changed = ed.del();
      CHECK(changed == (before < sizeBefore));
      CHECK(ed.cursor() == before);
      model.erase(before, sizeBefore - buf.size());
    } else if (op == 12) {
      ed.deleteWordBack();
      CHECK(ed.cursor() <= before);
      model.erase(ed.cursor(), before - ed.cursor());
    } else if (op == 13) {
      ed.left();
    } else if (op == 14) {
      ed.right();
    } else if (op == 15) {
      ed.up();
    } else if (op == 16) {
      ed.down();
    } else if (op == 17) {
      rng() % 2 ? ed.wordLeft() : ed.wordRight();
    } else if (op == 18) {
      rng() % 2 ? ed.lineStart() : ed.lineEnd();
    } else if (op == 19) {
      rng() % 2 ? ed.pageUp() : ed.pageDown();
    } else if (op == 20) {
      if (rng() % 8 == 0) (rng() % 2 ? ed.docStart() : ed.docEnd());
    } else if (op == 21) {
      // Font-size / orientation change mid-edit.
      width = (rng() % 2) ? 452 : 772;
      rows = 3 + static_cast<int>(rng() % 12);
      ed.setLayout(fonts[rng() % 3], width, rows);
    } else {
      canvas.setOrientation(static_cast<Orientation>(rng() % 4));
      ed.draw(canvas, 14, 40);
    }

    CHECK(buf.size() == model.size());
    CHECK(ed.cursor() <= buf.size());
    if (validUtf8) CHECK(isBoundary(model, ed.cursor()));

    if (step % 37 == 0) {
      CHECK(contents(buf) == model);
      checkLineModel(ed, buf, width);
      // After a draw the cursor's line must be on screen and top must be a real line start.
      ed.draw(canvas, 14, 40);
      CHECK(ed.lineContaining(ed.top()).start == ed.top());
      const size_t cursorLine = ed.lineContaining(ed.cursor()).start;
      Line line = ed.lineAt(ed.top());
      bool visible = false;
      for (int r = 0; r < rows; ++r) {
        if (line.start == cursorLine) {
          visible = true;
          break;
        }
        if (!ed.nextLine(line)) break;
      }
      CHECK(visible);
    }
  }
  CHECK(contents(buf) == model);
}

// ---------------------------------------------------------------------------

struct PageWalk {
  int pages = 0;
  bool increasing = true;
};

static PageWalk walkAllPages(MarkdownView& md, Canvas& canvas, size_t size) {
  PageWalk r;
  md.open(0);
  size_t last = md.pageOffset();
  CHECK(last == 0);
  r.pages = 1;
  md.draw(canvas, 14, 40);
  while (md.nextPage()) {
    const size_t off = md.pageOffset();
    if (off <= last) r.increasing = false;
    CHECK(off <= size);
    last = off;
    md.draw(canvas, 14, 40);
    if (++r.pages > 100000) {
      std::printf("pagination did not terminate\n");
      CHECK(false);
      break;
    }
  }
  CHECK(md.isLastPage());
  return r;
}

static void loadBuf(TextBuffer& buf, const std::string& s) {
  buf.clear();
  CHECK(buf.insert(0, s.data(), s.size()));
}

static void testMarkdown() {
  std::vector<uint8_t> fb(Canvas::kBufferBytes);
  Canvas canvas(fb.data());
  canvas.setOrientation(Orientation::Portrait);
  TextBuffer buf;
  CHECK(buf.allocate(70000));
  MarkdownView md(buf);
  md.setLayout(2, 452, 740);

  // Empty note: one empty page.
  loadBuf(buf, "");
  PageWalk w = walkAllPages(md, canvas, buf.size());
  CHECK(w.pages == 1);
  CHECK(!md.prevPage());

  // A document long enough for several pages; pages must advance and the page
  // opened for an offset must contain it.
  std::string doc = "# Title\n\nIntro with **bold**, *italic*, `code`, ~~gone~~ and a [link](http://x.y).\n\n";
  for (int i = 0; i < 60; ++i) {
    doc += "- item " + std::to_string(i) + " with some words to wrap around the line nicely\n";
    doc += std::to_string(i + 1) + ". numbered entry\n";
    doc += "> quoted line that is long enough to need wrapping onto a second line for sure\n";
    if (i % 7 == 0) doc += "```\nint x = 1;   // code\n```\n---\n- [x] done\n- [ ] todo\n## Section\n";
  }
  loadBuf(buf, doc);
  w = walkAllPages(md, canvas, buf.size());
  CHECK(w.pages > 5);
  CHECK(w.increasing);

  std::vector<size_t> starts;
  md.open(0);
  starts.push_back(md.pageOffset());
  while (md.nextPage()) starts.push_back(md.pageOffset());
  for (size_t target : {size_t{0}, doc.size() / 3, doc.size() / 2, doc.size() - 1, doc.size()}) {
    md.open(target);
    const size_t p = static_cast<size_t>(md.page());
    CHECK(p < starts.size());
    CHECK(md.pageOffset() == starts[p]);
    CHECK(starts[p] <= target);
    if (p + 1 < starts.size()) CHECK(target < starts[p + 1]);
    // Paging back and forth lands on the same offsets.
    if (md.prevPage()) {
      CHECK(md.pageOffset() == starts[p - 1]);
      CHECK(md.nextPage());
      CHECK(md.pageOffset() == starts[p]);
    }
  }

  // Pathological lines must stay fast: unmatched / repeatedly matched markers
  // on a single 64 KB line.
  const char* patterns[] = {"*a", "**a ", "[", "`", "~~a", "_a_", "*a*", "\\*", "](", "a*", "[a](", "__a"};
  for (const char* pat : patterns) {
    std::string big;
    while (big.size() + std::strlen(pat) <= 64000) big += pat;
    loadBuf(buf, big);
    const auto t0 = std::chrono::steady_clock::now();
    w = walkAllPages(md, canvas, buf.size());
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK(w.increasing);
    // Sanitizer build on a fast host; the device is far slower, so keep this tight.
    if (std::getenv("XTYPE_TEST_TIMING")) std::printf("pattern '%s': %.1f ms, %d pages\n", pat, ms, w.pages);
    if (ms > 400.0) {
      std::printf("SLOW pattern '%s': %.1f ms for %d pages\n", pat, ms, w.pages);
      std::printf("pathological markdown line is too slow\n");
      CHECK(false);
    }
  }

  // Worst case for the page table: 64 KB of blank lines.
  loadBuf(buf, std::string(64000, '\n'));
  w = walkAllPages(md, canvas, buf.size());
  CHECK(w.increasing && w.pages > 100);
}

static void testMarkdownFuzz(uint32_t seed) {
  std::mt19937 rng(seed);
  std::vector<uint8_t> fb(Canvas::kBufferBytes);
  Canvas canvas(fb.data());
  TextBuffer buf;
  CHECK(buf.allocate(5000));
  MarkdownView md(buf);
  static const char* pieces[] = {"*",  "**", "_",  "__", "`",   "```", "~~", "[",   "]",  "(",    ")",    "\\",
                                 "#",  "##", ">",  "-",  "- ",  "1. ", "\n", "\n",  " ",  " ",    "word", "a",
                                 "é",  "—",  "\t", "---", "[x] ", "[ ] ", "\r", "\xFF", "\x80", "~~~", "  ", "+ "};
  for (int round = 0; round < 400; ++round) {
    std::string doc;
    const size_t target = rng() % 4000;
    while (doc.size() < target) doc += pieces[rng() % (sizeof(pieces) / sizeof(pieces[0]))];
    loadBuf(buf, doc);
    canvas.setOrientation(static_cast<Orientation>(rng() % 4));
    md.setLayout(static_cast<int>(rng() % 5), (rng() % 2) ? 452 : 772, (rng() % 2) ? 430 : 740);
    const PageWalk w = walkAllPages(md, canvas, buf.size());
    CHECK(w.increasing);
    md.open(doc.empty() ? 0 : rng() % (doc.size() + 1));
    md.draw(canvas, 14, 40);
    while (md.prevPage()) md.draw(canvas, 14, 40);
    CHECK(md.page() == 0);
  }
}

// --- Rendered editing ----------------------------------------------------------------

static bool bruteInFence(const std::string& s, size_t lineStart) {
  bool in = false;
  size_t ls = 0;
  while (ls < lineStart) {
    size_t i = ls;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
    if (i + 2 < s.size() && (s[i] == '`' || s[i] == '~') && s[i + 1] == s[i] && s[i + 2] == s[i]) in = !in;
    const size_t nl = s.find('\n', ls);
    if (nl == std::string::npos) break;
    ls = nl + 1;
  }
  return in;
}

static std::vector<size_t> lineStarts(const std::string& s) {
  std::vector<size_t> out{0};
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '\n') out.push_back(i + 1);
  }
  return out;
}

static const char* const kMdPieces[] = {"*",  "**", "_",  "__",  "`",    "```",  "~~", "[",    "]",    "(",   ")",  "\\",
                                        "#",  "## ", ">", "-",   "- ",   "1. ",  "\n", "\n",   " ",    " ",   "word", "a",
                                        "é",  "—",  "\t", "---", "[x] ", "[ ] ", "\r", "~~~",  "  ",   "+ ",  "# ", "the "};
static const size_t kMdPieceCount = sizeof(kMdPieces) / sizeof(kMdPieces[0]);

// The parser's two forms of a line. Revealed must return every byte in order;
// hidden must return a subset of the same characters in the same styles.
static void testMarkdownReveal(uint32_t seed) {
  std::mt19937 rng(seed);
  TextBuffer buf;
  CHECK(buf.allocate(5000));
  md::Parser parser(buf);
  struct Shown {
    uint32_t cp;
    uint8_t style;
  };
  for (int round = 0; round < 300; ++round) {
    std::string doc;
    const size_t target = rng() % 1500;
    while (doc.size() < target) {
      doc += (seed % 2 && rng() % 40 == 0) ? "\xFF" : kMdPieces[rng() % kMdPieceCount];
    }
    loadBuf(buf, doc);
    parser.reset();
    parser.setSize(static_cast<int>(rng() % 5));
    const std::vector<size_t> starts = lineStarts(doc);

    // Fence state, asked for in a random order.
    for (int q = 0; q < 12; ++q) {
      const size_t ls = starts[rng() % starts.size()];
      CHECK(parser.inFenceAt(ls) == bruteInFence(doc, ls));
    }

    for (size_t ls : starts) {
      const md::Block b = parser.parseBlock(ls, bruteInFence(doc, ls));
      CHECK(b.lineStart == ls && b.contentStart >= ls && b.contentStart <= b.contentEnd && b.contentEnd <= b.lineEnd);

      std::vector<Shown> at(b.contentEnd - ls + 1, Shown{0, 0});
      md::Pos p = parser.start(b, true);
      CHECK(p.off == ls);
      int guard = 0;
      for (;;) {
        const size_t before = p.off;
        const md::Token t = parser.nextToken(p, b, true);
        if (t.eol) break;
        // The token is the character at the place the parser stood: nothing skipped.
        size_t i = before;
        const uint32_t cp = utf8Next(doc.data(), b.contentEnd, i);
        CHECK(t.cp == cp && p.off == i);
        if (before - ls < at.size()) at[before - ls] = Shown{t.cp, t.style};
        if (p.off <= before || ++guard > 100000) {
          CHECK(false);
          break;
        }
      }
      CHECK(p.off == b.contentEnd);

      const bool allMarkup = b.kind == md::Kind::Rule || b.kind == md::Kind::FenceMarker || b.kind == md::Kind::Blank;
      if (allMarkup) continue;  // not tokenised when hidden
      p = parser.start(b, false);
      CHECK(p.off == b.contentStart);
      size_t last = b.contentStart;
      for (;;) {
        const md::Token t = parser.nextToken(p, b, false);
        if (t.eol) break;
        // Find where this character came from: it ends at p.off.
        bool found = false;
        for (size_t len = 1; len <= 4 && len <= p.off - ls && !found; ++len) {
          size_t i = p.off - len;
          if (i < last) break;
          if (utf8Next(doc.data(), b.contentEnd, i) != t.cp || i != p.off) continue;
          const Shown& shown = at[p.off - len - ls];
          CHECK(shown.cp == t.cp);
          CHECK((shown.style & ~md::kMark) == t.style);  // styled alike in both forms
          found = true;
        }
        CHECK(found);
        CHECK(!(t.style & md::kMark));
        last = p.off;
      }
    }

    // Edits made through keepFenceBefore / fenceEdited keep the fence answers right.
    for (int e = 0; e < 25; ++e) {
      const size_t at = doc.empty() ? 0 : rng() % (doc.size() + 1);
      parser.keepFenceBefore(at);
      if (rng() % 3 == 0 && at < doc.size()) {
        const size_t n = 1 + rng() % 5;
        buf.erase(at, n);
        doc.erase(at, n);
      } else {
        const std::string ins = kMdPieces[rng() % kMdPieceCount];
        if (buf.insert(at, ins.data(), ins.size())) doc.insert(at, ins);
      }
      parser.fenceEdited();
      const std::vector<size_t> now = lineStarts(doc);
      for (int q = 0; q < 4; ++q) {
        const size_t ls = now[rng() % now.size()];
        CHECK(parser.inFenceAt(ls) == bruteInFence(doc, ls));
      }
    }
    CHECK(contents(buf) == doc);
  }
}

static int diffBits(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
  int n = 0;
  for (size_t i = 0; i < a.size(); ++i) n += __builtin_popcount(static_cast<unsigned>(a[i] ^ b[i]));
  return n;
}

// Draws the editor and checks what any state must satisfy: the view is settled
// (a second draw neither scrolls nor changes a pixel) and the cursor is on
// screen, exactly once.
static void checkEditorDraw(Editor& ed, Canvas& canvas, std::vector<uint8_t>& fb) {
  canvas.clear();
  ed.draw(canvas, 14, 40);
  const std::vector<uint8_t> first = fb;
  canvas.clear();
  CHECK(!ed.draw(canvas, 14, 40));
  CHECK(fb == first);
  canvas.clear();
  ed.draw(canvas, 14, 40, false);
  const int bits = diffBits(first, fb);
  if (bits == 0 && std::getenv("XTYPE_TEST_DEBUG")) {
    std::printf("no cursor: live=%d cursor=%zu top=%zu canvas=%dx%d\n", ed.live(), ed.cursor(), ed.top(), canvas.width(),
                canvas.height());
    FILE* f = std::fopen("/tmp/xtype_nocursor.pbm", "wb");
    if (f) {
      std::fprintf(f, "P4\n%d %d\n", Canvas::kPanelW, Canvas::kPanelH);
      std::fwrite(first.data(), 1, first.size(), f);
      std::fclose(f);
    }
  }
  CHECK(bits > 0);          // the cursor was drawn
  CHECK(bits <= 2 * 120);   // and is one bar, not two
}

static void testLiveEditor() {
  std::vector<uint8_t> fb(Canvas::kBufferBytes);
  Canvas canvas(fb.data());
  canvas.setOrientation(Orientation::Portrait);
  TextBuffer buf;
  CHECK(buf.allocate(60000));
  Editor ed(buf);
  ed.setLiveLayout(2, 452, 700);
  ed.reset();
  CHECK(ed.live());
  checkEditorDraw(ed, canvas, fb);  // empty note

  // Typing a note key by key, drawing after each, as the device does.
  const std::string typed = "# Title\n\nSome **bold**, *italic*, `code`, ~~gone~~ and a [link](http://x.y) here.\n"
                            "- item one\n  - nested\n1. first\n> quoted\n- [ ] todo\n- [x] done\n---\n```\nint x;\n```\n"
                            "## Second\nlast line";
  for (char ch : typed) {
    CHECK(ed.insert(&ch, 1));
    checkEditorDraw(ed, canvas, fb);
  }
  CHECK(contents(buf) == typed);

  // Walking the cursor through every position, both ways.
  ed.docStart();
  for (size_t i = 0; i <= typed.size(); ++i) {
    CHECK(ed.cursor() == i);
    checkEditorDraw(ed, canvas, fb);
    ed.right();
  }
  // Down from the top reaches the last line, always moving forward; Up returns.
  ed.docStart();
  for (int n = 0;; ++n) {
    const size_t before = ed.cursor();
    ed.down();
    checkEditorDraw(ed, canvas, fb);
    if (ed.cursor() == before) break;
    CHECK(ed.cursor() > before);
    if (n > 1000) {
      CHECK(false);
      break;
    }
  }
  CHECK(ed.cursor() >= typed.rfind('\n') + 1);
  for (int n = 0;; ++n) {
    const size_t before = ed.cursor();
    ed.up();
    checkEditorDraw(ed, canvas, fb);
    if (ed.cursor() == before) break;
    CHECK(ed.cursor() < before);
    if (n > 1000) {
      CHECK(false);
      break;
    }
  }
  CHECK(ed.cursor() <= typed.find('\n'));

  // Home and End work on the line as shown.
  ed.docStart();
  ed.lineEnd();
  CHECK(ed.cursor() == 7);  // after "# Title"
  ed.lineStart();
  CHECK(ed.cursor() == 0);

  // A heading is drawn larger and bolder than the same words as plain text,
  // whether or not the cursor is on it.
  auto inkOf = [&](const std::string& text, size_t cursor) {
    loadBuf(buf, text);
    ed.reset(cursor);
    canvas.clear();
    ed.draw(canvas, 14, 40, false);
    int black = 0;
    for (uint8_t byte : fb) black += __builtin_popcount(static_cast<unsigned>(static_cast<uint8_t>(~byte)));
    return black;
  };
  const int plainInk = inkOf("Title\n\nx", 8);
  const int headingInk = inkOf("# Title\n\nx", 10);
  const int headingRevealed = inkOf("# Title\n\nx", 3);
  CHECK(headingInk > plainInk * 3 / 2);
  CHECK(headingRevealed > headingInk);  // the "# " is shown too

  // Lines the cursor is not on are drawn as the reading view draws them. (No
  // blank lines or fences here: the editor gives those a full line each.)
  const std::string same = "# Head\n**bold** and *it* `code` ~~s~~ [l](u) wraps around onto a second line of the screen\n"
                           "- item one\n  - nested item\n1. first\n> quote\n- [x] done\n- [ ] todo\n---\nplain last line";
  loadBuf(buf, same);
  ed.reset(same.size());
  canvas.clear();
  ed.draw(canvas, 14, 40, false);
  const std::vector<uint8_t> live = fb;
  MarkdownView view(buf);
  view.setLayout(2, 452, 700);
  view.open(0);
  canvas.clear();
  view.draw(canvas, 14, 40);
  CHECK(fb == live);

  // Moving the cursor onto a line shows its markup; moving off hides it again.
  loadBuf(buf, "**bold**\nplain");
  ed.reset(9);
  canvas.clear();
  ed.draw(canvas, 14, 40, false);
  const std::vector<uint8_t> hidden = fb;
  ed.up();
  canvas.clear();
  ed.draw(canvas, 14, 40, false);
  CHECK(fb != hidden);
  ed.down();
  canvas.clear();
  ed.draw(canvas, 14, 40, false);
  CHECK(fb == hidden);

  // Scrolling: typing past the bottom keeps the cursor on screen, and a jump
  // shows the text that leads up to it.
  loadBuf(buf, "");
  ed.reset();
  for (int i = 0; i < 120; ++i) {
    const std::string line = (i % 9 == 0 ? "## Section " : "line ") + std::to_string(i) + "\n";
    CHECK(ed.insert(line.data(), line.size()));
    if (i % 5 == 0) checkEditorDraw(ed, canvas, fb);
  }
  checkEditorDraw(ed, canvas, fb);
  CHECK(ed.top() > 0);
  // Half pages in the rendered layout: the start of the note is 0, typing to
  // the end got well past it, and walking down from the start never goes back.
  {
    const int atEnd = ed.halfPage();
    CHECK(atEnd >= 6);
    ed.docStart();
    checkEditorDraw(ed, canvas, fb);
    CHECK(ed.halfPage() == 0 && ed.top() == 0);
    int last = 0;
    for (int i = 0; i < 400; ++i) {
      const size_t at = ed.cursor();
      ed.down();
      checkEditorDraw(ed, canvas, fb);
      CHECK(ed.halfPage() >= last && ed.halfPage() <= last + 1);
      last = ed.halfPage();
      if (ed.cursor() == at) break;
    }
    CHECK(last == atEnd);
    // Page Up moves the view exactly half a page each time, headings on screen
    // or not, until the start of the note is in view; then only the cursor moves.
    for (int k = atEnd - 1; k >= 0; --k) {
      ed.pageUp();
      checkEditorDraw(ed, canvas, fb);
      CHECK(ed.halfPage() == k);
    }
    CHECK(ed.top() == 0);
    for (int i = 0; i < 6; ++i) {
      ed.pageUp();
      checkEditorDraw(ed, canvas, fb);
    }
    CHECK(ed.halfPage() == 0 && ed.cursor() < 20);
    // Page Down the same, to the end.
    for (int k = 1; k <= atEnd; ++k) {
      ed.pageDown();
      checkEditorDraw(ed, canvas, fb);
      CHECK(ed.halfPage() == k);
    }
    for (int i = 0; i < 6; ++i) {
      ed.pageDown();
      checkEditorDraw(ed, canvas, fb);
    }
    CHECK(ed.halfPage() == atEnd && ed.cursor() >= buf.size() - 10);
    ed.docEnd();
  }
  ed.docStart();
  checkEditorDraw(ed, canvas, fb);
  CHECK(ed.top() == 0);
  ed.docEnd();
  checkEditorDraw(ed, canvas, fb);
  const size_t jumpTop = ed.top();
  CHECK(jumpTop > 0 && jumpTop < buf.size());
  for (int i = 0; i < 40; ++i) {
    ed.pageUp();
    checkEditorDraw(ed, canvas, fb);
  }
  CHECK(ed.cursor() < 40);
  for (int i = 0; i < 40; ++i) {
    ed.pageDown();
    checkEditorDraw(ed, canvas, fb);
  }
  CHECK(ed.cursor() >= buf.size() - 10);

  // Switching between the two layouts keeps the cursor and the text.
  const size_t keep = ed.cursor();
  ed.setLayout(&kFont_regular_28, 452, 20);
  CHECK(!ed.live() && ed.cursor() == keep);
  checkEditorDraw(ed, canvas, fb);
  canvas.setOrientation(Orientation::Landscape);
  ed.setLiveLayout(4, 772, 400);
  CHECK(ed.live() && ed.cursor() == keep);
  checkEditorDraw(ed, canvas, fb);
  canvas.setOrientation(Orientation::Portrait);

  // Speed: a keystroke and its redraw at the end of a full-size note, and in the
  // worst case of one enormous paragraph.
  for (int shape = 0; shape < 2; ++shape) {
    std::string big;
    while (big.size() < 47000) {
      big += shape == 0 ? "Some **bold** words and *more* of them in a line that goes on for a while, as prose does.\n"
                        : "word **b** ";
      if (shape == 0 && big.size() % 7 == 0) big += "\n## Heading\n\n- item\n";
    }
    loadBuf(buf, big);
    ed.setLiveLayout(0, 452, 740);
    ed.reset(buf.size());
    canvas.clear();
    ed.draw(canvas, 14, 40);
    const auto t0 = std::chrono::steady_clock::now();
    const int keys = 20;
    for (int k = 0; k < keys; ++k) {
      CHECK(ed.insert("x", 1));
      canvas.clear();
      ed.draw(canvas, 14, 40);
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / keys;
    if (std::getenv("XTYPE_TEST_TIMING")) std::printf("rendered editing, shape %d: %.2f ms per key\n", shape, ms);
    if (ms > 60.0) {
      std::printf("rendered editing is too slow: %.1f ms per key (shape %d)\n", ms, shape);
      CHECK(false);
    }
  }
}

static void testLiveEditorFuzz(bool validUtf8, uint32_t seed) {
  std::mt19937 rng(seed);
  TextBuffer buf;
  CHECK(buf.allocate(3000));
  Editor ed(buf);
  const Font* fonts[] = {&kFont_regular_20, &kFont_regular_28, &kFont_regular_39};
  ed.setLiveLayout(2, 452, 700);
  ed.reset();
  std::string model;
  std::vector<uint8_t> fb(Canvas::kBufferBytes);
  Canvas canvas(fb.data());
  canvas.setOrientation(Orientation::Portrait);

  for (int step = 0; step < 5000; ++step) {
    const size_t before = ed.cursor();
    const int op = static_cast<int>(rng() % 24);
    if (op < 9) {
      std::string ins;
      const int n = 1 + static_cast<int>(rng() % 6);
      for (int k = 0; k < n; ++k) {
        if (!validUtf8 && rng() % 5 == 0) {
          ins.push_back(static_cast<char>(rng() % 256 ? rng() % 256 : 0x80));
          if (ins.back() == '\0') ins.back() = '\xFF';
        } else {
          ins += kMdPieces[rng() % kMdPieceCount];
        }
      }
      const bool fits = model.size() + ins.size() <= 3000;
      CHECK(ed.insert(ins.data(), ins.size()) == fits);
      if (fits) {
        model.insert(before, ins);
        CHECK(ed.cursor() == before + ins.size());
      }
    } else if (op == 9 || op == 10) {
      const bool changed = ed.backspace();
      CHECK(changed == (before > 0));
      CHECK(ed.cursor() <= before);
      model.erase(ed.cursor(), before - ed.cursor());
    } else if (op == 11) {
      const size_t sizeBefore = buf.size();
      const bool changed = ed.del();
      CHECK(changed == (before < sizeBefore));
      CHECK(ed.cursor() == before);
      model.erase(before, sizeBefore - buf.size());
    } else if (op == 12) {
      ed.deleteWordBack();
      CHECK(ed.cursor() <= before);
      model.erase(ed.cursor(), before - ed.cursor());
    } else if (op == 13) {
      ed.left();
    } else if (op == 14) {
      ed.right();
    } else if (op == 15) {
      ed.up();
      CHECK(ed.cursor() <= before);
    } else if (op == 16) {
      ed.down();
      CHECK(ed.cursor() >= before);
    } else if (op == 17) {
      rng() % 2 ? ed.wordLeft() : ed.wordRight();
    } else if (op == 18) {
      if (rng() % 2) {
        ed.lineStart();
        CHECK(ed.cursor() <= before);
      } else {
        ed.lineEnd();
        CHECK(ed.cursor() >= before);
      }
    } else if (op == 19) {
      rng() % 2 ? ed.pageUp() : ed.pageDown();
    } else if (op == 20) {
      if (rng() % 8 == 0) (rng() % 2 ? ed.docStart() : ed.docEnd());
    } else if (op == 21) {
      // A new size, orientation or layout mid-edit. The text area stays on the
      // canvas, so that the cursor can be looked for.
      const bool portrait = rng() % 2;
      canvas.setOrientation(portrait ? Orientation::Portrait : Orientation::Landscape);
      const int width = portrait ? 452 : 772;
      if (rng() % 4 == 0) {
        ed.setLayout(fonts[rng() % 3], width, 3 + static_cast<int>(rng() % (portrait ? 10 : 5)));
      } else {
        ed.setLiveLayout(static_cast<int>(rng() % 5), width, 150 + static_cast<int>(rng() % (portrait ? 550 : 270)));
      }
    } else {
      canvas.clear();
      ed.draw(canvas, 14, 40);
    }

    CHECK(buf.size() == model.size());
    CHECK(ed.cursor() <= buf.size());
    if (validUtf8) CHECK(isBoundary(model, ed.cursor()));

    if (step % 23 == 0) {
      CHECK(contents(buf) == model);
      checkEditorDraw(ed, canvas, fb);
      // The view sits a whole number of half pages below the start of the note.
      CHECK(ed.halfPage() >= 0);
      if (!ed.live()) {
        long topIndex = 0;
        for (Line line = ed.lineAt(0); line.start != ed.top(); ++topIndex) {
          if (!ed.nextLine(line)) {
            topIndex = -1;
            break;
          }
        }
        const long half = ed.rows() / 2 > 0 ? ed.rows() / 2 : 1;
        CHECK(topIndex == ed.halfPage() * half);
      } else if (ed.top() == 0) {
        CHECK(ed.halfPage() == 0);
      }
    }
    if (step % 997 == 0 && ed.live()) {
      // From the top, Down must reach the last line in steps that only go
      // forward, and Up must come all the way back.
      const size_t keep = ed.cursor();
      ed.docStart();
      for (size_t n = 0; n <= model.size() + 2; ++n) {
        const size_t at = ed.cursor();
        ed.down();
        if (ed.cursor() == at) break;
        CHECK(ed.cursor() > at);
      }
      const size_t lastLine = model.rfind('\n') == std::string::npos ? 0 : model.rfind('\n') + 1;
      CHECK(ed.cursor() >= lastLine);
      for (size_t n = 0; n <= model.size() + 2; ++n) {
        const size_t at = ed.cursor();
        ed.up();
        if (ed.cursor() == at) break;
        CHECK(ed.cursor() < at);
      }
      const size_t firstEnd = model.find('\n') == std::string::npos ? model.size() : model.find('\n');
      CHECK(ed.cursor() <= firstEnd);
      ed.docStart();
      while (ed.cursor() < keep) ed.right();
    }
  }
  CHECK(contents(buf) == model);
}

// ---------------------------------------------------------------------------

static void testCanvasAndUi() {
  std::vector<uint8_t> fb(Canvas::kBufferBytes + 64, 0xAA);  // guard bytes after the buffer
  Canvas c(fb.data());
  for (int o = 0; o < kOrientationCount; ++o) {
    c.setOrientation(static_cast<Orientation>(o));
    c.clear();
    CHECK(c.width() * c.height() == 800 * 480);
    // Out-of-bounds drawing must be clipped, not written.
    c.fillRect(-50, -50, 2000, 2000);
    c.invertRect(-10, -10, 3000, 3000);
    c.pixel(-1, 0);
    c.pixel(c.width(), 0);
    c.pixel(0, c.height());
    c.drawText(kFont_bold_54, c.width() - 20, c.height() + 10, "Wgy");
    c.drawText(kFont_bold_54, -30, 5, "Wgy");
    c.drawRect(-5, -5, 0, 0);
    // Each corner maps to a distinct in-range bit.
    c.clear();
    c.pixel(0, 0);
    c.pixel(c.width() - 1, c.height() - 1);
    int black = 0;
    for (size_t i = 0; i < Canvas::kBufferBytes; ++i) black += __builtin_popcount(static_cast<uint8_t>(~fb[i]));
    CHECK(black == 2);

    ui::Menu menu;
    menu.title = "Notes";
    for (int i = 0; i < 40; ++i) menu.add("A fairly long note name number " + std::to_string(i), i % 3 ? "" : "12 KB");
    for (int i = 0; i < 45; ++i) {
      menu.draw(c);
      menu.moveDown();
    }
    CHECK(menu.selected == 5);
    menu.moveUp();
    CHECK(menu.selected == 4);
    // Rows with a second line are taller; paging must still show every row once.
    ui::Menu tall;
    tall.title = "Mixed";
    for (int i = 0; i < 23; ++i) {
      tall.add("Row " + std::to_string(i), i % 2 ? "v" : "", i % 3 == 0,
               i % 4 ? "312 words \xC2\xB7 saved 8:14 PM \xC2\xB7 not synced and more text than fits" : "");
    }
    for (int i = 0; i < 25; ++i) {
      tall.draw(c);
      tall.moveDown();
    }
    // A detail too long for one line breaks at its separators, nowhere else.
    {
      const Font& df = ui::smallFont();
      const std::string a = "8888 words", b = "saved 12/28/26 12:58 PM", d = "synced 12/28/26 12:58 PM";
      const std::string sep = " \xC2\xB7 ";
      const std::string all = a + sep + b + sep + d;
      const int wAll = df.textWidth(all.c_str());
      const int wAB = df.textWidth((a + sep + b).c_str());
      CHECK(ui::wrapDetail(df, all, wAll) == std::vector<std::string>{all});
      CHECK((ui::wrapDetail(df, all, wAll - 1) == std::vector<std::string>{a + sep + b, d}));
      CHECK((ui::wrapDetail(df, all, wAB) == std::vector<std::string>{a + sep + b, d}));
      CHECK((ui::wrapDetail(df, all, wAB - 1) == std::vector<std::string>{a, b, d}) ||
            (ui::wrapDetail(df, all, wAB - 1) == std::vector<std::string>{a, b + sep + d}));
      CHECK((ui::wrapDetail(df, all, 1) == std::vector<std::string>{a, b, d}));  // too narrow: one part a line
      CHECK((ui::wrapDetail(df, all, 0) == std::vector<std::string>{a, b, d}));
      CHECK(ui::wrapDetail(df, "", 100).empty());
      CHECK(ui::wrapDetail(df, "plain", 1) == std::vector<std::string>{"plain"});
      CHECK((ui::wrapDetail(df, "x" + sep, 1) == std::vector<std::string>{"x"}));  // trailing separator
      CHECK((ui::wrapDetail(df, sep + "x", 1) == std::vector<std::string>{"", "x"}));
      // Every width gives back the same parts in order, and no line overflows
      // unless it is a single part.
      for (int w = 0; w <= wAll + 4; w += 3) {
        const std::vector<std::string> lines = ui::wrapDetail(df, all, w);
        std::string joined;
        for (size_t i = 0; i < lines.size(); ++i) {
          joined += (i ? sep : "") + lines[i];
          CHECK(df.textWidth(lines[i].c_str()) <= w || lines[i].find(sep) == std::string::npos);
        }
        CHECK(joined == all);
      }
      ui::Menu wrapped;
      wrapped.title = "Wrapped";
      for (int i = 0; i < 30; ++i) wrapped.add("Note " + std::to_string(i), "", true, i % 2 ? all : a);
      for (int i = 0; i < 32; ++i) {
        wrapped.draw(c);
        wrapped.moveDown();
      }
    }
    ui::Menu emptyMenu;
    emptyMenu.moveDown();
    emptyMenu.moveUp();
    emptyMenu.draw(c);

    ui::TextField field;
    field.maxLen = 8;
    for (char ch : std::string("abcdefghij")) field.insert(ch);
    CHECK(field.text == "abcdefgh");
    CHECK(!field.insert('\n'));
    field.masked = true;
    ui::drawTextEntry(c, "Wi-Fi password", "Network: Some Very Long Network Name That Wraps", field, "Wrong password");
    field.maxLen = 200;
    field.masked = false;
    for (int i = 0; i < 150; ++i) field.insert('W');
    ui::drawTextEntry(c, "Name", "", field, nullptr);
    while (field.backspace()) {
    }
    CHECK(!field.backspace());
    ui::drawStatusBar(c, "A very long note title that cannot possibly fit in the bar at all, really", "1234 words  BT  100%");
    // The sleep screen: white on black, in any orientation, with or without a warning.
    for (const char* warning : {static_cast<const char*>(nullptr), "", "The last changes could not be saved.",
                                "a warning far too long for the screen, longer than the whole width of the display"}) {
      c.clear();
      ui::drawSleepScreen(c, warning);
      int blackPixels = 0;
      for (size_t i = 0; i < Canvas::kBufferBytes; ++i) blackPixels += __builtin_popcount(static_cast<uint8_t>(~fb[i]));
      const int total = Canvas::kPanelW * Canvas::kPanelH;
      CHECK(blackPixels > total * 80 / 100 && blackPixels < total * 97 / 100);
    }
    // The view marks and notices sit left of the battery level and never run into
    // the title, however little room is left; the two marks differ.
    for (ui::ViewIcon icon : {ui::ViewIcon::None, ui::ViewIcon::Markdown, ui::ViewIcon::Rendered}) {
      for (const char* notices : {static_cast<const char*>(nullptr), "", "CAPS", "NOT SAVED   CAPS   No keyboard",
                                  "a notice far too long for the bar, longer than the whole width of the screen"}) {
        ui::drawStatusBar(c, "A very long note title that cannot possibly fit in the bar at all, really", "100%", icon,
                          notices);
        ui::drawStatusBar(c, "A very long note title that cannot possibly fit in the bar at all, really", "100%", icon,
                          notices, "1234 of 5678");
        ui::drawStatusBar(c, "", "", icon, notices, "");
        ui::drawStatusBar(c, nullptr, nullptr, icon, notices, "2 of 7");
      }
    }
    {
      std::vector<uint8_t> shots[3];
      int k = 0;
      for (ui::ViewIcon icon : {ui::ViewIcon::None, ui::ViewIcon::Markdown, ui::ViewIcon::Rendered}) {
        c.clear();
        ui::drawStatusBar(c, "u", "90%", icon);
        shots[k++] = fb;
      }
      CHECK(shots[0] != shots[1] && shots[1] != shots[2] && shots[0] != shots[2]);
    }
    ui::drawHintBar(c, "Up/Down: move   OK: select   Back: cancel   and a lot more hint text than fits");
    {
      c.clear();
      const ui::ButtonIcon icons[4] = {ui::ButtonIcon::Back, ui::ButtonIcon::Confirm, ui::ButtonIcon::Up,
                                       ui::ButtonIcon::Down};
      ui::drawButtonBar(c, icons);
      std::vector<uint8_t> bar = fb;
      c.clear();
      const ui::ButtonIcon none[4] = {ui::ButtonIcon::None, ui::ButtonIcon::None, ui::ButtonIcon::None,
                                      ui::ButtonIcon::None};
      ui::drawButtonBar(c, none);
      CHECK(bar != fb);
      const ui::TextArea ca = ui::controlArea(c);
      CHECK(ca.x >= ui::kMargin && ca.y >= ui::statusBarHeight());
      CHECK(ca.width > 200 && ca.height > 200);
    }
    ui::drawMessage(c, "Title", "Body line one.\n\nSupercalifragilisticexpialidociousSupercalifragilisticexpialidocious end");
    ui::drawQr(c, "Sign in", "Scan and enter the code", "ABCD-EFGH", 33,
               [](void*, int x, int y) { return ((x * 7 + y * 13) % 3) == 0; }, nullptr);
  }
  for (size_t i = Canvas::kBufferBytes; i < fb.size(); ++i) CHECK(fb[i] == 0xAA);
}

// ---------------------------------------------------------------------------

static void report(HidKeyboard& kb, uint32_t now, uint8_t mods, std::initializer_list<uint8_t> keys) {
  uint8_t r[8] = {mods, 0, 0, 0, 0, 0, 0, 0};
  int i = 2;
  for (uint8_t k : keys) r[i++] = k;
  kb.feed(r, sizeof(r), now);
}

static std::string drain(HidKeyboard& kb) {
  std::string out;
  KeyEvent ev;
  while (kb.pop(ev)) {
    switch (ev.key) {
      case Key::Char:
        if (ev.ctrl) out += '^';
        out += ev.ch;
        break;
      case Key::Backspace:
        out += "<BS>";
        break;
      case Key::Enter:
        out += "<CR>";
        break;
      case Key::Left:
        out += "<L>";
        break;
      default:
        out += "<?>";
        break;
    }
  }
  return out;
}

static void testHidKeyboard() {
  const uint8_t A = 0x04, H = 0x0B, S = 0x16, T = 0x17, N1 = 0x1E, BS = 0x2A, CAPS = 0x39, LEFT = 0x50;
  const uint8_t LSHIFT = 0x02, LCTRL = 0x01, RALT = 0x40, LGUI = 0x08;

  // A repeatable key whose release never arrives. Held off, it emits nothing,
  // owes nothing for the time held off, and picks up again when allowed.
  {
    HidKeyboard stuck;
    report(stuck, 1000, 0, {BS});
    CHECK(drain(stuck) == "<BS>" && stuck.repeatingUsage() == BS);
    stuck.tick(1000 + HidKeyboard::kRepeatDelayMs);
    stuck.tick(1000 + HidKeyboard::kRepeatDelayMs + HidKeyboard::kRepeatIntervalMs);
    CHECK(drain(stuck) == "<BS>");  // never stacks repeats behind an unconsumed queue
    stuck.tick(1000 + HidKeyboard::kRepeatDelayMs + 2 * HidKeyboard::kRepeatIntervalMs);
    CHECK(drain(stuck) == "<BS>");
    for (uint32_t t = 1700; t < 4000; t += 7) stuck.holdRepeat(t);  // the keyboard has gone quiet
    CHECK(drain(stuck).empty() && stuck.repeatingUsage() == BS);
    stuck.tick(4000);  // heard from again, key still down: no burst for the silence
    CHECK(drain(stuck).empty());
    stuck.tick(4000 + HidKeyboard::kRepeatIntervalMs);
    CHECK(drain(stuck) == "<BS>");
    // Held off before the first repeat: the delay is not cut short.
    HidKeyboard early;
    report(early, 0, 0, {BS});
    drain(early);
    early.holdRepeat(10);
    early.tick(HidKeyboard::kRepeatDelayMs - 1);
    CHECK(drain(early).empty());
    early.tick(HidKeyboard::kRepeatDelayMs);
    CHECK(drain(early) == "<BS>");
    // Nothing repeating: holding off is a no-op.
    HidKeyboard idle;
    idle.holdRepeat(5);
    idle.tick(100000);
    CHECK(drain(idle).empty() && idle.repeatingUsage() == 0);

    // What a report shows as down, in each shape feed() takes.
    const uint8_t r8[8] = {0, 0, S, T, 0, 0, 0, 0};
    const uint8_t r9[9] = {1, 0, 0, S, 0, 0, 0, 0, 0};
    const uint8_t r7[7] = {0, T, S, 0, 0, 0, 0};
    const uint8_t up[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    CHECK(HidKeyboard::reportHasKey(r8, 8, S) && HidKeyboard::reportHasKey(r8, 8, T) && !HidKeyboard::reportHasKey(r8, 8, A));
    CHECK(HidKeyboard::reportHasKey(r9, 9, S) && !HidKeyboard::reportHasKey(r9, 9, 1));
    CHECK(HidKeyboard::reportHasKey(r7, 7, S) && HidKeyboard::reportHasKey(r7, 7, T));
    CHECK(!HidKeyboard::reportHasKey(up, 8, S) && !HidKeyboard::reportHasKey(up, 8, 0));
    CHECK(!HidKeyboard::reportHasKey(r8, 3, S) && !HidKeyboard::reportHasKey(nullptr, 8, S));
    CHECK(HidKeyboard::reportHasAnyKey(r8, 8) && HidKeyboard::reportHasAnyKey(r9, 9) &&
          HidKeyboard::reportHasAnyKey(r7, 7) && !HidKeyboard::reportHasAnyKey(up, 8));
    // The keyboard's own word that the key is up, fed as a report, ends the repeat.
    HidKeyboard told;
    report(told, 0, 0, {BS});
    drain(told);
    told.feed(up, sizeof(up), 600);
    told.tick(5000);
    CHECK(drain(told).empty() && told.repeatingUsage() == 0);

    // Printable characters never auto-repeat, while fast double-letters ("Mississippi") work.
    HidKeyboard letters;
    report(letters, 0, 0, {S});
    letters.tick(2000);
    CHECK(letters.repeatingUsage() == 0);
    CHECK(drain(letters) == "s");
    report(letters, 2010, 0, {});
    const uint8_t M = 0x10, I = 0x0C, P = 0x13;
    report(letters, 2020, LSHIFT, {M});
    report(letters, 2030, 0, {I});
    report(letters, 2040, 0, {S});
    report(letters, 2050, 0, {});
    report(letters, 2060, 0, {S});
    report(letters, 2070, 0, {I});
    report(letters, 2080, 0, {S});
    report(letters, 2090, 0, {});
    report(letters, 2100, 0, {S});
    report(letters, 2110, 0, {I});
    report(letters, 2120, 0, {P});
    report(letters, 2130, 0, {});
    report(letters, 2140, 0, {P});
    report(letters, 2150, 0, {I});
    report(letters, 2160, 0, {});
    CHECK(drain(letters) == "Mississippi");
  }

  HidKeyboard kb;
  // Slow rollover: 't' held 300 ms, then 'h' pressed while 't' is still down.
  // The stock decoder emitted "tth" here.
  report(kb, 0, 0, {T});
  kb.tick(300);
  report(kb, 300, 0, {T, H});
  report(kb, 350, 0, {H});
  report(kb, 400, 0, {});
  kb.tick(400);
  CHECK(drain(kb) == "th");
  CHECK(!kb.anyKeyHeld());

  // Keys may move between slots without being re-emitted.
  report(kb, 500, 0, {A, S});
  report(kb, 510, 0, {S, A});
  report(kb, 520, 0, {S});
  report(kb, 530, 0, {});
  CHECK(drain(kb) == "as");

  // Shift, digits and symbols.
  report(kb, 600, LSHIFT, {A});
  report(kb, 610, LSHIFT, {});
  report(kb, 620, LSHIFT, {N1});
  report(kb, 630, 0, {});
  CHECK(drain(kb) == "A!");

  // Modifier-only reports produce nothing (the stock decoder's generic path
  // could turn them into characters).
  for (uint8_t m : {LSHIFT, LCTRL, RALT, LGUI, uint8_t{0x04}, uint8_t{0x20}}) {
    report(kb, 700, m, {});
    report(kb, 710, 0, {});
  }
  CHECK(drain(kb).empty());

  // Caps Lock toggles letters only; Shift inverts it.
  report(kb, 800, 0, {CAPS});
  report(kb, 810, 0, {});
  CHECK(kb.capsLock());
  report(kb, 820, 0, {A});
  report(kb, 830, 0, {});
  report(kb, 840, LSHIFT, {A});
  report(kb, 850, 0, {});
  report(kb, 860, 0, {N1});
  report(kb, 870, 0, {});
  CHECK(drain(kb) == "Aa1");
  // Ctrl shortcuts report the unshifted key even with Caps Lock on, and Command works as Ctrl.
  report(kb, 880, LCTRL, {S});
  report(kb, 890, 0, {});
  report(kb, 900, LGUI, {S});
  report(kb, 910, 0, {});
  CHECK(drain(kb) == "^s^s");
  report(kb, 920, 0, {CAPS});
  report(kb, 930, 0, {});
  CHECK(!kb.capsLock());

  // Auto-repeat: starts after the delay, runs at most 1 per tick, stops on release.
  report(kb, 1000, 0, {BS});
  kb.tick(1000 + HidKeyboard::kRepeatDelayMs - 1);
  CHECK(drain(kb) == "<BS>");
  kb.tick(1000 + HidKeyboard::kRepeatDelayMs);
  CHECK(drain(kb) == "<BS>");
  kb.tick(1000 + HidKeyboard::kRepeatDelayMs + HidKeyboard::kRepeatIntervalMs);
  CHECK(drain(kb) == "<BS>");
  kb.tick(1000 + HidKeyboard::kRepeatDelayMs + 2 * HidKeyboard::kRepeatIntervalMs);
  CHECK(drain(kb) == "<BS>");
  report(kb, 1700, 0, {});
  kb.tick(5000);
  CHECK(drain(kb).empty());

  // A release that is already queued when the loop wakes from a long stall must
  // win: feed first, then tick, and nothing repeats.
  report(kb, 6000, 0, {BS});
  CHECK(drain(kb) == "<BS>");
  report(kb, 6100, 0, {});  // released during the stall
  kb.tick(7000);
  CHECK(drain(kb).empty());

  // A long stall while the key really is held yields a single repeat (no burst or backlog).
  report(kb, 8000, 0, {LEFT});
  CHECK(drain(kb) == "<L>");
  kb.tick(8000 + 2000);
  CHECK(drain(kb) == "<L>");
  kb.tick(8000 + 2010);
  CHECK(drain(kb).empty());  // no catch-up owed
  // Any report change purges queued repeat events while preserving real presses.
  kb.tick(8000 + 2010 + HidKeyboard::kRepeatIntervalMs);
  report(kb, 8000 + 2020 + HidKeyboard::kRepeatIntervalMs, 0, {LEFT, A});
  CHECK(drain(kb) == "a");
  kb.cancelRepeat();
  kb.tick(8000 + 3000);
  CHECK(drain(kb).empty());
  // ...and the guard stops repeating altogether after kRepeatMaxMs.
  kb.tick(8000 + HidKeyboard::kRepeatMaxMs + 1);
  kb.tick(8000 + HidKeyboard::kRepeatMaxMs + 500);
  CHECK(drain(kb).empty());
  report(kb, 50000, 0, {});

  // Shortcuts never repeat, including when Ctrl goes down mid-hold.
  report(kb, 60000, LCTRL, {S});
  kb.tick(62000);
  CHECK(drain(kb) == "^s");
  report(kb, 62010, 0, {});
  report(kb, 63000, 0, {S});
  report(kb, 63100, LCTRL, {S});
  kb.tick(64000);
  CHECK(drain(kb) == "s");
  report(kb, 64010, 0, {});

  // reset() (link loss) cancels a held key.
  report(kb, 70000, 0, {BS});
  CHECK(drain(kb) == "<BS>");
  kb.reset();
  kb.tick(75000);
  CHECK(drain(kb).empty());
  CHECK(!kb.anyKeyHeld());

  // Rollover-error reports leave the state untouched.
  report(kb, 80000, 0, {A});
  report(kb, 80010, 0, {1, 1, 1, 1, 1, 1});
  report(kb, 80020, 0, {A, H});
  report(kb, 80030, 0, {});
  CHECK(drain(kb) == "ah");

  // Other report shapes: 9 bytes with a report id, 7 bytes without the reserved byte.
  const uint8_t r9[9] = {1, LSHIFT, 0, T, 0, 0, 0, 0, 0};
  const uint8_t r9up[9] = {1, 0, 0, 0, 0, 0, 0, 0, 0};
  kb.feed(r9, 9, 90000);
  kb.feed(r9up, 9, 90010);
  const uint8_t r7[7] = {0, H, 0, 0, 0, 0, 0};
  const uint8_t r7up[7] = {0, 0, 0, 0, 0, 0, 0};
  kb.feed(r7, 7, 90020);
  kb.feed(r7up, 7, 90030);
  CHECK(drain(kb) == "Th");
  // Media-key and mouse-sized reports are ignored, as are null/empty inputs.
  const uint8_t media[2] = {0x04, 0x00};
  kb.feed(media, 2, 90040);
  kb.feed(media, 0, 90050);
  kb.feed(nullptr, 8, 90060);
  CHECK(drain(kb).empty());

  // Queue overflow drops events without corrupting state.
  for (int i = 0; i < 200; ++i) {
    report(kb, 100000 + static_cast<uint32_t>(i) * 10, 0, {A});
    report(kb, 100005 + static_cast<uint32_t>(i) * 10, 0, {});
  }
  const std::string many = drain(kb);
  CHECK(!many.empty() && many.size() < 200);
  for (char ch : many) CHECK(ch == 'a');

  // Random reports: must never crash or emit anything unprintable.
  std::mt19937 rng(7);
  for (int i = 0; i < 200000; ++i) {
    uint8_t r[9];
    for (auto& b : r) b = static_cast<uint8_t>(rng() % 3 == 0 ? rng() : 0);
    kb.feed(r, 1 + rng() % 9, static_cast<uint32_t>(i) * 7);
    kb.tick(static_cast<uint32_t>(i) * 7 + 3);
    KeyEvent ev;
    while (kb.pop(ev)) {
      CHECK(ev.key != Key::None);
      if (ev.key == Key::Char) CHECK(ev.ch >= 0x20 && ev.ch <= 0x7E);
    }
  }
}

static void testUtil() {
  CHECK(sanitizeNoteName("Chapter 7") == "Chapter 7");
  CHECK(sanitizeNoteName("  hello   world  ") == "hello world");
  CHECK(sanitizeNoteName("../../etc/passwd") == "etcpasswd");
  CHECK(sanitizeNoteName("a/b\\c:d*e?f\"g<h>i|j") == "abcdefghij");
  CHECK(sanitizeNoteName("...") == "");
  CHECK(sanitizeNoteName("") == "");
  CHECK(sanitizeNoteName(" . ") == "");
  CHECK(sanitizeNoteName("notes.") == "notes");
  CHECK(sanitizeNoteName(".hidden") == "hidden");
  CHECK(sanitizeNoteName("caf\xC3\xA9") == "caf");
  CHECK(sanitizeNoteName(std::string(500, 'x')).size() == kMaxNoteNameLen);
  CHECK(sanitizeNoteName(std::string("a\0b\nc", 5)) == "abc");

  CHECK(crc32Update(0, "123456789", 9) == 0xCBF43926u);  // standard check value
  CHECK(crc32Update(crc32Update(0, "1234", 4), "56789", 5) == 0xCBF43926u);
  CHECK(crc32Update(0, "", 0) == 0);

  CHECK(urlEncode("abc-_.~XYZ019") == "abc-_.~XYZ019");
  CHECK(urlEncode("a b&c=d/e+f") == "a%20b%26c%3Dd%2Fe%2Bf");
  CHECK(urlEncode("\xC3\xA9") == "%C3%A9");

  CHECK(nameLess("apple", "Banana"));
  CHECK(nameLess("Apple", "banana"));
  CHECK(!nameLess("banana", "Apple"));
  CHECK(nameLess("note", "note 2"));
  CHECK(!nameLess("same", "same"));
  CHECK(nameLess("Same", "same") != nameLess("same", "Same"));  // total order
}

static void testTouchKeyboard() {
  std::vector<uint8_t> fb(Canvas::kBufferBytes, 0xFF);
  Canvas c(fb.data());

  auto bitAtPanel = [&](int px, int py) {
    const uint8_t byte = fb[py * Canvas::kPanelStride + (px >> 3)];
    return (byte & static_cast<uint8_t>(0x80u >> (px & 7))) == 0;
  };

  for (int o = 0; o < kOrientationCount; ++o) {
    const auto ori = static_cast<Orientation>(o);
    c.setOrientation(ori);

    // mapTouch(nx, ny) must round-trip with Canvas::pixel(x, y) across all 4 orientations.
    const float probes[][2] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f}, {0.25f, 0.75f}, {0.82f, 0.14f}};
    for (const auto& p : probes) {
      c.clear();
      int lx = -1, ly = -1;
      c.mapTouch(p[0], p[1], lx, ly);
      CHECK(lx >= 0 && lx < c.width() && ly >= 0 && ly < c.height());
      c.pixel(lx, ly, true);
      const int expectedPx = static_cast<int>(p[0] * static_cast<float>(Canvas::kPanelW - 1) + 0.5f);
      const int expectedPy = static_cast<int>(p[1] * static_cast<float>(Canvas::kPanelH - 1) + 0.5f);
      CHECK(bitAtPanel(expectedPx, expectedPy));
    }

    CHECK(ui::hitTestKeyboardToggle(c, c.width() - 20, 10));
    CHECK(!ui::hitTestKeyboardToggle(c, 20, 10));
    CHECK(!ui::hitTestKeyboardToggle(c, c.width() - 20, c.height() / 2));
    CHECK(ui::hitTestViewToggle(c, c.width() - 120, 10));
    CHECK(!ui::hitTestViewToggle(c, c.width() - 20, 10));
    CHECK(!ui::hitTestViewToggle(c, 20, 10));

    ui::TouchKeyboard kb;
    CHECK(kb.height(c) > 180 && kb.height(c) < c.height() / 2 + 80);
    CHECK(kb.top(c) + kb.height(c) == c.height());

    // Draws cleanly with kb toggle in status bar and across all 3 layers.
    c.clear();
    ui::drawStatusBar(c, "Note", "90%", ui::ViewIcon::Markdown, nullptr, "Page 1", true, true);
    kb.draw(c);

    // Out-of-bounds tap above keyboard returns None.
    CHECK(kb.hitTest(c, c.width() / 2, kb.top(c) - 10).action == ui::OskAction::None);

    // Verify all 95 printable ASCII characters (0x20..0x7E) plus all special actions are reachable.
    bool seenAscii[128] = {};
    bool seenBs = false, seenEnter = false, seenTab = false, seenLeft = false, seenRight = false, seenHide = false;
    const ui::TouchKeyboard::Layer layers[] = {
        ui::TouchKeyboard::Layer::Letters,
        ui::TouchKeyboard::Layer::Numbers,
        ui::TouchKeyboard::Layer::Symbols,
    };
    for (ui::TouchKeyboard::Layer layer : layers) {
      const int shiftModes = (layer == ui::TouchKeyboard::Layer::Letters) ? 2 : 1;
      for (int s = 0; s < shiftModes; ++s) {
        const auto sh = s ? ui::TouchKeyboard::Shift::Caps : ui::TouchKeyboard::Shift::Off;
        for (int row = 0; row < 4; ++row) {
          const int ry = kb.top(c) + 12 + row * (c.isPortrait() ? 69 : 55);
          for (int rx = 12; rx < c.width(); rx += 16) {
            ui::TouchKeyboard probe;
            probe.setLayer(layer);
            probe.setShift(sh);
            const ui::OskResult res = probe.hitTest(c, rx, ry);
            if (res.action == ui::OskAction::Char) {
              const unsigned char uch = static_cast<unsigned char>(res.ch);
              if (uch < 128) seenAscii[uch] = true;
            } else if (res.action == ui::OskAction::Backspace) {
              seenBs = true;
            } else if (res.action == ui::OskAction::Enter) {
              seenEnter = true;
            } else if (res.action == ui::OskAction::Tab) {
              seenTab = true;
            } else if (res.action == ui::OskAction::Left) {
              seenLeft = true;
            } else if (res.action == ui::OskAction::Right) {
              seenRight = true;
            } else if (res.action == ui::OskAction::Hide) {
              seenHide = true;
            }
          }
        }
      }
    }
    for (int ch = 0x20; ch <= 0x7E; ++ch) {
      if (!seenAscii[ch]) std::printf("Missing ASCII 0x%02X (%c) in orientation %d\n", ch, ch, o);
      CHECK(seenAscii[ch]);
    }
    CHECK(seenBs && seenEnter && seenTab && seenLeft && seenRight && seenHide);
  }

  // Interactive Shift & Caps state machine + layer toggle in Portrait.
  c.setOrientation(Orientation::Portrait);
  ui::TouchKeyboard kb;
  const int row2Y = kb.top(c) + 1 + 6 + 2 * (63 + 6) + 30;
  const int row0Y = kb.top(c) + 1 + 6 + 30;
  const int row3Y = kb.top(c) + 1 + 6 + 3 * (63 + 6) + 30;
  // Unshifted 'q'
  CHECK(kb.hitTest(c, 24, row0Y).ch == 'q');
  // Tap Shift -> Once
  CHECK(kb.hitTest(c, 24, row2Y).action == ui::OskAction::StateChanged);
  CHECK(kb.shift() == ui::TouchKeyboard::Shift::Once);
  CHECK(kb.hitTest(c, 24, row0Y).ch == 'Q');
  CHECK(kb.shift() == ui::TouchKeyboard::Shift::Off);
  CHECK(kb.hitTest(c, 24, row0Y).ch == 'q');
  // Tap Shift twice -> Caps
  CHECK(kb.hitTest(c, 24, row2Y).action == ui::OskAction::StateChanged);
  CHECK(kb.hitTest(c, 24, row2Y).action == ui::OskAction::StateChanged);
  CHECK(kb.shift() == ui::TouchKeyboard::Shift::Caps);
  CHECK(kb.hitTest(c, 24, row0Y).ch == 'Q');
  CHECK(kb.shift() == ui::TouchKeyboard::Shift::Caps);
  // Tap Shift again -> Off
  CHECK(kb.hitTest(c, 24, row2Y).action == ui::OskAction::StateChanged);
  CHECK(kb.shift() == ui::TouchKeyboard::Shift::Off);
  // Tap 123 -> Numbers -> #+= -> Symbols -> ABC -> Letters
  CHECK(kb.hitTest(c, 30, row3Y).action == ui::OskAction::StateChanged);
  CHECK(kb.layer() == ui::TouchKeyboard::Layer::Numbers);
  CHECK(kb.hitTest(c, 24, row0Y).ch == '1');
  CHECK(kb.hitTest(c, 24, row2Y).action == ui::OskAction::StateChanged);
  CHECK(kb.layer() == ui::TouchKeyboard::Layer::Symbols);
  CHECK(kb.hitTest(c, 24, row0Y).ch == '[');
  CHECK(kb.hitTest(c, 30, row3Y).action == ui::OskAction::StateChanged);
  CHECK(kb.layer() == ui::TouchKeyboard::Layer::Letters);
  // Tap Hide -> Hide
  CHECK(kb.hitTest(c, c.width() - 24, row3Y).action == ui::OskAction::Hide);

  // Touch menu row hit-testing and paging across all 4 orientations.
  ui::Menu menu;
  menu.title = "Settings";
  for (int i = 0; i < 16; ++i) menu.add("Item " + std::to_string(i));
  for (int o = 0; o < kOrientationCount; ++o) {
    c.setOrientation(static_cast<Orientation>(o));
    menu.selected = 0;
    c.clear();
    const ui::MenuLayout page0 = menu.draw(c, /*reserveButtonBar=*/false, /*showBackChevron=*/true);
    CHECK(!page0.rows.empty());
    CHECK(page0.rows[0].h >= 60);
    c.clear();
    const ui::MenuLayout nonTouch = menu.draw(c, /*reserveButtonBar=*/true, /*showBackChevron=*/false);
    CHECK(!nonTouch.rows.empty());
    CHECK(page0.rows[0].h > nonTouch.rows[0].h);
    CHECK(page0.pages > 1);
    CHECK(page0.page == 0);
    CHECK(page0.nextPageIndex == static_cast<int>(page0.rows.size()));
    CHECK(page0.prevPageIndex >= page0.nextPageIndex);
    CHECK(page0.hitTestRow(page0.area.x + 20, page0.titleY + 5) == -1);
    for (const ui::MenuRowHit& r : page0.rows) {
      CHECK(page0.hitTestRow(page0.area.x + 20, r.y + r.h / 2) == r.index);
    }
    menu.selected = page0.nextPageIndex;
    const ui::MenuLayout page1 = menu.draw(c, /*reserveButtonBar=*/false, /*showBackChevron=*/true);
    CHECK(page1.page == 1);
    CHECK(page1.prevPageIndex == 0);
  }

  // Verify filled triangle pixels render for submenu right arrow and header back arrow.
  c.setOrientation(Orientation::Landscape);
  ui::Menu subMenu;
  subMenu.title = "Settings";
  subMenu.add("Sub", {}, false, {}, true);
  c.clear();
  const ui::MenuLayout subLay = subMenu.draw(c, /*reserveButtonBar=*/false, /*showBackChevron=*/true);
  bool backArrowLit = false;
  for (int y = subLay.titleY; y < subLay.titleY + subLay.titleH; ++y) {
    for (int x = subLay.area.x; x < subLay.area.x + 8; ++x) {
      if (bitAtPanel(x, y)) backArrowLit = true;
    }
  }
  CHECK(backArrowLit);
  bool subArrowLit = false;
  for (int y = subLay.rows[0].y; y < subLay.rows[0].y + subLay.rows[0].h; ++y) {
    for (int x = subLay.area.x + subLay.area.width - 10; x < subLay.area.x + subLay.area.width; ++x) {
      if (bitAtPanel(x, y)) subArrowLit = true;
    }
  }
  CHECK(subArrowLit);

  // Editor::tap in plain and rendered modes.
  TextBuffer ebuf;
  CHECK(ebuf.allocate(512));
  const char sample[] = "hello world\nsecond **bold** line\n";
  CHECK(ebuf.insert(0, sample, sizeof(sample) - 1));
  Editor ed(ebuf);
  const Font& body = ui::uiFont();
  ed.setLayout(&body, 400, 20);
  ed.reset(0);
  const int step = ed.lineAdvance();
  // Tap at start of second line ("second...") -> offset 12
  CHECK(ed.tap(0, step + 4));
  CHECK(ed.cursor() == 12);
  // Tap middle of first line ("hello world") -> inside (0, 12)
  CHECK(ed.tap(body.textWidth("hello "), 4));
  CHECK(ed.cursor() == 6);
  // Tap below last line -> end of buffer
  CHECK(ed.tap(0, step * 10));
  CHECK(ed.cursor() == ebuf.size());

  // Rendered mode: tap back onto line 1 ("second **bold** line") and below end
  ed.setLiveLayout(1, 400, 600);
  ed.reset(0);
  CHECK(ed.tap(0, step + 4));
  CHECK(ed.cursor() == 12);
  CHECK(ed.tap(0, step * 10));
  CHECK(ed.cursor() == ebuf.size());
  ebuf.release();

  // MenuItem home icon + wrapped prose detail increases row height and draws icon pixels.
  ui::Menu homeMenu;
  homeMenu.title = "Note";
  homeMenu.add("Plain");
  homeMenu.add("Home screen", {}, false,
               "When you're viewing a note, a short press of the bottom button opens the note settings, "
               "a long press brings you to the home menu.",
               true, true);
  c.setOrientation(Orientation::Portrait);
  c.clear();
  const ui::MenuLayout hl = homeMenu.draw(c, /*reserveButtonBar=*/false, /*showBackChevron=*/true);
  CHECK(hl.rows.size() == 2);
  CHECK(hl.rows[1].h > hl.rows[0].h + 20);

  // Infographic MenuStat card sits above clickable rows, isn't hit-tested, and keeps 5 touch rows on 1 page.
  ui::Menu noteCardMenu;
  noteCardMenu.title = "Hello from X4 Pro";
  noteCardMenu.addStat("Words", "17");
  noteCardMenu.addStat("Synced words", "17");
  noteCardMenu.addStat("Last saved", "11/29/26 1:42 PM");
  noteCardMenu.addStat("Last synced", "11/29/26 1:31 PM");
  noteCardMenu.add("Save / Sync");
  noteCardMenu.add("Rename", {}, false, {}, true);
  noteCardMenu.add("On-screen keyboard", "Shown");
  noteCardMenu.add("Markdown ReadMe", {}, false, {}, true);
  noteCardMenu.add("Home screen", {}, false,
                   "When you're viewing a note, a short press of the bottom button opens the note settings, "
                   "a long press brings you to the home menu.",
                   true, true);
  c.clear();
  const ui::MenuLayout ncl = noteCardMenu.draw(c, /*reserveButtonBar=*/false, /*showBackChevron=*/true);
  CHECK(ncl.pages == 1);
  CHECK(ncl.rows.size() == 5);
  CHECK(ncl.rows[0].y > ncl.titleY + ncl.titleH + 100);
  CHECK(ncl.hitTestRow(ncl.area.x + 20, ncl.rows[0].y - 10) == -1);
}

int main() {
  testUtf8();
  testFonts();
  testTextBuffer();
  testEditorBasics();
  for (uint32_t seed = 1; seed <= 6; ++seed) testEditorFuzz(true, seed);
  for (uint32_t seed = 101; seed <= 106; ++seed) testEditorFuzz(false, seed);
  testMarkdown();
  for (uint32_t seed = 1; seed <= 4; ++seed) testMarkdownFuzz(seed);
  for (uint32_t seed = 1; seed <= 4; ++seed) testMarkdownReveal(seed);
  testLiveEditor();
  for (uint32_t seed = 1; seed <= 4; ++seed) testLiveEditorFuzz(true, seed);
  for (uint32_t seed = 101; seed <= 104; ++seed) testLiveEditorFuzz(false, seed);
  testCanvasAndUi();
  testTouchKeyboard();
  testHidKeyboard();
  testUtil();
  std::printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures ? 1 : 0;
}
