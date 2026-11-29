#include "xcore/Ui.h"

#include <cstdio>
#include <cstring>

#include "xcore/FontData.h"

namespace xcore::ui {

namespace {
constexpr int kBarPad = 5;   // vertical padding inside status/hint bars
constexpr int kRowPad = 7;        // vertical padding inside menu rows
constexpr int kTouchRowPad = 18;  // extra vertical padding for touch tap targets
constexpr int kSideBarW = 36;  // width of vertical button indicator bar in landscape
constexpr int kTextTopGap = 6;
constexpr int kTextBottomGap = 4;

// Full-width area between status bar and bottom hint strip (dialogs and QR).
TextArea dialogArea(const Canvas& c) {
  const int top = statusBarHeight() + 10;
  return {kMargin, top, c.width() - 2 * kMargin, c.height() - top - hintBarHeight() - 6};
}
}  // namespace

TextArea controlArea(const Canvas& c, bool reserveButtonBar) {
  const int baseTop = statusBarHeight() + 10;
  if (!reserveButtonBar) {
    return {kMargin, baseTop, c.width() - 2 * kMargin, c.height() - baseTop - 10};
  }
  const int bottomPad = hintBarHeight() + 6;
  switch (c.orientation()) {
    case Orientation::Portrait:
      return {kMargin, baseTop, c.width() - 2 * kMargin, c.height() - baseTop - bottomPad};
    case Orientation::PortraitFlipped: {
      // Button bar sits directly below the status bar along the top bezel.
      const int top = statusBarHeight() + hintBarHeight() + 10;
      return {kMargin, top, c.width() - 2 * kMargin, c.height() - top - bottomPad};
    }
    case Orientation::Landscape:
      // Button bar sits along the right edge.
      return {kMargin, baseTop, c.width() - kMargin - (kSideBarW + 2 + kMargin), c.height() - baseTop - bottomPad};
    case Orientation::LandscapeFlipped: {
      // Button bar sits along the left edge.
      const int left = kSideBarW + 2 + kMargin;
      return {left, baseTop, c.width() - left - kMargin, c.height() - baseTop - bottomPad};
    }
  }
  return dialogArea(c);
}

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
constexpr int kKbIconW = 28;
constexpr int kKbIconH = 18;
constexpr uint32_t kMarkdownIcon[kViewIconH] = {
    0x0FFFFFFC, 0x1FFFFFFE, 0x38000007, 0x30000003, 0x30000003, 0x31830303,
    0x31C70303, 0x31EF0303, 0x31BB0303, 0x31931FE3, 0x31830FC3, 0x31830783,
    0x31830303, 0x30000003, 0x30000003, 0x38000007, 0x1FFFFFFE, 0x0FFFFFFC};

void drawKeyboardIcon(Canvas& c, int x, int y, bool active) {
  if (active) {
    c.fillRect(x, y, kKbIconW, kKbIconH, true);
  } else {
    c.drawRect(x, y, kKbIconW, kKbIconH, true);
  }
  const bool fg = !active;
  // 3 compact key rows inside the 28x18 frame
  for (int col = 0; col < 5; ++col) {
    c.fillRect(x + 4 + col * 4, y + 4, 3, 2, fg);
    c.fillRect(x + 5 + col * 4, y + 8, 3, 2, fg);
  }
  c.fillRect(x + 4, y + 12, 3, 2, fg);
  c.fillRect(x + 9, y + 12, 10, 2, fg);
  c.fillRect(x + 21, y + 12, 3, 2, fg);
}

constexpr int kTriHalfH = 6;       // 13 px tall, 10 px wide (UI menus)
constexpr int kTriW = (kTriHalfH * 3) / 2 + 1;
constexpr int kSmallTriHalfH = 5;  // 11 px tall, 8 px wide (status bar / paging)
constexpr int kSmallTriW = (kSmallTriHalfH * 3) / 2 + 1;

void drawTriangleRight(Canvas& c, int x, int cy, int halfH) {
  for (int r = -halfH; r <= halfH; ++r) {
    const int d = halfH - (r < 0 ? -r : r);
    c.hline(x, cy + r, (d * 3) / 2 + 1);
  }
}

void drawTriangleLeft(Canvas& c, int x, int cy, int halfH) {
  const int maxW = (halfH * 3) / 2 + 1;
  for (int r = -halfH; r <= halfH; ++r) {
    const int d = halfH - (r < 0 ? -r : r);
    const int len = (d * 3) / 2 + 1;
    c.hline(x + maxW - len, cy + r, len);
  }
}
}  // namespace

void drawStatusBar(Canvas& c, const char* left, const char* right, ViewIcon icon, const char* notices,
                   const char* page, bool kbButton, bool kbActive, bool backArrow) {
  const Font& f = smallFont();
  const int baseline = kBarPad + f.ascent;
  int x = c.width() - kMargin;  // everything on the right is laid out leftwards from here
  if (kbButton) {
    x -= kKbIconW;
    const int iconTop = (statusBarHeight() - 1 - kKbIconH) / 2;
    drawKeyboardIcon(c, x, iconTop, kbActive);
    x -= 10;
  }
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
  int leftX = kMargin;
  if (backArrow) {
    drawTriangleLeft(c, leftX, baseline - (f.ascent * 2) / 5, kSmallTriHalfH);
    leftX += kSmallTriW + 8;
  }
  if (left && *left && x > leftX) c.drawTextEllipsis(f, leftX, baseline, left, x - leftX);
  c.hline(0, statusBarHeight() - 1, c.width());
}

bool hitTestKeyboardToggle(const Canvas& c, int x, int y) {
  return x >= c.width() - 72 && x < c.width() && y >= 0 && y < statusBarHeight() + 24;
}

bool hitTestViewToggle(const Canvas& c, int x, int y) {
  return x >= c.width() - 160 && x < c.width() - 72 && y >= 0 && y < statusBarHeight() + 24;
}

void drawHintBar(Canvas& c, const char* text) {
  const Font& f = smallFont();
  const int top = c.height() - hintBarHeight();
  c.hline(0, top, c.width());
  if (text && *text) c.drawTextEllipsis(f, kMargin, top + 1 + kBarPad + f.ascent, text, c.width() - 2 * kMargin);
}

namespace {

void drawBitmask(Canvas& c, int x, int y, int w, int h, const uint32_t* rows) {
  for (int r = 0; r < h; ++r) {
    for (int col = 0; col < w; ++col) {
      if (rows[r] & (1u << (w - 1 - col))) c.pixel(x + col, y + r);
    }
  }
}

void drawButtonIcon(Canvas& c, ButtonIcon icon, int cx, int cy) {
  switch (icon) {
    case ButtonIcon::Back: {
      // 18 x 13 curved return arrow (↩)
      constexpr int kW = 18;
      constexpr int kH = 13;
      constexpr uint32_t kRows[kH] = {
          0x03000, 0x07000, 0x0F000, 0x1FFF0, 0x3FFF8, 0x1FFFC, 0x0F00E,
          0x0700E, 0x0300E, 0x0000E, 0x01FFC, 0x01FF8, 0x00000,
      };
      drawBitmask(c, cx - kW / 2, cy - kH / 2, kW, kH, kRows);
      break;
    }
    case ButtonIcon::Confirm: {
      // 18 x 13 checkmark (✓)
      constexpr int kW = 18;
      constexpr int kH = 13;
      constexpr uint32_t kRows[kH] = {
          0x00006, 0x0000F, 0x0001E, 0x0003C, 0x00078, 0x180F0, 0x3C1E0,
          0x1E3C0, 0x0F780, 0x07F00, 0x03E00, 0x01C00, 0x00800,
      };
      drawBitmask(c, cx - kW / 2, cy - kH / 2, kW, kH, kRows);
      break;
    }
    case ButtonIcon::Up:
      for (int r = 0; r < 8; ++r) c.hline(cx - r, cy - 4 + r, 2 * r + 1);
      break;
    case ButtonIcon::Down:
      for (int r = 0; r < 8; ++r) c.hline(cx - (7 - r), cy - 4 + r, 2 * (7 - r) + 1);
      break;
    case ButtonIcon::None:
      break;
  }
}

}  // namespace

void drawButtonBar(Canvas& c, const ButtonIcon icons[4]) {
  // Physical positions along the button edge, mapped from portrait X = {25, 130, 245, 350}, W = 106.
  constexpr int kPortraitX[4] = {25, 130, 245, 350};
  constexpr int kBoxSpan = 106;
  const int barH = hintBarHeight() - 2;
  const int topClamp = statusBarHeight() + 2;

  for (int i = 0; i < 4; ++i) {
    if (icons[i] == ButtonIcon::None) continue;
    int bx = 0, by = 0, bw = 0, bh = 0;
    const int p0 = kPortraitX[i];
    const int p1 = p0 + kBoxSpan;
    switch (c.orientation()) {
      case Orientation::Portrait:
        bx = p0;
        by = c.height() - hintBarHeight() + 1;
        bw = kBoxSpan;
        bh = barH;
        break;
      case Orientation::PortraitFlipped:
        // Horizontally mirrored (x_flipped = 479 - x_portrait) at the top under the status bar.
        bx = Canvas::kPanelH - p1;
        by = topClamp;
        bw = kBoxSpan;
        bh = barH;
        break;
      case Orientation::LandscapeFlipped:
        // Left edge (physical bottom of portrait = right edge of panel = left edge when flipped).
        bx = 2;
        by = p0 < topClamp ? topClamp : p0;
        bw = kSideBarW;
        bh = p1 - by;
        break;
      case Orientation::Landscape: {
        // Right edge (panel py = 479 - x_portrait, so inverted top-to-bottom).
        const int y0 = Canvas::kPanelH - p1;
        const int y1 = Canvas::kPanelH - p0;
        bx = c.width() - kSideBarW - 2;
        by = y0 < topClamp ? topClamp : y0;
        bw = kSideBarW;
        bh = y1 - by;
        break;
      }
    }
    if (bw <= 0 || bh <= 0) continue;
    c.drawRect(bx, by, bw, bh);
    drawButtonIcon(c, icons[i], bx + bw / 2, by + bh / 2);
  }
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

constexpr int kHomeIconW = 16;
constexpr int kHomeIconH = 16;

void drawHomeIcon(Canvas& c, int x, int y) {
  for (int i = 0; i <= 7; ++i) {
    c.hline(x + 7 - i, y + i, 2);
    c.hline(x + 7 + i, y + i, 2);
  }
  c.vline(x + 2, y + 7, 9);
  c.vline(x + 13, y + 7, 9);
  c.hline(x + 2, y + 15, 12);
  c.vline(x + 6, y + 10, 6);
  c.vline(x + 9, y + 10, 6);
  c.hline(x + 6, y + 10, 4);
}

std::vector<std::string> wrapDetailLines(const Font& font, const std::string& detail, int maxWidth) {
  static const char kSep[] = " \xC2\xB7 ";
  if (detail.find(kSep) != std::string::npos) return wrapDetail(font, detail, maxWidth);
  std::vector<std::string> lines;
  const size_t len = detail.size();
  size_t i = 0;
  while (i < len) {
    size_t k = i;
    size_t brk = i;
    bool haveBrk = false;
    size_t end = i;
    size_t next = len;
    int w = 0;
    bool wrapped = false;
    while (k < len) {
      if (detail[k] == '\n') {
        end = k;
        next = k + 1;
        wrapped = true;
        break;
      }
      size_t j = k;
      const uint32_t cp = utf8Next(detail.data(), len, j);
      const int adv = font.advance(cp);
      if (cp == ' ') {
        brk = j;
        haveBrk = true;
      } else if (w + adv > maxWidth && k > i) {
        end = haveBrk ? brk : k;
        next = end;
        wrapped = true;
        break;
      }
      w += adv;
      k = j;
    }
    if (!wrapped) end = len;
    while (end > i && detail[end - 1] == ' ') --end;
    lines.emplace_back(detail, i, end - i);
    i = next;
  }
  return lines;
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

int MenuLayout::hitTestRow(int x, int y) const {
  if (x < area.x - kMargin || x >= area.x + area.width + kMargin) return -1;
  for (const MenuRowHit& r : rows) {
    if (y >= r.y && y < r.y + r.h) return r.index;
  }
  return -1;
}

MenuLayout Menu::draw(Canvas& c, bool reserveButtonBar, bool showBackChevron) const {
  MenuLayout layout;
  const TextArea area = controlArea(c, reserveButtonBar);
  layout.area = area;
  const Font& tf = uiBoldFont();
  const Font& f = uiFont();
  const Font& df = smallFont();
  const Font& vf = face(Face::Bold, 0);
  int y = area.y;
  const bool touch = !reserveButtonBar;
  const int rowPad = touch ? kTouchRowPad : kRowPad;
  const int rowH = f.lineHeight + 2 * rowPad;
  const int detailH = df.lineHeight + 2;
  const int titleH = title.empty() ? 0 : tf.lineHeight + (touch ? 24 : 12);
  layout.titleY = y;
  layout.titleH = titleH;
  const int statCols = (area.width >= 600 && stats.size() <= 4) ? static_cast<int>(stats.size()) : 2;
  const int statRows = stats.empty() ? 0 : (static_cast<int>(stats.size()) + statCols - 1) / statCols;
  const int cellH = df.lineHeight + vf.lineHeight + 16;
  const int cardH = statRows * cellH;
  const int cardBlockH = stats.empty() ? 0 : cardH + (touch ? 10 : 8);
  const int avail = area.height - titleH - cardBlockH;
  const int count = static_cast<int>(items.size());
  constexpr int kMarkerW = 6;
  constexpr int kLabelIndent = 16;
  const int labelIndent = touch ? 0 : kLabelIndent;
  auto labelXOf = [&](const MenuItem& it) {
    return area.x + labelIndent + (it.note ? kNoteIconW + 8 : it.home ? kHomeIconW + 8 : 0);
  };
  auto detailOf = [&](const MenuItem& it) {
    return wrapDetailLines(df, it.detail, area.x + area.width - labelXOf(it));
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
  std::vector<int> pageStarts;
  int page = 0;
  int first = 0;  // first row of the page that holds the selection
  for (int i = 0; i < count;) {
    const int start = i;
    pageStarts.push_back(start);
    int used = 0;
    do {
      used += heightOf(i);
      ++i;
    } while (i < count && used + heightOf(i) <= avail);
    if (selected >= start && selected < i) {
      page = static_cast<int>(pageStarts.size()) - 1;
      first = start;
    }
  }
  const int pages = pageStarts.empty() ? 1 : static_cast<int>(pageStarts.size());
  layout.page = page;
  layout.pages = pages;
  if (pages > 1) {
    layout.prevPageIndex = pageStarts[static_cast<size_t>((page + pages - 1) % pages)];
    layout.nextPageIndex = pageStarts[static_cast<size_t>((page + 1) % pages)];
  }

  if (!title.empty()) {
    int reserve = 0;
    if (pages > 1) {
      char buf[24];
      snprintf(buf, sizeof(buf), "%d/%d", page + 1, pages);
      const Font& sf = smallFont();
      const int numW = sf.textWidth(buf);
      if (touch) {
        constexpr int kGap = 12;
        const int totalW = kSmallTriW + kGap + numW + kGap + kSmallTriW;
        const int px = area.x + area.width - totalW;
        const int cy = y + tf.ascent - (tf.ascent * 2) / 5;
        drawTriangleLeft(c, px, cy, kSmallTriHalfH);
        c.drawText(sf, px + kSmallTriW + kGap, y + tf.ascent, buf);
        drawTriangleRight(c, px + kSmallTriW + kGap + numW + kGap, cy, kSmallTriHalfH);
        reserve = totalW + 16;
      } else {
        c.drawText(sf, area.x + area.width - numW, y + tf.ascent, buf);
        reserve = numW + 16;
      }
    }
    int titleX = area.x;
    int titleReserve = reserve;
    if (showBackChevron) {
      drawTriangleLeft(c, titleX, y + tf.ascent - (tf.ascent * 2) / 5, kTriHalfH);
      titleX += kTriW + 10;
      titleReserve += kTriW + 10;
    }
    c.drawTextEllipsis(tf, titleX, y + tf.ascent, title.c_str(), area.width - titleReserve);
    if (touch) c.hline(area.x, y + titleH - 8, area.width);
    y += titleH;
  }
  if (!stats.empty()) {
    c.drawRect(area.x, y, area.width, cardH);
    const int colW = area.width / statCols;
    for (int col = 1; col < statCols; ++col) {
      c.vline(area.x + col * colW, y, cardH);
    }
    for (int r = 1; r < statRows; ++r) {
      c.hline(area.x, y + r * cellH, area.width);
    }
    constexpr int kCellPadX = 12;
    const int labelBaseOff = 6 + df.ascent;
    const int valueBaseOff = 6 + df.lineHeight + 4 + vf.ascent;
    for (size_t si = 0; si < stats.size(); ++si) {
      const int r = static_cast<int>(si) / statCols;
      const int col = static_cast<int>(si) % statCols;
      const int cx = area.x + col * colW;
      const int cy = y + r * cellH;
      const int cw = (col + 1 == statCols) ? (area.width - col * colW) : colW;
      const int maxTextW = cw - 2 * kCellPadX;
      if (maxTextW > 0) {
        c.drawTextEllipsis(df, cx + kCellPadX, cy + labelBaseOff, stats[si].label.c_str(), maxTextW);
        c.drawTextEllipsis(vf, cx + kCellPadX, cy + valueBaseOff, stats[si].value.c_str(), maxTextW);
      }
    }
    y += cardBlockH;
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
    layout.rows.push_back({i, y, h});
    if (!touch && i == selected) c.fillRect(area.x, y + 3, kMarkerW, h - 6);
    const int baseline = y + rowPad + f.ascent;
    const bool showSubmenu = it.submenu || it.value == ">";
    const bool hasValue = !it.value.empty() && it.value != ">";
    int rightUsed = 0;
    if (showSubmenu) {
      drawTriangleRight(c, area.x + area.width - kTriW, baseline - (f.ascent * 2) / 5, kTriHalfH);
      rightUsed = kTriW + 12;
    }
    if (hasValue) {
      const int valueW = f.textWidth(it.value.c_str());
      c.drawText(f, area.x + area.width - rightUsed - valueW, baseline, it.value.c_str());
      rightUsed += valueW + 16;
    }
    const int labelX = labelXOf(it);
    if (it.note) drawNoteIcon(c, area.x + labelIndent, baseline - kNoteIconH);
    else if (it.home) drawHomeIcon(c, area.x + labelIndent, baseline - kHomeIconH + 1);
    c.drawTextEllipsis(f, labelX, baseline, it.label.c_str(), area.x + area.width - labelX - rightUsed);
    if (!it.detail.empty()) {
      int detailBase = y + rowH - rowPad + 2 + df.ascent;
      for (const std::string& line : detailOf(it)) {
        c.drawTextEllipsis(df, labelX, detailBase, line.c_str(), area.x + area.width - labelX);
        detailBase += detailH;
      }
    }
    if (touch) {
      for (int dx = area.x + labelIndent; dx < area.x + area.width; dx += 4) {
        c.pixel(dx, y + h - 1);
      }
    }
    y += h;
  }
  return layout;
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

TextEntryLayout drawTextEntry(Canvas& c, const char* title, const char* prompt, const TextField& field,
                              const char* error, bool reserveButtonBar) {
  const TextArea area = controlArea(c, reserveButtonBar);
  const Font& tf = uiBoldFont();
  const Font& f = uiFont();
  int y = area.y;
  c.drawTextEllipsis(tf, area.x, y + tf.ascent, title, area.width);
  y += tf.lineHeight + 12;
  if (prompt && *prompt) y = drawWrapped(c, f, area.x, y, area.width, prompt) + 8;

  const int boxTop = y;
  const int boxH = f.lineHeight + 16;
  c.drawRect(area.x, boxTop, area.width, boxH);
  c.drawRect(area.x + 1, boxTop + 1, area.width - 2, boxH - 2);
  const int innerW = area.width - 24;
  const int baseline = boxTop + 8 + f.ascent;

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
  c.fillRect(endX + 1, boxTop + 8, 2, f.lineHeight);
  y += boxH + 12;

  if (error && *error) y = drawWrapped(c, f, area.x, y, area.width, error) + 12;
  return {area.x, boxTop, area.width, boxH, y};
}

void drawMessage(Canvas& c, const char* title, const char* body) {
  const TextArea area = dialogArea(c);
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
  const TextArea area = dialogArea(c);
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
