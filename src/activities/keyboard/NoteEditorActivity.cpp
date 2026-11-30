#include "NoteEditorActivity.h"

#include <Arduino.h>
#include <EpdFontFamily.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <OwnedFileSwap.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "I18nKeys.h"
#include "KeyboardBridge.h"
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
// A key resets the sleep timer the way a button press does: main.cpp restarts the
// timer on every loop while preventAutoSleep() is true, so a short window is enough.
constexpr unsigned long kKeyActivityMs = 2000;
}  // namespace

void NoteEditorActivity::onEnter() {
  Activity::onEnter();
  keyboardbridge::setEditorOwnsKeys(true);  // the editor reads typed keys itself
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
  full_ = false;
  backFailed_ = false;
  LOG_INF("NOTES", "[MEM] note editor: free=%u maxAlloc=%u (buffer %u B)", static_cast<uint32_t>(ESP.getFreeHeap()),
          static_cast<uint32_t>(ESP.getMaxAllocHeap()), static_cast<unsigned>(NoteEditor::kBufferSize));
  requestUpdate();
}

void NoteEditorActivity::onExit() {
  keyboardbridge::setEditorOwnsKeys(false);
  // Saving on the way out covers every exit path; the Back handler already
  // saved (and cleared the flag) on the normal path.
  if (editor_.isDirty() && editor_.length() > 0) saveNow();
  Activity::onExit();
}

void NoteEditorActivity::applyKey(const keyboardradio::KeyEvent& key) {
  using S = keyboardradio::SpecialKey;
  bool changed = false;
  bool inserting = true;
  if (key.ch != 0) {
    changed = editor_.insertChar(key.ch);
  } else {
    inserting = key.special == S::Enter || key.special == S::Tab;
    switch (key.special) {
      case S::Enter:
        changed = editor_.newline();
        break;
      case S::Backspace: {
        const size_t before = editor_.length();
        editor_.backspace();
        changed = true;
        if (editor_.length() < before) full_ = false;
        break;
      }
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
      case S::Escape:
        escapePressed_ = true;  // same as the Back button; handled in loop()
        break;
      default:
        break;
    }
  }
  if (inserting && !changed && !full_) {
    LOG_INF("NOTES", "Note full: key refused at %u bytes", static_cast<unsigned>(editor_.length()));
    full_ = true;
    requestUpdate();
  }
  if (changed) {
    lastKeyMs_ = millis();
    saveFailed_ = false;  // new text supersedes a failed save's message
    backFailed_ = false;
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
  radio_->poll();
  keyboardradio::KeyEvent k;
  while (radio_->popKey(k)) {
    applyKey(k);
    lastInputMs_ = millis();
  }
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
  }
}

bool NoteEditorActivity::preventAutoSleep() {
  return editor_.isDirty() || (lastInputMs_ != 0 && millis() - lastInputMs_ < kKeyActivityMs);
}

bool NoteEditorActivity::readyToSleep() { return !(editor_.isDirty() && editor_.length() > 0) || saveNow(); }

void NoteEditorActivity::statusLine(char* out, size_t maxLen) const {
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
  // Keyboard state, right-aligned on the same line.
  const char* kb = radio_->isConnected() ? tr(STR_BT_KEYBOARD_ON) : tr(STR_BT_KEYBOARD_OFF);
  renderer.drawText(UI_10_FONT_ID, renderer.getScreenWidth() - x - renderer.getTextWidth(UI_10_FONT_ID, kb), statusY,
                    kb);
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

  const auto labels = mappedInput.mapLabels(mappedInput.withBackArrow(tr(STR_NOTE_SAVE_CLOSE)), "", "", "");
  // Only Back does anything here. Empty slots go in as nullptr: "" would draw an inactive-button outline.
  const auto hint = [](const char* s) { return s != nullptr && s[0] != '\0' ? s : nullptr; };
  GUI.drawButtonHints(renderer, hint(labels.btn1), hint(labels.btn2), hint(labels.btn3), hint(labels.btn4));
  renderer.displayBuffer();
}
