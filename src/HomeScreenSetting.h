#pragma once
#include <cstdint>

// The Home screen setting keeps the old Theme field ("uiTheme") and its raw values. Only Carousel (4) and Minimal (5)
// remain; Dashboard (6) was Minimal's Home with stats, so it loads as Minimal, and every other value (the deleted
// Classic, Lyra, Lyra Extended, RoundedRaff list and Cover Grid, or a corrupt byte) loads as Carousel.
inline constexpr uint8_t HOME_SCREEN_CAROUSEL = 4;
inline constexpr uint8_t HOME_SCREEN_MINIMAL = 5;
inline constexpr uint8_t HOME_SCREEN_LEGACY_DASHBOARD = 6;

constexpr uint8_t migrateHomeScreen(const uint8_t stored) {
  return stored == HOME_SCREEN_MINIMAL || stored == HOME_SCREEN_LEGACY_DASHBOARD ? HOME_SCREEN_MINIMAL
                                                                                 : HOME_SCREEN_CAROUSEL;
}
