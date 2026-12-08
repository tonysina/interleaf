#pragma once

#include "MappedInputManager.h"

inline int settingValueDirection(const MappedInputManager& input) {
  using B = MappedInputManager::Button;
  if (input.wasReleased(B::Left)) return -1;
  if (input.wasReleased(B::Right)) return 1;
  return 0;
}

// Value steps stop at either end, even when the enclosing list wraps.
constexpr int stepSettingValue(const int current, const int direction, const int min, const int max,
                               const int step = 1) {
  const int next = current + direction * step;
  return next < min || next > max ? current : next;
}
