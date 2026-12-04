#pragma once

#include <memory>
#include <string>

#include "KeyboardRadio.h"
#include "activities/UiListActivity.h"
#include "notes/NoteEditor.h"
#include "notes/NoteFiles.h"

// Renames /notes/<oldName> (and its .bak sidecar) to the name `title` gives it (note::renameTarget's rules).
// newName receives the new file name (oldName when only the case differs: nothing is renamed). Returns the
// message to show when refused or failed, nullptr on success. Used by the list and by the editor (Ctrl+N).
const char* noteRenameOnCard(const char* oldName, const char* title, char* newName, size_t newLen);

// Root activity of the keyboard boot target (Notes mode): the notes list (a Keyboard row
// with the keyboard's state, "New note", the notes newest first) and the Keyboard page the
// Keyboard row opens (pairing). No tabs (PLAN phase 9). Both are FreeInkUI lists like
// Settings and Library. The Bluetooth radio is owned here; the editor receives a pointer.
// Back on the keyboard page returns to the list; Back on the list leaves the mode (silent restart to home).
class NotesActivity final : public UiListActivity {
 public:
  NotesActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const bool openKeyboardPage = false)
      : UiListActivity("Notes", renderer, mappedInput), page(openKeyboardPage ? Page::Keyboard : Page::Notes) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;

 protected:
  int listCount() const override;
  void onRowAction(const freeink::ui::ActionEvent& event) override;
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  void onBackButton() override;
  bool handleButtons() override;
  void navigateButtons() override;
  const char* headerTitle() const override;
  void drawChrome() override;
  void drawFooter() override;

 private:
  enum class Page : uint8_t { Notes, Keyboard };

  static constexpr int kMaxNotes = 48;
  static constexpr uint32_t kScanMs = 30000;

  void recoverOrphanBackups();
  void loadNotes();
  int pairedRows() const { return radio ? static_cast<int>(radio->bondedCount()) : 0; }
  int foundRows() const;  // scan results that are not paired
  bool isBonded(const char* addr) const;
  // Index into radio->device() of the k-th found row: HID devices come first.
  int foundDeviceIndex(int k) const;
  bool pairingBusy() const;
  int selectableCount() const;
  // Notes page rows: [Keyboard] (not in selection mode), New note (Delete in selection mode), then the notes.
  int newNoteRow() const { return page == Page::Notes && !selecting ? 1 : 0; }
  int noteForRow(int row) const { return row - newNoteRow() - 1; }  // -1 or less: not a note row
  bool hasHeader() const;
  int listIndexFor(int row) const;
  void statusValue(char* out, size_t len) const;
  void openNewNote();
  void openNoteFile(int row);
  // Option C front buttons: 3 = the row's other action, 4 = More... (labels in drawFooter).
  void thirdAction(int index);
  void moreAction(int index);
  // More... on a note (also hold Select, or a long press): Delete, Select notes, Cancel.
  void showNoteMenu(int idx, bool fromHold);
  void confirmDeleteNote(int idx);
  void confirmDeleteTicked();
  void deleteTicked();
  void startRename(int idx);
  void renameNote(int idx, const std::string& title);
  void setSelecting(bool on);
  int tickedCount() const;
  void activatePairingRow(int index);
  void connectTo(const char* addr);
  bool isConnectedRow(int index) const;  // paired row `index` is the connected keyboard
  void confirmForget(const std::string& addr, const std::string& name);
  void setPage(Page p);
  void setFocus(int f);

  void handleStartState();
  void leaveMode();

  std::unique_ptr<keyboardradio::Radio> radio;
  Page page = Page::Notes;
  int focus = 1;  // 1.. = rows; starts on the first row
  bool radioReady = false;
  bool startFailed = false;

  note::ListEntry notes[kMaxNotes] = {};
  int noteCount = 0;
  // Selection mode ("Select notes"): row 0 is Delete, note rows carry tick boxes.
  bool selecting = false;
  bool ticked[kMaxNotes] = {};
  bool holdHandled = false;  // the held Select opened the popup; its release is not an Open

  // Radio status surfaced by render; mirrors 4b's KeyboardActivity.
  uint32_t passkey = 0;
  bool passkeyPending = false;
  bool wasConnecting = false;
  bool connectFailed = false;
  bool noReconnect = false;  // set by Disconnect: no automatic reconnect until Connect or the next Notes start
  uint32_t lastSignature = 0;
  char connName[32] = {0};
  unsigned long reconnectArmedMs = 0;
  // Transient list message (e.g. "too large to open"); cleared when the list reloads.
  char statusMsg[96] = {0};

  // The open editor session: handed to the editor activity, freed on result.
  std::unique_ptr<NoteEditor> editor;
};
