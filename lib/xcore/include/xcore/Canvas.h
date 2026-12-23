// 1-bit drawing surface over the panel framebuffer, with logical rotation.
//
// The panel is kPanelW x kPanelH in memory (800x480 on X4/X4 Pro, 792x528 on X3);
// bit 1 = white, bit 0 = black, MSB = leftmost pixel. All drawing calls take
// logical coordinates for the current orientation and are clipped to the logical
// screen.
#pragma once
#include <cstddef>
#include <cstdint>

#include "xcore/Font.h"

#ifndef XTYPE_PANEL_W
#define XTYPE_PANEL_W 800
#endif
#ifndef XTYPE_PANEL_H
#define XTYPE_PANEL_H 480
#endif

namespace xcore {

enum class Orientation : uint8_t {
  Portrait = 0,          // 480x800, front buttons at the bottom
  Landscape = 1,         // 800x480, panel-native
  PortraitFlipped = 2,   // 480x800, rotated 180 degrees from Portrait
  LandscapeFlipped = 3,  // 800x480, rotated 180 degrees from Landscape
};
inline constexpr int kOrientationCount = 4;
const char* orientationName(Orientation o);

class Canvas {
 public:
  static constexpr int kPanelW = XTYPE_PANEL_W;
  static constexpr int kPanelH = XTYPE_PANEL_H;
  static constexpr int kPanelStride = kPanelW / 8;
  static constexpr size_t kBufferBytes = static_cast<size_t>(kPanelStride) * kPanelH;

  // `framebuffer` must hold kBufferBytes and outlive the canvas.
  explicit Canvas(uint8_t* framebuffer) : fb_(framebuffer) {}
  void setFramebuffer(uint8_t* framebuffer) { fb_ = framebuffer; }

  void setOrientation(Orientation o) { orientation_ = o; }
  Orientation orientation() const { return orientation_; }
  bool isPortrait() const { return orientation_ == Orientation::Portrait || orientation_ == Orientation::PortraitFlipped; }
  int width() const { return isPortrait() ? kPanelH : kPanelW; }
  int height() const { return isPortrait() ? kPanelW : kPanelH; }
  // Maps normalized native-panel coordinates [0, 1] into logical canvas pixels.
  void mapTouch(float nx, float ny, int& x, int& y) const;

  void clear(bool black = false);
  void dimBackground();
  void pixel(int x, int y, bool black = true);
  void fillRect(int x, int y, int w, int h, bool black = true);
  void drawRect(int x, int y, int w, int h, bool black = true);  // 1px outline
  void invertRect(int x, int y, int w, int h);
  void hline(int x, int y, int w, bool black = true) { fillRect(x, y, w, 1, black); }
  void vline(int x, int y, int h, bool black = true) { fillRect(x, y, 1, h, black); }

  // Draws UTF-8 text with its baseline at `baseline`; returns the pen x after the
  // last glyph. `black=false` draws white glyphs (for inverted rows).
  int drawText(const Font& font, int x, int baseline, const char* text, size_t len, bool black = true);
  int drawText(const Font& font, int x, int baseline, const char* cstr, bool black = true);
  // Text clipped to maxWidth with a trailing ellipsis when it does not fit.
  int drawTextEllipsis(const Font& font, int x, int baseline, const char* cstr, int maxWidth, bool black = true);
  int drawGlyph(const Font& font, int x, int baseline, uint32_t codepoint, bool black = true);

 private:
  uint8_t* fb_;
  Orientation orientation_ = Orientation::Landscape;
};

}  // namespace xcore
