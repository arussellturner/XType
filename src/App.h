// XType application: screens and the flows between them.
//
// Screens are modal functions that run their own event loop and return when the
// user leaves them. Everything runs on the main task; nextEvent() is the single
// place that pumps background work (keyboard, idle timer) while a screen waits.
#pragma once
#include <functional>
#include <string>

#include "Drive.h"
#include "Hw.h"
#include "Storage.h"
#include "xcore/Editor.h"
#include "xcore/HidKeyboard.h"
#include "xcore/MarkdownView.h"
#include "xcore/TextBuffer.h"
#include "xcore/Ui.h"

class App : private drive::Ui {
 public:
  App() : editor_(buf_), preview_(buf_) {}
  void begin();
  [[noreturn]] void run();

 private:
  // --- Event pump --------------------------------------------------------------
  // Waits up to waitMs for a key or button. Handles the power button and the
  // idle timer itself (both end in sleep()).
  bool nextEvent(xcore::KeyEvent& ev, uint32_t waitMs);

  // --- Screens -------------------------------------------------------------------
  void mainMenu();
  void editNote();
  void previewNote();
  void newNote();
  void openNoteMenu();
  void fontSettingsMenu();
  void markdownHelp();
  // Details of the open note, and renaming it.
  void noteSettings();
  void renameNote();
  void bluetoothMenu();
  void bluetoothPair();
  void wifiSetup();
  void syncNow();
  // Saves and powers down. Returns only if there are changes that could not be
  // saved and the device should therefore stay awake: on the idle timer always,
  // on a power-button press unless the user confirms losing them.
  void sleep(bool userRequested);

  // --- Reusable pieces -------------------------------------------------------------
  // Shows a menu; returns the chosen index, or -1 for Back. okLabel names what
  // the OK button does ("Select", "Open"); note is an optional line of
  // instruction shown above the button labels. onIdle, if given, is called about
  // once a second and returns true when it changed the menu.
  int runMenu(xcore::ui::Menu& menu, const char* okLabel, const char* note = nullptr,
              const std::function<bool(xcore::ui::Menu&)>& onIdle = {});
  // Text entry; true on Enter/OK, false on Esc/Back.
  bool textEntry(const char* title, const char* prompt, xcore::ui::TextField& field, const char* okLabel);
  // Button labels along the bottom: boxes above the physical buttons in portrait,
  // a line of text in the other orientations.
  void drawControls(const char* back, const char* ok, bool upDown, const char* note);
  // Shows a message and waits for any key.
  void message(const char* title, const char* body);
  // Shows a message without waiting (progress during blocking work).
  void progress(const char* title, const char* body, hw::Refresh mode = hw::Refresh::Fast);
  void drawStatus(const char* left);

  // --- Note handling -------------------------------------------------------------
  bool openNote(const std::string& name, uint32_t cursor);
  void closeNote();
  // Saves if there are unsaved changes. Reports a failure to the user once.
  bool saveNow();
  // Saves and closes the open note. False (note left open) if its changes could
  // not be saved: closing would throw them away.
  bool closeNoteSafely();
  void autosave();
  void rememberPosition();
  // Moves a note to the front of the recently-opened list (in memory only).
  void noteRecent(const std::string& name);
  void applyLayout();
  // Free the note's memory for radio-heavy work, and bring it back afterwards.
  void suspendNote();
  void resumeNote();

  // --- drive::Ui -------------------------------------------------------------------
  void status(const char* line) override;
  void showSignIn(const char* url, const char* userCode) override;
  bool cancelled() override;

  storage::Settings settings_;
  xcore::TextBuffer buf_;
  xcore::Editor editor_;
  xcore::MarkdownView preview_;

  std::string noteName_;        // empty: no note open
  bool wantEditor_ = false;     // run() shows the editor rather than the menu
  uint32_t savedRevision_ = 0;  // buffer revision last written to the card
  uint32_t lastEditMs_ = 0;
  uint32_t dirtySinceMs_ = 0;   // 0 while everything is saved
  bool saveFailed_ = false;
  uint32_t lastSaveAttemptMs_ = 0;
  uint32_t lastInputMs_ = 0;
  uint32_t lastClockCheckpointMs_ = 0;
  // Word count and time of the latest save, written to the note index when the
  // note is left (not on every autosave).
  bool infoPending_ = false;
  uint32_t pendingWords_ = 0;
  uint32_t pendingSavedAt_ = 0;

  std::string suspendedName_;
  uint32_t suspendedCursor_ = 0;
};
