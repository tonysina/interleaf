#include <cassert>
#include <cstdint>
#include <initializer_list>

#include "../../src/UiScaleSetting.h"

int main() {
  // Sizes saved by this build stay.
  for (const uint8_t points : {12, 14, 16}) {
    assert(isUiScalePointSize(points));
    assert(migrateUiScale(points) == points);
  }
  // Old Small (0) and Large (1), and the preview's step indices 0-4, all load as the default once.
  for (const uint8_t stored : {0, 1, 2, 3, 4}) {
    assert(migrateUiScale(stored) == UI_SCALE_DEFAULT_POINTS);
  }
  assert(UI_SCALE_DEFAULT_POINTS == 14);
  // Sizes that are no longer offered (10, 18) and corrupt values also fall back to the default.
  for (const uint8_t stored : {10, 13, 18, 255}) {
    assert(migrateUiScale(stored) == UI_SCALE_DEFAULT_POINTS);
  }
  // The migration is idempotent, so the persisted value is stable on the next load.
  assert(migrateUiScale(migrateUiScale(1)) == migrateUiScale(1));
  return 0;
}
