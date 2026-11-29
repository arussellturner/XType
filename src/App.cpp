#include "App.h"

#include <Arduino.h>
#include <BleKeyboardHost.h>
#include <qrcode.h>

#include <algorithm>
#include <vector>

#include "Console.h"
#include "Keyboard.h"
#include "Net.h"
#include "xcore/MarkdownView.h"
#include "xcore/Font.h"
#include "xcore/FontData.h"
#include "xcore/Util.h"

using xcore::Key;
using xcore::KeyEvent;
namespace ui = xcore::ui;

namespace {

constexpr uint32_t kIdleSleepMs = 10UL * 60UL * 1000UL;
constexpr uint32_t kClockCheckpointMs = 10UL * 60UL * 1000UL;
constexpr uint32_t kAutosaveIdleMs = 2500;   // save this long after the last keystroke
constexpr uint32_t kAutosaveMaxMs = 20000;   // ...or this long into continuous typing
constexpr uint32_t kSaveRetryMs = 15000;
// Largest note. Chosen so a full note still fits, with the reserve below, once
// Wi-Fi has been used: its network stack keeps about 22 KB for good.
constexpr size_t kNoteCapMax = 48 * 1024;
// Free heap the note buffer never eats into (BLE bursts, file I/O, menus).
constexpr size_t kHeapReserve = 20 * 1024;

bool heapAllowsAnotherBlock() { return hw::freeHeap() > kHeapReserve + xcore::TextBuffer::kBlockSize; }
constexpr uint32_t kWifiTimeoutMs = 20000;
constexpr uint32_t kPairTimeoutMs = 45000;

const char* const kSizeNames[] = {"XS", "S", "M", "L", "XL"};

bool swapFrontUpDown() {
  const auto o = hw::canvas().orientation();
  return o == xcore::Orientation::Landscape || o == xcore::Orientation::PortraitFlipped;
}

bool swapSideUpDown() {
  const auto o = hw::canvas().orientation();
  return o == xcore::Orientation::PortraitFlipped || o == xcore::Orientation::LandscapeFlipped;
}

bool isUp(const KeyEvent& e) {
  return e.key == Key::Up || e.key == (swapSideUpDown() ? Key::BtnDown : Key::BtnUp) ||
         e.key == (swapFrontUpDown() ? Key::BtnRight : Key::BtnLeft);
}
bool isDown(const KeyEvent& e) {
  return e.key == Key::Down || e.key == (swapSideUpDown() ? Key::BtnUp : Key::BtnDown) ||
         e.key == (swapFrontUpDown() ? Key::BtnLeft : Key::BtnRight);
}
bool isSelect(const KeyEvent& e) {
  return e.key == Key::Enter || e.key == Key::BtnConfirm || e.key == Key::BtnConfirmLong;
}
bool isBack(const KeyEvent& e) {
  return e.key == Key::Escape || e.key == Key::BtnBack || e.key == Key::BtnBackLong;
}

void logHeap(const char* tag) {
  Serial.printf("[heap] %-22s free=%u largest=%u\n", tag, static_cast<unsigned>(hw::freeHeap()),
                static_cast<unsigned>(hw::largestFreeBlock()));
}

std::string bluetoothStatus() {
  if (!BleHid.isRunning()) return "Off";
  if (BleHid.isConnected()) return BleHid.connectedName();
  if (BleHid.isConnecting()) return "Connecting...";
  return BleHid.pairedCount() > 0 ? "Searching..." : "Not paired";
}

// Back button (or the console's "xt key btn-back") during blocking work.
bool backPressed() {
  KeyEvent ev;
  while (hw::pollButton(ev) || console::poll(ev)) {
    if (ev.key == Key::BtnBack || ev.key == Key::BtnBackLong) return true;
    if (ev.key == Key::BtnPower) hw::show(hw::Refresh::Clean);  // refresh works here too
  }
  return false;
}

// Returns +1 for forward (swipe up or left), -1 for backward (swipe down or right).
int swipeDir(const xcore::Canvas& c, const hw::TouchEvent& tev) {
  int sx = 0, sy = 0, ex = 0, ey = 0;
  c.mapTouch(tev.nx, tev.ny, sx, sy);
  c.mapTouch(tev.endNx, tev.endNy, ex, ey);
  const int dx = ex - sx;
  const int dy = ey - sy;
  const int adx = dx < 0 ? -dx : dx;
  const int ady = dy < 0 ? -dy : dy;
  if (ady >= adx) return dy < 0 ? 1 : -1;
  return dx < 0 ? 1 : -1;
}

}  // namespace

// --- Startup ---------------------------------------------------------------------

void App::begin() {
  hw::confirmWake();  // back to sleep, without returning, unless the power button is being held
  const bool sd = hw::begin();
  lastInputMs_ = millis();
  logHeap("after hw::begin");

  if (!sd || !storage::begin()) {
    // Nothing can be saved without the card, so do not let the user start writing.
    hw::canvas().setOrientation(xcore::Orientation::Portrait);
    progress("No SD card", "XType keeps notes on the SD card, and could not open it.\n\nInsert a FAT32-formatted "
                           "card and press any button to restart.",
             hw::Refresh::Clean);
    KeyEvent ev;
    for (;;) {
      if (hw::pollButton(ev)) hw::restart();
      delay(20);
    }
  }

  settings_ = storage::loadSettings();
  hw::canvas().setOrientation(settings_.orientation);
  hw::setFastFrames(settings_.fastFrames);
  xcore::setFontFamily(settings_.fontFamily);

  if (!keyboard::begin()) Serial.println("[bt] Bluetooth failed to start");
  logHeap("after keyboard::begin");

  if (!settings_.lastNote.empty() && storage::noteExists(settings_.lastNote)) {
    wantEditor_ = openNote(settings_.lastNote, settings_.cursor);
  }
  logHeap("after note open");
}

void App::run() {
  for (;;) {
    if (wantEditor_ && !noteName_.empty()) editNote();
    wantEditor_ = false;
    mainMenu();
  }
}

// --- Event pump --------------------------------------------------------------------

bool App::nextEvent(KeyEvent& ev, uint32_t waitMs, hw::TouchEvent* touchOut) {
  const uint32_t start = millis();
  for (;;) {
    const uint32_t pollStart = millis();
    keyboard::poll();
    if (millis() - pollStart > 40) {
      Serial.printf("[bt] poll blocked for %u ms\n", static_cast<unsigned>(millis() - pollStart));
    }
    if (keyboard::pop(ev)) {
      lastInputMs_ = millis();
      return true;
    }
    hw::TouchEvent tev;
    if (hw::pollTouch(tev)) {
      lastInputMs_ = millis();
      keyboard::cancelRepeat();
      if (touchOut) {
        *touchOut = tev;
        ev = KeyEvent{};
        return true;
      }
      ev = KeyEvent{};
      ev.key = tev.longPress ? Key::BtnConfirmLong : Key::BtnConfirm;
      return true;
    }
    if (hw::pollButton(ev) || console::poll(ev)) {
      lastInputMs_ = millis();
      keyboard::cancelRepeat();
      if (ev.key == Key::BtnPower) {
        // Short press, on any screen: redraw what is showing with a clean-up
        // refresh. The canvas still holds the current screen.
        hw::show(hw::Refresh::Clean);
        continue;
      }
      if (ev.key == Key::BtnPowerLong) {
        sleep(true);
        continue;  // sleep was declined; the press itself is not passed on
      }
      return true;
    }
    if (millis() - lastInputMs_ > kIdleSleepMs) sleep(false);
    if (millis() - start >= waitMs) return false;
    hw::idle();
    if (millis() - lastClockCheckpointMs_ > kClockCheckpointMs) {
      lastClockCheckpointMs_ = millis();
      storage::clockCheckpoint();
    }
    delay(5);
  }
}

// --- Shared drawing ------------------------------------------------------------------

void App::drawStatus(const char* left, ui::ViewIcon icon, const char* page, bool kbButton, bool kbActive,
                     bool backArrow) {
  char notices[64];
  int n = 0;
  notices[0] = '\0';
  auto add = [&](const char* text) {
    n += snprintf(notices + n, sizeof(notices) - n, "%s%s", n ? "   " : "", text);
  };
  if (saveFailed_) add("NOT SAVED");
  if (keyboard::capsLock()) add("CAPS");
  if (!keyboard::connected() && !kbActive) add("No keyboard");
  char battery[8];
  snprintf(battery, sizeof(battery), "%d%%", hw::batteryPercent());
  ui::drawStatusBar(hw::canvas(), left, battery, icon, notices, page, kbButton, kbActive, backArrow);
}

void App::progress(const char* title, const char* body, hw::Refresh mode) {
  xcore::Canvas& c = hw::canvas();
  c.clear();
  drawStatus("XType");
  ui::drawMessage(c, title, body);
  hw::show(mode);
}

void App::message(const char* title, const char* body) {
  xcore::Canvas& c = hw::canvas();
  c.clear();
  drawStatus("XType");
  ui::drawMessage(c, title, body);
  ui::drawHintBar(c, "Press any key to continue");
  hw::show(hw::Refresh::Clean);
  KeyEvent ev;
  for (;;) {
    // A key still held from before (auto-repeat) must not dismiss the message.
    if (nextEvent(ev, 200) && !ev.repeat) return;
  }
}

void App::drawControls(const char* back, const char* ok, bool upDown, const char* note) {
  xcore::Canvas& c = hw::canvas();
  const bool touch = hw::hasTouch();
  if (!touch) {
    const bool swap = swapFrontUpDown();
    const ui::ButtonIcon icons[4] = {
        (back && *back) ? ui::ButtonIcon::Back : ui::ButtonIcon::None,
        (ok && *ok) ? ui::ButtonIcon::Confirm : ui::ButtonIcon::None,
        upDown ? (swap ? ui::ButtonIcon::Down : ui::ButtonIcon::Up) : ui::ButtonIcon::None,
        upDown ? (swap ? ui::ButtonIcon::Up : ui::ButtonIcon::Down) : ui::ButtonIcon::None,
    };
    ui::drawButtonBar(c, icons);
  }
  if (note && *note) {
    const xcore::Font& f = ui::smallFont();
    const ui::TextArea area = ui::controlArea(c, !touch);
    const int y = touch
                      ? c.height() - f.lineHeight - 8 + f.ascent
                      : (c.orientation() == xcore::Orientation::Portrait
                             ? c.height() - ui::hintBarHeight() - f.lineHeight - 4 + f.ascent
                             : c.height() - ui::hintBarHeight() + 6 + f.ascent);
    c.drawTextEllipsis(f, area.x, y, note, area.width);
  }
}

int App::runMenu(ui::Menu& menu, const char* okLabel, const char* note, const std::function<bool(ui::Menu&)>& onIdle,
                 bool* longBackOut) {
  if (longBackOut) *longBackOut = false;
  xcore::Canvas& c = hw::canvas();
  const bool touch = hw::hasTouch();
  const bool showBack = touch && menu.title != "XType";
  bool dirty = true;
  hw::Refresh mode = hw::Refresh::Page;
  uint32_t lastIdle = millis();
  ui::MenuLayout layout;
  for (;;) {
    if (dirty) {
      c.clear();
      drawStatus("XType");
      layout = menu.draw(c, !touch, showBack);
      drawControls("Back", okLabel, true, note);
      hw::show(mode);
      mode = hw::Refresh::Fast;
      dirty = false;
    }
    KeyEvent ev;
    hw::TouchEvent tev;
    uint32_t wait = 100;
    while (nextEvent(ev, wait, touch ? &tev : nullptr)) {
      wait = 0;  // take everything pending, then redraw once
      if (ev.key == Key::None && touch) {
        if (tev.swipe) {
          if (layout.pages > 1) {
            menu.selected = swipeDir(c, tev) > 0 ? layout.nextPageIndex : layout.prevPageIndex;
            mode = hw::Refresh::Page;
            dirty = true;
          }
          continue;
        }
        int tx = 0, ty = 0;
        c.mapTouch(tev.nx, tev.ny, tx, ty);
        const int hit = layout.hitTestRow(tx, ty);
        if (hit >= 0) {
          menu.selected = hit;
          return hit;
        }
        if (layout.titleH > 0 && ty >= layout.titleY - 12 && ty < layout.titleY + layout.titleH + 12) {
          if (layout.pages > 1 && tx >= layout.area.x + layout.area.width - 76) {
            menu.selected = layout.nextPageIndex;
            mode = hw::Refresh::Page;
            dirty = true;
            continue;
          }
          if (layout.pages > 1 && tx >= layout.area.x + layout.area.width - 152) {
            menu.selected = layout.prevPageIndex;
            mode = hw::Refresh::Page;
            dirty = true;
            continue;
          }
          if (showBack && tx < layout.area.x + 180) return -1;
        }
        continue;
      }
      if (isUp(ev)) {
        menu.moveUp();
        dirty = true;
      } else if (isDown(ev)) {
        menu.moveDown();
        dirty = true;
      } else if (isSelect(ev) && !ev.repeat) {
        if (!menu.items.empty()) return menu.selected;
      } else if (isBack(ev) && !ev.repeat) {
        if (longBackOut) *longBackOut = (ev.key == Key::BtnBackLong);
        return -1;
      }
    }
    if (onIdle && millis() - lastIdle >= 1000) {
      lastIdle = millis();
      if (onIdle(menu)) dirty = true;
    }
  }
}

bool App::textEntry(const char* title, const char* prompt, ui::TextField& field, const char* okLabel) {
  xcore::Canvas& c = hw::canvas();
  const bool touch = hw::hasTouch();
  bool oskOpen = touch && !keyboard::connected();
  ui::TouchKeyboard osk;
  bool dirty = true;
  hw::Refresh mode = hw::Refresh::Page;
  ui::TextEntryLayout layout;

  struct TouchBtn {
    int x = 0, y = 0, w = 0, h = 0;
    const char* label = nullptr;
    bool primary = false;
  };
  auto buildButtons = [&](TouchBtn btns[3]) -> int {
    if (!touch) return 0;
    constexpr int kBtnH = 38;
    constexpr int kGap = 10;
    const ui::TextArea area = ui::controlArea(c, !touch);
    if (oskOpen && layout.actionsY + kBtnH + 6 > osk.top(c)) return 0;
    const int count = oskOpen ? 2 : 3;
    const int bw = (area.width - (count - 1) * kGap) / count;
    int bx = area.x;
    btns[0] = {bx, layout.actionsY, bw, kBtnH, "Cancel", false};
    bx += bw + kGap;
    btns[1] = {bx, layout.actionsY, bw, kBtnH, okLabel, true};
    if (!oskOpen) {
      bx += bw + kGap;
      btns[2] = {bx, layout.actionsY, area.width - (bx - area.x), kBtnH, "Keyboard", false};
    }
    return count;
  };

  for (;;) {
    if (dirty) {
      c.clear();
      drawStatus("XType", ui::ViewIcon::None, nullptr, touch, oskOpen);
      layout = ui::drawTextEntry(c, title, prompt, field, nullptr, !touch);
      if (touch) {
        TouchBtn btns[3];
        const int btnCount = buildButtons(btns);
        const xcore::Font& f = ui::uiFont();
        for (int i = 0; i < btnCount; ++i) {
          const TouchBtn& b = btns[i];
          if (b.primary) {
            c.fillRect(b.x, b.y, b.w, b.h, true);
          } else {
            c.drawRect(b.x, b.y, b.w, b.h, true);
          }
          const int tw = f.textWidth(b.label);
          const int tx = b.x + (b.w - tw) / 2;
          const int ty = b.y + b.h / 2 + (f.ascent - f.descent) / 2;
          c.drawText(f, tx, ty, b.label, !b.primary);
        }
        if (oskOpen) osk.draw(c);
      } else {
        drawControls("Cancel", okLabel, false, nullptr);
      }
      hw::show(mode);
      mode = hw::Refresh::Fast;
      dirty = false;
    }
    KeyEvent ev;
    hw::TouchEvent tev;
    uint32_t wait = 100;
    while (nextEvent(ev, wait, touch ? &tev : nullptr)) {
      wait = 0;
      if (ev.key == Key::None && touch) {
        if (tev.swipe) continue;
        int tx = 0, ty = 0;
        c.mapTouch(tev.nx, tev.ny, tx, ty);
        if (ui::hitTestKeyboardToggle(c, tx, ty)) {
          oskOpen = !oskOpen;
          mode = hw::Refresh::Page;
          dirty = true;
          continue;
        }
        if (oskOpen && ty >= osk.top(c)) {
          const ui::OskResult res = osk.hitTest(c, tx, ty);
          if (res.action == ui::OskAction::Char) {
            dirty = field.insert(res.ch) || dirty;
          } else if (res.action == ui::OskAction::Backspace) {
            dirty = field.backspace() || dirty;
          } else if (res.action == ui::OskAction::Enter) {
            return true;
          } else if (res.action == ui::OskAction::Tab) {
            dirty = field.insert(' ') || dirty;
          } else if (res.action == ui::OskAction::Hide) {
            oskOpen = false;
            mode = hw::Refresh::Page;
            dirty = true;
          } else if (res.action == ui::OskAction::StateChanged) {
            mode = hw::Refresh::Page;
            dirty = true;
          }
          continue;
        }
        TouchBtn btns[3];
        const int btnCount = buildButtons(btns);
        int hit = -1;
        for (int i = 0; i < btnCount; ++i) {
          if (tx >= btns[i].x && tx < btns[i].x + btns[i].w && ty >= btns[i].y && ty < btns[i].y + btns[i].h) {
            hit = i;
            break;
          }
        }
        if (hit == 0) return false;
        if (hit == 1) return true;
        if (hit == 2) {
          oskOpen = true;
          mode = hw::Refresh::Page;
          dirty = true;
          continue;
        }
        if (!oskOpen && tx >= layout.boxX && tx < layout.boxX + layout.boxW && ty >= layout.boxY &&
            ty < layout.boxY + layout.boxH) {
          oskOpen = true;
          mode = hw::Refresh::Page;
          dirty = true;
        }
        continue;
      }
      if (ev.key == Key::Char && !ev.ctrl && !ev.alt) {
        dirty = field.insert(ev.ch) || dirty;
      } else if (ev.key == Key::Backspace) {
        dirty = field.backspace() || dirty;
      } else if (isSelect(ev) && !ev.repeat) {
        return true;
      } else if (isBack(ev) && !ev.repeat) {
        return false;
      }
    }
  }
}

// --- Notes -------------------------------------------------------------------------

void App::applyLayout() {
  xcore::Canvas& c = hw::canvas();
  c.setOrientation(settings_.orientation);
  xcore::setFontFamily(settings_.fontFamily);
  const xcore::Font& font = xcore::face(xcore::Face::Regular, settings_.fontSize);
  ui::TextArea area = ui::textArea(c);
  if (hw::hasTouch() && oskVisible_) {
    const int avail = osk_.top(c) - area.y - 4;
    area.height = avail > font.lineHeight ? avail : font.lineHeight;
  }
  if (settings_.rendered) {
    editor_.setLiveLayout(settings_.fontSize, area.width, area.height);
  } else {
    const int lineH = font.lineHeight + font.px / 8;
    const int rows = area.height / lineH;
    editor_.setLayout(&font, area.width, rows < 1 ? 1 : rows);
  }
}

bool App::openNote(const std::string& name, uint32_t cursor) {
  if (buf_.capacity() == 0) {
    buf_.allocate(kNoteCapMax);
    buf_.setGrowGuard(heapAllowsAnotherBlock);
  }
  const storage::LoadResult r = storage::loadNote(name, buf_);
  if (r != storage::LoadResult::Ok) {
    char body[200];
    if (r == storage::LoadResult::TooLarge) {
      snprintf(body, sizeof(body), "\"%s\" is larger than this device can hold in memory (about %u KB). Split it into "
                                   "smaller notes on a computer.",
               name.c_str(), static_cast<unsigned>(buf_.capacity() / 1024));
    } else {
      snprintf(body, sizeof(body), "\"%s\" could not be read from the SD card.", name.c_str());
    }
    buf_.release();
    noteName_.clear();
    message("Could not open note", body);
    return false;
  }
  noteName_ = name;
  savedRevision_ = buf_.revision();
  dirtySinceMs_ = 0;
  saveFailed_ = false;
  applyLayout();
  editor_.reset(cursor);
  const bool wasMostRecent = !settings_.recent.empty() && settings_.recent.front() == name;
  noteRecent(name);
  if (settings_.lastNote != name || settings_.cursor != cursor || !wasMostRecent) {
    settings_.lastNote = name;
    settings_.cursor = static_cast<uint32_t>(editor_.cursor());
    storage::saveSettings(settings_);
  }
  return true;
}

void App::closeNote() {
  noteName_.clear();
  buf_.release();
  dirtySinceMs_ = 0;
}

bool App::saveNow() {
  if (noteName_.empty() || buf_.revision() == savedRevision_) return true;
  lastSaveAttemptMs_ = millis();
  if (storage::saveNote(noteName_, buf_)) {
    savedRevision_ = buf_.revision();
    dirtySinceMs_ = 0;
    saveFailed_ = false;
    infoPending_ = true;
    pendingWords_ = static_cast<uint32_t>(editor_.wordCount());
    pendingSavedAt_ = storage::now();
    return true;
  }
  if (!saveFailed_) {
    saveFailed_ = true;  // set first: message() can re-enter saveNow() through sleep()
    message("Could not save", "Writing to the SD card failed, so your latest changes are only in memory. Check that the "
                              "card is seated and not full. XType will keep retrying; the status bar shows NOT SAVED "
                              "until it succeeds.");
  }
  return false;
}

bool App::closeNoteSafely() {
  if (noteName_.empty()) return true;
  if (!saveNow()) return false;
  rememberPosition();
  closeNote();
  return true;
}

void App::autosave() {
  if (noteName_.empty()) return;
  if (buf_.revision() == savedRevision_) {
    dirtySinceMs_ = 0;
    return;
  }
  const uint32_t now = millis();
  if (dirtySinceMs_ == 0) dirtySinceMs_ = now ? now : 1;
  if (saveFailed_ && now - lastSaveAttemptMs_ < kSaveRetryMs) return;
  if (now - lastEditMs_ >= kAutosaveIdleMs || now - dirtySinceMs_ >= kAutosaveMaxMs) saveNow();
}

void App::rememberPosition() {
  if (noteName_.empty()) return;
  if (infoPending_) {
    storage::recordSaved(noteName_, pendingWords_, pendingSavedAt_);
    infoPending_ = false;
  }
  const auto cursor = static_cast<uint32_t>(editor_.cursor());
  if (settings_.lastNote == noteName_ && settings_.cursor == cursor) return;
  settings_.lastNote = noteName_;
  settings_.cursor = cursor;
  storage::saveSettings(settings_);
}

void App::suspendNote() {
  suspendedName_.clear();
  if (noteName_.empty()) return;
  const std::string name = noteName_;
  const auto cursor = static_cast<uint32_t>(editor_.cursor());
  // Unsaved text must never be thrown away to make room: if the save fails the
  // note stays open and the caller runs with less memory instead.
  if (!closeNoteSafely()) return;
  suspendedName_ = name;
  suspendedCursor_ = cursor;
}

void App::resumeNote() {
  if (suspendedName_.empty()) return;
  const std::string name = suspendedName_;
  suspendedName_.clear();
  openNote(name, suspendedCursor_);
}

// --- Editor ------------------------------------------------------------------------

void App::editNote() {
  xcore::Canvas& c = hw::canvas();
  applyLayout();
  bool dirty = true;
  bool forcePage = true;
  bool wasConnected = keyboard::connected();
  bool wasCaps = keyboard::capsLock();
  bool wasFailed = saveFailed_;
  bool fullWarned = false;
  bool forceClean = false;
  const bool touch = hw::hasTouch();
  for (;;) {
    bool leave = false;
    bool toggleView = false;
    bool settings = false;
    KeyEvent ev;
    hw::TouchEvent tev;
    uint32_t wait = 40;
    // Apply everything that is pending before drawing: one refresh then covers
    // a whole burst of typing.
    while (!leave && !toggleView && !settings && nextEvent(ev, wait, touch ? &tev : nullptr)) {
      wait = 0;
      bool edited = false;
      bool full = false;
      if (ev.key == Key::None && touch) {
        if (tev.swipe) {
          int sx = 0, sy = 0;
          c.mapTouch(tev.nx, tev.ny, sx, sy);
          if (oskVisible_ && sy >= osk_.top(c)) continue;
          if (swipeDir(c, tev) > 0) {
            editor_.pageDown();
          } else {
            editor_.pageUp();
          }
          dirty = true;
          continue;
        }
        int tx = 0, ty = 0;
        c.mapTouch(tev.nx, tev.ny, tx, ty);
        if (ui::hitTestKeyboardToggle(c, tx, ty)) {
          oskVisible_ = !oskVisible_;
          applyLayout();
          forcePage = true;
          dirty = true;
        } else if (ui::hitTestViewToggle(c, tx, ty)) {
          toggleView = true;
        } else if (oskVisible_ && ty >= osk_.top(c)) {
          const ui::OskResult res = osk_.hitTest(c, tx, ty);
          switch (res.action) {
            case ui::OskAction::Char:
              edited = editor_.insert(&res.ch, 1);
              full = !edited;
              break;
            case ui::OskAction::Enter:
              edited = editor_.insert("\n", 1);
              full = !edited;
              break;
            case ui::OskAction::Backspace:
              edited = editor_.backspace();
              break;
            case ui::OskAction::Tab:
              edited = editor_.insert("    ", 4);
              full = !edited;
              break;
            case ui::OskAction::Left:
              editor_.left();
              break;
            case ui::OskAction::Right:
              editor_.right();
              break;
            case ui::OskAction::Hide:
              oskVisible_ = false;
              applyLayout();
              forcePage = true;
              break;
            case ui::OskAction::StateChanged:
              forcePage = true;
              break;
            case ui::OskAction::None:
              break;
          }
          if (edited) lastEditMs_ = millis();
          if (full && !fullWarned) {
            fullWarned = true;
            saveNow();
            char body[160];
            snprintf(body, sizeof(body),
                     "This note has reached the size the device can hold in memory (%u KB so far). "
                     "Start a new note to keep writing.",
                     static_cast<unsigned>(buf_.size() / 1024));
            message("Note is full", body);
            forcePage = true;
          }
          dirty = true;
        } else if (tev.longPress) {
          settings = true;
        } else if (ty >= ui::statusBarHeight()) {
          const ui::TextArea area = ui::textArea(c);
          if (editor_.tap(tx - area.x, ty - area.y)) dirty = true;
        }
        continue;
      }
      const bool word = ev.ctrl || ev.alt;
      switch (ev.key) {
        case Key::Char:
          if (ev.ctrl) {
            if (ev.ch == 's') {
              saveNow();
            } else if (ev.ch == 'l') {
              forceClean = true;  // redraw cleanly, clearing ghosting
            } else if (ev.ch == 'i' && !ev.repeat) {
              settings = true;
            } else if (ev.ch == 'p' && !ev.repeat) {
              toggleView = true;
            } else if ((ev.ch == '=' || ev.ch == '-') && !ev.repeat) {
              const int next = settings_.fontSize + (ev.ch == '=' ? 1 : -1);
              if (next >= 0 && next < xcore::kNumBodySizes) {
                settings_.fontSize = next;
                storage::saveSettings(settings_);
                applyLayout();
                forcePage = true;
              }
            }
          } else if (!ev.alt) {
            edited = editor_.insert(&ev.ch, 1);
            full = !edited;
          }
          break;
        case Key::Enter:
          edited = editor_.insert("\n", 1);
          full = !edited;
          break;
        case Key::Tab:
          edited = editor_.insert("    ", 4);
          full = !edited;
          break;
        case Key::Backspace:
          edited = word ? editor_.deleteWordBack() : editor_.backspace();
          break;
        case Key::Delete:
          edited = editor_.del();
          break;
        case Key::Left:
          word ? editor_.wordLeft() : editor_.left();
          break;
        case Key::Right:
          word ? editor_.wordRight() : editor_.right();
          break;
        case Key::Up:
          editor_.up();
          break;
        case Key::Down:
          editor_.down();
          break;
        case Key::Home:
          ev.ctrl ? editor_.docStart() : editor_.lineStart();
          break;
        case Key::End:
          ev.ctrl ? editor_.docEnd() : editor_.lineEnd();
          break;
        case Key::PageUp:
          editor_.pageUp();
          break;
        case Key::BtnUp:
          swapSideUpDown() ? editor_.pageDown() : editor_.pageUp();
          break;
        case Key::BtnLeft:
          swapFrontUpDown() ? editor_.pageDown() : editor_.pageUp();
          break;
        case Key::PageDown:
          editor_.pageDown();
          break;
        case Key::BtnDown:
          swapSideUpDown() ? editor_.pageUp() : editor_.pageDown();
          break;
        case Key::BtnRight:
          swapFrontUpDown() ? editor_.pageUp() : editor_.pageDown();
          break;
        case Key::Escape:
          if (!ev.repeat) leave = true;
          break;
        case Key::BtnBack:
          if (!ev.repeat) {
            if (touch) {
              settings = true;
            } else {
              leave = true;
            }
          }
          break;
        case Key::BtnBackLong:
          if (!ev.repeat) leave = true;
          break;
        case Key::BtnConfirm:
          toggleView = true;
          break;
        case Key::BtnConfirmLong:
          settings = true;
          break;
        default:
          break;
      }
      if (edited) lastEditMs_ = millis();
      if (full && !fullWarned) {
        // Tell the user once; typing into a full note is otherwise silently ignored.
        fullWarned = true;
        saveNow();
        char body[160];
        snprintf(body, sizeof(body), "This note has reached the size the device can hold in memory (%u KB so far). "
                                     "Start a new note to keep writing.",
                 static_cast<unsigned>(buf_.size() / 1024));
        message("Note is full", body);
        forcePage = true;
      }
      dirty = true;
    }

    autosave();

    if (leave) {
      saveNow();
      rememberPosition();
      return;
    }
    if (toggleView) {
      // Plain (the marks as typed) or rendered (the marks at work); both are
      // edited the same way, and the choice is kept.
      settings_.rendered = !settings_.rendered;
      storage::saveSettings(settings_);
      applyLayout();
      dirty = true;
      forcePage = true;
    }
    if (settings) {
      saveNow();
      rememberPosition();
      if (noteSettings()) return;
      applyLayout();
      dirty = true;
      forcePage = true;
    }

    // Status-bar changes that happen without a keystroke.
    if (keyboard::connected() != wasConnected || keyboard::capsLock() != wasCaps || saveFailed_ != wasFailed) dirty = true;

    if (dirty) {
      wasConnected = keyboard::connected();
      wasCaps = keyboard::capsLock();
      wasFailed = saveFailed_;
      c.clear();
      const ui::TextArea area = ui::textArea(c);
      const uint32_t drawStart = millis();
      const bool scrolled = editor_.draw(c, area.x, area.y);
      if (millis() - drawStart > 25) Serial.printf("[edit] draw %u ms\n", static_cast<unsigned>(millis() - drawStart));
      // The status bar after the text: drawing the text is what settles which
      // half page the view is on. No word count here: it would change the bar
      // on every word and turn each small typing update into a large one; the
      // page number changes only when the whole screen does. The menu shows the
      // word count.
      char page[24];
      const int halfPage = editor_.halfPage();
      snprintf(page, sizeof(page), "Page %d%s", halfPage / 2 + 1, halfPage % 2 ? "-1/2" : "");
      if (touch && oskVisible_) osk_.draw(c);
      drawStatus(noteName_.c_str(), settings_.rendered ? ui::ViewIcon::Rendered : ui::ViewIcon::Markdown, page, touch,
                 touch && oskVisible_);
      hw::show(forceClean ? hw::Refresh::Clean : forcePage || scrolled ? hw::Refresh::Page : hw::Refresh::Fast);
      forcePage = false;
      forceClean = false;
      dirty = false;
    }
  }
}

// --- Menus ---------------------------------------------------------------------------

void App::noteRecent(const std::string& name) {
  auto& r = settings_.recent;
  r.erase(std::remove(r.begin(), r.end(), name), r.end());
  r.insert(r.begin(), name);
  if (r.size() > storage::kMaxRecent) r.resize(storage::kMaxRecent);
}

void App::mainMenu() {
  enum Action { New, Recent, AllNotes, FontSettings, Bluetooth, Wifi, Sync, Launcher, OtherApp };
  constexpr size_t kRecentShown = 3;
  struct Entry {
    Action action;
    std::string note;  // for Recent
  };
  // What to keep selected when the menu is rebuilt: an action, plus the note for Recent.
  Entry selected = noteName_.empty() ? Entry{New, {}} : Entry{Recent, noteName_};

  for (;;) {
    // The notes to offer: recently opened ones that still exist, topped up with
    // other notes so there are three whenever the card has that many.
    std::vector<std::string> recent;
    for (const std::string& name : settings_.recent) {
      if (recent.size() < kRecentShown && storage::noteExists(name)) recent.push_back(name);
    }
    if (recent.size() < kRecentShown) {
      for (const std::string& name : storage::listNotes()) {
        if (recent.size() >= kRecentShown) break;
        if (std::find(recent.begin(), recent.end(), name) == recent.end()) recent.push_back(name);
      }
    }

    ui::Menu menu;
    menu.title = "XType";
    std::vector<Entry> entries;
    auto add = [&](Action a, const std::string& label, std::string value = {}, const std::string& note = {},
                   bool submenu = false) {
      if (a == selected.action && note == selected.note) menu.selected = static_cast<int>(entries.size());
      entries.push_back({a, note});
      menu.add(label, std::move(value), a == Recent, {}, submenu);
    };
    add(New, "New note", {}, {}, true);
    const std::vector<storage::NoteInfo> infos = storage::noteInfos(recent);
    for (size_t k = 0; k < recent.size(); ++k) {
      const std::string& name = recent[k];
      storage::NoteInfo info = infos[k];
      if (name == noteName_) info.words = static_cast<uint32_t>(editor_.wordCount());  // live, not as last recorded
      // "312 words · saved 11/28/26 8:14 PM · synced 11/27/26 9:02 PM"; the menu
      // moves parts to a further line when they do not fit on one.
      std::string detail = std::to_string(info.words) + (info.words == 1 ? " word" : " words");
      if (info.savedAt) detail += " \xC2\xB7 saved " + storage::formatWhen(info.savedAt, true);
      detail += info.syncedAt ? " \xC2\xB7 synced " + storage::formatWhen(info.syncedAt, true) : " \xC2\xB7 not synced";
      if (name == selected.note && selected.action == Recent) menu.selected = static_cast<int>(entries.size());
      entries.push_back({Recent, name});
      menu.add(name, {}, true, detail);
    }
    add(AllNotes, "All notes", {}, {}, true);
    add(FontSettings, "Settings", {}, {}, true);
    const size_t btIndex = entries.size();
    add(Bluetooth, "Keyboard", bluetoothStatus(), {}, true);
    const std::vector<storage::WifiCredential> wifi = storage::loadWifi();
    add(Wifi, "Wi-Fi", wifi.empty() ? "Not set up" : wifi.front().ssid, {}, true);
    add(Sync, "Sync / Save", drive::signedIn() ? "" : "Not signed in");
    if (hw::launcherPresent()) add(Launcher, "Exit to Launcher");
    if (hw::otherAppPresent()) add(OtherApp, "Switch to CrossPoint");

    const int i = runMenu(menu, "Select", nullptr, [&](ui::Menu& m) {
      const std::string s = bluetoothStatus();
      if (m.items[btIndex].value == s) return false;
      m.items[btIndex].value = s;
      return true;
    });
    if (i < 0) {
      if (noteName_.empty()) continue;  // nothing to go back to
      wantEditor_ = true;
      return;
    }
    selected = entries[static_cast<size_t>(i)];
    switch (selected.action) {
      case New:
        newNote();
        break;
      case Recent:
        if (selected.note == noteName_) {
          wantEditor_ = true;
        } else if (closeNoteSafely()) {
          wantEditor_ = openNote(selected.note, 0);
        }
        break;
      case AllNotes:
        openNoteMenu();
        break;
      case FontSettings:
        fontSettingsMenu();
        break;
      case Bluetooth:
        bluetoothMenu();
        break;
      case Wifi:
        wifiSetup();
        break;
      case Sync:
        syncNow();
        break;
      case Launcher:
        if (!saveNow()) break;  // never leave over unsaved text
        rememberPosition();
        progress("Exiting to Launcher", "Press OK when the Launcher start screen appears. If you press nothing, "
                                        "Launcher starts XType again after a few seconds.",
                 hw::Refresh::Clean);
        storage::clockCheckpoint();
        for (int tries = 0; tries < 30 && !keyboard::end(); ++tries) delay(100);
        hw::exitToLauncher();
      case OtherApp:
        if (!saveNow()) break;  // never leave over unsaved text
        rememberPosition();
        progress("Switching to CrossPoint", "To come back, choose \"Switch to XType\" on CrossPoint's home screen.",
                 hw::Refresh::Clean);
        storage::clockCheckpoint();
        for (int tries = 0; tries < 30 && !keyboard::end(); ++tries) delay(100);
        hw::switchToOtherApp();  // returns only if it failed
        keyboard::begin();
        message("Could not switch", "The start-up setting could not be written. XType is still the firmware in use.");
        break;
    }
    if (wantEditor_ && !noteName_.empty()) return;
    wantEditor_ = false;
    // After opening or creating a note that then failed to show, keep the menu on it.
    if (!noteName_.empty() && (selected.action == New || selected.action == AllNotes)) selected = Entry{Recent, noteName_};
  }
}

namespace {
struct TimezoneOption {
  const char* label;
  const char* shortName;
  const char* posix;
};

constexpr TimezoneOption kTimezones[] = {
    {"UTC (GMT)", "UTC", "UTC0"},
    {"US Pacific (Los Angeles)", "Pacific", "PST8PDT,M3.2.0,M11.1.0"},
    {"US Mountain (Denver)", "Mountain", "MST7MDT,M3.2.0,M11.1.0"},
    {"US Arizona (Phoenix)", "Arizona", "MST7"},
    {"US Central (Chicago)", "Central", "CST6CDT,M3.2.0,M11.1.0"},
    {"US Eastern (New York)", "Eastern", "EST5EDT,M3.2.0,M11.1.0"},
    {"US Alaska (Anchorage)", "Alaska", "AKST9AKDT,M3.2.0,M11.1.0"},
    {"US Hawaii (Honolulu)", "Hawaii", "HST10"},
    {"Atlantic (Halifax)", "Atlantic", "AST4ADT,M3.2.0,M11.1.0"},
    {"Newfoundland (St. John's)", "Newfoundland", "NST3:30NDT,M3.2.0,M11.1.0"},
    {"Mexico City", "Mexico City", "CST6"},
    {"Sao Paulo (BRT)", "Sao Paulo", "<-03>3"},
    {"UK / Ireland (London)", "London", "GMT0BST,M3.5.0/1,M10.5.0"},
    {"Central Europe (Berlin/Paris)", "CET", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"Eastern Europe (Athens/Bucharest)", "EET", "EET-2EEST,M3.5.0/3,M10.5.0/4"},
    {"South Africa (Johannesburg)", "SAST", "SAST-2"},
    {"Dubai (GST)", "Dubai", "<+04>-4"},
    {"India (IST)", "India", "IST-5:30"},
    {"Singapore / Hong Kong / China", "SGT/CST", "<+08>-8"},
    {"Japan / Korea (Tokyo/Seoul)", "JST/KST", "JST-9"},
    {"Australia Eastern (Sydney)", "Sydney", "AEST-10AEDT,M10.1.0,M4.1.0/3"},
    {"Australia Queensland (Brisbane)", "Brisbane", "AEST-10"},
    {"New Zealand (Auckland)", "Auckland", "NZST-12NZDT,M9.5.0,M4.1.0/3"},
};

std::string timezoneShortName(const std::string& posix) {
  for (const TimezoneOption& tz : kTimezones) {
    if (posix == tz.posix) return tz.shortName;
  }
  return posix.size() > 12 ? posix.substr(0, 12) : posix;
}
}  // namespace

void App::fontSettingsMenu() {
  enum Item { Typeface, Size, Orient, Speed, Timezone, Markdown };
  int selected = Typeface;
  for (;;) {
    ui::Menu menu;
    menu.title = "Settings";
    menu.add("Font", xcore::fontFamilyName(settings_.fontFamily));
    menu.add("Font size", kSizeNames[settings_.fontSize]);
    menu.add("Orientation", xcore::orientationName(settings_.orientation));
    int speed = 0;
    while (speed < storage::kSpeedCount - 1 && storage::kSpeedFrames[speed] != settings_.fastFrames) ++speed;
    // A frame count set by hand in settings.json is shown as what it is.
    const bool custom = storage::kSpeedFrames[speed] != settings_.fastFrames;
    menu.add("Screen updates", custom ? std::to_string(settings_.fastFrames) + " frames" : storage::kSpeedNames[speed]);
    menu.add("Time zone", timezoneShortName(storage::timezone()), false, {}, true);
    menu.add("Markdown ReadMe", {}, false, {}, true);
    menu.selected = selected;

    const int i = runMenu(menu, "Select");
    if (i < 0) return;
    selected = i;
    if (i == Timezone) {
      timezoneMenu();
      continue;
    }
    if (i == Markdown) {
      markdownHelp();
      continue;
    }
    switch (i) {
      case Typeface:
        settings_.fontFamily = (settings_.fontFamily + 1) % xcore::fontFamilyCount();
        xcore::setFontFamily(settings_.fontFamily);
        break;
      case Size:
        settings_.fontSize = (settings_.fontSize + 1) % xcore::kNumBodySizes;
        break;
      case Orient:
        settings_.orientation =
            static_cast<xcore::Orientation>((static_cast<int>(settings_.orientation) + 1) % xcore::kOrientationCount);
        hw::canvas().setOrientation(settings_.orientation);
        break;
      case Speed: {
        int next = 0;
        while (next < storage::kSpeedCount && storage::kSpeedFrames[next] != settings_.fastFrames) ++next;
        next = (next + 1) % storage::kSpeedCount;  // a hand-set value steps to the first level
        settings_.fastFrames = storage::kSpeedFrames[next];
        hw::setFastFrames(settings_.fastFrames);
        break;
      }
    }
    storage::saveSettings(settings_);
  }
}

void App::timezoneMenu() {
  const std::string current = storage::timezone();
  ui::Menu menu;
  menu.title = "Time zone";
  int k = 0;
  for (const TimezoneOption& tz : kTimezones) {
    const bool active = current == tz.posix;
    if (active) menu.selected = k;
    menu.add(tz.label, active ? "Active" : "");
    ++k;
  }
  const int i = runMenu(menu, "Select");
  if (i < 0 || i >= static_cast<int>(sizeof(kTimezones) / sizeof(kTimezones[0]))) return;
  if (!storage::setTimezone(kTimezones[i].posix)) {
    message("Time zone", "Could not write /XType/config.json on the SD card.");
  }
}

void App::markdownHelp() {
  // The help is itself Markdown, shown with the note renderer, so it doubles as
  // a demonstration. Code spans show the marks exactly as typed.
  static const char kHelp[] =
      "# Markdown\n"
      "\n"
      "Type these marks as you write. A note can be shown plain, with the marks as typed, or rendered, with the "
      "marks at work. You can write in either.\n"
      "\n"
      "## Switching views\n"
      "\n"
      "In a note, press the **OK** button or `Ctrl+P` to switch (or tap the view icon on X4 Pro). In the rendered "
      "view, the line you are typing on still shows its marks. On X4 Pro, tap text to place the cursor and swipe to "
      "scroll. Hold **OK** (or short-press Home / long-press the screen on X4 Pro) for the note's settings; "
      "long-press Home on X4 Pro to return to the main menu.\n"
      "\n"
      "## Marks\n"
      "\n"
      "`# Title` makes a heading. `##` and `###` make smaller ones.\n"
      "`**bold**` gives **bold**\n"
      "`*italic*` gives *italic*\n"
      "`~~struck~~` gives ~~struck~~\n"
      "\\`code\\` gives `code`\n"
      "`[text](address)` gives a [link](address)\n"
      "\n"
      "At the start of a line:\n"
      "\n"
      "`- item` a bullet (indent it for a sub-item)\n"
      "`1. item` a numbered item\n"
      "`- [ ] task` an open checkbox\n"
      "`- [x] task` a ticked checkbox\n"
      "`> text` a quotation\n"
      "`---` alone on a line draws a rule\n"
      "Three backquotes alone on a line start a block of code; three more end it.\n";

  xcore::TextBuffer text;
  if (!text.allocate(sizeof(kHelp)) || !text.insert(0, kHelp, sizeof(kHelp) - 1)) {
    message("Markdown", "Not enough memory to show this page.");
    return;
  }
  xcore::Canvas& c = hw::canvas();
  const bool touch = hw::hasTouch();
  xcore::MarkdownView view(text);
  const ui::TextArea area = ui::controlArea(c, !touch);
  view.setLayout(1, area.width, area.height);
  view.open(0);
  bool dirty = true;
  for (;;) {
    if (dirty) {
      c.clear();
      char left[48];
      snprintf(left, sizeof(left), "Markdown   page %d", view.page() + 1);
      drawStatus(left, ui::ViewIcon::None, nullptr, false, false, touch);
      view.draw(c, area.x, area.y);
      drawControls("Back", "", true, nullptr);
      hw::show(hw::Refresh::Page);
      dirty = false;
    }
    KeyEvent ev;
    hw::TouchEvent tev;
    if (!nextEvent(ev, 100, touch ? &tev : nullptr)) continue;
    if (ev.key == Key::None && touch) {
      if (tev.swipe) {
        dirty = swipeDir(c, tev) > 0 ? view.nextPage() : view.prevPage();
        continue;
      }
      int tx = 0, ty = 0;
      c.mapTouch(tev.nx, tev.ny, tx, ty);
      if (ty < ui::statusBarHeight() + 16 && tx < 200) return;
      if (tx >= c.width() / 2) {
        dirty = view.nextPage();
      } else {
        dirty = view.prevPage();
      }
      continue;
    }
    const bool next = isDown(ev) || ev.key == Key::Right || ev.key == Key::PageDown || isSelect(ev) ||
                      (ev.key == Key::Char && ev.ch == ' ');
    const bool prev = isUp(ev) || ev.key == Key::Left || ev.key == Key::PageUp || ev.key == Key::Backspace;
    if (isBack(ev) && !ev.repeat) return;
    if (next) dirty = view.nextPage();
    if (prev) dirty = view.prevPage();
  }
}

bool App::noteSettings() {
  for (;;) {
    if (noteName_.empty()) return false;
    const storage::NoteInfo info = storage::noteInfos({noteName_}).front();
    ui::Menu menu;
    menu.title = noteName_;
    menu.addStat("Words", std::to_string(editor_.wordCount()));
    menu.addStat("Synced words", info.syncedAt ? std::to_string(info.syncedWords) : "-");
    menu.addStat("Last saved", info.savedAt ? storage::formatWhen(info.savedAt, false)
                                            : storage::clockValid() ? "Not yet" : "Time not known");
    menu.addStat("Last synced", info.syncedAt ? storage::formatWhen(info.syncedAt, false) : "Not synced");

    const int syncIndex = static_cast<int>(menu.items.size());
    menu.add("Save / Sync", drive::signedIn() ? "" : "Not signed in");
    const int renameIndex = static_cast<int>(menu.items.size());
    menu.add("Rename", {}, false, {}, true);
    int oskIndex = -1;
    if (hw::hasTouch()) {
      oskIndex = static_cast<int>(menu.items.size());
      menu.add("On-screen keyboard", oskVisible_ ? "Shown" : "Hidden");
    }
    const int mdIndex = static_cast<int>(menu.items.size());
    menu.add("Markdown ReadMe", {}, false, {}, true);
    const int homeIndex = static_cast<int>(menu.items.size());
    const std::string homeHint =
        hw::hasTouch()
            ? "When you're viewing a note, a short press of the bottom button opens the note settings, "
              "a long press brings you to the home menu."
            : "";
    menu.add("Home screen", {}, false, homeHint, true, true);
    bool longBack = false;
    const int i = runMenu(menu, "Select", storage::clockValid() ? nullptr : "The clock is set during a sync.", {},
                          &longBack);
    if (i < 0) return longBack;
    if (i == syncIndex) {
      syncNow();
    } else if (i == renameIndex) {
      renameNote();
    } else if (i == oskIndex) {
      oskVisible_ = !oskVisible_;
      return false;
    } else if (i == mdIndex) {
      markdownHelp();
    } else if (i == homeIndex) {
      return true;
    }
  }
}

void App::renameNote() {
  if (!saveNow()) return;  // the file must hold the text before it is moved
  rememberPosition();
  const std::string from = noteName_;
  ui::TextField field;
  field.maxLen = xcore::kMaxNoteNameLen;
  field.text = from;
  for (;;) {
    if (!textEntry("Rename note", "Edit the name and press Enter.", field, "Rename")) return;
    const std::string to = xcore::sanitizeNoteName(field.text);
    if (to.empty()) {
      message("Name not usable", "Use letters, digits, spaces or simple punctuation in the name.");
      continue;
    }
    if (to == from) return;
    // The card's file names ignore case, so a change of capitals alone is the same file.
    const bool sameFile = strcasecmp(to.c_str(), from.c_str()) == 0;
    if (!sameFile && storage::noteExists(to)) {
      message("Name already used", "Another note already has that name. Pick a different one.");
      continue;
    }
    if (!storage::renameNote(from, to)) {
      message("Could not rename", "The SD card refused the new name. The note keeps its old name.");
      return;
    }
    drive::noteRenamed(from, to);
    noteName_ = to;
    settings_.lastNote = to;
    for (std::string& r : settings_.recent) {
      if (r == from) r = to;
    }
    storage::saveSettings(settings_);
    return;
  }
}

void App::newNote() {
  // A free "Untitled N" name, offered so a note can be started without typing one.
  std::string fallback;
  for (int n = 1; n < 1000; ++n) {
    fallback = "Untitled " + std::to_string(n);
    if (!storage::noteExists(fallback)) break;
  }
  char prompt[160];
  snprintf(prompt, sizeof(prompt), "Type a name and press Enter. Leave it empty to use \"%s\".", fallback.c_str());

  ui::TextField field;
  field.maxLen = xcore::kMaxNoteNameLen;
  for (;;) {
    if (!textEntry("New note", prompt, field, "Create")) return;
    std::string name = xcore::sanitizeNoteName(field.text);
    if (field.text.empty()) name = fallback;
    if (name.empty()) {
      message("Name not usable", "Use letters, digits, spaces or simple punctuation in the name.");
      continue;
    }
    if (storage::noteExists(name)) {
      message("Name already used", "A note with that name already exists. Pick another name, or open the existing "
                                   "note from \"All notes\".");
      continue;
    }
    if (!closeNoteSafely()) return;
    // Create the (empty) file right away so the note exists even if nothing is typed.
    xcore::TextBuffer empty;
    if (!empty.allocate(16) || !storage::saveNote(name, empty)) {
      message("Could not create note", "Writing to the SD card failed. Check that the card is seated and not full.");
      return;
    }
    empty.release();
    wantEditor_ = openNote(name, 0);
    return;
  }
}

void App::openNoteMenu() {
  const std::vector<std::string> names = storage::listNotes();
  if (names.empty()) {
    message("No notes yet", "Choose \"New note\" to start writing.");
    return;
  }
  ui::Menu menu;
  menu.title = "All notes";
  for (size_t k = 0; k < names.size(); ++k) {
    menu.add(names[k], {}, true);
    if (names[k] == noteName_) menu.selected = static_cast<int>(k);
  }
  const int i = runMenu(menu, "Open");
  if (i < 0) return;
  const std::string& name = names[static_cast<size_t>(i)];
  if (name == noteName_) {
    wantEditor_ = true;
    return;
  }
  if (!closeNoteSafely()) return;
  wantEditor_ = openNote(name, 0);
}

// --- Bluetooth ---------------------------------------------------------------------------

void App::bluetoothMenu() {
  for (;;) {
    ui::Menu menu;
    menu.title = "Keyboard";
    menu.add("Status", bluetoothStatus());
    menu.add("Pair a new keyboard", {}, false, {}, true);
    const uint8_t paired = BleHid.pairedCount();
    for (uint8_t k = 0; k < paired; ++k) menu.add(std::string("Forget ") + BleHid.paired(k).name);
    const int i = runMenu(menu, "Select", nullptr, [&](ui::Menu& m) {
      const std::string s = bluetoothStatus();
      if (m.items[0].value == s) return false;
      m.items[0].value = s;
      return true;
    });
    if (i < 0) return;
    if (i == 1) {
      bluetoothPair();
    } else if (i >= 2 && i - 2 < BleHid.pairedCount()) {
      char addr[18];
      strlcpy(addr, BleHid.paired(static_cast<uint8_t>(i - 2)).addr, sizeof(addr));
      BleHid.forget(addr);
    }
  }
}

void App::bluetoothPair() {
  if (!BleHid.isRunning()) {
    message("Bluetooth is off", "Bluetooth could not be started. Restart the device and try again.");
    return;
  }
  // Scanning and pairing allocate from the same heap the open note occupies;
  // give it back for the duration.
  suspendNote();
  struct Resume {
    App* app;
    ~Resume() { app->resumeNote(); }
  } resume{this};
  constexpr uint32_t kScanMs = 15000;
  BleHid.startScan(kScanMs);
  ui::Menu menu;
  menu.title = "Pair a keyboard";
  std::vector<std::string> addrs;
  auto rebuild = [&](ui::Menu& m) {
    if (!BleHid.isScanning()) BleHid.startScan(kScanMs);  // keep looking while this screen is open
    bool changed = false;
    const uint8_t n = BleHid.deviceCount();
    for (uint8_t k = 0; k < n; ++k) {
      const freeink::DiscoveredDevice& d = BleHid.device(k);
      if (!d.connectable) continue;
      size_t at = 0;
      while (at < addrs.size() && addrs[at] != d.addr) ++at;
      const char* tag = d.hid ? "keyboard" : "";
      if (at == addrs.size()) {
        addrs.emplace_back(d.addr);
        m.add(d.name, tag);
        changed = true;
      } else if (m.items[at].label != d.name || m.items[at].value != tag) {
        m.items[at].label = d.name;  // the name can arrive after the address
        m.items[at].value = tag;
        changed = true;
      }
    }
    return changed;
  };
  const int i = runMenu(menu, "Pair", "Put the keyboard in pairing mode.", rebuild);
  BleHid.stopScan();
  if (i < 0 || static_cast<size_t>(i) >= addrs.size()) {
    BleHid.releaseScanResults();
    return;
  }
  const std::string addr = addrs[static_cast<size_t>(i)];
  const std::string name = menu.items[static_cast<size_t>(i)].label;

  char body[200];
  snprintf(body, sizeof(body), "Connecting to %s...\n\nIf the keyboard needs a code, it will be shown here.", name.c_str());
  progress("Pairing", body);
  if (!BleHid.connect(addr.c_str())) {
    BleHid.releaseScanResults();
    message("Pairing failed", "Could not start the connection. Try again.");
    return;
  }
  const uint32_t start = millis();
  bool ok = false;
  char why[48] = "";
  while (millis() - start < kPairTimeoutMs) {
    keyboard::poll();
    uint32_t passkey = 0;
    if (BleHid.takePairingPasskey(passkey)) {
      snprintf(body, sizeof(body), "On %s, type\n\n%06u\n\nand press Enter.", name.c_str(), static_cast<unsigned>(passkey));
      progress("Pairing", body);
    }
    if (BleHid.isConnected()) {
      ok = true;
      break;
    }
    if (BleHid.takeConnectFailure(why, sizeof(why))) break;
    if (backPressed()) break;
    delay(30);
  }
  lastInputMs_ = millis();
  BleHid.releaseScanResults();
  if (ok) {
    snprintf(body, sizeof(body), "%s is paired. It will reconnect by itself whenever it is on and in range.", name.c_str());
    message("Keyboard connected", body);
  } else {
    snprintf(body, sizeof(body), "Could not pair with %s%s%s. Make sure it is still in pairing mode and try again.",
             name.c_str(), why[0] ? ": " : "", why);
    message("Pairing failed", body);
  }
}

// --- Wi-Fi -----------------------------------------------------------------------------

void App::wifiSetup() {
  suspendNote();  // the Wi-Fi stack needs the memory the note buffer uses
  progress("Wi-Fi", "Looking for networks...");
  const std::vector<net::Network> nets = net::scan();
  lastInputMs_ = millis();
  if (nets.empty()) {
    net::off();
    resumeNote();
    message("Wi-Fi", "No networks found. Turn on your phone's hotspot and try again.");
    return;
  }
  ui::Menu menu;
  menu.title = "Choose a network";
  for (const auto& n : nets) menu.add(n.ssid, n.open ? "open" : "");
  const int i = runMenu(menu, "Connect");
  if (i < 0) {
    net::off();
    resumeNote();
    return;
  }
  const net::Network& chosen = nets[static_cast<size_t>(i)];
  ui::TextField field;
  field.maxLen = 63;  // WPA2 passphrase limit
  if (!chosen.open) {
    char prompt[120];
    snprintf(prompt, sizeof(prompt), "Password for \"%s\". It is shown as you type.", chosen.ssid.c_str());
    if (!textEntry("Wi-Fi password", prompt, field, "Connect")) {
      net::off();
      resumeNote();
      return;
    }
  }
  char body[160];
  snprintf(body, sizeof(body), "Connecting to \"%s\"...", chosen.ssid.c_str());
  progress("Wi-Fi", body);
  const net::ConnectResult r = net::connect(chosen.ssid, field.text, kWifiTimeoutMs, backPressed);
  lastInputMs_ = millis();
  net::off();  // only needed while syncing
  resumeNote();
  switch (r) {
    case net::ConnectResult::Connected:
      storage::rememberWifi({chosen.ssid, field.text});
      snprintf(body, sizeof(body), "Connected to \"%s\". XType will use it when you sync, and stays offline otherwise.",
               chosen.ssid.c_str());
      message("Wi-Fi saved", body);
      break;
    case net::ConnectResult::WrongPassword:
      message("Wi-Fi", "The network rejected the password. Check it and try again.");
      break;
    case net::ConnectResult::NotFound:
      message("Wi-Fi", "The network disappeared before the connection completed. Move closer and try again.");
      break;
    case net::ConnectResult::Timeout:
      message("Wi-Fi", "Connecting took too long. Check the password and signal, then try again.");
      break;
    case net::ConnectResult::Cancelled:
      break;
  }
}

// --- Sync ------------------------------------------------------------------------------

void App::status(const char* line) { progress("Google Drive", line); }

bool App::cancelled() { return backPressed(); }

void App::showSignIn(const char* url, const char* userCode) {
  // Version 6 at low error correction holds 134 bytes, enough for any verification URL.
  constexpr uint8_t kVersion = 6;
  static uint8_t modules[211];  // qrcode_getBufferSize(6) = 211
  static QRCode qr;
  xcore::Canvas& c = hw::canvas();
  c.clear();
  drawStatus("XType");
  if (strlen(url) <= 134 && qrcode_getBufferSize(kVersion) <= sizeof(modules) &&
      qrcode_initText(&qr, modules, kVersion, ECC_LOW, url) == 0) {
    char body[200];
    snprintf(body, sizeof(body), "Scan this with your phone (or open %s), sign in to Google, and enter this code:",
             url + (strncmp(url, "https://", 8) == 0 ? 8 : 0));
    ui::drawQr(c, "Sign in to Google", body, userCode, qr.size,
               [](void* ctx, int x, int y) {
                 return qrcode_getModule(static_cast<QRCode*>(ctx), static_cast<uint8_t>(x), static_cast<uint8_t>(y));
               },
               &qr);
  } else {
    char body[240];
    snprintf(body, sizeof(body), "On your phone, open\n%s\nsign in to Google, and enter this code:\n\n%s", url, userCode);
    ui::drawMessage(c, "Sign in to Google", body);
  }
  ui::drawHintBar(c, "Waiting for approval...   Back: cancel");
  hw::show(hw::Refresh::Clean);
}

void App::syncNow() {
  if (!drive::configured()) {
    message("Google Drive is not set up", "Create a Google OAuth client (type \"TVs and Limited Input devices\") and "
                                          "put its ID and secret in /XType/config.json on the SD card. The setup "
                                          "guide in the XType folder on your computer has the steps.");
    return;
  }
  const std::vector<storage::WifiCredential> saved = storage::loadWifi();
  if (saved.empty()) {
    message("Wi-Fi is not set up", "Choose \"Wi-Fi\" in the menu first and connect to your hotspot or home network.");
    return;
  }

  suspendNote();
  progress("Google Drive", "Turning Bluetooth off while syncing (the keyboard reconnects afterwards)...");
  for (int tries = 0; tries < 50 && !keyboard::end(); ++tries) delay(100);
  logHeap("sync: BLE off");

  std::string failure;
  progress("Google Drive", "Looking for your Wi-Fi network...");
  const std::vector<net::Network> visible = net::scan();
  const storage::WifiCredential* use = nullptr;
  for (const auto& cred : saved) {
    for (const auto& n : visible) {
      if (n.ssid == cred.ssid) {
        use = &cred;
        break;
      }
    }
    if (use) break;
  }
  if (!use) {
    failure = "None of your saved Wi-Fi networks is in range. Turn on your hotspot and try again.";
  } else {
    char body[160];
    snprintf(body, sizeof(body), "Connecting to \"%s\"...", use->ssid.c_str());
    progress("Google Drive", body);
    const net::ConnectResult r = net::connect(use->ssid, use->password, kWifiTimeoutMs, backPressed);
    if (r == net::ConnectResult::Cancelled) {
      failure = "Sync cancelled.";
    } else if (r != net::ConnectResult::Connected) {
      failure = "Could not connect to \"" + use->ssid + "\". If its password changed, set it up again under Wi-Fi.";
    }
  }
  logHeap("sync: Wi-Fi up");

  drive::Result result;
  if (failure.empty()) {
    bool haveTime = false;
    bool cancelled = false;
    for (int attempt = 1; attempt <= 3; ++attempt) {
      if (attempt == 1) {
        progress("Google Drive", "Starting the handshake...");
      } else {
        char body[64];
        snprintf(body, sizeof(body), "Starting the handshake... (attempt %d of 3)", attempt);
        progress("Google Drive", body);
      }
      bool freshTime = false;
      haveTime = net::syncClock(storage::timezone().c_str(), storage::clockValid(), 15000, backPressed, &freshTime,
                                &cancelled);
      if (freshTime) storage::clockSynced();
      if (haveTime) break;
      if (cancelled) {
        failure = "Sync cancelled.";
        break;
      }
      if (!net::connected()) break;
      if (attempt < 3) delay(500);
    }
    if (!haveTime && failure.empty()) {
      failure = "Could not get the time from the internet, which secure connections need. Check that the network has "
                "internet access.";
    } else if (haveTime) {
      result = drive::sync(*this);
      logHeap("sync: done");
      Serial.printf("[stack] loop task minimum free during sync: %u bytes\n",
                    static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
    }
  }

  net::off();
  if (!keyboard::begin()) Serial.println("[bt] Bluetooth failed to restart");
  resumeNote();
  lastInputMs_ = millis();
  message(failure.empty() && result.ok ? "Backup complete" : "Google Drive",
          failure.empty() ? result.message.c_str() : failure.c_str());
}

// --- Sleep -----------------------------------------------------------------------------

void App::sleep(bool userRequested) {
  if (!saveNow()) {
    // Sleeping clears memory, and the unsaved text exists nowhere else.
    lastInputMs_ = millis();
    if (!userRequested) return;  // idle timer: stay awake and keep retrying the save
    xcore::Canvas& mc = hw::canvas();
    mc.clear();
    drawStatus("XType");
    ui::drawMessage(mc, "Unsaved changes", "Your latest changes could not be written to the SD card. Sleeping now "
                                           "would lose them.\n\nPress the power button again to sleep anyway, or any "
                                           "other key to keep working.");
    hw::show(hw::Refresh::Page);
    for (;;) {
      KeyEvent ev;
      keyboard::poll();
      if (keyboard::pop(ev) && !ev.repeat) return;
      if (hw::pollButton(ev)) {
        if (ev.key == Key::BtnPower || ev.key == Key::BtnPowerLong) break;
        return;
      }
      delay(10);
    }
  }
  const bool saved = buf_.revision() == savedRevision_ || noteName_.empty();
  rememberPosition();
  xcore::Canvas& c = hw::canvas();
  c.clear();
  ui::drawSleepScreen(c, saved ? nullptr : "The last changes could not be saved.");
  hw::show(hw::Refresh::Clean);
  storage::clockCheckpoint();
  for (int tries = 0; tries < 30 && !keyboard::end(); ++tries) delay(100);
  hw::deepSleep();
}
