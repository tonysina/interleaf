#pragma once

#include <HalGPIO.h>
#include <Memory.h>

#include "AppCapabilities.h"

// Current button-only images target X3/X4/X4 Classic. Use the image capability
// so a failed touch probe on another device cannot advertise front buttons.
inline constexpr bool deviceHasFrontButtons() { return true; }

inline bool deviceHasEdgeSideButtons(const HalGPIO& gpio) {
#ifdef SIMULATOR
  return true;
#else
  return gpio.hasEdgeSideButtons();
#endif
}

// Portrait side-button geometry for orientation-aware menu and slider input.
// Keep the legacy side-button hint layout separate.
inline constexpr bool deviceUsesHorizontalSideButtonsForMenus(const HalGPIO&) { return true; }

inline bool deviceUsesSideButtonHintGutters(const HalGPIO& gpio) {
  if (!deviceHasEdgeSideButtons(gpio)) return false;
  return true;
}
