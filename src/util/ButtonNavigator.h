#pragma once

#include <array>
#include <functional>

#include "MappedInputManager.h"

class ButtonNavigator final {
  using Callback = std::function<void()>;
  using ListCallback = std::function<void(bool repeat)>;
  // One button fills both slots: a plain std::array would value-initialise the second slot to Button::Back.
  struct Buttons : std::array<MappedInputManager::Button, 2> {
    // Implicit so callers can write {Button::Left}.
    // cppcheck-suppress noExplicitConstructor
    constexpr Buttons(const MappedInputManager::Button button)  // NOLINT(google-explicit-constructor)
        : std::array<MappedInputManager::Button, 2>{button, button} {}
    constexpr Buttons(const MappedInputManager::Button first, const MappedInputManager::Button second)
        : std::array<MappedInputManager::Button, 2>{first, second} {}
  };

  const uint16_t continuousStartMs;
  const uint16_t continuousIntervalMs;
  uint32_t lastPressTime = 0;
  uint32_t lastContinuousNavTime = 0;
  bool hasRepeated = false;
  bool nextPressed = false;
  bool previousPressed = false;
  static const MappedInputManager* mappedInput;

  [[nodiscard]] bool shouldNavigateContinuously() const;
  void onListNavigation(const Buttons& buttons, const ListCallback& callback, bool& pressed);

 public:
  explicit ButtonNavigator(const uint16_t continuousIntervalMs = 500, const uint16_t continuousStartMs = 500)
      : continuousStartMs(continuousStartMs), continuousIntervalMs(continuousIntervalMs) {}

  static void setMappedInputManager(const MappedInputManager& mappedInputManager) { mappedInput = &mappedInputManager; }

  void onNext(const ListCallback& callback, MappedInputManager::Button button = MappedInputManager::Button::Down);
  void onPrevious(const ListCallback& callback, MappedInputManager::Button button = MappedInputManager::Button::Up);
  void onPressAndContinuous(const Buttons& buttons, const Callback& callback);

  void onNextPress(const Callback& callback);
  void onPreviousPress(const Callback& callback);
  void onPress(const Buttons& buttons, const Callback& callback);

  void onNextRelease(const Callback& callback);
  void onPreviousRelease(const Callback& callback);
  void onRelease(const Buttons& buttons, const Callback& callback);

  void onNextContinuous(const Callback& callback);
  void onPreviousContinuous(const Callback& callback);
  void onContinuous(const Buttons& buttons, const Callback& callback);

  [[nodiscard]] static int nextIndex(int currentIndex, int totalItems, bool repeat = false);
  [[nodiscard]] static int previousIndex(int currentIndex, int totalItems, bool repeat = false);

  [[nodiscard]] static int nextPageIndex(int currentIndex, int totalItems, int itemsPerPage);
  [[nodiscard]] static int previousPageIndex(int currentIndex, int totalItems, int itemsPerPage);

  [[nodiscard]] static constexpr Buttons getNextButtons() {
    return {MappedInputManager::Button::Down, MappedInputManager::Button::Down};
  }
  [[nodiscard]] static constexpr Buttons getPreviousButtons() {
    return {MappedInputManager::Button::Up, MappedInputManager::Button::Up};
  }
};
