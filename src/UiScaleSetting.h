#pragma once
#include <algorithm>
#include <cstdint>
#include <iterator>

// UI Scale is stored as the UI font point size. Earlier builds stored 0 (Small, 10 pt) or 1 (Large, 12 pt), and the
// UI Scale preview stored step indices 0-4. None of those is an offered size, so all of them load as the default once.
inline constexpr uint8_t UI_SCALE_POINT_SIZES[] = {12, 14, 16};
inline constexpr uint8_t UI_SCALE_DEFAULT_POINTS = 14;

constexpr bool isUiScalePointSize(const uint8_t value) {
  return std::any_of(std::begin(UI_SCALE_POINT_SIZES), std::end(UI_SCALE_POINT_SIZES),
                     [value](const uint8_t points) { return points == value; });
}

constexpr uint8_t migrateUiScale(const uint8_t stored) {
  return isUiScalePointSize(stored) ? stored : UI_SCALE_DEFAULT_POINTS;
}
