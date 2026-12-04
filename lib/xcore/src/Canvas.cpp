#include "xcore/Canvas.h"

#include <cstring>

namespace xcore {

const char* orientationName(Orientation o) {
  switch (o) {
    case Orientation::Portrait:
      return "Portrait";
    case Orientation::Landscape:
      return "Landscape";
    case Orientation::PortraitFlipped:
      return "Portrait (flipped)";
    case Orientation::LandscapeFlipped:
      return "Landscape (flipped)";
  }
  return "Landscape";
}

void Canvas::clear(bool black) { std::memset(fb_, black ? 0x00 : 0xFF, kBufferBytes); }

void Canvas::mapTouch(float nx, float ny, int& x, int& y) const {
  if (nx < 0.0f) nx = 0.0f;
  if (nx > 1.0f) nx = 1.0f;
  if (ny < 0.0f) ny = 0.0f;
  if (ny > 1.0f) ny = 1.0f;
  const int px = static_cast<int>(nx * static_cast<float>(kPanelW - 1) + 0.5f);
  const int py = static_cast<int>(ny * static_cast<float>(kPanelH - 1) + 0.5f);
  switch (orientation_) {
    case Orientation::Portrait:
      x = kPanelH - 1 - py;
      y = px;
      break;
    case Orientation::Landscape:
      x = px;
      y = py;
      break;
    case Orientation::PortraitFlipped:
      x = py;
      y = kPanelW - 1 - px;
      break;
    case Orientation::LandscapeFlipped:
      x = kPanelW - 1 - px;
      y = kPanelH - 1 - py;
      break;
  }
}

void Canvas::pixel(int x, int y, bool black) {
  if (x < 0 || y < 0 || x >= width() || y >= height()) return;
  int px = x;
  int py = y;
  switch (orientation_) {
    case Orientation::Portrait:
      px = y;
      py = kPanelH - 1 - x;
      break;
    case Orientation::Landscape:
      break;
    case Orientation::PortraitFlipped:
      px = kPanelW - 1 - y;
      py = x;
      break;
    case Orientation::LandscapeFlipped:
      px = kPanelW - 1 - x;
      py = kPanelH - 1 - y;
      break;
  }
  uint8_t& b = fb_[py * kPanelStride + (px >> 3)];
  const uint8_t mask = static_cast<uint8_t>(0x80u >> (px & 7));
  if (black) {
    b = static_cast<uint8_t>(b & ~mask);
  } else {
    b = static_cast<uint8_t>(b | mask);
  }
}

void Canvas::fillRect(int x, int y, int w, int h, bool black) {
  if (w <= 0 || h <= 0) return;
  int x1 = x + w;
  int y1 = y + h;
  if (x < 0) x = 0;
  if (y < 0) y = 0;
  if (x1 > width()) x1 = width();
  if (y1 > height()) y1 = height();
  for (int yy = y; yy < y1; ++yy) {
    for (int xx = x; xx < x1; ++xx) pixel(xx, yy, black);
  }
}

void Canvas::drawRect(int x, int y, int w, int h, bool black) {
  if (w <= 0 || h <= 0) return;
  hline(x, y, w, black);
  hline(x, y + h - 1, w, black);
  vline(x, y, h, black);
  vline(x + w - 1, y, h, black);
}

void Canvas::invertRect(int x, int y, int w, int h) {
  if (w <= 0 || h <= 0) return;
  int x1 = x + w;
  int y1 = y + h;
  if (x < 0) x = 0;
  if (y < 0) y = 0;
  if (x1 > width()) x1 = width();
  if (y1 > height()) y1 = height();
  for (int yy = y; yy < y1; ++yy) {
    for (int xx = x; xx < x1; ++xx) {
      int px = xx;
      int py = yy;
      switch (orientation_) {
        case Orientation::Portrait:
          px = yy;
          py = kPanelH - 1 - xx;
          break;
        case Orientation::Landscape:
          break;
        case Orientation::PortraitFlipped:
          px = kPanelW - 1 - yy;
          py = xx;
          break;
        case Orientation::LandscapeFlipped:
          px = kPanelW - 1 - xx;
          py = kPanelH - 1 - yy;
          break;
      }
      fb_[py * kPanelStride + (px >> 3)] ^= static_cast<uint8_t>(0x80u >> (px & 7));
    }
  }
}

int Canvas::drawGlyph(const Font& font, int x, int baseline, uint32_t codepoint, bool black) {
  const Glyph& g = font.glyph(codepoint);
  const int gx = x + g.left;
  const int gy = baseline - g.top;
  // Skip glyphs that are entirely off-screen; pixel() clips the partial ones.
  if (gx < width() && gy < height() && gx + g.width > 0 && gy + g.height > 0) {
    const int rowBytes = (g.width + 7) / 8;
    const uint8_t* rows = font.bitmap + g.offset;
    for (int ry = 0; ry < g.height; ++ry) {
      const uint8_t* row = rows + ry * rowBytes;
      for (int rx = 0; rx < g.width; ++rx) {
        if (row[rx >> 3] & (0x80u >> (rx & 7))) pixel(gx + rx, gy + ry, black);
      }
    }
  }
  return x + g.advance;
}

int Canvas::drawText(const Font& font, int x, int baseline, const char* text, size_t len, bool black) {
  size_t i = 0;
  while (i < len) {
    uint32_t cp = utf8Next(text, len, i);
    if (cp == '\t') {
      x += 4 * font.advance(' ');
      continue;
    }
    if (cp < 0x20) continue;  // other control characters take no space
    x = drawGlyph(font, x, baseline, cp, black);
  }
  return x;
}

int Canvas::drawText(const Font& font, int x, int baseline, const char* cstr, bool black) {
  return drawText(font, x, baseline, cstr, std::strlen(cstr), black);
}

int Canvas::drawTextEllipsis(const Font& font, int x, int baseline, const char* cstr, int maxWidth, bool black) {
  const size_t len = std::strlen(cstr);
  if (font.textWidth(cstr, len) <= maxWidth) return drawText(font, x, baseline, cstr, len, black);
  const int ellipsisW = font.advance(0x2026);
  size_t i = 0;
  int w = 0;
  size_t fit = 0;
  while (i < len) {
    const size_t start = i;
    const int adv = font.advance(utf8Next(cstr, len, i));
    if (w + adv + ellipsisW > maxWidth) {
      fit = start;
      break;
    }
    w += adv;
    fit = i;
  }
  x = drawText(font, x, baseline, cstr, fit, black);
  return drawGlyph(font, x, baseline, 0x2026, black);
}

}  // namespace xcore
