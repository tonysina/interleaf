#include "NotesActivity.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <OwnedFileSwap.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

#include "I18nKeys.h"
#include "MappedInputManager.h"
#include "Memory.h"
#include "NoteEditorActivity.h"
#include "SilentRestart.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "fontIds.h"

namespace {
constexpr int kRowHeight = 28;
constexpr uint32_t kReconnectGiveUpMs = 20000;

// Row 0 is "New note", rows 1..noteCount are the files (newest first), the
// last row is the pairing entry.
constexpr int pairingRow(int noteCount) { return 1 + noteCount; }
}  // namespace

void NotesActivity::onEnter() {
  Activity::onEnter();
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
  if (!radio->start()) {
    startFailed = true;
    requestUpdate();
    return;
  }
  loadNotes();
  requestUpdate();
}

void NotesActivity::onExit() {
  if (radio) {
    radio->setActive(false);
    radio->stop();  // device: tears down the NimBLE stack and returns its RAM
    radio.reset();
  }
  editor.reset();
  Activity::onExit();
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
  selection = 0;
  statusMsg[0] = '\0';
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
}

void NotesActivity::handleStartState() {
  if (radioReady || startFailed || !radio) return;
  if (radio->isRunning()) {
    radioReady = true;
    if (radio->bondedCount() > 0) {
      const auto& bond = radio->bonded(0);
      if (!radio->armBondedReconnect(bond.addr)) radio->scan(5000);
      reconnectArmedMs = millis();
    } else {
      radio->scan(5000);
    }
    requestUpdate();
  } else if (radio->startFailed()) {
    startFailed = true;
    requestUpdate();
  }
}

void NotesActivity::openSelected() {
  if (selection == 0) {
    openNewNote();
  } else if (selection >= 1 && selection <= noteCount) {
    openNoteFile(selection - 1);
  } else {
    view = View::Pairing;
    selection = 0;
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

void NotesActivity::handlePairingButtons() {
  const int rows = static_cast<int>(radio->bondedCount() + radio->deviceCount());
  if (rows == 0) {
    selection = 0;
  } else if (selection >= rows) {
    selection = rows - 1;
  }
  // X3 side buttons: the menu Up/Down roles sit on the physical Left/Right
  // keys, so go through menuButton() exactly like the rest of the lists do.
  if (mappedInput.wasPressed(mappedInput.menuButton(MappedInputManager::Button::Up))) {
    if (rows > 0) selection = (selection + rows - 1) % rows;
    requestUpdate();
  }
  if (mappedInput.wasPressed(mappedInput.menuButton(MappedInputManager::Button::Down))) {
    if (rows > 0) selection = (selection + 1) % rows;
    requestUpdate();
  }
  if (mappedInput.wasPressed(mappedInput.menuButton(MappedInputManager::Button::Left))) {
    // "Previous" direction forgets the selected bonded row (remapped per device).
    if (selection < radio->bondedCount()) {
      char addr[18];
      std::snprintf(addr, sizeof(addr), "%s", radio->bonded(selection).addr);
      radio->forget(addr);
      requestUpdate();
    }
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    if (selection < rows) {
      char addr[18];
      if (selection < radio->bondedCount()) {
        std::snprintf(addr, sizeof(addr), "%s", radio->bonded(selection).addr);
      } else {
        std::snprintf(addr, sizeof(addr), "%s", radio->device(selection - radio->bondedCount()).addr);
      }
      radio->scan(0);
      radio->connect(addr);
      requestUpdate();
    }
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    view = View::List;
    requestUpdate();
  }
}

void NotesActivity::handleListButtons() {
  const int rows = rowCount();
  if (selection >= rows) selection = rows - 1;
  if (mappedInput.wasPressed(mappedInput.menuButton(MappedInputManager::Button::Up))) {
    selection = (selection + rows - 1) % rows;
    requestUpdate();
  }
  if (mappedInput.wasPressed(mappedInput.menuButton(MappedInputManager::Button::Down))) {
    selection = (selection + 1) % rows;
    requestUpdate();
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    openSelected();
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    leaveMode();
  }
}

void NotesActivity::loop() {
  if (!radio) {
    if (startFailed && mappedInput.wasReleased(MappedInputManager::Button::Back)) leaveMode();
    return;
  }
  radio->poll();
  handleStartState();

  // Passkey, same as 4b.
  uint32_t passkey = 0;
  if (radio->takePairingPasskey(passkey) && !passkeyPending) {
    std::snprintf(passkeyBuf, sizeof(passkeyBuf), tr(STR_BT_PASSKEY_FORMAT), static_cast<unsigned>(passkey));
    passkeyPending = true;
    LOG_INF("BLE", "Pairing passkey: %u", static_cast<unsigned>(passkey));
    requestUpdate();
  }
  // Cache the connected name on the main task; render reads it on the render task.
  if (radio->isConnected()) {
    std::snprintf(connName, sizeof(connName), "%s", radio->connectedName());
  } else {
    connName[0] = '\0';
  }

  if (startFailed) {
    if (mappedInput.wasReleased(MappedInputManager::Button::Back)) leaveMode();
    return;
  }
  if (!radioReady) return;

  if (view == View::Pairing) {
    // Connected (or reconnect done): back to the notes list.
    if (radio->isConnected()) {
      view = View::List;
      selection = 0;
      requestUpdate();
    } else {
      handlePairingButtons();
    }
  } else {
    handleListButtons();
  }
}

void NotesActivity::render(RenderLock&&) {
  renderer.clearScreen();
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int x = metrics.contentSidePadding;

  const char* title = tr(STR_NOTES);
  if (view == View::Pairing) title = tr(STR_BLUETOOTH_KEYBOARD);
  const Rect header = TouchHeaderBackButton::headerRect(renderer, mappedInput);
  if (mappedInput.hasTouchHardware()) {
    TouchHeaderBackButton::draw(renderer, header, title, false);
  } else {
    GUI.drawHeader(renderer, header, title);
  }

  int y = header.y + header.height + metrics.verticalSpacing;
  const char* status = nullptr;
  if (!radio || startFailed) {
    status = tr(STR_BT_START_FAILED);
  } else if (passkeyPending) {
    status = passkeyBuf;
  } else if (radio->isConnecting()) {
    status = tr(STR_CONNECTING);
  } else if (radio->isConnected()) {
    status = connName;
  } else if (radio->isScanning()) {
    status = tr(STR_SCANNING);
  } else if (reconnectArmedMs != 0 && millis() - reconnectArmedMs < kReconnectGiveUpMs) {
    status = tr(STR_BT_RECONNECTING);
  } else if (radioReady && !radio->isConnected()) {
    status = tr(STR_BT_NOT_CONNECTED);
  }
  if (status && status[0] != '\0') {
    renderer.drawText(UI_10_FONT_ID, x, y, status, false);
    y += 22;
  }
  if (statusMsg[0] != '\0' && view == View::List) {
    renderer.drawText(UI_10_FONT_ID, x, y, statusMsg, false);
    y += 22;
    statusMsg[0] = '\0';  // one-shot message
  }

  if (startFailed) {
    renderer.drawText(UI_10_FONT_ID, x, y + 8, tr(STR_BT_START_FAILED_HINT), false);
    renderer.displayBuffer();
    return;
  }

  if (view == View::Pairing) {
    const int bonded = radio ? static_cast<int>(radio->bondedCount()) : 0;
    const int found = radio ? static_cast<int>(radio->deviceCount()) : 0;
    const int rows = bonded + found;
    if (rows == 0) {
      renderer.drawCenteredText(UI_12_FONT_ID, y + 40, tr(STR_BT_NO_KEYBOARDS), true);
    } else {
      char line[72];
      for (int i = 0; i < rows && i < 12; ++i) {
        const char* name;
        const bool isBonded = i < bonded;
        name = isBonded ? radio->bonded(i).name : radio->device(i - bonded).name;
        std::snprintf(line, sizeof(line), "%s%s%s", i == selection ? "* " : "  ", name,
                      isBonded ? tr(STR_BT_PAIRED_TAG) : "");
        renderer.drawText(UI_12_FONT_ID, x, y + i * kRowHeight, line, true);
      }
    }
    const auto labels = mappedInput.mapLabels(tr(STR_EXIT), tr(STR_SELECT), tr(STR_FORGET_BUTTON), "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  } else {
    const int rows = rowCount();
    char noteTitle[64];
    for (int i = 0; i < rows && i < 16; ++i) {
      const char* label;
      if (i == 0)
        label = tr(STR_NEW_NOTE);
      else if (i == pairingRow(noteCount))
        label = tr(STR_BLUETOOTH_KEYBOARD);
      else {
        note::filenameToTitle(notes[i - 1].filename, noteTitle, sizeof(noteTitle));
        label = noteTitle;
      }
      char line[80];
      std::snprintf(line, sizeof(line), "%s%s", i == selection ? "* " : "  ", label);
      renderer.drawText(UI_12_FONT_ID, x, y + i * kRowHeight, line, true);
    }
    if (noteCount == 0) {
      renderer.drawText(UI_10_FONT_ID, x, y + (1 + pairingRow(0) + 1) * kRowHeight, tr(STR_NO_NOTES), false);
    }
    const auto labels = mappedInput.mapLabels(tr(STR_EXIT), tr(STR_SELECT), "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  }
  renderer.displayBuffer();
}
