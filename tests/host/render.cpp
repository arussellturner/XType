// Renders representative screens to PBM files so layout can be checked by eye
// without a device. Usage: tests/host/render.sh <output-dir>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "xcore/Canvas.h"
#include "xcore/Editor.h"
#include "xcore/FontData.h"
#include "xcore/TextBuffer.h"
#include "xcore/TouchKeyboard.h"
#include "xcore/Ui.h"

using namespace xcore;

static std::vector<uint8_t> g_fb(Canvas::kBufferBytes);

// Writes the canvas as the user would see it (logical orientation).
static void save(Canvas& c, const std::string& path) {
  // Read pixels back through the same mapping the canvas draws with: plot a
  // probe canvas would be circular, so decode the panel buffer directly.
  const int w = c.width();
  const int h = c.height();
  FILE* f = std::fopen(path.c_str(), "wb");
  if (!f) {
    std::perror(path.c_str());
    return;
  }
  std::fprintf(f, "P1\n%d %d\n", w, h);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      int px = x;
      int py = y;
      switch (c.orientation()) {
        case Orientation::Portrait:
          px = y;
          py = Canvas::kPanelH - 1 - x;
          break;
        case Orientation::Landscape:
          break;
        case Orientation::PortraitFlipped:
          px = Canvas::kPanelW - 1 - y;
          py = x;
          break;
        case Orientation::LandscapeFlipped:
          px = Canvas::kPanelW - 1 - x;
          py = Canvas::kPanelH - 1 - y;
          break;
      }
      const bool white = g_fb[py * Canvas::kPanelStride + (px >> 3)] & (0x80u >> (px & 7));
      std::fputc(white ? '0' : '1', f);
    }
    std::fputc('\n', f);
  }
  std::fclose(f);
}

// A formatted note. Formatting is held as hidden one-byte codes (RichText.h):
// \x01..\x05 at the start of a paragraph make it H1, H2, H3, a bullet or a
// numbered item; \x10..\x17 switch bold (1), italic (2) and underline (4).
static const char* kSample =
    "\x01Morning pages\n"
    "The ferry left at \x11six\x10, and nobody on the dock seemed to mind the \x12" "cold\x10. I had a thermos, a "
    "notebook, and the \x14vague idea\x10 that I would finally finish the chapter.\n"
    "\n"
    "\x02Things to fix\n"
    "\x04The opening is too slow\n"
    "\x04" "Cut the second flashback\n"
    "\x04Rename the dog\n"
    "\n"
    "\x03The plan\n"
    "\x05" "Draft\n"
    "\x05Rest\n"
    "\x05Revise\n"
    "\n"
    "Last line, with the cursor after it.";

static void pageLabel(const Editor& ed, bool touch, char* out, size_t n) {
  const int hp = ed.halfPage();
  if (touch) {
    std::snprintf(out, n, "%d%s", hp / 2 + 1, hp % 2 ? ".5" : "");
  } else {
    std::snprintf(out, n, "Page %d%s", hp / 2 + 1, hp % 2 ? "-1/2" : "");
  }
}

int main(int argc, char** argv) {
  const std::string out = argc > 1 ? argv[1] : ".";
  Canvas c(g_fb.data());
  TextBuffer buf;
  buf.allocate(8192);
  buf.insert(0, kSample, std::strlen(kSample));
  const std::string text(kSample);

  const struct {
    Orientation o;
    const char* tag;
  } orients[] = {{Orientation::Portrait, "portrait"}, {Orientation::Landscape, "landscape"}};

  for (int family = 0; family < fontFamilyCount(); ++family)
    for (const auto& oc : orients) {
      setFontFamily(family);
      const std::string famTag = family == 0 ? "" : std::string("_") + fontFamilyName(family);
      c.setOrientation(oc.o);

      // The note as it reads on the X4 (buttons, status bar).
      for (int size : {0, 2, 4}) {
        const ui::TextArea area = ui::noteTextArea(c, false);
        Editor ed(buf);
        ed.setLiveLayout(size, area.width, area.height);
        ed.reset(buf.size());
        c.clear();
        ed.draw(c, area.x, area.y);
        char page[24];
        pageLabel(ed, false, page, sizeof(page));
        ui::drawStatusBar(c, "Morning pages", "87%", nullptr, page);
        save(c, out + "/note" + famTag + "_" + oc.tag + "_size" + std::to_string(size) + ".pbm");
      }

      // A selection on the X4: the key commands along the bottom.
      // The same on the X4 Pro: top bar and tappable buttons.
      for (int touch = 0; touch < 2; ++touch) {
        ui::TextArea area = ui::noteTextArea(c, touch != 0);
        area.height -= ui::selectionBarHeight(c, touch == 0);
        Editor ed(buf);
        ed.setLiveLayout(2, area.width, area.height);
        ed.reset(text.find("thermos"));
        for (int i = 0; i < 3; ++i) ed.wordRight(true);
        ed.toggleStyle(rt::kBold);
        c.clear();
        ed.draw(c, area.x, area.y);
        const SelectionFormat fmt = ed.selectionFormat();
        ui::SelectionMenuState st;
        st.hasSelection = true;
        st.helpOnly = touch == 0;
        st.bold = fmt.bold;
        st.italic = fmt.italic;
        st.underline = fmt.underline;
        st.headingLevel = fmt.headingLevel;
        ui::drawSelectionMenu(c, st, c.height());
        char page[24];
        pageLabel(ed, touch != 0, page, sizeof(page));
        if (touch) {
          ui::drawNoteTopBar(c, "Morning pages", page, false, nullptr, family == 1);
        } else {
          ui::drawStatusBar(c, "Morning pages", "87%", nullptr, page);
        }
        save(c, out + "/select" + famTag + "_" + oc.tag + (touch ? "_touch" : "") + ".pbm");
        ed.toggleStyle(rt::kBold);  // leave the shared text as it was
      }

      c.clear();
      ui::drawSleepScreen(c);
      save(c, out + "/sleep" + famTag + "_" + oc.tag + ".pbm");
      c.clear();
      ui::drawSleepScreen(c, "The last changes could not be saved.");
      save(c, out + "/sleep_warning" + famTag + "_" + oc.tag + ".pbm");

      // Home, with buttons (X4) and without (X4 Pro).
      for (int touch = 0; touch < 2; ++touch) {
        ui::HomeState home;
        home.recent = {{"Morning pages", "64 words \xC2\xB7 synced"},
                       {"Chapter seven", "1,204 words \xC2\xB7 not synced"},
                       {"Shopping list", "8 words \xC2\xB7 synced"}};
        home.keyboard = ui::ConnState::Connected;
        home.wifi = ui::ConnState::Disconnected;
        home.hasBacklight = touch != 0;
        home.showOtherApp = touch != 0;
        home.showLauncher = touch == 0;
        home.selected = 1;
        home.showFocus = touch == 0;
        c.clear();
        ui::drawStatusBar(c, "XType", "87%");
        ui::drawHomeScreen(c, home, touch == 0);
        if (!touch) {
          const bool swap = oc.o == Orientation::Landscape;
          const ui::ButtonIcon icons[4] = {
              ui::ButtonIcon::Back,
              ui::ButtonIcon::Confirm,
              swap ? ui::ButtonIcon::Down : ui::ButtonIcon::Up,
              swap ? ui::ButtonIcon::Up : ui::ButtonIcon::Down,
          };
          ui::drawButtonBar(c, icons);
        }
        save(c, out + "/menu" + famTag + "_" + oc.tag + (touch ? "_touch" : "") + ".pbm");
      }

      {
        ui::SettingsState st;
        st.fontFamily = family;
        st.orientation = oc.o == Orientation::Portrait ? 0 : 1;
        st.timezoneShort = "Pacific";
        c.clear();
        ui::drawStatusBar(c, "XType", "87%");
        ui::drawSettingsScreen(c, st, false);
        save(c, out + "/settings" + famTag + "_" + oc.tag + "_touch.pbm");
      }

      ui::TextField field;
      field.text = "Chapter seven";
      c.clear();
      ui::drawStatusBar(c, "XType", "87%");
      ui::drawTextEntry(c, "New note", "Type a name, then press Enter.", field, nullptr);
      ui::drawHintBar(c, "Enter: create   Esc: cancel");
      save(c, out + "/entry" + famTag + "_" + oc.tag + ".pbm");

      c.clear();
      ui::drawStatusBar(c, "XType", "87%");
      ui::drawQr(c, "Sign in to Google", "Scan with your phone, sign in, and enter this code:", "HJKL-QWRT", 33,
                 [](void*, int x, int y) { return ((x * 31 + y * 17 + x * y) % 5) < 2; }, nullptr);
      ui::drawHintBar(c, "Waiting for approval...   Back: cancel");
      save(c, out + "/qr" + famTag + "_" + oc.tag + ".pbm");
    }

  // The on-screen keyboard (X4 Pro) in every orientation, and its other layers.
  setFontFamily(0);
  const struct {
    Orientation o;
    const char* tag;
  } oskOrientations[] = {
      {Orientation::Portrait, "portrait"},
      {Orientation::Landscape, "landscape"},
      {Orientation::PortraitFlipped, "portrait_flipped"},
      {Orientation::LandscapeFlipped, "landscape_flipped"},
  };
  for (const auto& oc : oskOrientations) {
    c.setOrientation(oc.o);
    ui::TouchKeyboard kb;
    TextBuffer tb;
    tb.allocate(4096);
    const char* hello = "\x02Hello X4 Pro\nTesting the \x11on-screen\x10 keyboard.";
    tb.insert(0, hello, std::strlen(hello));
    Editor ed(tb);
    ui::TextArea ta = ui::noteTextArea(c, true);
    ta.height = kb.top(c) - ta.y - 4;
    ed.setLiveLayout(1, ta.width, ta.height);
    ed.reset(tb.size());
    c.clear();
    ed.draw(c, ta.x, ta.y);
    kb.draw(c);
    ui::drawNoteTopBar(c, "Notes", "1", true, nullptr, true);
    save(c, out + "/osk_editor_" + oc.tag + ".pbm");
  }
  {
    c.setOrientation(Orientation::Portrait);
    ui::TouchKeyboard kb;
    kb.setLayer(ui::TouchKeyboard::Layer::Numbers);
    c.clear();
    ui::drawStatusBar(c, "XType", "94%", nullptr, nullptr, true, true);
    ui::TextField field;
    field.text = "MyWiFiPassword!";
    ui::drawTextEntry(c, "Wi-Fi password", "Network: HomeWiFi", field, nullptr);
    kb.draw(c);
    save(c, out + "/osk_entry_portrait.pbm");

    kb.setLayer(ui::TouchKeyboard::Layer::Symbols);
    c.clear();
    ui::drawNoteTopBar(c, "Note", "1", true);
    kb.draw(c);
    save(c, out + "/osk_symbols_portrait.pbm");

    c.setOrientation(Orientation::Landscape);
    c.clear();
    ui::drawNoteTopBar(c, "Note", "1", true);
    kb.draw(c);
    save(c, out + "/osk_symbols_landscape.pbm");
  }
  return 0;
}
