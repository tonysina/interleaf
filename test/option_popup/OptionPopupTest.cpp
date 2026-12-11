#include <gtest/gtest.h>

#include <functional>

#include "components/OptionPopup.h"

namespace {

TEST(OptionPopup, OnlyConfirmationsMoveWithAllFourButtons) {
  GfxRenderer renderer;
  HalGPIO gpio;
  MappedInputManager input(gpio, renderer);
  OptionPopup popup;
  const char* options[] = {"Cancel", "Delete"};
  popup.show("Delete?", options, 2, 0, [](int) {});
  ASSERT_TRUE(popup.processRender(renderer, input));
  EXPECT_TRUE(GUI.lastPreviousHint.empty());
  EXPECT_TRUE(GUI.lastNextHint.empty());
  using B = MappedInputManager::Button;
  input.injectButtonRelease(B::Right);
  popup.handleInput(input, [] {});
  EXPECT_EQ(popup.selectedOption(), 0);
  popup.setConfirmationActionIndex(1);
  ASSERT_TRUE(popup.processRender(renderer, input));
  EXPECT_EQ(GUI.lastPreviousHint, "<");
  EXPECT_EQ(GUI.lastNextHint, ">");
  for (const auto button : {B::Up, B::Down, B::Left, B::Right}) {
    const int before = popup.selectedOption();
    input.injectButtonRelease(button);
    popup.handleInput(input, [] {});
    EXPECT_EQ(popup.selectedOption(), 1 - before);
  }
  input.injectButtonRelease(B::Back);
  popup.handleInput(input, [] {});
  EXPECT_FALSE(popup.isActive());
}

TEST(OptionPopup, MenuAndSortDecorationsDoNotLeakToNextPopup) {
  GfxRenderer renderer;
  OptionPopup popup;
  const char* options[] = {"First", "Second"};

  popup.show("Sort", options, 2, 0, [](const int) {});
  popup.setDividerAfterOption(0);
  popup.render(renderer);
  EXPECT_EQ(renderer.lineCount(), 1);
  EXPECT_EQ(renderer.triangleCount(), 0);

  popup.show("Menu", options, 2, 0, [](const int) {});
  popup.setSelectionArrow(true);
  popup.render(renderer);
  EXPECT_EQ(renderer.lineCount(), 1);
  EXPECT_EQ(renderer.triangleCount(), 1);

  popup.show("Other", options, 2, 0, [](const int) {});
  popup.render(renderer);
  EXPECT_EQ(renderer.lineCount(), 1);
  EXPECT_EQ(renderer.triangleCount(), 1);
}

TEST(OptionPopup, NotesFollowHighlightAndResetOnReuse) {
  GfxRenderer renderer;
  HalGPIO gpio;
  MappedInputManager input(gpio, renderer);
  OptionPopup popup;
  const char* options[] = {"Directional", "Legacy"};
  popup.show("Navigation", options, 2, 0, [](const int) {});
  popup.setOptionNotes({{"Front:", "Up/Down", "Side:", "Left/Right"}, {"Front:", "Up/Down", "Side:", "Up/Down"}});
  popup.render(renderer);
  EXPECT_EQ(GUI.lastNoteLabel, "Front:");
  EXPECT_EQ(GUI.lastNoteBody, "Up/Down");
  EXPECT_EQ(GUI.lastSecondNoteLabel, "Side:");
  EXPECT_EQ(GUI.lastSecondNoteBody, "Left/Right");

  ButtonNavigator::injectNextRelease();
  popup.handleInput(input, [] {});
  popup.render(renderer);
  EXPECT_EQ(GUI.getLastSelectedIndex(), 1);
  EXPECT_EQ(GUI.lastSecondNoteBody, "Up/Down");

  popup.show("Other", options, 2, 0, [](const int) {}, {"Note:", "Existing note"});
  popup.render(renderer);
  EXPECT_EQ(GUI.lastNoteLabel, "Note:");
  EXPECT_EQ(GUI.lastNoteBody, "Existing note");
  EXPECT_TRUE(GUI.lastSecondNoteLabel.empty());
  EXPECT_TRUE(GUI.lastSecondNoteBody.empty());
}

TEST(OptionPopup, PowerConfirmSelectionSuppressesItsPowerRelease) {
  GfxRenderer renderer;
  HalGPIO gpio;
  MappedInputManager input(gpio, renderer);
  OptionPopup popup;
  int selections = 0;

  const char* options[] = {"Toggle Frontlight"};
  popup.show("Quick Actions", options, 1, 0, [&](const int selectedIndex) {
    EXPECT_EQ(selectedIndex, 0);
    ++selections;
  });

  input.injectPowerConfirmPress();
  EXPECT_TRUE(popup.handleInput(input, [] {}));

  EXPECT_EQ(selections, 1);
  EXPECT_FALSE(popup.isActive());
  EXPECT_TRUE(input.isPowerReleaseSuppressed());

  input.injectPowerConfirmRelease();
  EXPECT_FALSE(input.wasReleased(MappedInputManager::Button::Power));
  // The global dispatcher and active reader can both observe the same
  // hardware release edge in one loop; neither may run the shortcut.
  EXPECT_FALSE(input.wasReleased(MappedInputManager::Button::Power));

  input.advanceInputFrame();
  input.injectPowerConfirmPress();
  input.injectPowerConfirmRelease();
  EXPECT_TRUE(input.wasReleased(MappedInputManager::Button::Power));
}

TEST(OptionPopup, InertRowIgnoresConfirmAndResetsOnReuse) {
  GfxRenderer renderer;
  HalGPIO gpio;
  MappedInputManager input(gpio, renderer);
  OptionPopup popup;
  int selections = 0;
  const char* options[] = {"English: Built in"};
  popup.show("Packs", options, 1, 0, [&](int) { ++selections; });
  popup.setInertOptionIndex(0);
  popup.render(renderer);
  input.injectPowerConfirmPress();
  popup.handleInput(input, [] {});
  EXPECT_TRUE(popup.isActive());
  EXPECT_EQ(selections, 0);
  input.injectPowerConfirmRelease();
  input.advanceInputFrame();
  popup.show("Other", options, 1, 0, [&](int) { ++selections; });
  popup.render(renderer);
  input.injectPowerConfirmPress();
  popup.handleInput(input, [] {});
  EXPECT_EQ(selections, 1);
  EXPECT_FALSE(popup.isActive());
}

TEST(OptionPopup, InertRowKeepsAnotherRowsHighlightAndConfirmAction) {
  GfxRenderer renderer;
  HalGPIO gpio;
  MappedInputManager input(gpio, renderer);
  OptionPopup popup;
  int selected = -1;
  const char* options[] = {"English: Built in", "German: Install"};
  popup.show("Packs", options, 2, 1, [&](int value) { selected = value; });
  popup.setInertOptionIndex(0);
  popup.render(renderer);
  EXPECT_FALSE(popup.simulatorOptionDisabled(0));
  EXPECT_EQ(GUI.getLastSelectedIndex(), 1);
  EXPECT_EQ(selected, -1);
  input.injectPowerConfirmPress();
  popup.handleInput(input, [] {});
  EXPECT_EQ(selected, 1);
}

TEST(OptionPopup, ButtonNavigationSkipsDisabledOptions) {
  GfxRenderer renderer;
  HalGPIO gpio;
  MappedInputManager input(gpio, renderer);
  OptionPopup popup;
  int selectedIndex = -1;

  const char* options[] = {"Sync Progress", "Nearby Position Sync", "Send to Nearby Device"};
  popup.show("Sync & Transfer", options, 3, 2, [&](const int index) { selectedIndex = index; });
  popup.setDisabledOptions({true, true, false});

  ButtonNavigator::injectNextRelease();
  EXPECT_TRUE(popup.handleInput(input, [] {}));
  input.injectPowerConfirmPress();
  EXPECT_TRUE(popup.handleInput(input, [] {}));
  EXPECT_EQ(selectedIndex, 2);
}

TEST(OptionPopup, CalibratedRowsStayVisible) {
  GfxRenderer renderer;
  const std::array<int, 4> cases[] = {{9, 3, 3, 3}, {0, 0, 0, 0}, {32, 32, 32, 32}, {21, 7, 32, 13}};
  for (const auto& edges : cases) {
    renderer.insets = edges;
    OptionPopup popup;
    const char* options[] = {"One", "Two", "Three", "Four", "Five", "Six", "Seven", "Eight"};
    popup.show("Calibration options", options, 8, 0, [](int) {});
    popup.render(renderer);
    const auto safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
    for (int i = 0; i < 8; ++i) {
      const auto row = popup.simulatorOptionRect(i);
      EXPECT_GE(row.x, safe.x);
      EXPECT_GE(row.y, safe.y);
      EXPECT_LE(row.x + row.width, safe.x + safe.width);
      EXPECT_LE(row.y + row.height, safe.y + safe.height);
    }
  }
}

}  // namespace

TEST(OptionPopup, BorrowedDisabledOptionsAndOwnedReuse) {
  GfxRenderer renderer;
  HalGPIO gpio;
  MappedInputManager input(gpio, renderer);
  OptionPopup popup;
  std::vector<std::string> names{"English", "Duplicate", "Community"};
  std::vector<bool> disabled{false, true, false};
  int selected = -1;
  popup.showBorrowed(STR_SAVE, OptionLabels(names, disabled), 0, [&](int index) { selected = index; });
  ButtonNavigator::injectNextRelease();
  EXPECT_TRUE(popup.handleInput(input, [] {}));
  popup.render(renderer);
  EXPECT_EQ(GUI.getLastSelectedIndex(), 2);
  input.injectPowerConfirmPress();
  EXPECT_TRUE(popup.handleInput(input, [] {}));
  EXPECT_EQ(selected, 2);
  popup.clear();
  names.clear();
  disabled.clear();
  const char* owned[] = {"Owned"};
  popup.show("Reuse", owned, 1, 0, [&](int index) { selected = index + 10; });
  popup.render(renderer);
  EXPECT_EQ(GUI.getLastSelectedIndex(), 0);
  input.injectPowerConfirmPress();
  EXPECT_TRUE(popup.handleInput(input, [] {}));
  EXPECT_EQ(selected, 10);
}
