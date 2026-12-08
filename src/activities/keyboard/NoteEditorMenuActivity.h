#pragma once

#include <I18n.h>

#include <string>
#include <vector>

#include "activities/Activity.h"
#include "components/OptionPopup.h"

// The notes editor's menu: the house option popup over the editor, rows with their current value
// ("Font Size: Medium"). Select returns the row index; Back (or Esc on the
// Bluetooth keyboard, through keyboardbridge) cancels. A value row is stepped by the editor, which then opens
// the menu again on the same row: requiresFreshBackdrop() makes the editor redraw first, so the popup sits on
// the text in its new font.
class NoteEditorMenuActivity final : public Activity {
 public:
  enum Row { RowWritingMode, RowFocus, RowFontSize, RowWordCount, RowLayout, RowShortcuts, RowRename };

  NoteEditorMenuActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::vector<std::string> labels,
                         int selected)
      : Activity("NoteEditorMenu", renderer, mappedInput), labels_(std::move(labels)), selected_(selected) {}

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool requiresFreshBackdrop() const override { return true; }

 private:
  std::vector<std::string> labels_;
  int selected_;
  OptionPopup popup_;
  bool chosen_ = false;
  bool isValueRow() const;
  void choose(int index, int direction);
};

// Read-only list of the editor's keys. Back (or Esc) closes it.
class NoteShortcutsActivity final : public Activity {
 public:
  struct Row {
    const char* keys;  // key names, not translated ("Ctrl+S"); nullptr: keysName
    StrId action;
    StrId keysName = StrId::STR_SC_ARROWS;  // translated key name when keys is nullptr
  };
  NoteShortcutsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const Row* rows, int count)
      : Activity("NoteShortcuts", renderer, mappedInput), rows_(rows), count_(count) {}

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;

 private:
  const Row* rows_;
  int count_;
};
