// Screen-level drawing: status bar, menus, text entry, messages, QR codes.
// Pure rendering from plain data, so every screen can be drawn on a host build.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "xcore/Canvas.h"
#include "xcore/Editor.h"
#include "xcore/MarkdownView.h"

namespace xcore::ui {

inline constexpr int kMargin = 14;  // left/right text margin, px

const Font& uiFont();      // menus and dialogs
const Font& uiBoldFont();  // titles and the selected row
const Font& smallFont();   // status and hint bars

int statusBarHeight();
int hintBarHeight();

// Top bar: `left` is elided if needed, `right` is right-aligned. A rule separates
// it from the content below.
// Which way a note is being shown; drawn as a small mark in the status bar.
enum class ViewIcon : uint8_t {
  None,
  Markdown,  // the Markdown mark: the text as typed
  Rendered,  // "Aa": the Markdown at work
};
// `right` is drawn at the right edge (the battery level); to its left, in this
// order, `icon`, `page` ("2 of 7") and `notices` (either may be null); `left`
// gets the rest.
void drawStatusBar(Canvas& c, const char* left, const char* right, ViewIcon icon = ViewIcon::None,
                   const char* notices = nullptr, const char* page = nullptr);
// Bottom bar with a one-line key hint.
void drawHintBar(Canvas& c, const char* text);
// Labels in boxes directly above the X4's four front buttons, in their physical
// order: Back, OK, Left, Right. An empty or null label leaves its place blank.
// Only meaningful in portrait, where those buttons sit under the screen: in any
// other orientation nothing is drawn and false is returned, so the caller can
// fall back to drawHintBar().
bool drawButtonBar(Canvas& c, const char* const labels[4]);

// Draws text wrapped to `width`, honouring '\n'. Returns the y below the last line.
int drawWrapped(Canvas& c, const Font& font, int x, int y, int width, const char* text);

// Text area of the editor / rendered view for the canvas's orientation.
struct TextArea {
  int x, y, width, height;
};
TextArea textArea(const Canvas& c);
// Number of text lines of `font` that fit in the text area.
int editorRows(const Canvas& c, const Font& font);

struct MenuItem {
  std::string label;
  std::string value;  // optional, right-aligned
  bool note = false;  // draw a note icon before the label
  // Optional text under the label in the small font; makes the row taller. Parts
  // joined by " \xC2\xB7 " move to a further line when they do not fit on one.
  std::string detail;
};

// The lines a detail text takes in maxWidth: broken only at " \xC2\xB7 " separators,
// as few lines as possible. A part wider than maxWidth stays whole on its own
// line (the caller elides it).
std::vector<std::string> wrapDetail(const Font& font, const std::string& detail, int maxWidth);

class Menu {
 public:
  std::string title;
  std::vector<MenuItem> items;
  int selected = 0;

  void clear() {
    items.clear();
    selected = 0;
  }
  void add(std::string label, std::string value = {}, bool note = false, std::string detail = {}) {
    items.push_back({std::move(label), std::move(value), note, std::move(detail)});
  }
  void moveUp();    // wraps around
  void moveDown();  // wraps around
  // Draws title and items between the status and hint bars. Lists longer than
  // the screen are shown a page at a time.
  void draw(Canvas& c) const;
};

// Single-line text input (note names, Wi-Fi passwords). ASCII only.
class TextField {
 public:
  std::string text;
  size_t maxLen = 64;
  bool masked = false;  // show all but the last character as bullets

  bool insert(char ch);  // false if full or not printable
  bool backspace();
};

// "Title / prompt / [field]" screen.
void drawTextEntry(Canvas& c, const char* title, const char* prompt, const TextField& field, const char* error);

// Centered title with a wrapped body below it.
void drawMessage(Canvas& c, const char* title, const char* body);

// What the screen shows while the device is asleep: the XType mark in white on
// black, and how to wake it. `warning` (may be null) is a line the user must
// not miss, shown above that.
void drawSleepScreen(Canvas& c, const char* warning = nullptr);

// QR code with wrapped instructions. module(ctx, x, y) reports dark modules of a
// size x size code. `code` is an optional short string shown large (a user code).
using QrModuleFn = bool (*)(void* ctx, int x, int y);
void drawQr(Canvas& c, const char* title, const char* body, const char* code, int size, QrModuleFn module,
            void* ctx);

}  // namespace xcore::ui
