#pragma once

#include <memory>
#include <string>

#include "KeyboardRadio.h"
#include "activities/Activity.h"
#include "notes/KeyLayout.h"
#include "notes/NoteEditor.h"

// The notes editor screen. The 16 KB buffer lives in the NoteEditor owned by
// NotesActivity; this activity only draws it and pumps the keyboard radio
// (whose queue is the only key source here). X3 Back saves first, then pops;
// a failed save keeps the text in RAM and stays on screen. Button 2 (or Ctrl+M)
// opens the editor menu; Ctrl+letter shortcuts run from one table (kShortcuts).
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

  // Editor shortcuts: Ctrl + the key (US position). Slice C adds rows here.
  struct Shortcut {
    char key;  // lowercase US letter
    void (NoteEditorActivity::*run)();
  };

 private:
  static const Shortcut kShortcuts[];

  void applyKey(const keyboardradio::KeyEvent& key);
  void insertTyped(const keyboardradio::KeyEvent& key);
  void autosave(unsigned long now);
  // Saves buffer()/length() through OwnedFileSwap (.tmp then .bak). False keeps
  // the dirty flag set.
  bool saveNow();
  void statusLine(char* out, size_t maxLen) const;

  // Font size: measures the font, then re-wraps the text and the viewport to it.
  void applyFont();
  static int32_t advanceOf(void* ctx, uint32_t codepoint);
  // Keyboard layout: "" = US. False (and US) when the file cannot be read.
  bool loadLayout(const char* fileName);
  void nextLayout();
  void showCounts();

  // Shortcut and menu actions.
  void saveShortcut();
  void renameNote();
  void openMenu() { openMenuAt(0); }
  void openMenuAt(int row);
  void openShortcuts();
  void stepFontSize();

  keyboardradio::Radio* radio_;
  NoteEditor& editor_;
  std::string filename_;  // "" until the first save derives it (or Rename names it)

  // Owned while a non-US layout is active (KeyLayout, ~1.1 KB): the only layout in RAM.
  std::unique_ptr<KeyLayout> layout_;
  int fontId_ = 0;
  int rowHeight_ = 28;
  int visibleLines_ = 1;
  // Advances (px) of printable ASCII in the editor font, so wrapping a 16 KB note needs no glyph lookups.
  uint8_t asciiAdvance_[95] = {};
  char message_[64] = {0};  // transient status (word count, layout problems); the next key clears it

  unsigned long lastKeyMs_ = 0;    // 0: no key yet this session
  unsigned long lastInputMs_ = 0;  // any key, also cursor moves
  unsigned long lastSaveMs_ = 0;
  // Edit cost (insert/delete plus re-wrap), logged on exit: the per-keystroke budget on a full note.
  uint32_t editCount_ = 0;
  uint32_t editMaxUs_ = 0;
  uint64_t editTotalUs_ = 0;
  bool escapePressed_ = false;  // Esc on the Bluetooth keyboard acts as Back
  bool childOpen_ = false;      // a shortcut opened a screen this pass: stop reading keys
  bool saveFailed_ = false;
  bool backFailed_ = false;  // the last Back could not save; the next one leaves anyway
  bool full_ = false;        // a key was refused at the 16 KB limit; cleared when the text shrinks
};
