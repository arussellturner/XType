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
// gets the rest. When `kbButton` is true, an on-screen keyboard toggle icon is
// drawn at the far right edge and `right` shifts left of it.
void drawStatusBar(Canvas& c, const char* left, const char* right, ViewIcon icon = ViewIcon::None,
                   const char* notices = nullptr, const char* page = nullptr, bool kbButton = false,
                   bool kbActive = false, bool backArrow = false);
bool hitTestKeyboardToggle(const Canvas& c, int x, int y);
bool hitTestViewToggle(const Canvas& c, int x, int y);
// Bottom bar with a one-line key hint.
void drawHintBar(Canvas& c, const char* text);

enum class ButtonIcon : uint8_t { None, Back, Confirm, Up, Down };

// Icon boxes next to the X4's four front buttons (in their physical order:
// Back, OK, Left/Up, Right/Down), rotated to match the screen orientation so
// every orientation shows button indicators along its button edge.
void drawButtonBar(Canvas& c, const ButtonIcon icons[4]);

// Draws text wrapped to `width`, honouring '\n'. Returns the y below the last line.
int drawWrapped(Canvas& c, const Font& font, int x, int y, int width, const char* text);

// Text area of the editor / rendered view for the canvas's orientation.
struct TextArea {
  int x, y, width, height;
};
TextArea textArea(const Canvas& c);
// Area between status bar and control button bar (or full width/height when
// `reserveButtonBar` is false on touch-only devices).
TextArea controlArea(const Canvas& c, bool reserveButtonBar = true);
// Number of text lines of `font` that fit in the text area.
int editorRows(const Canvas& c, const Font& font);

struct MenuItem {
  std::string label;
  std::string value;  // optional, right-aligned
  bool note = false;  // draw a note icon before the label
  // Optional text under the label in the small font; makes the row taller. Parts
  // joined by " \xC2\xB7 " move to a further line when they do not fit on one.
  std::string detail;
  bool submenu = false;  // draw right triangle indicator for submenu / subpage
  bool home = false;     // draw a home icon before the label
};

// The lines a detail text takes in maxWidth: broken only at " \xC2\xB7 " separators,
// as few lines as possible. A part wider than maxWidth stays whole on its own
// line (the caller elides it).
std::vector<std::string> wrapDetail(const Font& font, const std::string& detail, int maxWidth);

struct MenuRowHit {
  int index = -1;
  int y = 0;
  int h = 0;
};

struct MenuLayout {
  TextArea area{};
  int titleY = 0;
  int titleH = 0;
  int page = 0;
  int pages = 1;
  int prevPageIndex = 0;
  int nextPageIndex = 0;
  std::vector<MenuRowHit> rows;

  int hitTestRow(int x, int y) const;
};

struct MenuStat {
  std::string label;
  std::string value;
};

class Menu {
 public:
  std::string title;
  std::vector<MenuStat> stats;
  std::vector<MenuItem> items;
  int selected = 0;

  void clear() {
    stats.clear();
    items.clear();
    selected = 0;
  }
  void addStat(std::string label, std::string value) {
    stats.push_back({std::move(label), std::move(value)});
  }
  void add(std::string label, std::string value = {}, bool note = false, std::string detail = {},
           bool submenu = false, bool home = false) {
    items.push_back({std::move(label), std::move(value), note, std::move(detail), submenu, home});
  }
  void moveUp();    // wraps around
  void moveDown();  // wraps around
  // Draws title and items, returning the drawn row bounds for touch hit-testing.
  MenuLayout draw(Canvas& c, bool reserveButtonBar = true, bool showBackChevron = false) const;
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

struct TextEntryLayout {
  int boxX = 0;
  int boxY = 0;
  int boxW = 0;
  int boxH = 0;
  int actionsY = 0;
};

// "Title / prompt / [field]" screen. Returns geometry for touch controls.
TextEntryLayout drawTextEntry(Canvas& c, const char* title, const char* prompt, const TextField& field,
                              const char* error, bool reserveButtonBar = true);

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
