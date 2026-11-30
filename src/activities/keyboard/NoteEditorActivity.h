#pragma once

#include <memory>
#include <string>

#include "KeyboardRadio.h"
#include "activities/Activity.h"
#include "notes/NoteEditor.h"

// The notes editor screen. The 16 KB buffer lives in the NoteEditor owned by
// NotesActivity; this activity only draws it and pumps the keyboard radio
// (whose queue is the only key source here). X3 Back saves first, then pops;
// a failed save keeps the text in RAM and stays on screen.
class NoteEditorActivity final : public Activity {
 public:
  NoteEditorActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, keyboardradio::Radio* radio,
                     NoteEditor& editor, std::string filename)
      : Activity("NoteEditor", renderer, mappedInput), radio_(radio), editor_(editor), filename_(std::move(filename)) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  // Typed keys count as user activity (they bypass the GPIO input check), and
  // unsaved text keeps the device awake so a failed save is never followed by sleep.
  bool preventAutoSleep() override;
  // Power-button sleep: saves first; a failed save keeps the editor open and awake.
  bool readyToSleep() override;

 private:
  void applyKey(const keyboardradio::KeyEvent& key);
  void autosave(unsigned long now);
  // Saves buffer()/length() through OwnedFileSwap (.tmp then .bak). False keeps
  // the dirty flag set.
  bool saveNow();
  void statusLine(char* out, size_t maxLen) const;

  keyboardradio::Radio* radio_;
  NoteEditor& editor_;
  std::string filename_;  // "" until the first save derives it

  int charsPerLine_ = 40;
  int visibleLines_ = 1;
  unsigned long lastKeyMs_ = 0;    // 0: no key yet this session
  unsigned long lastInputMs_ = 0;  // any key, also cursor moves
  unsigned long lastSaveMs_ = 0;
  bool escapePressed_ = false;  // Esc on the Bluetooth keyboard acts as Back
  bool saveFailed_ = false;
  bool backFailed_ = false;  // the last Back could not save; the next one leaves anyway
  bool full_ = false;        // a key was refused at the 16 KB limit; cleared when the text shrinks
};
