#pragma once

#include <cstdint>

namespace textDarkness {
// Coverage is 0=transparent, 1=light gray, 2=dark gray, 3=solid ink.
// Keep a gray edge at both stronger settings; never enlarge the glyph.
constexpr uint8_t coverage(uint8_t ink, uint8_t level) {
  if (level == 1 && ink == 1) return 2;
  if (level == 2 && ink != 0 && ink != 3) return ink + 1;
  return ink;
}

// With anti-aliasing off the B/W glyph is blitted again at these offsets (logical px): Dark = +1 right, +1 down;
// Darker adds +2 right. "Paperback Look" from Lector (diogo7dias/lector@abcab9f, MIT), GlyphBitmap.h inkPlanFor.
struct Offset {
  int8_t dx;
  int8_t dy;
};
constexpr Offset kSmearOffsets[] = {{1, 0}, {0, 1}, {2, 0}};
constexpr uint8_t smearOffsetCount(uint8_t level) { return level == 1 ? 2 : level == 2 ? 3 : 0; }
}  // namespace textDarkness
