// Renders representative screens to PBM files so layout can be checked by eye
// without a device. Usage: tests/host/render.sh <output-dir>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "xcore/Canvas.h"
#include "xcore/Editor.h"
#include "xcore/FontData.h"
#include "xcore/MarkdownView.h"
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

static const char* kSample =
    "# Morning pages\n"
    "\n"
    "The ferry left at **six**, and nobody on the dock seemed to mind the *cold*. I had a thermos, a "
    "notebook, and the vague idea that I would finally finish the chapter.\n"
    "\n"
    "## Things to fix\n"
    "\n"
    "- The opening is too slow\n"
    "- Cut the second flashback\n"
    "  - or move it to chapter 4\n"
    "- [x] Rename the dog\n"
    "- [ ] Check the tide tables\n"
    "\n"
    "1. Draft\n"
    "2. Rest\n"
    "3. Revise\n"
    "\n"
    "> Write drunk, edit sober. (Probably not Hemingway.)\n"
    "\n"
    "Inline `code`, ~~struck text~~ and a [link](https://example.com) all render.\n"
    "\n"
    "```\n"
    "for (;;) write();\n"
    "```\n"
    "\n"
    "---\n"
    "\n"
    "Last line, with the cursor after it.";

int main(int argc, char** argv) {
  const std::string out = argc > 1 ? argv[1] : ".";
  Canvas c(g_fb.data());
  TextBuffer buf;
  buf.allocate(8192);
  buf.insert(0, kSample, std::strlen(kSample));

  const struct {
    Orientation o;
    const char* tag;
  } orients[] = {{Orientation::Portrait, "portrait"}, {Orientation::Landscape, "landscape"}};

  for (int family = 0; family < fontFamilyCount(); ++family)
  for (const auto& oc : orients) {
    setFontFamily(family);
    const std::string famTag = family == 0 ? "" : std::string("_") + fontFamilyName(family);
    c.setOrientation(oc.o);
    const ui::TextArea area = ui::textArea(c);

    for (int size : {0, 2, 4}) {
      const Font& f = face(Face::Regular, size);
      Editor ed(buf);
      ed.setLayout(&f, area.width, ui::editorRows(c, f));
      ed.reset(buf.size());
      c.clear();
      ed.draw(c, area.x, area.y);
      {
        char page[24];
        std::snprintf(page, sizeof(page), "Page %d%s", ed.halfPage() / 2 + 1, ed.halfPage() % 2 ? "-1/2" : "");
        ui::drawStatusBar(c, "Morning pages", "87%", ui::ViewIcon::Markdown, nullptr, page);
      }
      save(c, out + "/editor" + famTag + "_" + oc.tag + "_size" + std::to_string(size) + ".pbm");

      if (size == 2) {
        ed.docStart();
        c.clear();
        ui::drawStatusBar(c, "Morning pages", "112 words   KB   87%");
        ed.draw(c, area.x, area.y);
        save(c, out + "/editor" + famTag + "_" + oc.tag + "_top.pbm");
      }

      // Rendered editing: the cursor at the end, on a heading, and in a list item.
      if (size != 4) {
        const std::string text(kSample);
        const struct {
          size_t cursor;
          const char* tag;
        } spots[] = {{text.size(), "end"}, {5, "heading"}, {text.find("Cut the") + 3, "item"}, {text.find("**six**") + 4, "bold"}};
        for (const auto& spot : spots) {
          Editor live(buf);
          live.setLiveLayout(size, area.width, area.height);
          live.reset(spot.cursor);
          c.clear();
          live.draw(c, area.x, area.y);
          char page[24];
          std::snprintf(page, sizeof(page), "Page %d%s", live.halfPage() / 2 + 1, live.halfPage() % 2 ? "-1/2" : "");
          ui::drawStatusBar(c, "Morning pages", "87%", ui::ViewIcon::Rendered,
                            std::string(spot.tag) == "item" ? "CAPS   No keyboard" : nullptr, page);
          save(c, out + "/live" + famTag + "_" + oc.tag + "_size" + std::to_string(size) + "_" + spot.tag + ".pbm");
        }
      }

      MarkdownView md(buf);
      md.setLayout(size, area.width, area.height);
      md.open(0);
      int page = 0;
      do {
        c.clear();
        char right[32];
        std::snprintf(right, sizeof(right), "Preview   page %d", md.page() + 1);
        ui::drawStatusBar(c, "Morning pages", right);
        md.draw(c, area.x, area.y);
        save(c, out + "/preview" + famTag + "_" + oc.tag + "_size" + std::to_string(size) + "_p" + std::to_string(page) + ".pbm");
        ++page;
      } while (md.nextPage() && page < 3);
    }

    c.clear();
    ui::drawSleepScreen(c);
    save(c, out + "/sleep" + famTag + "_" + oc.tag + ".pbm");
    c.clear();
    ui::drawSleepScreen(c, "The last changes could not be saved.");
    save(c, out + "/sleep_warning" + famTag + "_" + oc.tag + ".pbm");

    ui::Menu menu;
    menu.title = "XType";
    menu.add("New note");
    menu.add("Morning pages", "", true, "112 words \xC2\xB7 saved 11/28/26 9:10 PM \xC2\xB7 synced 11/28/26 9:02 PM");
    menu.add("Chapter seven", "", true, "40 words \xC2\xB7 synced 11/28/26 9:02 PM");
    menu.add("A note with quite a long name to elide", "", true, "8 words \xC2\xB7 not synced");
    menu.add("All notes");
    menu.add("Settings", ">");
    menu.add("Keyboard", "Connected");
    menu.add("Wi-Fi", "Not set up");
    menu.add("Sync / Save", "");
    menu.add("Exit to Launcher");
    menu.selected = 2;
    c.clear();
    ui::drawStatusBar(c, "XType", "87%");
    menu.draw(c);
    {
      const bool swap = oc.o == Orientation::Landscape;
      const ui::ButtonIcon icons[4] = {
          ui::ButtonIcon::Back,
          ui::ButtonIcon::Confirm,
          swap ? ui::ButtonIcon::Down : ui::ButtonIcon::Up,
          swap ? ui::ButtonIcon::Up : ui::ButtonIcon::Down,
      };
      ui::drawButtonBar(c, icons);
    }
    save(c, out + "/menu" + famTag + "_" + oc.tag + ".pbm");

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

  // Also render the menu in the flipped orientations so all four button bar
  // positions can be inspected.
  setFontFamily(0);
  const struct {
    Orientation o;
    const char* tag;
  } flipped[] = {{Orientation::PortraitFlipped, "portrait_flipped"},
                 {Orientation::LandscapeFlipped, "landscape_flipped"}};
  for (const auto& fc : flipped) {
    c.setOrientation(fc.o);
    ui::Menu menu;
    menu.title = "Settings";
    menu.add("Font", "Serif");
    menu.add("Font size", "M");
    menu.add("Orientation", orientationName(fc.o));
    menu.add("Screen updates", "Fastest");
    menu.add("Markdown ReadMe", ">");
    menu.selected = 2;
    c.clear();
    ui::drawStatusBar(c, "XType", "100%");
    menu.draw(c);
    const bool swap =
        fc.o == xcore::Orientation::Landscape || fc.o == xcore::Orientation::PortraitFlipped;
    const ui::ButtonIcon icons[4] = {
        ui::ButtonIcon::Back,
        ui::ButtonIcon::Confirm,
        swap ? ui::ButtonIcon::Down : ui::ButtonIcon::Up,
        swap ? ui::ButtonIcon::Up : ui::ButtonIcon::Down,
    };
    ui::drawButtonBar(c, icons);
    save(c, out + "/menu_" + fc.tag + ".pbm");
  }

  // Render on-screen touch keyboard screens across orientations and layers.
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
    tb.insert(0, "Hello X4 Pro!\nTesting the on-screen keyboard layout.", 53);
    Editor ed(tb);
    const Font& font = face(Face::Regular, 1);
    const ui::TextArea ta = ui::textArea(c);
    const int availH = kb.top(c) - ta.y - 4;
    const int lineH = font.lineHeight + font.px / 8;
    ed.setLayout(&font, ta.width, availH / lineH);
    c.clear();
    ed.draw(c, ta.x, ta.y);
    kb.draw(c);
    ui::drawStatusBar(c, "Notes", "94%", ui::ViewIcon::Markdown, nullptr, "Page 1", true, true);
    save(c, out + "/osk_editor_" + oc.tag + ".pbm");
  }
  {
    c.setOrientation(Orientation::Portrait);
    ui::TouchKeyboard kb;
    kb.setLayer(ui::TouchKeyboard::Layer::Numbers);
    c.clear();
    ui::drawStatusBar(c, "XType", "94%", ui::ViewIcon::None, nullptr, nullptr, true, true);
    ui::TextField field;
    field.text = "MyWiFiPassword!";
    const ui::TextEntryLayout tl = ui::drawTextEntry(c, "Wi-Fi password", "Network: HomeWiFi", field, nullptr);
    const int bw = (ui::controlArea(c).width - 10) / 2;
    c.drawRect(ui::controlArea(c).x, tl.actionsY, bw, 38);
    c.fillRect(ui::controlArea(c).x + bw + 10, tl.actionsY, bw, 38);
    kb.draw(c);
    save(c, out + "/osk_entry_portrait.pbm");

    kb.setLayer(ui::TouchKeyboard::Layer::Symbols);
    c.clear();
    ui::drawStatusBar(c, "Note", "94%", ui::ViewIcon::Rendered, nullptr, "Page 1", true, true);
    kb.draw(c);
    save(c, out + "/osk_symbols_portrait.pbm");

    c.setOrientation(Orientation::Landscape);
    c.clear();
    ui::drawStatusBar(c, "Note", "94%", ui::ViewIcon::Rendered, nullptr, "Page 1", true, true);
    kb.draw(c);
    save(c, out + "/osk_symbols_landscape.pbm");
  }
  return 0;
}
