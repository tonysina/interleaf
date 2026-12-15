#include "ButtonNavigator.h"

const MappedInputManager* ButtonNavigator::mappedInput = nullptr;

void ButtonNavigator::onNext(const ListCallback& callback, MappedInputManager::Button button) {
  onListNavigation(button, callback, nextPressed);
}

void ButtonNavigator::onPrevious(const ListCallback& callback, MappedInputManager::Button button) {
  onListNavigation(button, callback, previousPressed);
}

void ButtonNavigator::onListNavigation(const Buttons& buttons, const ListCallback& callback, bool& pressed) {
  if (!mappedInput) return;
  const auto button = buttons.front();
  if (mappedInput->wasPressed(button)) pressed = true;
  // A side button already held when a screen starts has no tap to complete.
  if (!pressed) return;
  if (mappedInput->wasReleased(button)) {
    pressed = false;
    onRelease(buttons, [&] { callback(false); });
    return;
  }
  onContinuous(buttons, [&] { callback(true); });
}

void ButtonNavigator::onPressAndContinuous(const Buttons& buttons, const Callback& callback) {
  onPress(buttons, callback);
  onContinuous(buttons, callback);
}

void ButtonNavigator::onNextPress(const Callback& callback) { onPress(getNextButtons(), callback); }

void ButtonNavigator::onPreviousPress(const Callback& callback) { onPress(getPreviousButtons(), callback); }

void ButtonNavigator::onNextRelease(const Callback& callback) { onRelease(getNextButtons(), callback); }

void ButtonNavigator::onPreviousRelease(const Callback& callback) { onRelease(getPreviousButtons(), callback); }

void ButtonNavigator::onNextContinuous(const Callback& callback) { onContinuous(getNextButtons(), callback); }

void ButtonNavigator::onPreviousContinuous(const Callback& callback) { onContinuous(getPreviousButtons(), callback); }

void ButtonNavigator::onPress(const Buttons& buttons, const Callback& callback) {
  const bool wasPressed = std::any_of(buttons.begin(), buttons.end(), [](const MappedInputManager::Button button) {
    return mappedInput != nullptr && mappedInput->wasPressed(button);
  });

  if (wasPressed) {
    callback();
  }
}

void ButtonNavigator::onRelease(const Buttons& buttons, const Callback& callback) {
  const bool wasReleased = std::any_of(buttons.begin(), buttons.end(), [](const MappedInputManager::Button button) {
    return mappedInput != nullptr && mappedInput->wasReleased(button);
  });

  if (wasReleased) {
    if (!hasRepeated) {
      callback();
    }

    hasRepeated = false;
  }
}

void ButtonNavigator::onContinuous(const Buttons& buttons, const Callback& callback) {
  const bool wasPressed = std::any_of(buttons.begin(), buttons.end(), [](const MappedInputManager::Button button) {
    return mappedInput != nullptr && mappedInput->wasPressed(button);
  });
  if (wasPressed) {
    // A render wait can age a sampled press before the activity receives it.
    // Give this press its own repeat window; never count it as a hold as well.
    lastPressTime = mappedInput->buttonSampleTime();
    hasRepeated = false;
    return;
  }

  const bool isPressed = std::any_of(buttons.begin(), buttons.end(), [this](const MappedInputManager::Button button) {
    return mappedInput != nullptr && mappedInput->isPressed(button) && shouldNavigateContinuously();
  });

  if (isPressed) {
    callback();
    lastContinuousNavTime = mappedInput->buttonSampleTime();
    hasRepeated = true;
  }
}

bool ButtonNavigator::shouldNavigateContinuously() const {
  if (!mappedInput) return false;

  const uint32_t now = mappedInput->buttonSampleTime();
  const bool buttonHeldLongEnough =
      mappedInput->getHeldTime() > continuousStartMs && (now - lastPressTime) > continuousStartMs;
  const bool navigationIntervalElapsed = !hasRepeated || (now - lastContinuousNavTime) > continuousIntervalMs;

  return buttonHeldLongEnough && navigationIntervalElapsed;
}

int ButtonNavigator::nextIndex(const int currentIndex, const int totalItems, const bool repeat) {
  if (totalItems <= 0) return 0;

  if (repeat) return std::min(currentIndex + 1, totalItems - 1);
  return (currentIndex + 1) % totalItems;
}

int ButtonNavigator::previousIndex(const int currentIndex, const int totalItems, const bool repeat) {
  if (totalItems <= 0) return 0;

  if (repeat) return std::max(currentIndex - 1, 0);
  return (currentIndex + totalItems - 1) % totalItems;
}

int ButtonNavigator::nextPageIndex(const int currentIndex, const int totalItems, const int itemsPerPage) {
  if (totalItems <= 0 || itemsPerPage <= 0) return 0;

  // When items fit on one page, use index navigation instead
  if (totalItems <= itemsPerPage) {
    return nextIndex(currentIndex, totalItems, true);
  }

  const int lastPageIndex = (totalItems - 1) / itemsPerPage;
  const int currentPageIndex = currentIndex / itemsPerPage;

  if (currentPageIndex < lastPageIndex) {
    return (currentPageIndex + 1) * itemsPerPage;
  }

  return totalItems - 1;
}

int ButtonNavigator::previousPageIndex(const int currentIndex, const int totalItems, const int itemsPerPage) {
  if (totalItems <= 0 || itemsPerPage <= 0) return 0;

  // When items fit on one page, use index navigation instead
  if (totalItems <= itemsPerPage) {
    return previousIndex(currentIndex, totalItems, true);
  }

  const int currentPageIndex = currentIndex / itemsPerPage;

  if (currentPageIndex > 0) {
    return (currentPageIndex - 1) * itemsPerPage;
  }

  return 0;
}
