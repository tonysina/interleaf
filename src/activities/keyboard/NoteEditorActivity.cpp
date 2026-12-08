#include "NoteEditorActivity.h"

#include <Arduino.h>
#include <EpdFontData.h>
#include <EpdFontFamily.h>
#include <FontCacheManager.h>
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
#include <optional>
#include <vector>

#include "CrossPointSettings.h"
#include "I18nKeys.h"
#include "KeyboardBridge.h"
#include "Memory.h"
#include "NoteEditorMenuActivity.h"
#include "NotesActivity.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "notes/NoteFiles.h"
#include "util/SettingValue.h"

namespace {
// MicroSlate's autosave rules (its config.h): save after 10 s of no keystrokes,
// hard-cap at 60 s of continuous typing, and on a paragraph break at most every 3 s.
constexpr unsigned long kAutoSaveIdleMs = 10000;
constexpr unsigned long kAutoSaveMaxMs = 60000;
constexpr unsigned long kAutoSaveParaMinMs = 3000;
// A key resets the sleep timer the way a button press does: main.cpp restarts the
// timer on every loop while preventAutoSleep() is true, so a short window is enough.
constexpr unsigned long kKeyActivityMs = 2000;

// Editor text sizes: fonts already in the firmware. Medium (UI 12) was the only size before. Inter (UI) is stored
// uncompressed; Lexend Deca is compressed and its renders decompress a glyph group (ASCII 9.6 KB, Latin-1 11 KB),
// released after each render. Lexend 20 was tried: its 14-17 KB groups took the rename screen to 7 KB free.
constexpr int kFontIds[] = {UI_10_FONT_ID, UI_12_FONT_ID, LEXENDDECA_16_FONT_ID};
constexpr bool kFontCompressed[] = {false, false, true};
constexpr StrId kFontNames[] = {StrId::STR_SMALL, StrId::STR_MEDIUM, StrId::STR_LARGE};
constexpr uint8_t kFontCount = sizeof(kFontIds) / sizeof(kFontIds[0]);
constexpr int kCaretWidth = 2;
constexpr char kLayoutDir[] = "/notes/layouts";

// The Shortcuts page (keep in step with NoteEditorActivity::kShortcuts).
const NoteShortcutsActivity::Row kShortcutRows[] = {
    {"Ctrl+S", StrId::STR_SC_SAVE},
    {"Ctrl+Z", StrId::STR_SC_UNDO},
    {"Ctrl+Y", StrId::STR_SC_REDO},
    {"Ctrl+F", StrId::STR_SC_FIND},
    {"Ctrl+T", StrId::STR_SC_TYPEWRITER},
    {"Ctrl+P", StrId::STR_SC_PAGINATION},
    {"Ctrl+H", StrId::STR_SC_FOCUS},
    {"Ctrl+N", StrId::STR_SC_RENAME},
    {"Ctrl+W", StrId::STR_SC_WORD_COUNT},
    {"Ctrl+M", StrId::STR_SC_MENU},
    {"Ctrl+K", StrId::STR_SC_LAYOUT},
    {"Esc", StrId::STR_SC_CLOSE},
    {nullptr, StrId::STR_SC_MOVE, StrId::STR_SC_ARROWS},
};

using enum NoteEditorMenuActivity::Row;
constexpr StrId kModeNames[] = {StrId::STR_NOTE_MODE_NORMAL, StrId::STR_NOTE_MODE_TYPEWRITER,
                                StrId::STR_NOTE_MODE_PAGINATION};

uint8_t fontSizeSetting() { return SETTINGS.noteFontSize < kFontCount ? SETTINGS.noteFontSize : 1; }

// The render task reads the text, line table, viewport, layout and file name. Keys are applied with the render
// lock held (loop()); menu and rename result handlers run without it, so their changes take it here. The mutex
// is not recursive on the device: never take it twice.
class EditLock {
 public:
  EditLock() {
    if (!RenderLock::heldByCurrentTask()) lock_.emplace();
  }

 private:
  std::optional<RenderLock> lock_;
};
}  // namespace

const NoteEditorActivity::Shortcut NoteEditorActivity::kShortcuts[] = {
    {'s', &NoteEditorActivity::saveShortcut},
    {'n', &NoteEditorActivity::renameNote},
    {'w', &NoteEditorActivity::showCounts},
    {'m', &NoteEditorActivity::openMenu},
    {'k', &NoteEditorActivity::nextLayout},
    {'z', &NoteEditorActivity::undo},
    {'y', &NoteEditorActivity::redo},
    {'f', &NoteEditorActivity::openFind},
    {'t', &NoteEditorActivity::toggleTypewriter},
    {'p', &NoteEditorActivity::togglePagination},
    {'h', &NoteEditorActivity::toggleFocus},
};

uint8_t NoteEditorActivity::writingMode() { return SETTINGS.noteWritingMode < 3 ? SETTINGS.noteWritingMode : 0; }

void NoteEditorActivity::onEnter() {
  Activity::onEnter();
  keyboardbridge::setEditorOwnsKeys(true);  // the editor reads typed keys itself
  // Drop keys that piled up while the list was on screen.
  keyboardradio::KeyEvent k;
  while (radio_->popKey(k)) {
  }
  if (SETTINGS.noteKeyboardLayout[0] != '\0') loadLayout(SETTINGS.noteKeyboardLayout);
  applyFont();

  lastSaveMs_ = millis();
  lastKeyMs_ = 0;
  saveFailed_ = false;
  full_ = false;
  backFailed_ = false;
  finding_ = false;
  pendingCount_ = 0;
  lastRenderStart_ = editor_.viewportStartLine();
  requestUpdate();
}

void NoteEditorActivity::onExit() {
  keyboardbridge::setEditorOwnsKeys(false);
  // Saving on the way out covers every exit path; the Back handler already
  // saved (and cleared the flag) on the normal path.
  if (editor_.isDirty() && editor_.length() > 0) saveNow();
  if (editCount_ > 0) {
    LOG_INF("NOTES", "[PERF] note editor: %u edits, re-wrap max %u us, mean %u us (text %u B, %d lines)",
            static_cast<unsigned>(editCount_), static_cast<unsigned>(editMaxUs_),
            static_cast<unsigned>(editTotalUs_ / editCount_), static_cast<unsigned>(editor_.length()),
            editor_.lineCount());
  }
  LOG_INF("NOTES", "[PERF] note editor display: %u updates, %u moved the text (mode %u, focus %u)",
          static_cast<unsigned>(renderCount_), static_cast<unsigned>(movedCount_), static_cast<unsigned>(writingMode()),
          static_cast<unsigned>(SETTINGS.noteFocusMode));
  Activity::onExit();
}

int32_t NoteEditorActivity::advanceOf(void* ctx, const uint32_t codepoint) {
  const auto* self = static_cast<const NoteEditorActivity*>(ctx);
  if (codepoint >= 32 && codepoint < 127) return self->asciiAdvance_[codepoint - 32];
  int32_t advance = 0;
  int top = 0;
  if (self->renderer.getCodepointMetrics(self->fontId_, codepoint, EpdFontFamily::REGULAR, advance, top)) {
    return fp4::toPixel(advance);
  }
  return self->asciiAdvance_['?' - 32];
}

void NoteEditorActivity::layoutRows(int& bodyTop, int& statusY) const {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int statusHeight = renderer.getLineHeight(UI_10_FONT_ID);
  if (SETTINGS.noteFocusMode) {
    int top = 0;
    int right = 0;
    int bottom = 0;
    int left = 0;
    renderer.getOrientedViewableTRBL(&top, &right, &bottom, &left);
    bodyTop = top + metrics.verticalSpacing;
    statusY = renderer.getScreenHeight() - bottom - metrics.verticalSpacing - statusHeight;
    return;
  }
  const Rect header = TouchHeaderBackButton::headerRect(renderer, mappedInput);
  bodyTop = header.y + header.height + metrics.verticalSpacing;
  statusY = renderer.getScreenHeight() - metrics.buttonHintsHeight - metrics.verticalSpacing - statusHeight;
}

void NoteEditorActivity::applyFont() {
  EditLock lock;
  fontId_ = kFontIds[fontSizeSetting()];
  for (uint32_t cp = 32; cp < 127; ++cp) {
    int32_t advance = 0;
    int top = 0;
    if (!renderer.getCodepointMetrics(fontId_, cp, EpdFontFamily::REGULAR, advance, top)) advance = 0;
    // Whole pixels: drawText snaps every glyph advance to a pixel, so the sum of the fixed-point advances
    // under-measures a line (31 Inter 10 "M" ran 6 px past the margin).
    asciiAdvance_[cp - 32] = static_cast<uint8_t>(std::clamp(fp4::toPixel(advance), 0, 255));
  }
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int contentWidth = renderer.getScreenWidth() - 2 * metrics.contentSidePadding;
  // Pixels; the caret may sit after the last character.
  editor_.setWrapWidth(contentWidth - kCaretWidth, &NoteEditorActivity::advanceOf, this);
  const int lineHeight = renderer.getLineHeight(fontId_);
  rowHeight_ = lineHeight * 14 / 15;  // UI 12 (30 px line): the 28 px rows of before
  // Same layout as render(): rows between the header and the status line.
  int bodyTop = 0;
  int statusTop = 0;
  layoutRows(bodyTop, statusTop);
  visibleLines_ = std::max(1, (statusTop - bodyTop) / rowHeight_);
  editor_.setVisibleLines(visibleLines_);
  editor_.setViewMode(static_cast<NoteEditor::ViewMode>(writingMode()));
  LOG_INF("NOTES",
          "[MEM] note editor: free=%u maxAlloc=%u (buffer %u B, undo %u B, font size %u, row %d px, %d rows, layout "
          "%s, mode %u, focus %u)",
          static_cast<uint32_t>(ESP.getFreeHeap()), static_cast<uint32_t>(ESP.getMaxAllocHeap()),
          static_cast<unsigned>(NoteEditor::kBufferSize),
          static_cast<unsigned>(editor_.undoAvailable() ? NoteEditor::kUndoBytes : 0),
          static_cast<unsigned>(fontSizeSetting()), rowHeight_, visibleLines_, layout_ ? layout_->tag() : "US",
          static_cast<unsigned>(writingMode()), static_cast<unsigned>(SETTINGS.noteFocusMode));
}

void NoteEditorActivity::stepFontSize(const int direction) {
  const int current = fontSizeSetting();
  const int next =
      direction == 0 ? (current + 1) % kFontCount : stepSettingValue(current, direction, 0, kFontCount - 1);
  if (next == current) return;
  SETTINGS.noteFontSize = static_cast<uint8_t>(next);
  if (!SETTINGS.saveToFile()) LOG_ERR("NOTES", "Could not save the editor font size");
  applyFont();
  requestUpdate();
}

void NoteEditorActivity::stepWritingMode(const int direction) {
  const int current = writingMode();
  const int count = std::size(kModeNames);
  const int next = direction == 0 ? (current + 1) % count : stepSettingValue(current, direction, 0, count - 1);
  if (next != current) setWritingMode(static_cast<uint8_t>(next));
}

void NoteEditorActivity::setWritingMode(const uint8_t mode) {
  SETTINGS.noteWritingMode = mode;
  if (!SETTINGS.saveToFile()) LOG_ERR("NOTES", "Could not save the writing mode");
  LOG_INF("NOTES", "Writing mode %u", static_cast<unsigned>(mode));
  applyFont();
  requestUpdate();
}

void NoteEditorActivity::toggleFocus() {
  SETTINGS.noteFocusMode = SETTINGS.noteFocusMode ? 0 : 1;
  if (!SETTINGS.saveToFile()) LOG_ERR("NOTES", "Could not save Focus mode");
  applyFont();
  requestUpdate();
}

void NoteEditorActivity::undo() {
  if (!editor_.undo()) std::snprintf(message_, sizeof(message_), "%s", tr(STR_NOTE_NOTHING_TO_UNDO));
}

void NoteEditorActivity::redo() {
  if (!editor_.redo()) std::snprintf(message_, sizeof(message_), "%s", tr(STR_NOTE_NOTHING_TO_REDO));
}

void NoteEditorActivity::openFind() {
  finding_ = true;
  findHit_ = false;
  findMissed_ = false;
  query_[0] = '\0';
  requestUpdate();
}

void NoteEditorActivity::findNext() {
  if (query_[0] == '\0') return;
  // From the cursor; after a hit, from just past it, so Enter walks through the matches.
  const size_t from = static_cast<size_t>(editor_.cursorPos()) + (findHit_ ? 1 : 0);
  const int at = NoteEditor::find(editor_.buffer(), editor_.length(), query_, from);
  findMissed_ = at < 0;
  findHit_ = at >= 0;
  if (at >= 0) editor_.setCursor(at);
}

// The find field owns the typed keys: text goes into the query, Enter finds, Esc closes with the cursor at the
// match. Ctrl shortcuts do nothing while it is open.
void NoteEditorActivity::findKey(const keyboardradio::KeyEvent& key) {
  using S = keyboardradio::SpecialKey;
  requestUpdate();
  if (key.special == S::Escape) {
    finding_ = false;
    return;
  }
  if (key.special == S::Enter) {
    findNext();
    return;
  }
  if ((key.mods & keyboardradio::ModCtrl) != 0) return;
  size_t len = std::strlen(query_);
  if (key.special == S::Backspace) {
    while (len > 0 && (static_cast<unsigned char>(query_[len - 1]) & 0xC0) == 0x80) len--;  // continuation bytes
    if (len > 0) len--;
    query_[len] = '\0';
  } else if (key.special == S::None) {
    char scratch[2];
    const char* text = typedText(key, scratch);
    if (len + std::strlen(text) < sizeof(query_)) std::strcat(query_, text);
  } else {
    return;  // arrows and Tab: no change
  }
  findHit_ = false;
  findMissed_ = false;
}

bool NoteEditorActivity::loadLayout(const char* fileName) {
  layout_.reset();
  if (fileName[0] == '\0') return true;
  char path[64];
  std::snprintf(path, sizeof(path), "%s/%s", kLayoutDir, fileName);
  HalFile file = Storage.open(path, O_RDONLY);
  if (!file) {
    LOG_ERR("NOTES", "Keyboard layout %s not found; using US", path);
    std::snprintf(message_, sizeof(message_), "%s", tr(STR_NOTE_LAYOUT_LOAD_FAILED));
    return false;
  }
  // One block for the whole map while the editor is open (see KeyLayout.h); freed on exit or switch to US.
  layout_ = makeUniqueNoThrow<KeyLayout>();
  if (!layout_) {
    file.close();
    LOG_ERR("NOTES", "No memory for the keyboard layout (%u B); using US", static_cast<unsigned>(sizeof(KeyLayout)));
    std::snprintf(message_, sizeof(message_), "%s", tr(STR_NOTE_LAYOUT_LOAD_FAILED));
    return false;
  }
  char chunk[128];
  for (int n = file.read(chunk, sizeof(chunk)); n > 0; n = file.read(chunk, sizeof(chunk))) {
    layout_->feed(chunk, static_cast<size_t>(n));
  }
  file.close();
  layout_->finish();
  layout_->setFallbackTag(fileName);
  if (layout_->skippedLines() > 0) {
    LOG_INF("NOTES", "Keyboard layout %s: %d bad lines skipped (first: line %d)", path, layout_->skippedLines(),
            layout_->firstSkippedLine());
    std::snprintf(message_, sizeof(message_), tr(STR_NOTE_LAYOUT_SKIPPED_FORMAT), layout_->tag(),
                  layout_->skippedLines());
  }
  LOG_INF("NOTES", "[MEM] keyboard layout %s (%s, %u B): free=%u maxAlloc=%u", fileName, layout_->tag(),
          static_cast<unsigned>(sizeof(KeyLayout)), static_cast<uint32_t>(ESP.getFreeHeap()),
          static_cast<uint32_t>(ESP.getMaxAllocHeap()));
  return true;
}

// US then each /notes/layouts/*.txt in name order. Select and Ctrl+K cycle; value steps stop at either end.
void NoteEditorActivity::stepLayout(const int direction) {
  EditLock lock;  // layout_ is replaced; the render reads its tag
  const char* current = SETTINGS.noteKeyboardLayout;
  if (direction < 0 && !*current) return;
  char next[sizeof(SETTINGS.noteKeyboardLayout)] = {0};
  HalFile dir = Storage.open(kLayoutDir, O_RDONLY);
  if (dir && dir.isDirectory()) {
    dir.rewindDirectory();
    for (HalFile f = dir.openNextFile(); f; f = dir.openNextFile()) {
      char name[64] = {0};
      f.getName(name, sizeof(name));
      const bool directory = f.isDirectory();
      f.close();
      const size_t len = std::strlen(name);
      if (directory || name[0] == '.' || len < 5 || len >= sizeof(next) || strcasecmp(name + len - 4, ".txt") != 0) {
        continue;
      }
      const int relative = std::strcmp(name, current);
      const int candidateOrder = std::strcmp(name, next);
      const bool closer =
          direction < 0 ? relative < 0 && candidateOrder > 0 : relative > 0 && (!*next || candidateOrder < 0);
      if (closer) std::snprintf(next, sizeof(next), "%s", name);
    }
  }
  if (dir) dir.close();
  if (direction > 0 && !*next) return;
  if (std::strcmp(current, next) == 0) return;
  message_[0] = '\0';
  if (!loadLayout(next)) next[0] = '\0';
  std::snprintf(SETTINGS.noteKeyboardLayout, sizeof(SETTINGS.noteKeyboardLayout), "%s", next);
  if (!SETTINGS.saveToFile()) LOG_ERR("NOTES", "Could not save the keyboard layout");
  LOG_INF("NOTES", "Keyboard layout: %s", next[0] ? next : "US");
  requestUpdate();
}

void NoteEditorActivity::showCounts() {
  const auto counts = editor_.counts();
  std::snprintf(message_, sizeof(message_), tr(STR_NOTE_WORDS_FORMAT), static_cast<unsigned>(counts.words),
                static_cast<unsigned>(counts.chars));
  requestUpdate();
}

void NoteEditorActivity::saveShortcut() {
  if (saveNow()) message_[0] = '\0';  // the status line shows Saved
}

void NoteEditorActivity::openMenuAt(const int row) {
  std::vector<std::string> labels;
  labels.reserve(7);
  char buf[96];
  std::snprintf(buf, sizeof(buf), "%s: %s", tr(STR_NOTE_WRITING_MODE), I18N.get(kModeNames[writingMode()]));
  labels.emplace_back(buf);
  std::snprintf(buf, sizeof(buf), "%s: %s", tr(STR_NOTE_FOCUS_MODE), SETTINGS.noteFocusMode ? tr(STR_ON) : tr(STR_OFF));
  labels.emplace_back(buf);
  std::snprintf(buf, sizeof(buf), "%s: %s", tr(STR_FONT_SIZE), I18N.get(kFontNames[fontSizeSetting()]));
  labels.emplace_back(buf);
  std::snprintf(buf, sizeof(buf), "%s: %u", tr(STR_NOTE_WORD_COUNT), static_cast<unsigned>(editor_.counts().words));
  labels.emplace_back(buf);
  std::snprintf(buf, sizeof(buf), "%s: %s", tr(STR_NOTE_KEYBOARD_LAYOUT),
                layout_ ? layout_->tag() : tr(STR_NOTE_LAYOUT_US));
  labels.emplace_back(buf);
  labels.emplace_back(tr(STR_NOTE_SHORTCUTS));
  labels.emplace_back(tr(STR_RENAME_NOTE));
  auto menu = makeUniqueNoThrow<NoteEditorMenuActivity>(renderer, mappedInput, std::move(labels), row);
  if (!menu) {
    LOG_ERR("NOTES", "Cannot open the editor menu (out of memory)");
    return;
  }
  keyboardbridge::setEditorOwnsKeys(false);  // keyboard arrows/Enter/Esc drive the popup as buttons
  childOpen_ = true;
  startActivityForResult(std::move(menu), [this](const ActivityResult& res) {
    keyboardbridge::setEditorOwnsKeys(true);
    if (res.isCancelled) return;
    const auto* choice = std::get_if<NoteEditorMenuResult>(&res.data);
    if (!choice) return;
    switch (choice->row) {
      case RowWritingMode:
        stepWritingMode(choice->direction);
        openMenuAt(RowWritingMode);
        break;
      case RowFocus:
        if (choice->direction == 0 ||
            stepSettingValue(!!SETTINGS.noteFocusMode, choice->direction, 0, 1) != !!SETTINGS.noteFocusMode) {
          toggleFocus();
        }
        openMenuAt(RowFocus);
        break;
      case RowFontSize:
        stepFontSize(choice->direction);
        openMenuAt(RowFontSize);  // Settings-style: Select steps the value, the menu stays
        break;
      case RowWordCount:
        showCounts();
        break;
      case RowLayout:
        stepLayout(choice->direction);
        openMenuAt(RowLayout);
        break;
      case RowShortcuts:
        openShortcuts();
        break;
      case RowRename:
        renameNote();
        break;
      default:
        break;
    }
  });
}

void NoteEditorActivity::openShortcuts() {
  auto page = makeUniqueNoThrow<NoteShortcutsActivity>(
      renderer, mappedInput, kShortcutRows, static_cast<int>(sizeof(kShortcutRows) / sizeof(kShortcutRows[0])));
  if (!page) {
    LOG_ERR("NOTES", "Cannot open the shortcuts page (out of memory)");
    return;
  }
  keyboardbridge::setEditorOwnsKeys(false);  // Esc closes it as Back
  childOpen_ = true;
  startActivityForResult(std::move(page), [](const ActivityResult&) { keyboardbridge::setEditorOwnsKeys(true); });
}

// Ctrl+N and the menu: the app's text entry, as in the notes list. A typed new note saves first (its name comes
// from its first line); an empty one takes the entered name for its first save.
void NoteEditorActivity::renameNote() {
  if (filename_.empty() && editor_.length() > 0) saveNow();
  char title[64] = {0};
  size_t extLen = 3;  // ".md"
  if (!filename_.empty()) {
    note::filenameToTitle(filename_.c_str(), title, sizeof(title));
    const char* dot = std::strrchr(filename_.c_str(), '.');
    if (dot) extLen = std::strlen(dot);
  }
  auto entry = makeUniqueNoThrow<KeyboardEntryActivity>(renderer, mappedInput, tr(STR_RENAME), title,
                                                        note::kMaxFileNameLen - 1 - extLen, InputType::Text, 1);
  if (!entry) {
    LOG_ERR("NOTES", "Cannot open the rename keyboard (out of memory)");
    return;
  }
  childOpen_ = true;
  startActivityForResult(std::move(entry), [this](const ActivityResult& res) {
    keyboardbridge::setEditorOwnsKeys(true);  // the text field released the keys on exit
    if (res.isCancelled) return;
    const auto* typed = std::get_if<KeyboardResult>(&res.data);
    if (!typed) {
      LOG_ERR("NOTES", "Rename returned an unexpected result");
      return;
    }
    char newName[note::kMaxFileNameLen] = {0};
    const char* refusal = nullptr;
    if (filename_.empty()) {
      const auto check = note::renameTarget("note.md", typed->text.c_str(), newName, sizeof(newName));
      char path[160];
      std::snprintf(path, sizeof(path), "/notes/%s", newName);
      refusal = check == note::RenameCheck::Empty     ? tr(STR_NOTE_NAME_EMPTY)
                : check == note::RenameCheck::TooLong ? tr(STR_NOTE_NAME_TOO_LONG)
                : Storage.exists(path)                ? tr(STR_NOTE_NAME_TAKEN)
                                                      : nullptr;
    } else {
      refusal = noteRenameOnCard(filename_.c_str(), typed->text.c_str(), newName, sizeof(newName));
    }
    EditLock lock;  // the header draws filename_
    if (refusal) {
      std::snprintf(message_, sizeof(message_), "%s", refusal);
    } else {
      filename_ = newName;
      message_[0] = '\0';
    }
    requestUpdate();
  });
}

// Typed text through the active layout (US: the key's own character).
const char* NoteEditorActivity::typedText(const keyboardradio::KeyEvent& key, char (&scratch)[2]) const {
  if (!layout_) {
    scratch[0] = key.ch;
    scratch[1] = '\0';
    return scratch;
  }
  return layout_->map(key.ch, key.keycode, (key.mods & keyboardradio::ModShift) != 0,
                      (key.mods & keyboardradio::ModAltGr) != 0, scratch);
}

void NoteEditorActivity::insertTyped(const keyboardradio::KeyEvent& key) {
  char scratch[2];
  const char* text = typedText(key, scratch);
  if (text[0] != '\0' && !editor_.insertText(text) && !full_) {
    LOG_INF("NOTES", "Note full: key refused at %u bytes", static_cast<unsigned>(editor_.length()));
    full_ = true;
  }
}

void NoteEditorActivity::applyKey(const keyboardradio::KeyEvent& key) {
  using S = keyboardradio::SpecialKey;
  if (finding_) {
    findKey(key);
    return;
  }
  const size_t lengthBefore = editor_.length();
  if (key.ch != 0 && (key.mods & keyboardradio::ModCtrl) != 0) {
    // A shortcut, never text; unknown combinations do nothing.
    message_[0] = '\0';
    char letter = static_cast<char>(std::tolower(static_cast<unsigned char>(key.ch)));
    if (letter == 'z' && (key.mods & keyboardradio::ModShift) != 0) letter = 'y';  // Ctrl+Shift+Z: redo
    const auto* shortcut = std::find_if(std::begin(kShortcuts), std::end(kShortcuts),
                                        [letter](const Shortcut& s) { return s.key == letter; });
    if (shortcut != std::end(kShortcuts)) (this->*shortcut->run)();
    if (editor_.length() != lengthBefore) noteEdited(lengthBefore);  // undo/redo
    requestUpdate();
    return;
  }
  const bool hadMessage = message_[0] != '\0';
  message_[0] = '\0';  // any key closes the word count or a layout message
  const int cursorBefore = editor_.cursorPos();
  const bool fullBefore = full_;
  const uint32_t startUs = micros();
  if (key.special == S::None) {
    insertTyped(key);
  } else {
    switch (key.special) {
      case S::Enter:
        if (!editor_.newline()) full_ = true;
        break;
      case S::Backspace:
        editor_.backspace();
        break;
      case S::Tab:
        if (!editor_.insertText("    ")) full_ = true;
        break;
      case S::Left:
        editor_.moveLeft();
        break;
      case S::Right:
        editor_.moveRight();
        break;
      case S::Up:
        editor_.moveUp();
        break;
      case S::Down:
        editor_.moveDown();
        break;
      case S::Escape:
        escapePressed_ = true;  // same as the Back button; handled in loop()
        break;
      default:
        break;
    }
  }
  const bool changed = editor_.length() != lengthBefore;
  if (changed) {
    const uint32_t us = micros() - startUs;
    editCount_++;
    editTotalUs_ += us;
    editMaxUs_ = std::max(editMaxUs_, us);
    noteEdited(lengthBefore);
  }
  if (changed || hadMessage || full_ != fullBefore || editor_.cursorPos() != cursorBefore) requestUpdate();
}

void NoteEditorActivity::noteEdited(const size_t lengthBefore) {
  if (editor_.length() < lengthBefore) full_ = false;
  lastKeyMs_ = millis();
  saveFailed_ = false;  // new text supersedes a failed save's message
  backFailed_ = false;
}

bool NoteEditorActivity::saveNow() {
  // A new note gets its name from its first line; an empty new note has nothing to keep.
  if (filename_.empty()) {
    if (editor_.length() == 0) {
      editor_.clearDirty();
      return true;
    }
    char title[128] = {0};
    char nameBuf[note::kMaxFileNameLen] = {0};
    editor_.firstLine(title, sizeof(title));
    note::deriveUniqueFilename(
        title,
        [](const char* name) {
          char path[160];
          std::snprintf(path, sizeof(path), "/notes/%s", name);
          return Storage.exists(path);
        },
        nameBuf, sizeof(nameBuf));
    if (nameBuf[0] == '\0') {
      LOG_ERR("NOTES", "Save refused: %s_2 .. _99 are all taken", title);
      saveFailed_ = true;
      requestUpdate();
      return false;
    }
    filename_ = nameBuf;
  }
  char path[160];
  std::snprintf(path, sizeof(path), "/notes/%s", filename_.c_str());
  // Atomic: exactly length() bytes to .tmp, sync, rotate the original to .bak, rename.
  // No String copy: a failed 16 KB copy on a fragmented heap used to publish an empty file.
  if (!OwnedFileSwap::save("NOTES", path, reinterpret_cast<const uint8_t*>(editor_.buffer()), editor_.length())) {
    LOG_ERR("NOTES", "Save failed: %s", path);
    saveFailed_ = true;
    requestUpdate();
    return false;
  }
  editor_.clearDirty();
  editor_.clearParagraphBreak();
  lastSaveMs_ = millis();
  saveFailed_ = false;
  LOG_INF("NOTES", "Saved %s (%u bytes)", filename_.c_str(), static_cast<unsigned>(editor_.length()));
  requestUpdate();
  return true;
}

void NoteEditorActivity::autosave(unsigned long now) {
  // After a failed save, wait for the next key instead of retrying every loop.
  if (!editor_.isDirty() || lastKeyMs_ == 0 || saveFailed_) return;
  const bool idle = now - lastKeyMs_ >= kAutoSaveIdleMs;
  const bool cap = now - lastSaveMs_ >= kAutoSaveMaxMs;
  const bool paragraph = editor_.hasParagraphBreakPending() && now - lastSaveMs_ >= kAutoSaveParaMinMs;
  if (idle || cap || paragraph) {
    LOG_INF("NOTES", "Autosave: %s", idle ? "idle" : (cap ? "cap" : "paragraph break"));
    saveNow();
  }
}

void NoteEditorActivity::loop() {
  childOpen_ = false;
  radio_->poll();
  {
    // Edits change the text, line table and viewport the render task draws: apply keys only while it is not
    // drawing. Try, not wait: during an e-ink refresh the keys stay in the radio's queue (16 on the device) and
    // in pending_ (16 more), and the main loop keeps running.
    RenderLock lock(RenderLock::Mode::Try);
    keyboardradio::KeyEvent k;
    if (!lock.ownsLock()) {
      while (pendingCount_ < kPendingKeys && radio_->popKey(k)) pending_[pendingCount_++] = k;
    } else {
      // A shortcut that opens a screen (menu, rename) leaves later radio keys in the queue for that screen;
      // keys already taken into pending_ are dropped then.
      bool any = false;
      for (int i = 0; i < pendingCount_ && !childOpen_; ++i, any = true) applyKey(pending_[i]);
      pendingCount_ = 0;
      while (!childOpen_ && radio_->popKey(k)) {
        applyKey(k);
        any = true;
      }
      if (any) lastInputMs_ = millis();
    }
  }
  if (childOpen_) return;
  autosave(millis());
  if (finding_ && mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    finding_ = false;  // Back closes the find field first, like Esc
    requestUpdate();
    return;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Back) || escapePressed_) {
    escapePressed_ = false;
    // Back leaves the editor; a failed save keeps the text on screen. A second Back in a row
    // discards it: with a full or broken card there is otherwise no way out but a reset.
    if (saveNow() || !(editor_.isDirty() && editor_.length() > 0) || backFailed_) {
      finish();
    } else {
      backFailed_ = true;
    }
  } else if (!finding_ && mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
    // Button 2: the menu. On the press: the popup chooses on a press, and the release that follows a choice
    // must not open the menu again.
    openMenu();
  }
}

bool NoteEditorActivity::preventAutoSleep() {
  return editor_.isDirty() || (lastInputMs_ != 0 && millis() - lastInputMs_ < kKeyActivityMs);
}

bool NoteEditorActivity::readyToSleep() { return !(editor_.isDirty() && editor_.length() > 0) || saveNow(); }

void NoteEditorActivity::statusLine(char* out, size_t maxLen) const {
  if (finding_) {
    std::snprintf(out, maxLen, findMissed_ ? tr(STR_NOTE_FIND_NOT_FOUND_FORMAT) : tr(STR_NOTE_FIND_FORMAT), query_);
    return;
  }
  if (message_[0] != '\0') {
    std::snprintf(out, maxLen, "%s", message_);
    return;
  }
  const char* state = saveFailed_ ? tr(STR_NOT_SAVED) : (editor_.isDirty() ? tr(STR_UNSAVED) : tr(STR_SAVED));
  std::snprintf(out, maxLen, "%s%s%s", state, full_ ? " - " : "", full_ ? tr(STR_NOTE_FULL) : "");
}

void NoteEditorActivity::render(RenderLock&&) {
  renderer.clearScreen();
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int x = metrics.contentSidePadding;
  const bool focus = SETTINGS.noteFocusMode != 0;
  int bodyTop = 0;
  int statusY = 0;
  layoutRows(bodyTop, statusY);

  if (!focus) {
    const Rect header = TouchHeaderBackButton::headerRect(renderer, mappedInput);
    char headerTitle[80] = {0};
    if (filename_.empty()) {
      std::snprintf(headerTitle, sizeof(headerTitle), "%s", tr(STR_NEW_NOTE));
    } else {
      note::filenameToTitle(filename_.c_str(), headerTitle, sizeof(headerTitle));
    }
    if (mappedInput.hasTouchHardware()) {
      TouchHeaderBackButton::draw(renderer, header, headerTitle, false);
    } else {
      GUI.drawHeader(renderer, header, headerTitle);
    }
  }

  // Status line at the bottom, in black: it shows whether the note is saved. Focus mode shows only what
  // matters (a failed save, a full note, a message, the find field).
  if (!focus || finding_ || saveFailed_ || full_ || message_[0] != '\0') {
    char status[160] = {0};
    statusLine(status, sizeof(status));
    renderer.drawText(UI_10_FONT_ID, x, statusY, status);
    if (finding_ && !findMissed_) {
      // Caret after the query.
      renderer.fillRect(x + renderer.getTextWidth(UI_10_FONT_ID, status) + 1, statusY, kCaretWidth,
                        renderer.getLineHeight(UI_10_FONT_ID), true);
    }
  }
  if (!focus) {
    // Page (Pagination), layout tag (when not US) and keyboard state, right-aligned on the same line.
    char page[24] = "";
    if (writingMode() == 2) {
      std::snprintf(page, sizeof(page), tr(STR_NOTE_PAGE_FORMAT), editor_.page(), editor_.pageCount());
    }
    char right[96];
    std::snprintf(right, sizeof(right), "%s%s%s%s%s", page, page[0] ? "   " : "", layout_ ? layout_->tag() : "",
                  layout_ ? "   " : "", radio_->isConnected() ? tr(STR_BT_KEYBOARD_ON) : tr(STR_BT_KEYBOARD_OFF));
    renderer.drawText(UI_10_FONT_ID, renderer.getScreenWidth() - x - renderer.getTextWidth(UI_10_FONT_ID, right),
                      statusY, right);
  }

  // Typewriter mode starts above the first line (blank rows) to keep the cursor on the middle row.
  const int start = editor_.viewportStartLine();
  if (renderCount_ > 0 && start != lastRenderStart_) movedCount_++;
  renderCount_++;
  lastRenderStart_ = start;
  const int cursorPos = editor_.cursorPos();
  const int cursorLine = editor_.cursorLine();
  const int lineHeight = renderer.getLineHeight(fontId_);
  const char* buf = editor_.buffer();
  for (int i = 0; i < visibleLines_; ++i) {
    const int line = start + i;
    if (line < 0) continue;
    if (line >= editor_.lineCount()) break;
    const int lineStart = editor_.lineStart(line);
    const int lineEnd = editor_.lineEnd(line);
    const int y = bodyTop + i * rowHeight_;
    // Copy: drawText needs a terminated string. A wrapped line is one screen width, far below 255 bytes.
    char row[256];
    const int n = std::min(lineEnd - lineStart, static_cast<int>(sizeof(row)) - 1);
    std::memcpy(row, buf + lineStart, static_cast<size_t>(n));
    row[n] = '\0';
    renderer.drawText(fontId_, x, y, row, true);
    if (line == cursorLine && cursorPos >= lineStart && cursorPos <= lineStart + n) {
      // Caret: a bar before the character at the cursor, measured like the text is drawn.
      row[cursorPos - lineStart] = '\0';
      const int caretX = x + renderer.getTextAdvanceX(fontId_, row, EpdFontFamily::REGULAR);
      renderer.fillRect(caretX, y, kCaretWidth, lineHeight, true);
    }
  }
  if (kFontCompressed[fontSizeSetting()]) {
    // Give the decompressed glyph group back now: kept, it would cost the editor 10-20 KB of heap the whole time.
    if (auto* fontCache = renderer.getFontCacheManager()) fontCache->clearCache();
  }

  if (!focus) {
    const auto labels = mappedInput.mapLabels(mappedInput.withBackArrow(tr(STR_NOTE_SAVE_CLOSE)), tr(STR_MENU), "", "");
    // Empty slots go in as nullptr: "" would draw an inactive-button outline.
    const auto hint = [](const char* s) { return s != nullptr && s[0] != '\0' ? s : nullptr; };
    GUI.drawButtonHints(renderer, hint(labels.btn1), hint(labels.btn2), hint(labels.btn3), hint(labels.btn4));
  }
  renderer.displayBuffer();
}
