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
    {"Ctrl+N", StrId::STR_SC_RENAME},
    {"Ctrl+W", StrId::STR_SC_WORD_COUNT},
    {"Ctrl+M", StrId::STR_SC_MENU},
    {"Ctrl+K", StrId::STR_SC_LAYOUT},
    {"Esc", StrId::STR_SC_CLOSE},
    {nullptr, StrId::STR_SC_MOVE, StrId::STR_SC_ARROWS},
};

enum MenuRow : int { RowFontSize = 0, RowWordCount, RowLayout, RowShortcuts, RowRename };

uint8_t fontSizeSetting() { return SETTINGS.noteFontSize < kFontCount ? SETTINGS.noteFontSize : 1; }
}  // namespace

const NoteEditorActivity::Shortcut NoteEditorActivity::kShortcuts[] = {
    {'s', &NoteEditorActivity::saveShortcut}, {'n', &NoteEditorActivity::renameNote},
    {'w', &NoteEditorActivity::showCounts},   {'m', &NoteEditorActivity::openMenu},
    {'k', &NoteEditorActivity::nextLayout},
};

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

void NoteEditorActivity::applyFont() {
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
  // Same layout as render(): rows between the header and the status line above the button hints.
  const Rect header = TouchHeaderBackButton::headerRect(renderer, mappedInput);
  const int bodyTop = header.y + header.height + metrics.verticalSpacing;
  const int statusTop = renderer.getScreenHeight() - metrics.buttonHintsHeight - metrics.verticalSpacing -
                        renderer.getLineHeight(UI_10_FONT_ID);
  visibleLines_ = std::max(1, (statusTop - bodyTop) / rowHeight_);
  editor_.setVisibleLines(visibleLines_);
  LOG_INF("NOTES", "[MEM] note editor: free=%u maxAlloc=%u (buffer %u B, font size %u, row %d px, layout %s)",
          static_cast<uint32_t>(ESP.getFreeHeap()), static_cast<uint32_t>(ESP.getMaxAllocHeap()),
          static_cast<unsigned>(NoteEditor::kBufferSize), static_cast<unsigned>(fontSizeSetting()), rowHeight_,
          layout_ ? layout_->tag() : "US");
}

void NoteEditorActivity::stepFontSize() {
  SETTINGS.noteFontSize = static_cast<uint8_t>((fontSizeSetting() + 1) % kFontCount);
  if (!SETTINGS.saveToFile()) LOG_ERR("NOTES", "Could not save the editor font size");
  applyFont();
  requestUpdate();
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

// US -> each /notes/layouts/*.txt in name order -> US. One directory pass, no list kept.
void NoteEditorActivity::nextLayout() {
  const char* current = SETTINGS.noteKeyboardLayout;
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
      if (std::strcmp(name, current) > 0 && (next[0] == '\0' || std::strcmp(name, next) < 0)) {
        std::snprintf(next, sizeof(next), "%s", name);
      }
    }
  }
  if (dir) dir.close();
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
  labels.reserve(5);
  char buf[96];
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
    const auto* choice = std::get_if<FileBrowserActionResult>(&res.data);
    if (!choice) return;
    switch (choice->action) {
      case RowFontSize:
        stepFontSize();
        openMenuAt(RowFontSize);  // Settings-style: Select steps the value, the menu stays
        break;
      case RowWordCount:
        showCounts();
        break;
      case RowLayout:
        nextLayout();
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
void NoteEditorActivity::insertTyped(const keyboardradio::KeyEvent& key) {
  if (!layout_) {
    if (key.ch != 0 && !editor_.insertChar(key.ch) && !full_) {
      LOG_INF("NOTES", "Note full: key refused at %u bytes", static_cast<unsigned>(editor_.length()));
      full_ = true;
    }
    return;
  }
  char scratch[2];
  const char* text = layout_->map(key.ch, key.keycode, (key.mods & keyboardradio::ModShift) != 0,
                                  (key.mods & keyboardradio::ModAltGr) != 0, scratch);
  if (text[0] != '\0' && !editor_.insertText(text) && !full_) {
    LOG_INF("NOTES", "Note full: key refused at %u bytes", static_cast<unsigned>(editor_.length()));
    full_ = true;
  }
}

void NoteEditorActivity::applyKey(const keyboardradio::KeyEvent& key) {
  using S = keyboardradio::SpecialKey;
  if (key.ch != 0 && (key.mods & keyboardradio::ModCtrl) != 0) {
    // A shortcut, never text; unknown combinations do nothing.
    message_[0] = '\0';
    const char letter = static_cast<char>(std::tolower(static_cast<unsigned char>(key.ch)));
    for (const auto& shortcut : kShortcuts) {
      if (shortcut.key == letter) {
        (this->*shortcut.run)();
        break;
      }
    }
    requestUpdate();
    return;
  }
  const bool hadMessage = message_[0] != '\0';
  message_[0] = '\0';  // any key closes the word count or a layout message
  const size_t lengthBefore = editor_.length();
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
    if (editor_.length() < lengthBefore) full_ = false;
    lastKeyMs_ = millis();
    saveFailed_ = false;  // new text supersedes a failed save's message
    backFailed_ = false;
  }
  if (changed || hadMessage || full_ != fullBefore || editor_.cursorPos() != cursorBefore) requestUpdate();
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
  keyboardradio::KeyEvent k;
  // A shortcut that opens a screen (menu, rename) leaves later keys in the queue for that screen.
  while (!childOpen_ && radio_->popKey(k)) {
    applyKey(k);
    lastInputMs_ = millis();
  }
  if (childOpen_) return;
  autosave(millis());
  if (mappedInput.wasReleased(MappedInputManager::Button::Back) || escapePressed_) {
    escapePressed_ = false;
    // Back leaves the editor; a failed save keeps the text on screen. A second Back in a row
    // discards it: with a full or broken card there is otherwise no way out but a reset.
    if (saveNow() || !(editor_.isDirty() && editor_.length() > 0) || backFailed_) {
      finish();
    } else {
      backFailed_ = true;
    }
  } else if (mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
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
  const int pageH = renderer.getScreenHeight();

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

  // Status line sits at the bottom; the body fills the space between.
  char status[160] = {0};
  statusLine(status, sizeof(status));
  // Above the button hints, in black: the status shows whether the note is saved.
  const int statusY =
      pageH - metrics.buttonHintsHeight - metrics.verticalSpacing - renderer.getLineHeight(UI_10_FONT_ID);
  renderer.drawText(UI_10_FONT_ID, x, statusY, status);
  // Layout tag (when not US) and keyboard state, right-aligned on the same line.
  char right[64];
  std::snprintf(right, sizeof(right), "%s%s%s", layout_ ? layout_->tag() : "", layout_ ? "   " : "",
                radio_->isConnected() ? tr(STR_BT_KEYBOARD_ON) : tr(STR_BT_KEYBOARD_OFF));
  renderer.drawText(UI_10_FONT_ID, renderer.getScreenWidth() - x - renderer.getTextWidth(UI_10_FONT_ID, right), statusY,
                    right);
  const int bodyTop = header.y + header.height + metrics.verticalSpacing;

  const int start = editor_.viewportStartLine();
  const int lines = std::min(visibleLines_, std::max(0, editor_.lineCount() - start));
  const int cursorPos = editor_.cursorPos();
  const int cursorLine = editor_.cursorLine();
  const int lineHeight = renderer.getLineHeight(fontId_);
  const char* buf = editor_.buffer();
  for (int i = 0; i < lines; ++i) {
    const int line = start + i;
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

  const auto labels = mappedInput.mapLabels(mappedInput.withBackArrow(tr(STR_NOTE_SAVE_CLOSE)), tr(STR_MENU), "", "");
  // Empty slots go in as nullptr: "" would draw an inactive-button outline.
  const auto hint = [](const char* s) { return s != nullptr && s[0] != '\0' ? s : nullptr; };
  GUI.drawButtonHints(renderer, hint(labels.btn1), hint(labels.btn2), hint(labels.btn3), hint(labels.btn4));
  renderer.displayBuffer();
}
