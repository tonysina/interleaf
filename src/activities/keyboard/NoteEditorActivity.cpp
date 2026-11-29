#include "NoteEditorActivity.h"

#include <Arduino.h>
#include <EpdFontFamily.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "I18nKeys.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "notes/NoteFiles.h"

namespace {
constexpr int kRowHeight = 28;
// MicroSlate's autosave rules (its config.h): save after 10 s of no keystrokes,
// hard-cap at 60 s of continuous typing, and on a paragraph break at most every 3 s.
constexpr unsigned long kAutoSaveIdleMs = 10000;
constexpr unsigned long kAutoSaveMaxMs = 60000;
constexpr unsigned long kAutoSaveParaMinMs = 3000;
}  // namespace

void NoteEditorActivity::onEnter() {
  Activity::onEnter();
  // Drop keys that piled up while the list was on screen.
  keyboardradio::KeyEvent k;
  while (radio_->popKey(k)) {
  }

  const auto& metrics = UITheme::getInstance().getMetrics();
  const int contentWidth = renderer.getScreenWidth() - 2 * metrics.contentSidePadding;
  const int charAdvance = std::max(1, renderer.getTextAdvanceX(UI_12_FONT_ID, "n", EpdFontFamily::REGULAR));
  editor_.setCharsPerLine(contentWidth / charAdvance);
  const int pageH = renderer.getScreenHeight();
  // Same layout as render(): rows between the header and the status line above the button hints.
  const Rect header = TouchHeaderBackButton::headerRect(renderer, mappedInput);
  const int bodyTop = header.y + header.height + metrics.verticalSpacing;
  const int statusTop =
      pageH - metrics.buttonHintsHeight - metrics.verticalSpacing - renderer.getLineHeight(UI_10_FONT_ID);
  visibleLines_ = std::max(1, (statusTop - bodyTop) / kRowHeight);
  editor_.setVisibleLines(visibleLines_);

  lastSaveMs_ = millis();
  lastKeyMs_ = 0;
  saveFailed_ = false;
  LOG_INF("NOTES", "[MEM] note editor: free=%u maxAlloc=%u (buffer %u B)", static_cast<uint32_t>(ESP.getFreeHeap()),
          static_cast<uint32_t>(ESP.getMaxAllocHeap()), static_cast<unsigned>(NoteEditor::kBufferSize));
  requestUpdate();
}

void NoteEditorActivity::onExit() {
  // Saving on the way out covers every exit path; the Back handler already
  // saved (and cleared the flag) on the normal path.
  if (editor_.isDirty() && editor_.length() > 0) saveNow();
  Activity::onExit();
}

void NoteEditorActivity::applyKey(const keyboardradio::KeyEvent& key) {
  using S = keyboardradio::SpecialKey;
  bool changed = false;
  if (key.ch != 0) {
    changed = editor_.insertChar(key.ch);
  } else {
    switch (key.special) {
      case S::Enter:
        changed = editor_.newline();
        break;
      case S::Backspace:
        editor_.backspace();
        changed = true;
        break;
      case S::Tab:
        changed = editor_.insertText("    ");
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
      default:  // Escape: nothing to do in the editor (Back leaves)
        break;
    }
  }
  if (changed) {
    lastKeyMs_ = millis();
    saveFailed_ = false;  // new text supersedes a failed save's message
    requestUpdate();
  }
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
    filename_ = nameBuf;
  }
  char path[160];
  std::snprintf(path, sizeof(path), "/notes/%s", filename_.c_str());
  // writeFile() is atomic: content to .tmp, verify, rotate original to .bak, rename.
  // The buffer is NUL-terminated at length() by the editor, so the plain ctor is exact.
  if (!Storage.writeFile(path, String(editor_.buffer()))) {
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
  if (!editor_.isDirty() || lastKeyMs_ == 0) return;
  const bool idle = now - lastKeyMs_ >= kAutoSaveIdleMs;
  const bool cap = now - lastSaveMs_ >= kAutoSaveMaxMs;
  const bool paragraph = editor_.hasParagraphBreakPending() && now - lastSaveMs_ >= kAutoSaveParaMinMs;
  if (idle || cap || paragraph) {
    LOG_INF("NOTES", "Autosave: %s", idle ? "idle" : (cap ? "cap" : "paragraph break"));
    saveNow();
  }
}

void NoteEditorActivity::loop() {
  radio_->poll();
  keyboardradio::KeyEvent k;
  while (radio_->popKey(k)) applyKey(k);
  autosave(millis());
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    // Back leaves the editor; a failed save keeps the text on screen.
    if (saveNow() || !(editor_.isDirty() && editor_.length() > 0)) finish();
  }
}

void NoteEditorActivity::statusLine(char* out, size_t maxLen) const {
  const char* state = saveFailed_ ? tr(STR_NOT_SAVED) : (editor_.isDirty() ? tr(STR_UNSAVED) : tr(STR_SAVED));
  char name[80] = {0};
  if (filename_.empty()) {
    std::snprintf(name, sizeof(name), "%s", tr(STR_NEW_NOTE));
  } else {
    note::filenameToTitle(filename_.c_str(), name, sizeof(name));
  }
  std::snprintf(out, maxLen, "%s - %s", name, state);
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
  renderer.drawText(UI_10_FONT_ID, x,
                    pageH - metrics.buttonHintsHeight - metrics.verticalSpacing - renderer.getLineHeight(UI_10_FONT_ID),
                    status);
  const int bodyTop = header.y + header.height + metrics.verticalSpacing;

  const int start = editor_.viewportStartLine();
  const int lines = std::min(visibleLines_, std::max(0, editor_.lineCount() - start));
  const int cursorPos = editor_.cursorPos();
  const int cursorLine = editor_.cursorLine();
  for (int i = 0; i < lines; ++i) {
    const int line = start + i;
    const int lineStart = editor_.lineStart(line);
    const int lineEnd = editor_.lineEnd(line);
    const char* buf = editor_.buffer();
    char row[128];
    if (line == cursorLine && cursorPos >= lineStart && cursorPos <= lineEnd) {
      // Draw the line with an underscore cursor at the caret.
      int n = 0;
      const int before = std::min(cursorPos - lineStart, 60);
      std::memcpy(row, buf + lineStart, static_cast<size_t>(before));
      n = before;
      row[n++] = '_';
      const int after = std::min(lineEnd - cursorPos, 60 - before - 1);
      std::memcpy(row + n, buf + cursorPos, static_cast<size_t>(after));
      n += after;
      row[n] = '\0';
    } else {
      const int n = std::min(lineEnd - lineStart, 126);
      std::memcpy(row, buf + lineStart, static_cast<size_t>(n));
      row[n] = '\0';
    }
    renderer.drawText(UI_12_FONT_ID, x, bodyTop + i * kRowHeight, row, true);
  }

  const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  renderer.displayBuffer();
}
