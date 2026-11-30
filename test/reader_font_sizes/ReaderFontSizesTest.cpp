#include <cassert>
#include <iterator>

#include "../../src/ReaderFontSizeStep.h"
#include "../../src/util/FontFamilyLabel.h"

int main() {
  assert(fontFamilyLabel("Bitter", BUILTIN_FONT_POINT_SIZE_RANGE) == "Bitter (10-20pt)");
  assert(std::size(BUILTIN_READER_FONT_SIZES) == 6);
  assert(closestBuiltinReaderPointSize(8) == 10);
  assert(closestBuiltinReaderPointSize(15) == 14);
  assert(closestBuiltinReaderPointSize(18) == 18);
  assert(closestBuiltinReaderPointSize(19) == 18);
  assert(closestBuiltinReaderPointSize(22) == 20);
  uint8_t selected = BUILTIN_READER_FONT_SIZES[0];
  assert(!changeReaderFontSizeStep(BUILTIN_READER_FONT_SIZES, std::size(BUILTIN_READER_FONT_SIZES), selected, false,
                                   FontSizeStepMode::Clamp));
  assert(changeReaderFontSizeStep(BUILTIN_READER_FONT_SIZES, std::size(BUILTIN_READER_FONT_SIZES), selected, false));
  assert(selected == BUILTIN_READER_FONT_SIZES[std::size(BUILTIN_READER_FONT_SIZES) - 1]);
}
