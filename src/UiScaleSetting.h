#pragma once
#include <cstdint>

// UI Scale is stored as the UI font point size. Earlier builds stored 0 (Small, 10 pt) or 1 (Large, 12 pt), and the
// UI Scale preview stored step indices 0-4. None of those is an offered size, so all of them load as the default once.
inline constexpr uint8_t UI_SCALE_POINT_SIZES[] = {12, 14, 16};
inline constexpr uint8_t UI_SCALE_DEFAULT_POINTS = 14;

constexpr bool isUiScalePointSize(const uint8_t value) {
  for (const uint8_t points : UI_SCALE_POINT_SIZES) {
    if (points == value) return true;
  }
  return false;
}

constexpr uint8_t migrateUiScale(const uint8_t stored) {
  return isUiScalePointSize(stored) ? stored : UI_SCALE_DEFAULT_POINTS;
}
