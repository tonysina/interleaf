#include "ReaderBookSummary.h"

#include <GfxRenderer.h>

#include <algorithm>
#include <string>

#include "UIScale.h"
#include "UITheme.h"
#include "fontIds.h"

namespace {
// Space between the header rule and the chapter line's glyph box.
constexpr int kChapterTopGap = 4;

bool hasChapter(const char* chapter) { return chapter != nullptr && chapter[0] != '\0'; }

int chapterLineHeight(const GfxRenderer& renderer, const char* chapter) {
  return hasChapter(chapter)
             ? kChapterTopGap + renderer.getLineHeight(renderer.filenameFontId(uiScaleSpec().hintFontId))
             : 0;
}
int progressWidth(const int width) {
  return std::max(0, width - UITheme::getInstance().getMetrics().contentSidePadding * 2);
}

// Prefer normal size, then the original compact UI font, then the smallest
// built-in font. A long localized line moves only the estimates to a second
// row, rather than clipping the last estimate.
int timeLeftFont(const GfxRenderer& renderer, const char* text, const int width) {
  for (const int fontId : {uiScaleSpec().bodyFontId, uiScaleSpec().hintFontId, SMALL_FONT_ID}) {
    // cppcheck-suppress useStlAlgorithm
    if (renderer.getTextWidth(fontId, text) <= progressWidth(width)) return fontId;
  }
  return 0;
}
}  // namespace

namespace ReaderBookSummary {

int height(const GfxRenderer& renderer, const char* chapter, const char* progress, const ReaderTimeLeftLabels& timeLeft,
           const int width) {
  int height = chapterLineHeight(renderer, chapter) + UITheme::getInstance().getMetrics().tabBarHeight;
  if (!timeLeft.empty()) {
    char line[192];
    std::snprintf(line, sizeof(line), "%s", progress);
    appendReaderTimeLeft(line, sizeof(line), timeLeft);
    if (!timeLeftFont(renderer, line, width)) height += renderer.getLineHeight(uiScaleSpec().hintFontId) + 4;
  }
  return height;
}

void draw(const GfxRenderer& renderer, const Rect& rect, const char* chapter, const char* progress,
          const ReaderTimeLeftLabels& timeLeft) {
  const int chapterHeight = chapterLineHeight(renderer, chapter);
  const auto scale = uiScaleSpec();
  if (chapterHeight > 0) {
    const int sidePadding = UITheme::getInstance().getMetrics().contentSidePadding;
    const int chapterFontId = renderer.filenameFontId(scale.hintFontId);
    const std::string visible = renderer.truncatedText(chapterFontId, chapter, rect.width - sidePadding * 2);
    renderer.drawText(chapterFontId, rect.x + sidePadding, rect.y + kChapterTopGap, visible.c_str());
  }
  const Rect row{rect.x, rect.y + chapterHeight, rect.width, UITheme::getInstance().getMetrics().tabBarHeight};
  const int padding = UITheme::getInstance().getMetrics().contentSidePadding;
  int ruleY = row.y + row.height - 1;
  char line[192];
  std::snprintf(line, sizeof(line), "%s", progress);
  if (!timeLeft.empty()) appendReaderTimeLeft(line, sizeof(line), timeLeft);
  const int font = timeLeftFont(renderer, line, rect.width);
  const int lineFont = font != 0 ? font : scale.hintFontId;
  const auto visible = renderer.truncatedText(lineFont, font != 0 ? line : progress, progressWidth(rect.width));
  const int top = std::max(0, (row.height - renderer.getLineHeight(lineFont)) / 2);
  renderer.drawText(lineFont, row.x + padding, row.y + top, visible.c_str());
  if (font == 0 && !timeLeft.empty()) {
    line[0] = '\0';
    appendReaderTimeLeft(line, sizeof(line), timeLeft);
    const int width = progressWidth(rect.width);
    const int secondaryFont = renderer.getTextWidth(scale.hintFontId, line) <= width ? scale.hintFontId : SMALL_FONT_ID;
    const auto secondary = renderer.truncatedText(secondaryFont, line, width);
    renderer.drawText(secondaryFont, row.x + padding, row.y + row.height, secondary.c_str());
    ruleY += renderer.getLineHeight(scale.hintFontId) + 4;
  }
  renderer.drawLine(row.x, ruleY, row.x + row.width - 1, ruleY, 1, true);
}

}  // namespace ReaderBookSummary
