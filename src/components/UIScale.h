#pragma once
#include <algorithm>
#include <cstdint>
#include <iterator>

#include "CrossPointSettings.h"
#include "fontIds.h"

// Maps the uiScale setting (the UI font point size) to the UI fonts. Small and body use the same font so list labels
// and their values have the same visible size. Row heights, header height, and touch sizes are derived from the body
// font's line height by FreeInkApp.
struct UIScaleSpec {
  int smallFontId;
  int bodyFontId;
  int titleFontId;
  int hintFontId;     // front button hints: one step below the body
  int hintBarGrowth;  // px added to the theme's buttonHintsHeight (hint line height - Inter 8's 20 px)
};

// One row per offered size (UI_SCALE_POINT_SIZES). Titles use one step up where it exists.
struct UIScaleStep {
  uint8_t points;
  int bodyFontId;
  int titleFontId;
  int hintFontId;
  int hintBarGrowth;
};
inline constexpr UIScaleStep kUiScaleSteps[] = {
    {12, UI_12_FONT_ID, UI_14_FONT_ID, UI_10_FONT_ID, 5},
    {14, UI_14_FONT_ID, UI_16_FONT_ID, UI_12_FONT_ID, 10},
    {16, UI_16_FONT_ID, UI_16_FONT_ID, UI_14_FONT_ID, 15},
};
static_assert(std::size(kUiScaleSteps) == std::size(UI_SCALE_POINT_SIZES), "one step per UI Scale size");

inline const UIScaleStep& uiScaleStep() {
  const auto withPoints = [](const uint8_t points) {
    return std::find_if(std::begin(kUiScaleSteps), std::end(kUiScaleSteps),
                        [points](const UIScaleStep& step) { return step.points == points; });
  };
  if (const auto* step = withPoints(SETTINGS.uiScale); step != std::end(kUiScaleSteps)) return *step;
  if (const auto* step = withPoints(UI_SCALE_DEFAULT_POINTS); step != std::end(kUiScaleSteps)) return *step;
  return kUiScaleSteps[0];
}

// Extra line height over Inter 12 (30 px): Inter's line height grows 5 px per 2 pt (35 px at 14, 40 px at 16). Layouts
// sized for scale 12 add this to rows and headers that hold one line of UI text.
inline int uiScaleLineGrowth() { return (uiScaleStep().points - 12) * 5 / 2; }

// Shifts a UI font chosen for UI Scale 12 (Inter 8, 10, 12 or 14) up one step per size above 12 (at most maxSteps),
// capped at Inter 16. Screens laid out for 12 keep their proportions at 14 and 16. Other font ids are unchanged.
inline int uiScaledFontId(const int fontIdAt12, const int maxSteps = 2) {
  static constexpr int ladder[] = {SMALL_FONT_ID, UI_10_FONT_ID, UI_12_FONT_ID, UI_14_FONT_ID, UI_16_FONT_ID};
  const int steps = std::clamp((uiScaleStep().points - 12) / 2, 0, std::max(0, maxSteps));
  for (int i = 0; i < static_cast<int>(std::size(ladder)); i++) {
    if (ladder[i] == fontIdAt12) return ladder[std::min(i + steps, static_cast<int>(std::size(ladder)) - 1)];
  }
  return fontIdAt12;
}

inline UIScaleSpec uiScaleSpec() {
  const auto& step = uiScaleStep();
  return {step.bodyFontId, step.bodyFontId, step.titleFontId, step.hintFontId, step.hintBarGrowth};
}
