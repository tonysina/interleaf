#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "AppCapabilities.h"
#include "components/themes/BaseTheme.h"

// Header-only empty type lets shared render code compile while the compiler
// removes every registration call from button-only images.
class TouchRegistry {
 public:
  enum Kind : uint8_t { Item = 0, Back = 1, Tab = 2, Cover = 3, Button = 4, Footnote = 5 };

  static TouchRegistry& getInstance() {
    static TouchRegistry instance;
    return instance;
  }

  constexpr void setEnabled(bool) {}
  constexpr bool isEnabled() const { return false; }
  constexpr void beginFrame() {}
  constexpr void add(const Rect&, int, Kind) {}
  constexpr void publish() {}
  constexpr void clear() {}
  constexpr bool hitTest(int, int, Kind, int&) const { return false; }
};
