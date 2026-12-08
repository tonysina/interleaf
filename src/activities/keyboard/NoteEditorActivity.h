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
// Writing modes and Focus mode (SETTINGS) set the viewport rule and the rows; Ctrl+F opens a find field in the
// status line that takes the typed keys until Enter finds or Esc/Back closes it.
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
  // The text a key types through the active layout ("" for none); scratch holds a one-byte result.
  const char* typedText(const keyboardradio::KeyEvent& key, char (&scratch)[2]) const;
  void insertTyped(const keyboardradio::KeyEvent& key);
  // After an edit: autosave timer, failed-save and full flags.
  void noteEdited(size_t lengthBefore);
  void autosave(unsigned long now);
  // Saves buffer()/length() through OwnedFileSwap (.tmp then .bak). False keeps
  // the dirty flag set.
  bool saveNow();
  void statusLine(char* out, size_t maxLen) const;

  // Font size, writing mode and Focus mode: measures the font, then re-wraps the text and sets the rows and the
  // viewport rule.
  void applyFont();
  // Body rows from bodyTop down to the status line at statusY; Focus mode drops the header and the button hints.
  void layoutRows(int& bodyTop, int& statusY) const;
  static int32_t advanceOf(void* ctx, uint32_t codepoint);
  // Keyboard layout: "" = US. False (and US) when the file cannot be read.
  bool loadLayout(const char* fileName);
  void nextLayout() { stepLayout(0); }
  void stepLayout(int direction);
  void showCounts();

  // Shortcut and menu actions.
  void saveShortcut();
  void renameNote();
  void openMenu() { openMenuAt(0); }
  void openMenuAt(int row);
  void openShortcuts();
  void stepFontSize(int direction);
  void setWritingMode(uint8_t mode);
  void stepWritingMode(int direction);
  void toggleTypewriter() { setWritingMode(writingMode() == 1 ? 0 : 1); }
  void togglePagination() { setWritingMode(writingMode() == 2 ? 0 : 2); }
  void toggleFocus();
  void undo();
  void redo();
  void openFind();
  void findKey(const keyboardradio::KeyEvent& key);
  void findNext();
  static uint8_t writingMode();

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
  char query_[32] = {0};    // find field (UTF-8 through the layout)
  bool finding_ = false;    // the find field takes the typed keys
  bool findHit_ = false;    // the cursor sits on a match of query_: Enter looks after it
  bool findMissed_ = false;

  // Keys taken off the radio while the render task held the lock (see loop()).
  static constexpr int kPendingKeys = 16;
  keyboardradio::KeyEvent pending_[kPendingKeys];
  int pendingCount_ = 0;

  // Display updates this session, and those that moved the text (viewport start changed): logged on exit.
  uint32_t renderCount_ = 0;
  uint32_t movedCount_ = 0;
  int lastRenderStart_ = 0;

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
