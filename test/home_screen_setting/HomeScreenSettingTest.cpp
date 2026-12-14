#include <cassert>
#include <cstdint>
#include <initializer_list>

#include "../../src/HomeScreenSetting.h"

int main() {
  // Minimal stays; Dashboard (Minimal's Home with stats) becomes Minimal.
  assert(migrateHomeScreen(5) == HOME_SCREEN_MINIMAL);
  assert(migrateHomeScreen(6) == HOME_SCREEN_MINIMAL);
  // Carousel stays; Classic, Lyra, Lyra Extended, RoundedRaff, Cover Grid and corrupt bytes become Carousel.
  for (const uint8_t stored : {0, 1, 2, 3, 4, 7, 8, 42, 255}) {
    assert(migrateHomeScreen(stored) == HOME_SCREEN_CAROUSEL);
  }
  // Idempotent, so the saved value is stable on the next load.
  for (int stored = 0; stored < 256; ++stored) {
    const uint8_t once = migrateHomeScreen(static_cast<uint8_t>(stored));
    assert(migrateHomeScreen(once) == once);
  }
  return 0;
}
