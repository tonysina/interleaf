#pragma once

#include "MappedInputManager.h"

inline int settingValueDirection(const MappedInputManager& input) {
  using B = MappedInputManager::Button;
  if (input.wasReleased(B::Left)) return -1;
  if (input.wasReleased(B::Right)) return 1;
  return 0;
}

// A press wraps past either end (max -> min, min -> max), as list rows do; a hold (repeat) stops at the end.
constexpr int stepSettingValue(const int current, const int direction, const int min, const int max, const int step = 1,
                               const bool hold = false) {
  const int next = current + direction * step;
  if (next >= min && next <= max) return next;
  if (hold) return next < min ? min : max;
  return next < min ? max : min;
}
