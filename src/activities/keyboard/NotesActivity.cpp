#include "NotesActivity.h"

#include <Arduino.h>
#include <DateFormatting.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <OwnedFileSwap.h>
#include <strings.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

#include "CrossPointSettings.h"
#include "I18nKeys.h"
#include "KeyboardBridge.h"
#include "MappedInputManager.h"
#include "Memory.h"
#include "NoteEditorActivity.h"
#include "SilentRestart.h"
#include "activities/home/FileBrowserActionActivity.h"
#include "activities/util/ConfirmationActivity.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "components/CompactHeader.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "components/UIThemeTokens.h"
#include "components/UiAppHelpers.h"
#include "components/icons/listIcons.h"
#include "fontIds.h"

namespace fui = freeink::ui;

namespace {
constexpr uint32_t kReconnectGiveUpMs = 20000;
constexpr unsigned long kHoldMs = 1000;  // the Library's hold for a row's action popup (GO_HOME_MS)
// Rocker hold that switches tab: the reader's rocker hold (ReaderUtils::SKIP_HOLD_MS, chapter skip), so one
// hold length serves the rocker everywhere. Past the 500 ms the old classic scheme used to flip tabs.
constexpr unsigned long kTabHoldMs = 600;
}  // namespace

void NotesActivity::onEnter() {
  UiListActivity::onEnter();
  LOG_INF("BLE", "[MEM] keyboard mode entry: free=%u maxAlloc=%u", static_cast<uint32_t>(ESP.getFreeHeap()),
          static_cast<uint32_t>(ESP.getMaxAllocHeap()));
  radio = keyboardradio::createRadio();
  if (!radio) {
    LOG_ERR("BLE", "No radio implementation available");
    startFailed = true;
    requestUpdate();
    return;
  }
  radio->setActive(true);
  keyboardbridge::attach(radio.get());
  if (!radio->start()) {
    startFailed = true;
    requestUpdate();
    return;
  }
  loadNotes();
  requestUpdate();
}

void NotesActivity::onExit() {
  keyboardbridge::detach();
  if (radio) {
    radio->setActive(false);
    radio->stop();  // device: tears down the NimBLE stack and returns its RAM
    radio.reset();
  }
  editor.reset();
  UiListActivity::onExit();
}

void NotesActivity::leaveMode() {
  // Leaving the mode is a silent restart back to home (like File Transfer).
  silentRestart();
}

// A save cut off by power loss between its two renames leaves only <note>.bak.
// Rename each such orphan back before the list is read (one per directory scan,
// because renaming while the directory is iterated is not safe on FAT).
void NotesActivity::recoverOrphanBackups() {
  for (int pass = 0; pass < kMaxNotes; ++pass) {
    char path[160] = {0};
    HalFile dir = Storage.open("/notes", O_RDONLY);
    if (!dir || !dir.isDirectory()) {
      if (dir) dir.close();
      return;
    }
    dir.rewindDirectory();
    for (HalFile f = dir.openNextFile(); f; f = dir.openNextFile()) {
      char name[128] = {0};
      char target[128] = {0};
      f.getName(name, sizeof(name));
      f.close();
      if (!note::backupTarget(name, target, sizeof(target))) continue;
      std::snprintf(path, sizeof(path), "/notes/%s", target);
      if (!Storage.exists(path)) break;
      path[0] = '\0';
    }
    dir.close();
    if (path[0] == '\0') return;
    if (!OwnedFileSwap::recover(path)) {
      LOG_ERR("NOTES", "Could not recover %s from its .bak", path);
      return;
    }
    LOG_INF("NOTES", "Recovered %s from its .bak", path);
  }
}

void NotesActivity::loadNotes() {
  noteCount = 0;
  statusMsg[0] = '\0';
  std::fill(std::begin(ticked), std::end(ticked), false);  // ticks are by row; the rows change
  if (!Storage.ensureDirectoryExists("/notes")) {
    LOG_ERR("NOTES", "Could not create /notes");
    return;
  }
  recoverOrphanBackups();
  HalFile dir = Storage.open("/notes", O_RDONLY);
  if (!dir || !dir.isDirectory()) {
    if (dir) dir.close();
    return;
  }
  dir.rewindDirectory();
  // Every entry is scanned; the newest kMaxNotes are kept, newest first.
  int total = 0;
  for (HalFile f = dir.openNextFile(); f; f = dir.openNextFile()) {
    char name[128] = {0};
    f.getName(name, sizeof(name));
    if (note::filenameVisible(name)) {
      ++total;
      if (!note::addNewest(notes, noteCount, kMaxNotes, name, f.modificationTime())) {
        LOG_ERR("NOTES", "Skipping %s: name longer than %d bytes", name, note::kMaxFileNameLen - 1);
      }
    }
    f.close();
  }
  dir.close();
  LOG_INF("NOTES", "Notes list: %d of %d files", noteCount, total);
  if (focus > 0) setFocus(std::min(focus, selectableCount()));  // re-sync the list selection with the new rows
}

void NotesActivity::handleStartState() {
  if (radioReady || startFailed || !radio) return;
  if (radio->isRunning()) {
    radioReady = true;
    // Any paired keyboard reconnects on its own; scanning happens only on the Keyboard tab.
    if (!noReconnect && radio->armBondedReconnect()) reconnectArmedMs = millis();
    requestUpdate();
  } else if (radio->startFailed()) {
    startFailed = true;
    requestUpdate();
  }
}

void NotesActivity::openNewNote() {
  if (editor) return;  // an editor is already open (should not happen; it blocks the list)
  editor = makeUniqueNoThrow<NoteEditor>();
  if (!editor || !editor->ready()) {
    LOG_ERR("NOTES", "Cannot open the editor (out of memory)");
    editor.reset();
    std::snprintf(statusMsg, sizeof(statusMsg), "Not enough memory");
    requestUpdate();
    return;
  }
  editor->clear();
  auto activity = makeUniqueNoThrow<NoteEditorActivity>(renderer, mappedInput, radio.get(), *editor, "");
  if (!activity) {
    editor.reset();
    return;
  }
  startActivityForResult(std::move(activity), [this](const ActivityResult&) {
    editor.reset();  // frees the 16 KB buffer
    loadNotes();     // the note now exists (or not, if it failed to save)
  });
}

void NotesActivity::openNoteFile(int index) {
  if (editor) return;
  editor = makeUniqueNoThrow<NoteEditor>();
  if (!editor || !editor->ready()) {
    editor.reset();
    LOG_ERR("NOTES", "Cannot open the editor (out of memory)");
    return;
  }
  char path[160];
  std::snprintf(path, sizeof(path), "/notes/%s", notes[index].filename);
  HalFile file = Storage.open(path, O_RDONLY);
  if (!file) {
    LOG_ERR("NOTES", "Could not open %s", path);
    editor.reset();
    std::snprintf(statusMsg, sizeof(statusMsg), "Could not open the note");
    requestUpdate();
    return;
  }
  if (file.size() >= NoteEditor::kBufferSize) {
    // Opening it would truncate it, and the next save would write the cut copy back.
    LOG_INF("NOTES", "Refusing %s: %u bytes (max %u)", path, static_cast<unsigned>(file.size()),
            static_cast<unsigned>(NoteEditor::kBufferSize - 1));
    file.close();
    editor.reset();
    std::snprintf(statusMsg, sizeof(statusMsg), "%s", tr(STR_NOTE_TOO_LARGE));
    requestUpdate();
    return;
  }
  // The accessor is const but the buffer is writable. A short or failed read
  // must not open: the next autosave would write the cut copy back.
  const size_t len = file.size();
  const bool complete =
      note::readWhole([](void* f, char* buf, size_t n) { return static_cast<HalFile*>(f)->read(buf, n); }, &file, len,
                      const_cast<char*>(editor->buffer()), NoteEditor::kBufferSize);
  file.close();
  if (!complete) {
    LOG_ERR("NOTES", "Read of %s failed or stopped short of %u bytes", path, static_cast<unsigned>(len));
    editor.reset();
    std::snprintf(statusMsg, sizeof(statusMsg), "%s", tr(STR_NOTE_READ_FAILED));
    requestUpdate();
    return;
  }
  editor->openNote(editor->buffer(), len);
  auto activity =
      makeUniqueNoThrow<NoteEditorActivity>(renderer, mappedInput, radio.get(), *editor, notes[index].filename);
  if (!activity) {
    editor.reset();
    return;
  }
  startActivityForResult(std::move(activity), [this](const ActivityResult&) {
    editor.reset();
    loadNotes();
  });
}

int NotesActivity::tickedCount() const { return static_cast<int>(std::count(ticked, ticked + noteCount, true)); }

void NotesActivity::setSelecting(const bool on) {
  selecting = on;
  std::fill(std::begin(ticked), std::end(ticked), false);
  if (focus == 0) setFocus(1);  // selection mode has no tab band
  requestUpdate();
}

// More... for one note: Delete, Select notes, Cancel (Rename is button 3).
void NotesActivity::showNoteMenu(const int idx, const bool fromHold) {
  if (idx < 0 || idx >= noteCount) return;
  char title[64];
  note::filenameToTitle(notes[idx].filename, title, sizeof(title));
  std::vector<FileBrowserActionActivity::MenuItem> items;
  items.reserve(3);
  items.push_back({FileBrowserAction::Delete, StrId::STR_DELETE});
  items.push_back({FileBrowserAction::NoteSelect, StrId::STR_SELECT_NOTES});
  items.push_back({FileBrowserAction::NoteCancel, StrId::STR_CANCEL});
  auto menu = makeUniqueNoThrow<FileBrowserActionActivity>(renderer, mappedInput, title, std::move(items), fromHold);
  if (!menu) {
    LOG_ERR("NOTES", "Cannot open the note menu (out of memory)");
    holdHandled = false;
    return;
  }
  // The list is not reloaded while the popup is open, so the index still names the same note.
  startActivityForResult(std::move(menu), [this, idx](const ActivityResult& res) {
    holdHandled = false;  // the popup took the held Select's release
    if (res.isCancelled || idx >= noteCount) return;
    switch (static_cast<FileBrowserAction>(std::get<FileBrowserActionResult>(res.data).action)) {
      case FileBrowserAction::Delete:
        confirmDeleteNote(idx);
        break;
      case FileBrowserAction::NoteSelect:
        setSelecting(true);
        ticked[idx] = true;  // the note the popup was opened on starts ticked
        break;
      default:
        break;
    }
  });
}

void NotesActivity::confirmDeleteNote(const int idx) {
  char title[64];
  note::filenameToTitle(notes[idx].filename, title, sizeof(title));
  char heading[96];
  std::snprintf(heading, sizeof(heading), tr(STR_DELETE_NOTE_FORMAT), title);
  auto confirm = makeUniqueNoThrow<ConfirmationActivity>(renderer, mappedInput, heading, tr(STR_CANNOT_BE_UNDONE));
  if (!confirm) {
    LOG_ERR("NOTES", "Cannot open the delete confirmation (out of memory)");
    return;
  }
  confirm->setOptionLabels(StrId::STR_CANCEL, StrId::STR_DELETE);
  startActivityForResult(std::move(confirm), [this, idx](const ActivityResult& res) {
    if (res.isCancelled || idx >= noteCount) return;
    std::fill(std::begin(ticked), std::end(ticked), false);
    ticked[idx] = true;
    deleteTicked();
  });
}

void NotesActivity::confirmDeleteTicked() {
  const int count = tickedCount();
  if (count == 0) return;
  if (count == 1) {  // one note: name it, as the single delete does
    confirmDeleteNote(static_cast<int>(std::find(ticked, ticked + noteCount, true) - ticked));
    return;
  }
  char heading[64];
  std::snprintf(heading, sizeof(heading), tr(STR_DELETE_NOTES_FORMAT), count);
  auto confirm = makeUniqueNoThrow<ConfirmationActivity>(renderer, mappedInput, heading, tr(STR_CANNOT_BE_UNDONE));
  if (!confirm) {
    LOG_ERR("NOTES", "Cannot open the delete confirmation (out of memory)");
    return;
  }
  confirm->setOptionLabels(StrId::STR_CANCEL, StrId::STR_DELETE);
  startActivityForResult(std::move(confirm), [this](const ActivityResult& res) {
    if (!res.isCancelled) deleteTicked();
  });
}

// Removes every ticked note with its .bak sidecar, leaves selection mode and reloads the list.
void NotesActivity::deleteTicked() {
  int deleted = 0;
  int failed = 0;
  for (int i = 0; i < noteCount; ++i) {
    if (!ticked[i]) continue;
    char path[160];
    char bak[168];
    std::snprintf(path, sizeof(path), "/notes/%s", notes[i].filename);
    std::snprintf(bak, sizeof(bak), "%s.bak", path);
    // The sidecar goes first: a .bak left without its note would be recovered as the note on the next load.
    if (Storage.exists(bak) && !Storage.remove(bak)) {
      LOG_ERR("NOTES", "Could not delete %s; keeping %s", bak, path);
      ++failed;
      continue;
    }
    if (!Storage.remove(path)) {
      LOG_ERR("NOTES", "Could not delete %s", path);
      ++failed;
      continue;
    }
    ++deleted;
  }
  LOG_INF("NOTES", "Deleted %d notes, %d failed", deleted, failed);
  selecting = false;
  loadNotes();
  if (failed > 0) std::snprintf(statusMsg, sizeof(statusMsg), "%s", tr(STR_NOTE_DELETE_FAILED));
  LOG_INF("NOTES", "[MEM] list after delete: free=%u maxAlloc=%u", static_cast<uint32_t>(ESP.getFreeHeap()),
          static_cast<uint32_t>(ESP.getMaxAllocHeap()));
  setFocus(std::min(std::max(focus, 1), selectableCount()));
}

// The app's text entry (the Library's Rename); a connected Bluetooth keyboard types into it as well.
void NotesActivity::startRename(const int idx) {
  char title[64];
  note::filenameToTitle(notes[idx].filename, title, sizeof(title));
  const char* dot = std::strrchr(notes[idx].filename, '.');
  const size_t extLen = dot ? std::strlen(dot) : 3;
  auto keyboard = makeUniqueNoThrow<KeyboardEntryActivity>(renderer, mappedInput, tr(STR_RENAME), title,
                                                           note::kMaxFileNameLen - 1 - extLen, InputType::Text, 1);
  if (!keyboard) {
    LOG_ERR("NOTES", "Cannot open the rename keyboard (out of memory)");
    return;
  }
  startActivityForResult(std::move(keyboard), [this, idx](const ActivityResult& res) {
    if (res.isCancelled || idx >= noteCount) return;
    const auto* typed = std::get_if<KeyboardResult>(&res.data);
    if (!typed) {
      LOG_ERR("NOTES", "Rename returned an unexpected result");
      return;
    }
    renameNote(idx, typed->text);
  });
}

const char* noteRenameOnCard(const char* oldName, const char* title, char* newName, const size_t newLen) {
  const auto check = note::renameTarget(oldName, title, newName, newLen);
  const char* refusal = check == note::RenameCheck::Empty     ? tr(STR_NOTE_NAME_EMPTY)
                        : check == note::RenameCheck::TooLong ? tr(STR_NOTE_NAME_TOO_LONG)
                                                              : nullptr;
  char oldPath[160];
  char newPath[160];
  std::snprintf(oldPath, sizeof(oldPath), "/notes/%s", oldName);
  std::snprintf(newPath, sizeof(newPath), "/notes/%s", newName);
  if (!refusal && ::strcasecmp(newName, oldName) == 0) {  // same name (FAT names ignore case)
    std::snprintf(newName, newLen, "%s", oldName);
    return nullptr;
  }
  if (!refusal && Storage.exists(newPath)) refusal = tr(STR_NOTE_NAME_TAKEN);
  if (refusal) {
    LOG_INF("NOTES", "Rename of %s to \"%s\" refused: %s", oldName, title, refusal);
    return refusal;
  }
  if (!Storage.rename(oldPath, newPath)) {
    LOG_ERR("NOTES", "Could not rename %s to %s", oldPath, newPath);
    return tr(STR_NOTE_RENAME_FAILED);
  }
  char oldBak[168];
  char newBak[168];
  std::snprintf(oldBak, sizeof(oldBak), "%s.bak", oldPath);
  std::snprintf(newBak, sizeof(newBak), "%s.bak", newPath);
  if (Storage.exists(oldBak) && !Storage.rename(oldBak, newBak)) {
    LOG_ERR("NOTES", "Could not rename %s to %s", oldBak, newBak);  // the old .bak stays: recovered as a copy
  }
  LOG_INF("NOTES", "Renamed %s to %s", oldPath, newPath);
  return nullptr;
}

void NotesActivity::renameNote(const int idx, const std::string& title) {
  char newName[note::kMaxFileNameLen];
  const char* refusal = noteRenameOnCard(notes[idx].filename, title.c_str(), newName, sizeof(newName));
  if (refusal) {
    std::snprintf(statusMsg, sizeof(statusMsg), "%s", refusal);
    requestUpdate();
    return;
  }
  if (std::strcmp(newName, notes[idx].filename) == 0) return;
  loadNotes();
  LOG_INF("NOTES", "[MEM] list after rename: free=%u maxAlloc=%u", static_cast<uint32_t>(ESP.getFreeHeap()),
          static_cast<uint32_t>(ESP.getMaxAllocHeap()));
  for (int i = 0; i < noteCount; ++i) {
    if (std::strcmp(notes[i].filename, newName) == 0) setFocus(i + 2);  // follow the note to its new place
  }
}

bool NotesActivity::isBonded(const char* addr) const {
  for (int i = 0; i < pairedRows(); ++i) {
    if (std::strcmp(radio->bonded(static_cast<uint8_t>(i)).addr, addr) == 0) return true;
  }
  return false;
}

int NotesActivity::foundRows() const {
  if (!radio) return 0;
  int n = 0;
  for (int i = 0; i < radio->deviceCount(); ++i) {
    char addr[18];  // device() and bonded() share one buffer: copy before the next call
    std::snprintf(addr, sizeof(addr), "%s", radio->device(static_cast<uint8_t>(i)).addr);
    if (!isBonded(addr)) ++n;
  }
  return n;
}

int NotesActivity::foundDeviceIndex(const int k) const {
  // Scan results that are not paired yet: keyboards (HID) first, then the rest, each in scan order.
  int seen = 0;
  for (int pass = 0; pass < 2; ++pass) {
    for (int i = 0; i < radio->deviceCount(); ++i) {
      const auto d = radio->device(static_cast<uint8_t>(i));  // copy: bonded() reuses the buffer
      if (d.hid != (pass == 0) || isBonded(d.addr)) continue;
      if (seen++ == k) return i;
    }
  }
  return 0;
}

bool NotesActivity::pairingBusy() const {
  return tab == Tab::Keyboard && radio && (radio->isConnecting() || passkeyPending);
}

// Selectable rows (what the focus ring walks); the "All Notes" header is a list item but not a row.
int NotesActivity::selectableCount() const {
  if (!radio || startFailed) return 0;
  return tab == Tab::Keyboard ? pairedRows() + foundRows() + 1 : 1 + noteCount;
}

bool NotesActivity::hasHeader() const { return tab == Tab::Notes && noteCount > 0 && radio && !startFailed; }

// List items: the rows plus the header (right after "New note") when it is shown.
int NotesActivity::listCount() const { return selectableCount() + (hasHeader() ? 1 : 0); }

// List index of a selectable row.
int NotesActivity::listIndexFor(const int row) const { return hasHeader() && row >= 1 ? row + 1 : row; }

void NotesActivity::onRowAction(const fui::ActionEvent& event) {
  if (event.value < 0 || event.value >= selectableCount()) return;
  setFocus(event.value + 1);  // actionValue is the row, not the list index
  if (event.longPress) {
    if (tab == Tab::Notes && !selecting && radioReady && event.value >= 1) showNoteMenu(event.value - 1, false);
    return;
  }
  activateIndex(event.value);
}

const char* NotesActivity::headerTitle() const { return tr(STR_NOTES); }

// Focus ring like Settings: 0 is the tab band, 1..selectableCount() are the rows.
void NotesActivity::setFocus(const int f) {
  focus = f;
  auto& n = activeNav();
  if (f == 0) {
    n.reset();
    n.selected.store(-1);
  } else {
    n.requestSelection(listIndexFor(f - 1));
  }
  requestUpdate();
}

void NotesActivity::setTab(const Tab t) {
  if (t == tab) return;
  tab = t;
  LOG_DBG("NOTES", "Tab: %s", t == Tab::Keyboard ? "Keyboard" : "Notes");
  connectFailed = false;
  activeNav().reset();
  if (t == Tab::Notes && radio) {
    radio->scan(0);  // scanning runs only on the Keyboard tab
    if (!noReconnect && !radio->isConnected() && radio->armBondedReconnect()) reconnectArmedMs = millis();
  }
  setFocus(focus == 0 ? 0 : 1);  // from the tab row stay on it; from a row (rocker hold) go to the first row
}

void NotesActivity::onBackButton() {
  if (!radio || startFailed) {
    leaveMode();
  } else if (pairingBusy()) {
    radio->disconnect();  // cancel the attempt, stay on the Keyboard tab
    passkeyPending = false;
    wasConnecting = false;  // a cancel is not a failure: no "Could not connect"
    requestUpdate();
  } else {
    leaveMode();
  }
}

bool NotesActivity::handleButtons() {
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    if (selecting) {
      setSelecting(false);  // Back leaves selection mode, not the Notes screen
    } else {
      onBackButton();
    }
    return true;
  }
  // Hold Select on a note opens its action popup, as the Library does for a book.
  if (!holdHandled && radioReady && !startFailed && tab == Tab::Notes && !selecting && focus >= 2 &&
      focus <= selectableCount() && mappedInput.isPressed(MappedInputManager::Button::Confirm) &&
      mappedInput.getHeldTime() >= kHoldMs) {
    holdHandled = true;
    showNoteMenu(focus - 2, true);
    return true;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    if (holdHandled) {
      holdHandled = false;
      return true;
    }
    if (!radioReady || startFailed || pairingBusy()) return true;
    if (focus == 0 && !selecting) {
      setTab(tab == Tab::Notes ? Tab::Keyboard : Tab::Notes);  // tab row: button 2 = next tab
    } else if (focus >= 1 && focus <= selectableCount()) {
      activateIndex(focus - 1);
    }
    return true;
  }
  // Option C: button 3 is the row's other action, button 4 More... (labels in drawFooter).
  const bool third = mappedInput.wasReleased(MappedInputManager::Button::Left);
  if (!third && !mappedInput.wasReleased(MappedInputManager::Button::Right)) return false;
  if (radioReady && !startFailed && !pairingBusy() && focus >= 1 && focus <= selectableCount()) {
    if (third) {
      thirdAction(focus - 1);
    } else {
      moreAction(focus - 1);
    }
  }
  return true;
}

void NotesActivity::thirdAction(const int index) {
  if (tab == Tab::Keyboard) {
    if (index >= pairedRows()) return;
    const auto b = radio->bonded(static_cast<uint8_t>(index));  // copy: the radio reuses its buffer
    confirmForget(b.addr, b.name);
  } else if (selecting) {
    confirmDeleteTicked();  // does nothing with no ticks
  } else if (index >= 1 && index <= noteCount) {
    startRename(index - 1);
  }
}

void NotesActivity::moreAction(const int index) {
  if (tab == Tab::Notes && !selecting && index >= 1 && index <= noteCount) showNoteMenu(index - 1, false);
}

// Tabs (every tabbed screen): the tab row is a stop at the top of the list, so a rocker tap moves onto it and off it;
// there button 2 switches tab. Holding the rocker switches tab from any row. A tap moves on release, so a hold never
// moves.
// Front buttons 3/4 act on the row (handleButtons), so the Menu Navigation setting has nothing to change here.
void NotesActivity::navigateButtons() {
  using B = MappedInputManager::Button;
  const bool held = mappedInput.isPressed(B::Up) || mappedInput.isPressed(B::Down);
  if (rockerHoldHandled) {
    if (!held) rockerHoldHandled = false;  // this pass carries the hold's release: not a move
    return;
  }
  if (!radioReady || startFailed || pairingBusy()) return;
  const auto flip = [this] {
    if (!selecting) setTab(tab == Tab::Notes ? Tab::Keyboard : Tab::Notes);  // selection mode locks the tab
  };
  if (keyboardbridge::tabKeyPressed()) {
    flip();
    return;
  }
  if (held && mappedInput.getHeldTime() >= kTabHoldMs) {
    rockerHoldHandled = true;
    flip();
    return;
  }
  const bool up = mappedInput.wasReleased(B::Up);
  if (!up && !mappedInput.wasReleased(B::Down)) return;
  // Stops: the tab row (focus 0), then the rows (focus 1..). Selection mode locks the tab, so it has no tab stop.
  const int first = selecting ? 1 : 0;
  const int stops = selectableCount() + 1 - first;
  const int pos = std::max(focus, first) - first;
  setFocus(first + (up ? ButtonNavigator::previousIndex(pos, stops) : ButtonNavigator::nextIndex(pos, stops)));
}

void NotesActivity::activateIndex(const int index) {
  if (!radioReady || startFailed) return;
  if (tab == Tab::Keyboard) {
    activatePairingRow(index);
  } else if (selecting) {
    if (index == 0) {
      confirmDeleteTicked();
    } else if (index <= noteCount) {
      ticked[index - 1] = !ticked[index - 1];
      requestUpdate();
    }
  } else if (index == 0) {
    openNewNote();
  } else if (index <= noteCount) {
    openNoteFile(index - 1);
  }
}

void NotesActivity::activatePairingRow(const int index) {
  if (pairingBusy()) return;
  const int paired = pairedRows();
  const int found = foundRows();
  if (index < paired) {
    if (isConnectedRow(index)) {
      radio->disconnect();  // the SDK also drops its reconnect plan; noReconnect keeps us from re-arming it
      noReconnect = true;
      requestUpdate();
    } else {
      const auto b = radio->bonded(static_cast<uint8_t>(index));  // copy: connectTo scans first
      connectTo(b.addr);
    }
    return;
  }
  if (index == paired + found) {
    connectFailed = false;
    radio->scan(0);
    radio->scan(kScanMs);
    requestUpdate();
    return;
  }
  char addr[18] = {0};
  std::snprintf(addr, sizeof(addr), "%s", radio->device(static_cast<uint8_t>(foundDeviceIndex(index - paired))).addr);
  connectTo(addr);
}

void NotesActivity::connectTo(const char* addr) {
  connectFailed = false;
  noReconnect = false;  // an explicit Connect lifts the Disconnect hold
  radio->scan(0);
  radio->connect(addr);
  requestUpdate();
}

bool NotesActivity::isConnectedRow(const int index) const {
  return index < pairedRows() && radio->isConnected() &&
         std::strcmp(radio->bonded(static_cast<uint8_t>(index)).name, connName) == 0;
}

void NotesActivity::confirmForget(const std::string& addr, const std::string& name) {
  char heading[96] = {0};
  std::snprintf(heading, sizeof(heading), tr(STR_BT_FORGET_QUESTION), name.c_str());
  auto confirm = std::make_unique<ConfirmationActivity>(renderer, mappedInput, heading, "");
  confirm->setOptionLabels(StrId::STR_CANCEL, StrId::STR_FORGET_BUTTON);
  startActivityForResult(std::move(confirm), [this, addr](const ActivityResult& res) {
    if (res.isCancelled || !radio) return;
    radio->forget(addr.c_str());
    setFocus(1);
  });
}

void NotesActivity::loop() {
  if (radio && !startFailed) {
    radio->poll();
    handleStartState();

    uint32_t key = 0;
    if (radio->takePairingPasskey(key) && !passkeyPending) {
      passkey = key;
      passkeyPending = true;
      LOG_INF("BLE", "Pairing passkey: %u", static_cast<unsigned>(key));
    }
    const bool connecting = radio->isConnecting();
    if (!connecting) passkeyPending = false;

    if (radioReady && tab == Tab::Keyboard && !radio->isConnected()) {
      if (wasConnecting && !connecting) connectFailed = true;
      // Keep looking for keyboards while nothing is connecting.
      if (!connecting && !radio->isScanning()) radio->scan(kScanMs);
    }
    wasConnecting = connecting;

    const bool reconnecting = reconnectArmedMs != 0 && millis() - reconnectArmedMs < kReconnectGiveUpMs;
    const uint32_t sig = static_cast<uint32_t>(tab) | static_cast<uint32_t>(radio->deviceCount()) << 1 |
                         static_cast<uint32_t>(radio->bondedCount()) << 6 | radio->isScanning() << 10 |
                         connecting << 11 | radio->isConnected() << 12 | passkeyPending << 13 | connectFailed << 14 |
                         radioReady << 15 | reconnecting << 16;
    if (sig != lastSignature) {
      lastSignature = sig;
      requestUpdate();
    }
    // Cache the connected name on the main task; render reads it on the render task.
    if (radio->isConnected()) {
      std::snprintf(connName, sizeof(connName), "%s", radio->connectedName());
    } else {
      connName[0] = '\0';
    }
  }
  const int count = selectableCount();
  // Keep focus on a row that exists; the tab row (0) is a stop except in selection mode.
  const int first = selecting ? 1 : 0;
  if (count > 0 && (focus < first || focus > count)) setFocus(std::clamp(focus, first, count));
  UiListActivity::loop();
}

namespace {
// An empty hint slot is nullptr: "" would draw the small outline marker of an inactive button.
const char* hint(const char* s) { return s != nullptr && s[0] != '\0' ? s : nullptr; }
}  // namespace

void NotesActivity::buildScreen(UiScreen& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const fui::Rect safe = screen.frame().safeRect();
  // Same layout as Settings: compact header, tab band directly below, then the rows.
  const Rect header = TouchHeaderBackButton::compactHeaderRect(renderer);
  const int tabTop = std::max<int>(safe.y, header.y + header.height - 1);
  setUiContentMargin(
      screen, renderer,
      fui::Insets{static_cast<int16_t>(tabTop), 0, static_cast<int16_t>(UITheme::getButtonHintsReserve(renderer)), 0});
  if (!radio || startFailed) return;  // drawFooter paints the message

  fui::TabItem tabs[2];
  tabs[0].label = tr(STR_NOTES);
  tabs[1].label = tr(STR_BT_TAB_KEYBOARD);
  for (int i = 0; i < 2; ++i) {
    tabs[i].value = static_cast<int16_t>(i);
    tabs[i].selected = static_cast<int>(tab) == i;
  }
  fui::TabBarProps tabProps;
  tabProps.tabs = tabs;
  tabProps.count = 2;
  tabProps.text = screen.theme().smallText;
  tabProps.tabInset = fui::Insets{2, 2, 4, 2};
  tabProps.contentInset = fui::Insets{2, 4, 2, 4};
  const int16_t tabLineHeight = screen.target().lineHeight(screen.theme().smallText.font);
  const int16_t preferredTabHeight = static_cast<int16_t>(metrics.tabBarHeight);
  const int16_t tabBand = preferredTabHeight > tabLineHeight + 10 ? preferredTabHeight : tabLineHeight + 10;
  // Settings' two-state treatment: band gray and solid pill while the tab band has focus.
  const bool tabsFocused = focus == 0;
  const bool borderedTabs = metrics.tabBarAppearance == ThemeTabBarAppearance::BorderedText;
  const bool roundedRaffTabs = SETTINGS.uiTheme == CrossPointSettings::UI_THEME::ROUNDEDRAFF;
  tabProps.divider = true;
  fui::StyleSet tabStyles;
  if (roundedRaffTabs) {
    tabStyles.explicitlySet = true;
    tabStyles.normal.foreground = fui::Paint::solid(fui::Color::Black);
    tabStyles.selected.background = fui::Paint::solid(tabsFocused ? fui::Color::Black : fui::Color::DarkGray);
    tabStyles.selected.foreground = fui::Paint::solid(fui::Color::White);
    tabStyles.selected.radius = 18;
    tabStyles.focused = tabStyles.selected;
    tabStyles.active = tabStyles.selected;
    tabProps.tabStyles = tabStyles;
  } else if (!borderedTabs) {
    tabStyles.explicitlySet = true;
    tabStyles.normal.foreground = fui::Paint::solid(fui::Color::Black);
    if (tabsFocused) {
      tabStyles.selected.background = fui::Paint::solid(fui::Color::Black);
      tabStyles.selected.foreground = fui::Paint::solid(fui::Color::White);
      tabStyles.selected.radius = screen.theme().listRowRadius;
    } else {
      tabStyles.selected.background = fui::Paint::dither(fui::Color::LightGray);
      tabStyles.selected.foreground = fui::Paint::solid(fui::Color::Black);
      tabProps.tabInset.bottom = 0;
      tabProps.selectedUnderline = 2;
    }
    tabStyles.focused = tabStyles.selected;
    tabStyles.active = tabStyles.selected;
    tabProps.tabStyles = tabStyles;
  }
  {
    const fui::Rect tabRect = screen.takeTop(tabBand);
    if (!roundedRaffTabs && !borderedTabs && tabsFocused) {
      screen.target().fill(tabRect, fui::Paint::dither(fui::Color::LightGray));
    }
    drawUiTabBar(screen, tabProps, tabRect, metrics.tabBarAppearance);
    screen.spacer(static_cast<int16_t>(metrics.verticalSpacing));
  }
  if (pairingBusy()) return;  // drawFooter paints the progress panel

  const int count = selectableCount();
  std::vector<std::string> labels(count);
  std::vector<std::string> values(count);
  std::vector<fui::ListItem> items;
  items.reserve(count + 1);
  std::string headerLabel;
  char buf[64];
  if (tab == Tab::Keyboard) {
    const int paired = pairedRows();
    const int found = foundRows();
    for (int i = 0; i < count; ++i) {
      if (i < paired) {
        const auto& b = radio->bonded(static_cast<uint8_t>(i));
        labels[i] = b.name;
        values[i] = isConnectedRow(i) ? tr(STR_BT_CONNECTED) : tr(STR_BT_PAIRED);
      } else if (i < paired + found) {
        labels[i] = radio->device(static_cast<uint8_t>(foundDeviceIndex(i - paired))).name;
      } else {
        labels[i] = tr(STR_BT_RESCAN);
      }
    }
  } else {
    for (int i = 0; i < count; ++i) {
      if (i == 0) {
        labels[i] = selecting ? tr(STR_DELETE) : tr(STR_NEW_NOTE);
        continue;
      }
      note::filenameToTitle(notes[i - 1].filename, buf, sizeof(buf));
      labels[i] = buf;
      const char* dot = std::strrchr(notes[i - 1].filename, '.');
      const bool markdown = dot != nullptr && ::strcasecmp(dot, ".md") == 0;
      if (markdown) values[i] = tr(STR_NOTE_MD_TAG);  // Markdown notes are tagged; .txt notes show only the date
      const uint16_t date = static_cast<uint16_t>(notes[i - 1].modTime >> 16);
      if (date == 0) continue;
      const char sep = SETTINGS.dateSeparator == CrossPointSettings::DATE_SEPARATOR_PERIOD   ? '.'
                       : SETTINGS.dateSeparator == CrossPointSettings::DATE_SEPARATOR_HYPHEN ? '-'
                                                                                             : '/';
      if (formatDateParts(buf, sizeof(buf), 1980u + (date >> 9), (date >> 5) & 15u, date & 31u, SETTINGS.dateFormat,
                          sep)) {
        if (markdown) values[i] += "   ";
        values[i] += buf;
      }
    }
  }
  for (int i = 0; i < count; ++i) {
    fui::ListItem item;
    item.label = labels[i].c_str();
    if (!values[i].empty()) item.value = values[i].c_str();
    if (tab == Tab::Notes) {
      item.icon = i > 0       ? listIconFor(UIIcon::Text, 24)
                  : selecting ? fui::bitmapFromIcon(icon_trash_2_24)
                              : fui::bitmapFromIcon(icon_notebook_pen_24);
      if (selecting && i > 0) {
        item.toggle = true;  // tick box (syncListViewport draws toggles as checkboxes)
        item.toggleChecked = ticked[i - 1];
      }
    }
    item.actionValue = static_cast<int16_t>(i);
    items.push_back(item);
    if (i == 0 && hasHeader()) {
      fui::ListItem sectionHeader;  // Settings-style section header between New note and the notes
      sectionHeader.label = uiListSectionHeaderLabel(headerLabel, tr(STR_ALL_NOTES));
      sectionHeader.isHeader = true;
      items.push_back(sectionHeader);
    }
  }

  fui::ListProps props;
  props.items = items.data();
  props.count = static_cast<uint16_t>(items.size());
  props.action = ACTION_ROW;
  // Physical buttons stay in loop(); a long press on a note opens its popup.
  props.inputMask = static_cast<uint16_t>(tab == Tab::Notes ? fui::InputTouch | fui::InputLongPress : fui::InputTouch);
  props.valueInset = 8;
  props.labelText = screen.theme().bodyText;
  props.headerText = screen.theme().bodyText;
  props.headerText.bold = true;
  configureUiListSectionHeaders(props, screen);
  const auto rows = configureUiList(props, screen.theme(), screen.body());
  nav.visibleRows = rows > 0 ? rows : 1;
  syncListViewport(screen, props);
  screen.list(props);
}

void NotesActivity::drawChrome() {
  char selectedTitle[32];
  const char* title = headerTitle();
  if (selecting) {
    std::snprintf(selectedTitle, sizeof(selectedTitle), tr(STR_NOTES_SELECTED_FORMAT), tickedCount());
    title = selectedTitle;
  }
  if (mappedInput.hasTouchHardware()) {
    TouchHeaderBackButton::drawCompact(renderer, title);
  } else {
    CompactHeader::drawTitle(renderer, title);
  }
}

void NotesActivity::drawFooter() {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int x = metrics.contentSidePadding;
  const int pageH = renderer.getScreenHeight();
  const int mid = pageH / 2;
  const int statusY =
      pageH - metrics.buttonHintsHeight - metrics.verticalSpacing - renderer.getLineHeight(UI_10_FONT_ID);
  const char* confirm = "";
  const char* back = tr(STR_EXIT);
  const char* third = nullptr;  // option C: button 3 = the row's other action, 4 = More...
  const char* more = nullptr;

  if (!radio || startFailed) {
    renderer.drawCenteredText(UI_12_FONT_ID, mid - 20, tr(STR_BT_START_FAILED), true, EpdFontFamily::BOLD);
    renderer.drawCenteredText(UI_10_FONT_ID, mid + 20, tr(STR_BT_START_FAILED_HINT));
  } else if (pairingBusy()) {
    back = tr(STR_CANCEL);
    const int lineH = renderer.getLineHeight(UI_12_FONT_ID);
    if (passkeyPending) {
      char digits[24];
      std::snprintf(digits, sizeof(digits), "%06u", static_cast<unsigned>(passkey));
      char spaced[48] = {0};
      for (size_t i = 0, o = 0; digits[i] != '\0' && o + 2 < sizeof(spaced); ++i) {
        spaced[o++] = digits[i];
        spaced[o++] = ' ';
      }
      renderer.drawCenteredText(UI_12_FONT_ID, mid - lineH * 2, tr(STR_BT_ENTER_CODE));
      renderer.drawCenteredText(UI_12_FONT_ID, mid, spaced, true, EpdFontFamily::BOLD);
    } else {
      renderer.drawCenteredText(UI_12_FONT_ID, mid - lineH, tr(STR_CONNECTING), true, EpdFontFamily::BOLD);
    }
  } else {
    const bool onTabRow = focus == 0 && !selecting;
    if (tab == Tab::Notes && noteCount == 0) {
      // Empty state: what to do next; with no keyboard paired, where to pair one first.
      const int lineH = renderer.getLineHeight(UI_10_FONT_ID);
      renderer.drawCenteredText(UI_12_FONT_ID, mid - lineH, tr(STR_NO_NOTES), true, EpdFontFamily::BOLD);
      renderer.drawCenteredText(UI_10_FONT_ID, mid + lineH,
                                pairedRows() > 0 ? tr(STR_NO_NOTES_HINT) : tr(STR_NO_NOTES_PAIR_HINT));
    }
    if (selecting) {
      back = tr(STR_CANCEL);
      const bool anyTicked = tickedCount() > 0;
      confirm = focus <= 1 ? (anyTicked ? tr(STR_DELETE) : "") : tr(STR_TOGGLE);
      if (anyTicked) third = tr(STR_DELETE);
      if (statusMsg[0] != '\0') renderer.drawText(UI_10_FONT_ID, x, statusY, statusMsg);
    } else if (tab == Tab::Notes) {
      confirm = focus <= 1 ? tr(STR_NEW) : tr(STR_OPEN);
      if (focus >= 2) {
        third = tr(STR_RENAME);
        more = tr(STR_MORE_MENU);
      }
      if (statusMsg[0] != '\0') renderer.drawText(UI_10_FONT_ID, x, statusY, statusMsg);
    } else {
      const int paired = pairedRows();
      const int found = foundRows();
      const int sel = focus - 1;
      confirm = sel < paired           ? (isConnectedRow(sel) ? tr(STR_BT_DISCONNECT) : tr(STR_CONNECT))
                : sel < paired + found ? tr(STR_CONNECT)
                                       : tr(STR_BT_RESCAN);
      if (sel < paired) third = tr(STR_FORGET_BUTTON);
      if (connectFailed) {
        renderer.drawText(UI_10_FONT_ID, x, statusY, tr(STR_BT_CONNECT_FAILED));
      } else if (radio->isScanning() && paired + found > 0) {
        renderer.drawText(UI_10_FONT_ID, x, statusY, tr(STR_BT_PAIRING_MODE));  // a quiet status line
      }
    }
    if (onTabRow) {  // the tab row: button 2 names the tab it switches to, as in Settings
      confirm = tab == Tab::Notes ? tr(STR_BT_TAB_KEYBOARD) : tr(STR_NOTES);
      third = nullptr;
      more = nullptr;
    }
    // Keyboard tab empty state (whatever has focus): say what to do.
    if (tab == Tab::Keyboard && !connectFailed && pairedRows() + foundRows() == 0) {
      const int lineH = renderer.getLineHeight(UI_10_FONT_ID);
      renderer.drawCenteredText(UI_12_FONT_ID, mid - lineH, tr(STR_BT_NO_KEYBOARDS), true, EpdFontFamily::BOLD);
      renderer.drawCenteredText(UI_10_FONT_ID, mid + lineH, tr(STR_BT_PAIRING_MODE));
    }
  }
  const auto labels = mappedInput.mapLabels(mappedInput.withBackArrow(back), confirm, third, more);
  GUI.drawButtonHints(renderer, hint(labels.btn1), hint(labels.btn2), hint(labels.btn3), hint(labels.btn4));
}
