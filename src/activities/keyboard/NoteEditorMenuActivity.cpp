#include "NoteEditorMenuActivity.h"

#include <GfxRenderer.h>

#include <algorithm>

#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "util/SettingValue.h"

void NoteEditorMenuActivity::onEnter() {
  Activity::onEnter();
  popup_.setDismissOnOutsideTouchDown(true);
  popup_.show(tr(STR_MENU), labels_, selected_, [this](const int index) { choose(index, 0); });
  requestUpdate();
}

void NoteEditorMenuActivity::choose(const int index, const int direction) {
  chosen_ = true;
  setResult(NoteEditorMenuResult{index, direction});
  finish();
}

bool NoteEditorMenuActivity::isValueRow() const {
  const int row = popup_.selectedOption();
  return row == RowWritingMode || row == RowFocus || row == RowFontSize || row == RowLayout;
}

void NoteEditorMenuActivity::loop() {
  if (const int direction = settingValueDirection(mappedInput); direction && isValueRow()) {
    choose(popup_.selectedOption(), direction);
    return;
  }
  popup_.handleInput(mappedInput, [this] { requestUpdate(); });
  if (!popup_.isActive() && !chosen_) {
    ActivityResult result;
    result.isCancelled = true;
    setResult(std::move(result));
    finish();
  }
}

void NoteEditorMenuActivity::render(RenderLock&&) {
  const bool value = isValueRow();
  const bool toggle = popup_.selectedOption() == RowFocus;
  popup_.processRender(renderer, mappedInput, value ? (toggle ? tr(STR_OFF) : tr(STR_PREVIOUS_VALUE)) : nullptr,
                       value ? (toggle ? tr(STR_ON) : tr(STR_NEXT_VALUE)) : nullptr);
}

void NoteShortcutsActivity::onEnter() {
  Activity::onEnter();
  requestUpdate();
}

void NoteShortcutsActivity::loop() {
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) finish();
}

void NoteShortcutsActivity::render(RenderLock&&) {
  renderer.clearScreen();
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect header = TouchHeaderBackButton::headerRect(renderer, mappedInput);
  GUI.drawHeader(renderer, header, tr(STR_NOTE_SHORTCUTS));
  const int x = metrics.contentSidePadding;
  const auto keys = [this](const int i) { return rows_[i].keys ? rows_[i].keys : I18N.get(rows_[i].keysName); };
  int keysWidth = 0;
  for (int i = 0; i < count_; ++i)
    keysWidth = std::max(keysWidth, renderer.getTextWidth(UI_12_FONT_ID, keys(i), EpdFontFamily::BOLD));
  const int rowHeight = renderer.getLineHeight(UI_12_FONT_ID) + metrics.verticalSpacing;
  int y = header.y + header.height + metrics.verticalSpacing;
  for (int i = 0; i < count_; ++i, y += rowHeight) {
    renderer.drawText(UI_12_FONT_ID, x, y, keys(i), true, EpdFontFamily::BOLD);
    renderer.drawText(UI_12_FONT_ID, x + keysWidth + 2 * metrics.contentSidePadding, y, I18N.get(rows_[i].action));
  }
  const auto labels = mappedInput.mapLabels(mappedInput.withBackArrow(tr(STR_BACK)), "", "", "");
  const auto hint = [](const char* s) { return s != nullptr && s[0] != '\0' ? s : nullptr; };
  GUI.drawButtonHints(renderer, hint(labels.btn1), hint(labels.btn2), hint(labels.btn3), hint(labels.btn4));
  renderer.displayBuffer();
}
