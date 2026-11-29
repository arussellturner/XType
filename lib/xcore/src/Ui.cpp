#include "xcore/Ui.h"

#include <cstdio>
#include <cstring>

#include "xcore/FontData.h"

namespace xcore::ui {

namespace {
constexpr int kBarPad = 5;   // vertical padding inside status/hint bars
constexpr int kRowPad = 7;   // vertical padding inside menu rows
constexpr int kTextTopGap = 6;
constexpr int kTextBottomGap = 4;

struct Content {
  int x, y, width, height;
};
// Area between the status bar and the hint bar.
Content contentArea(const Canvas& c) {
  const int top = statusBarHeight() + 10;
  return {kMargin, top, c.width() - 2 * kMargin, c.height() - top - hintBarHeight() - 6};
}
}  // namespace

const Font& uiFont() { return face(Face::Regular, 1); }
const Font& uiBoldFont() { return face(Face::Bold, 1); }
const Font& smallFont() { return face(Face::Regular, 0); }

int statusBarHeight() { return smallFont().lineHeight + 2 * kBarPad; }
int hintBarHeight() { return smallFont().lineHeight + 2 * kBarPad; }

namespace {
// The Markdown mark, 30 x 18: a rounded frame around "M" and a down arrow. One
// word per row, bit 29 leftmost.
constexpr int kViewIconW = 30;
constexpr int kViewIconH = 18;
constexpr uint32_t kMarkdownIcon[kViewIconH] = {
    0x0FFFFFFC, 0x1FFFFFFE, 0x38000007, 0x30000003, 0x30000003, 0x31830303,
    0x31C70303, 0x31EF0303, 0x31BB0303, 0x31931FE3, 0x31830FC3, 0x31830783,
    0x31830303, 0x30000003, 0x30000003, 0x38000007, 0x1FFFFFFE, 0x0FFFFFFC};
}  // namespace

void drawStatusBar(Canvas& c, const char* left, const char* right, ViewIcon icon, const char* notices,
                   const char* page) {
  const Font& f = smallFont();
  const int baseline = kBarPad + f.ascent;
  int x = c.width() - kMargin;  // everything on the right is laid out leftwards from here
  if (right && *right) {
    x -= f.textWidth(right);
    c.drawText(f, x, baseline, right);
    x -= 12;
  }
  if (icon != ViewIcon::None) {
    x -= kViewIconW;
    if (icon == ViewIcon::Markdown) {
      // Sits on the text: two pixels below the baseline, as tall as a capital and a little more.
      const int top = baseline + 2 - kViewIconH;
      for (int row = 0; row < kViewIconH; ++row) {
        for (int col = 0; col < kViewIconW; ++col) {
          if (kMarkdownIcon[row] & (1u << (kViewIconW - 1 - col))) c.pixel(x + col, top + row);
        }
      }
    } else {
      const Font& bold = face(Face::Bold, 0);
      c.drawText(bold, x + (kViewIconW - bold.textWidth("Aa")) / 2, baseline, "Aa");
    }
    x -= 12;
  }
  for (const char* text : {page, notices}) {
    if (!text || !*text) continue;
    x -= f.textWidth(text);
    c.drawText(f, x, baseline, text);
    x -= 12;
  }
  if (left && *left && x > kMargin) c.drawTextEllipsis(f, kMargin, baseline, left, x - kMargin);
  c.hline(0, statusBarHeight() - 1, c.width());
}

void drawHintBar(Canvas& c, const char* text) {
  const Font& f = smallFont();
  const int top = c.height() - hintBarHeight();
  c.hline(0, top, c.width());
  if (text && *text) c.drawTextEllipsis(f, kMargin, top + 1 + kBarPad + f.ascent, text, c.width() - 2 * kMargin);
}

bool drawButtonBar(Canvas& c, const char* const labels[4]) {
  if (c.orientation() != Orientation::Portrait) return false;
  // Left edges and width of the areas above the four buttons on the 480 px wide
  // screen (the same positions CrossPoint labels them at).
  constexpr int kX[4] = {25, 130, 245, 350};
  constexpr int kW = 106;
  const Font& f = smallFont();
  const int top = c.height() - hintBarHeight() + 1;
  const int boxH = hintBarHeight() - 2;
  for (int i = 0; i < 4; ++i) {
    const char* label = labels[i];
    if (!label || !*label) continue;
    c.drawRect(kX[i], top, kW, boxH);
    const int w = f.textWidth(label);
    const int tx = w < kW - 8 ? kX[i] + (kW - w) / 2 : kX[i] + 4;
    c.drawTextEllipsis(f, tx, top + (boxH - f.lineHeight) / 2 + f.ascent, label, kW - 8);
  }
  return true;
}

int drawWrapped(Canvas& c, const Font& font, int x, int y, int width, const char* text) {
  const int lineH = font.lineHeight + font.px / 8;
  const size_t len = std::strlen(text);
  size_t i = 0;
  while (i < len) {
    // Find the end of this visual line: [i, end), continuing at `next`.
    size_t end = i;
    size_t next = len;
    size_t brk = 0;
    bool haveBrk = false;
    int w = 0;
    size_t k = i;
    bool wrapped = false;
    while (k < len) {
      if (text[k] == '\n') {
        end = k;
        next = k + 1;
        wrapped = true;
        break;
      }
      size_t j = k;
      const uint32_t cp = utf8Next(text, len, j);
      const int adv = font.advance(cp);
      if (cp == ' ') {
        brk = j;
        haveBrk = true;
      } else if (w + adv > width && k > i) {
        end = haveBrk ? brk : k;
        next = end;
        wrapped = true;
        break;
      }
      w += adv;
      k = j;
    }
    if (!wrapped) end = len;
    c.drawText(font, x, y + font.ascent, text + i, end - i);
    y += lineH;
    i = next;
  }
  return y;
}

TextArea textArea(const Canvas& c) {
  const int top = statusBarHeight() + kTextTopGap;
  return {kMargin, top, c.width() - 2 * kMargin, c.height() - top - kTextBottomGap};
}

int editorRows(const Canvas& c, const Font& font) {
  const int lineH = font.lineHeight + font.px / 8;
  const int rows = textArea(c).height / lineH;
  return rows < 1 ? 1 : rows;
}

namespace {
constexpr int kNoteIconW = 14;
constexpr int kNoteIconH = 18;

// A sheet of paper with a folded corner and two lines of writing.
void drawNoteIcon(Canvas& c, int x, int y) {
  constexpr int kFold = 5;
  c.vline(x, y, kNoteIconH);
  c.hline(x, y + kNoteIconH - 1, kNoteIconW);
  c.hline(x, y, kNoteIconW - kFold);
  c.vline(x + kNoteIconW - 1, y + kFold, kNoteIconH - kFold);
  for (int i = 0; i <= kFold; ++i) c.pixel(x + kNoteIconW - 1 - kFold + i, y + i);  // the fold
  c.vline(x + kNoteIconW - 1 - kFold, y, kFold);
  c.hline(x + kNoteIconW - 1 - kFold, y + kFold, kFold);
  c.hline(x + 3, y + 9, kNoteIconW - 6);
  c.hline(x + 3, y + 13, kNoteIconW - 6);
}
}  // namespace

std::vector<std::string> wrapDetail(const Font& font, const std::string& detail, int maxWidth) {
  static const char kSep[] = " \xC2\xB7 ";
  constexpr size_t kSepLen = sizeof(kSep) - 1;
  std::vector<std::string> lines;
  size_t lineStart = 0;  // where the current line begins
  size_t lineEnd = std::string::npos;  // end of the last part known to fit on it
  size_t pos = 0;
  while (lineStart < detail.size()) {
    const size_t sep = detail.find(kSep, pos);
    const size_t partEnd = sep == std::string::npos ? detail.size() : sep;
    const bool fits = font.textWidth(detail.data() + lineStart, partEnd - lineStart) <= maxWidth;
    if (!fits && lineEnd != std::string::npos) {
      // This part does not fit after the ones before it: it starts the next line.
      lines.emplace_back(detail, lineStart, lineEnd - lineStart);
      lineStart = lineEnd + kSepLen;
      lineEnd = std::string::npos;
      pos = lineStart;
      continue;
    }
    lineEnd = partEnd;  // fits, or is alone on the line and too wide whatever is done
    if (sep == std::string::npos) {
      lines.emplace_back(detail, lineStart, lineEnd - lineStart);
      break;
    }
    pos = sep + kSepLen;
  }
  return lines;
}

void Menu::moveUp() {
  if (items.empty()) return;
  selected = selected > 0 ? selected - 1 : static_cast<int>(items.size()) - 1;
}

void Menu::moveDown() {
  if (items.empty()) return;
  selected = selected + 1 < static_cast<int>(items.size()) ? selected + 1 : 0;
}

void Menu::draw(Canvas& c) const {
  const Content area = contentArea(c);
  const Font& tf = uiBoldFont();
  const Font& f = uiFont();
  const Font& df = smallFont();
  int y = area.y;
  const int rowH = f.lineHeight + 2 * kRowPad;
  const int detailH = df.lineHeight + 2;
  const int titleH = title.empty() ? 0 : tf.lineHeight + 12;
  const int avail = area.height - titleH;
  const int count = static_cast<int>(items.size());
  constexpr int kMarkerW = 6;
  constexpr int kLabelIndent = 16;
  auto labelXOf = [&](const MenuItem& it) { return area.x + kLabelIndent + (it.note ? kNoteIconW + 8 : 0); };
  auto detailOf = [&](const MenuItem& it) {
    return wrapDetail(df, it.detail, area.x + area.width - labelXOf(it));
  };
  // Row heights are needed several times over for paging; work the wrapping out once.
  std::vector<uint8_t> detailRows(items.size(), 0);
  for (size_t i = 0; i < items.size(); ++i) {
    if (items[i].detail.empty()) continue;
    const size_t n = detailOf(items[i]).size();
    detailRows[i] = static_cast<uint8_t>(n > 255 ? 255 : n);
  }
  auto heightOf = [&](int i) { return rowH + detailRows[static_cast<size_t>(i)] * detailH; };

  // Rows differ in height, so pages are found by filling the space top-down. A
  // page always takes at least one row, however tall.
  int pages = 0;
  int page = 0;
  int first = 0;  // first row of the page that holds the selection
  for (int i = 0; i < count;) {
    const int start = i;
    int used = 0;
    do {
      used += heightOf(i);
      ++i;
    } while (i < count && used + heightOf(i) <= avail);
    if (selected >= start && selected < i) {
      page = pages;
      first = start;
    }
    ++pages;
  }

  if (!title.empty()) {
    int reserve = 0;
    if (pages > 1) {
      char buf[16];
      snprintf(buf, sizeof(buf), "%d/%d", page + 1, pages);
      const int w = smallFont().textWidth(buf);
      c.drawText(smallFont(), area.x + area.width - w, y + tf.ascent, buf);
      reserve = w + 16;
    }
    c.drawTextEllipsis(tf, area.x, y + tf.ascent, title.c_str(), area.width - reserve);
    y += titleH;
  }
  // The selected row is marked only by a bar at its left. Moving the selection
  // then changes two small rectangles and no text, which is what a quick
  // e-paper update handles best.
  int used = 0;
  for (int i = first; i < count; ++i) {
    const MenuItem& it = items[static_cast<size_t>(i)];
    const int h = heightOf(i);
    if (i > first && used + h > avail) break;
    used += h;
    if (i == selected) c.fillRect(area.x, y + 3, kMarkerW, h - 6);
    const int baseline = y + kRowPad + f.ascent;
    int valueW = 0;
    if (!it.value.empty()) {
      valueW = f.textWidth(it.value.c_str());
      c.drawText(f, area.x + area.width - valueW, baseline, it.value.c_str());
      valueW += 16;
    }
    const int labelX = labelXOf(it);
    if (it.note) drawNoteIcon(c, area.x + kLabelIndent, baseline - kNoteIconH);
    c.drawTextEllipsis(f, labelX, baseline, it.label.c_str(), area.x + area.width - labelX - valueW);
    if (!it.detail.empty()) {
      int detailBase = y + rowH - kRowPad + 2 + df.ascent;
      for (const std::string& line : detailOf(it)) {
        c.drawTextEllipsis(df, labelX, detailBase, line.c_str(), area.x + area.width - labelX);
        detailBase += detailH;
      }
    }
    y += h;
  }
}

bool TextField::insert(char ch) {
  if (ch < 0x20 || ch > 0x7E || text.size() >= maxLen) return false;
  text.push_back(ch);
  return true;
}

bool TextField::backspace() {
  if (text.empty()) return false;
  text.pop_back();
  return true;
}

void drawTextEntry(Canvas& c, const char* title, const char* prompt, const TextField& field, const char* error) {
  const Content area = contentArea(c);
  const Font& tf = uiBoldFont();
  const Font& f = uiFont();
  int y = area.y;
  c.drawTextEllipsis(tf, area.x, y + tf.ascent, title, area.width);
  y += tf.lineHeight + 12;
  if (prompt && *prompt) y = drawWrapped(c, f, area.x, y, area.width, prompt) + 8;

  const int boxH = f.lineHeight + 16;
  c.drawRect(area.x, y, area.width, boxH);
  c.drawRect(area.x + 1, y + 1, area.width - 2, boxH - 2);
  const int innerW = area.width - 24;
  const int baseline = y + 8 + f.ascent;

  // Masked fields show bullets for everything but the character just typed.
  std::string shown;
  if (field.masked) {
    for (size_t i = 0; i + 1 < field.text.size(); ++i) shown += "\xE2\x80\xA2";
    if (!field.text.empty()) shown.push_back(field.text.back());
  } else {
    shown = field.text;
  }
  // Keep the end of long input visible: drop characters from the front until it fits.
  size_t start = 0;
  const size_t len = shown.size();
  while (start < len && f.textWidth(shown.c_str() + start, len - start) > innerW) {
    start += utf8Len(shown.c_str(), len, start);
  }
  const int endX = c.drawText(f, area.x + 12, baseline, shown.c_str() + start, len - start);
  c.fillRect(endX + 1, y + 8, 2, f.lineHeight);
  y += boxH + 12;

  if (error && *error) drawWrapped(c, f, area.x, y, area.width, error);
}

void drawMessage(Canvas& c, const char* title, const char* body) {
  const Content area = contentArea(c);
  const Font& tf = uiBoldFont();
  int y = area.y;
  if (title && *title) {
    c.drawTextEllipsis(tf, area.x, y + tf.ascent, title, area.width);
    y += tf.lineHeight + 12;
  }
  if (body && *body) drawWrapped(c, uiFont(), area.x, y, area.width, body);
}

void drawQr(Canvas& c, const char* title, const char* body, const char* code, int size, QrModuleFn module,
            void* ctx) {
  const Content area = contentArea(c);
  const Font& tf = uiBoldFont();
  int y = area.y;
  c.drawTextEllipsis(tf, area.x, y + tf.ascent, title, area.width);
  y += tf.lineHeight + 12;
  const int availH = area.y + area.height - y;

  constexpr int kQuiet = 4;  // quiet-zone modules on each side, per the QR spec
  const bool sideBySide = !c.isPortrait();
  const int maxPx = sideBySide ? availH : (availH * 55 / 100 < area.width ? availH * 55 / 100 : area.width);
  int scale = maxPx / (size + 2 * kQuiet);
  if (scale < 1) scale = 1;
  const int qrPx = scale * (size + 2 * kQuiet);
  const int qx = sideBySide ? area.x : area.x + (area.width - qrPx) / 2;
  for (int my = 0; my < size; ++my) {
    for (int mx = 0; mx < size; ++mx) {
      if (module(ctx, mx, my)) c.fillRect(qx + (mx + kQuiet) * scale, y + (my + kQuiet) * scale, scale, scale);
    }
  }

  int tx = area.x;
  int ty = y + qrPx + 8;
  int tw = area.width;
  if (sideBySide) {
    tx = area.x + qrPx + 16;
    ty = y + 4;
    tw = area.x + area.width - tx;
  }
  if (body && *body) ty = drawWrapped(c, uiFont(), tx, ty, tw, body) + 10;
  if (code && *code) {
    const Font& cf = face(Face::Bold, 4);
    c.drawText(cf, tx, ty + cf.ascent, code);
  }
}

namespace {
// A filled rectangle with quarter-circle corners of radius r.
void fillRounded(Canvas& c, int x, int y, int w, int h, int r, bool black) {
  c.fillRect(x, y, w, h, black);
  for (int dy = 0; dy < r; ++dy) {
    for (int dx = 0; dx < r; ++dx) {
      // Outside the circle centred r in from the corner (pixel centres, doubled to stay in integers).
      const int ex = 2 * (r - dx) - 1;
      const int ey = 2 * (r - dy) - 1;
      if (ex * ex + ey * ey <= 4 * r * r) continue;
      c.pixel(x + dx, y + dy, !black);
      c.pixel(x + w - 1 - dx, y + dy, !black);
      c.pixel(x + dx, y + h - 1 - dy, !black);
      c.pixel(x + w - 1 - dx, y + h - 1 - dy, !black);
    }
  }
}

// Text with extra space between its letters; returns its width. Draws nothing when c is null.
int drawSpaced(Canvas* c, const Font& f, int x, int baseline, const char* text, int extra, bool black) {
  const int start = x;
  for (const char* p = text; *p; ++p) {
    if (c) c->drawGlyph(f, x, baseline, static_cast<unsigned char>(*p), black);
    x += f.advance(static_cast<unsigned char>(*p)) + extra;
  }
  return x - start - (*text ? extra : 0);
}
}  // namespace

void drawSleepScreen(Canvas& c, const char* warning) {
  const int w = c.width();
  const int h = c.height();
  const bool tall = h > w;
  const bool white = false;  // the `black` argument of the drawing calls
  c.fillRect(0, 0, w, h);
  c.drawRect(12, 12, w - 24, h - 24, white);
  c.drawRect(13, 13, w - 26, h - 26, white);

  // The mark: X, black in a white block, then "Type" and a text cursor.
  const Font& logo = kFont_logo;
  const Glyph& gx = logo.glyph('X');
  const int cap = gx.top;  // height of a capital
  const int pad = 14;
  const int block = cap + 2 * pad;
  const int gap = 10;
  const int typeW = logo.textWidth("Type");
  const int cursorGap = 8;
  const int cursorW = 9;
  const int x = (w - (block + gap + typeW + cursorGap + cursorW)) / 2;
  const int base = h * (tall ? 40 : 44) / 100;
  fillRounded(c, x, base - cap - pad, block, block, 10, white);
  c.drawGlyph(logo, x + (block - gx.width) / 2 - gx.left, base, 'X', true);
  c.drawText(logo, x + block + gap, base, "Type", white);
  c.fillRect(x + block + gap + typeW + cursorGap, base - cap - pad, cursorW, block, white);

  // A page of writing under it, the last line stopped short.
  static const int kLines[] = {100, 93, 100, 80, 100, 42};
  const int lines = tall ? 6 : 3;
  const int lineW = 320;
  int y = base + pad + (tall ? 64 : 38);
  for (int i = 0; i < lines; ++i) {
    const int pct = i == lines - 1 ? 42 : kLines[i];
    c.fillRect((w - lineW) / 2, y, lineW * pct / 100, 2, white);
    y += 24;
  }

  const Font& f = smallFont();
  static const char kTag[] = "WRITE. NOTHING ELSE.";
  const int tagW = drawSpaced(nullptr, f, 0, 0, kTag, 6, white);
  drawSpaced(&c, f, (w - tagW) / 2, y + (tall ? 30 : 14) + f.ascent, kTag, 6, white);

  static const char kHint[] = "Hold the power button to wake";
  const int hintBase = h - (tall ? 70 : 44) + f.ascent;
  c.drawText(f, (w - f.textWidth(kHint)) / 2, hintBase, kHint, white);
  if (warning && *warning) {
    const Font& bold = face(Face::Bold, 0);
    const int ww = bold.textWidth(warning);
    c.drawTextEllipsis(bold, ww < w - 48 ? (w - ww) / 2 : 24, hintBase - f.lineHeight - 8, warning, w - 48, white);
  }
}

}  // namespace xcore::ui
