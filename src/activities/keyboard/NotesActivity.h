#pragma once

#include <memory>
#include <string>

#include "KeyboardRadio.h"
#include "activities/Activity.h"
#include "notes/NoteEditor.h"
#include "notes/NoteFiles.h"

// Root activity of the keyboard boot target (Notes mode): the notes list
// (newest first, "New note", open) plus the 4b pairing screen, reachable from
// the list. The Bluetooth radio is owned here; the editor receives a pointer.
// Back on the list leaves the mode (silent restart to home).
class NotesActivity final : public Activity {
 public:
  NotesActivity(GfxRenderer& renderer, MappedInputManager& mappedInput) : Activity("Notes", renderer, mappedInput) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;

 private:
  enum class View : uint8_t { List, Pairing };

  struct NoteEntry {
    char filename[note::kMaxFileNameLen] = {0};
    char title[64] = {0};
    uint32_t modTime = 0;
  };

  static constexpr int kMaxNotes = 48;

  void loadNotes();
  int rowCount() const { return 1 + noteCount + 1; }  // New note, files..., pairing
  void openSelected();
  void openNewNote();
  void openNoteFile(int row);

  void handleStartState();
  void handlePairingButtons();
  void handleListButtons();
  void leaveMode();

  std::unique_ptr<keyboardradio::Radio> radio;
  View view = View::List;
  bool radioReady = false;
  bool startFailed = false;

  NoteEntry notes[kMaxNotes] = {};
  int noteCount = 0;
  int selection = 0;

  // Radio status surfaced by render; mirrors 4b's KeyboardActivity.
  char passkeyBuf[48] = {0};
  bool passkeyPending = false;
  char connName[32] = {0};
  unsigned long reconnectArmedMs = 0;
  // Transient list message (e.g. "too large to open"); cleared on next change.
  char statusMsg[96] = {0};

  // The open editor session: handed to the editor activity, freed on result.
  std::unique_ptr<NoteEditor> editor;
};
