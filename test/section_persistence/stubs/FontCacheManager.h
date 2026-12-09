#pragma once

#include <cstdint>

// Models the SD-font layout kerning decision per style: bit s = kerned, bit s + 4 = advance-only.
class FontCacheManager {
 public:
  uint8_t loadable = 0x0F;    // Styles whose kerning table loads now.
  uint8_t usedStyles = 0x01;  // Styles the layout decides on.
  uint8_t state = 0;
  uint8_t lastPartial = 0;
  uint8_t firstPartial = 0;  // Of the first begin since begins was reset.
  int begins = 0;
  bool beginSdLayoutKerning(int, uint8_t partial = 0) {
    if (begins++ == 0) firstPartial = partial;
    lastPartial = partial;
    const uint8_t forced = partial >> 4;
    const uint8_t required = partial & 0x0F;
    const uint8_t decided = (required | usedStyles | forced) & 0x0F;
    const uint8_t kerned = decided & loadable & static_cast<uint8_t>(~forced);
    state = static_cast<uint8_t>(kerned | ((decided & ~kerned) << 4));
    return (required & ~loadable) == 0;
  }
  uint8_t sdLayoutKerningState() const { return state; }
  void releaseSdLayoutKerning() {}
  void releaseSdFontCaches() {}
};
