#include "MinimalTheme.h"

#include <Arduino.h>
#include <Bitmap.h>
#include <Epub.h>
#include <FsHelpers.h>
#include <GfxRenderer.h>
#include <HalGPIO.h>
#include <HalPowerManager.h>
#include <HalStorage.h>
#include <I18n.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numeric>
#include <string>
#include <vector>

#include "CalibratedThemeLayout.h"
#include "RecentBooksStore.h"
#include "activities/reader/BookReadingStats.h"
#include "activities/reader/GlobalReadingStats.h"
#include "activities/reader/ReadingStatsUtils.h"
#include "components/UIScale.h"
#include "components/UITheme.h"
#include "components/UiAppHelpers.h"
#include "components/icons/afternoon.h"
#include "components/icons/book24.h"
#include "components/icons/evening.h"
#include "components/icons/morning.h"
#include "components/icons/night.h"
#include "components/icons/streak.h"
#include "fontIds.h"

namespace {
struct MinimalQuote {
  const char* text;
  const char* author;
};

constexpr MinimalQuote kQuotes[] = {
    {"\"Nobody can guess how a person’s life or a people’s fate may be changed by one book, or one poem, or even a "
     "single sentence.\"",
     "Ursula K. Le Guin"},
    {"\"I have always imagined that Paradise will be a kind of library.\"", "Jorge Luis Borges"},
    {"\"A reader lives a thousand lives before he dies. The man who never reads lives only one.\"",
     "George R.R. Martin"},
    {"\"So many books, so little time.\"", "Frank Zappa"},
    {"\"If you only read the books that everyone else is reading, you can only think what everyone else is thinking.\"",
     "Haruki Murakami"},
    {"\"Books are mirrors: you only see in them what you already have inside you.\"", "Carlos Ruiz Zafón"},
    {"\"Books are a uniquely portable magic.\"", "Stephen King"}};

constexpr int kCoverCornerRadius = 8;
constexpr int kProgressBarHeight = 6;
constexpr int kMenuPanelWidth = 384;
constexpr int kProgressBlockGap = 8;
constexpr int kProgressBarGap = 4;
constexpr int kProgressLabelGap = 5;
constexpr int kStatsFooterReaderIconSize = 24;
constexpr int kStatsFooterStreakIconSize = 24;
constexpr int kStatsFooterSideInset = 48;
int homeButtonHintSelection = -1;

bool dominantReaderTypeBucket(const GlobalReadingStats& globalStats, ReadingTimeBucket& bucketOut) {
  const auto& values = globalStats.timeOfDaySeconds;
  const uint32_t totalSeconds = std::accumulate(values.begin(), values.end(), 0u);
  if (totalSeconds == 0) {
    return false;
  }

  const size_t dominantIndex =
      static_cast<size_t>(std::distance(values.begin(), std::max_element(values.begin(), values.end())));
  bucketOut = static_cast<ReadingTimeBucket>(dominantIndex);
  return true;
}

const char* readerTypeLabel(const GlobalReadingStats& globalStats) {
  ReadingTimeBucket bucket = ReadingTimeBucket::Night;
  if (!dominantReaderTypeBucket(globalStats, bucket)) {
    return tr(STR_STATS_NEW_READER);
  }

  switch (bucket) {
    case ReadingTimeBucket::Morning:
      return tr(STR_STATS_MORNING_READER);
    case ReadingTimeBucket::Afternoon:
      return tr(STR_STATS_AFTERNOON_READER);
    case ReadingTimeBucket::Evening:
      return tr(STR_STATS_EVENING_READER);
    case ReadingTimeBucket::Night:
    default:
      return tr(STR_STATS_NIGHT_READER);
  }
}

const uint8_t* readerTypeIcon(const GlobalReadingStats& globalStats) {
  ReadingTimeBucket bucket = ReadingTimeBucket::Night;
  if (!dominantReaderTypeBucket(globalStats, bucket)) {
    return Book24Icon;
  }

  switch (bucket) {
    case ReadingTimeBucket::Morning:
      return MorningReaderIcon;
    case ReadingTimeBucket::Afternoon:
      return AfternoonReaderIcon;
    case ReadingTimeBucket::Evening:
      return EveningReaderIcon;
    case ReadingTimeBucket::Night:
    default:
      return NightReaderIcon;
  }
}

void formatStreakStat(const GlobalReadingStats& globalStats, char* buf, const size_t len) {
  if (len == 0) {
    return;
  }

  ReadingStatsDateTime today;
  const uint16_t streak =
      getCurrentLocalReadingStatsDateTime(today) ? globalStats.currentReadingStreak(&today.date) : 0;
  if (streak == 0) {
    snprintf(buf, len, "%s", tr(STR_STATS_NO_STREAK));
    return;
  }

  snprintf(buf, len, tr(STR_STATS_DAY_STREAK_FORMAT), static_cast<unsigned>(streak));
}

Rect coverImageRectForFrame(const Rect& coverRect);

void drawCenteredStatsRow(const GfxRenderer& renderer, const uint8_t* icon, const int iconSize, const char* label,
                          const int regionTop, const int regionBottom, const bool inverted) {
  const auto safe = UITheme::getInstance().getScreenSafeArea(renderer);
  const int regionHeight = regionBottom - regionTop;
  if (regionHeight <= 0) {
    return;
  }

  const int availableWidth = std::max(1, safe.width - kStatsFooterSideInset * 2);
  const int iconTextGap = 10;
  const std::string text = renderer.truncatedText(UI_10_FONT_ID, label, availableWidth - iconSize - iconTextGap);
  const auto ink = renderer.getTextVerticalBounds(UI_10_FONT_ID, text.c_str());
  const int textHeight = ink.bottom - ink.top;
  const int rowHeight = std::max(textHeight, iconSize);
  if (regionHeight < rowHeight) return;
  const int topY = regionTop + (regionHeight - rowHeight) / 2;
  const int textWidth = renderer.getTextWidth(UI_10_FONT_ID, text.c_str());
  const int blockWidth = iconSize + iconTextGap + textWidth;
  const int iconX = safe.x + (safe.width - blockWidth) / 2;
  const int iconY = topY + (rowHeight - iconSize) / 2;
  const int textX = iconX + iconSize + iconTextGap;
  const int textY = topY + (rowHeight - textHeight) / 2 - ink.top;

  if (inverted) {
    renderer.drawIcon(icon, iconX, iconY, iconSize, iconSize);
  } else {
    renderer.drawIconInverted(icon, iconX, iconY, iconSize, iconSize);
  }
  renderer.drawText(UI_10_FONT_ID, textX, textY, text.c_str(), inverted);
}

int progressBlockHeight(const GfxRenderer& renderer) {
  return kProgressBlockGap + renderer.getLineHeight(UI_10_FONT_ID) * 2 + kProgressBarGap + kProgressBarHeight +
         kProgressLabelGap;
}

void drawStatsOverlay(const GfxRenderer& renderer, const GlobalReadingStats& globalStats, const Rect& coverRect,
                      const bool inverted) {
  char streakBuf[48];
  formatStreakStat(globalStats, streakBuf, sizeof(streakBuf));
  const char* readerLabel = readerTypeLabel(globalStats);

  const auto safe = UITheme::getInstance().getScreenSafeArea(renderer);
  const int readerRegionTop = safe.y;
  const int readerRegionBottom = coverImageRectForFrame(coverRect).y;
  drawCenteredStatsRow(renderer, readerTypeIcon(globalStats), kStatsFooterReaderIconSize, readerLabel, readerRegionTop,
                       readerRegionBottom, inverted);

  const int streakRegionTop = coverRect.y + coverRect.height + progressBlockHeight(renderer);
  const int streakRegionBottom = safe.y + safe.height;
  drawCenteredStatsRow(renderer, StreakIcon, kStatsFooterStreakIconSize, streakBuf, streakRegionTop, streakRegionBottom,
                       inverted);
}

Rect coverRectForScreen(const GfxRenderer& renderer, Rect content, const bool statsSleep = false) {
  // Keep room for both progress labels even before reading stats have loaded.
  const int progressHeight = progressBlockHeight(renderer);
  const int statsHeight = statsSleep ? std::max(kStatsFooterStreakIconSize, renderer.getLineHeight(UI_10_FONT_ID)) : 0;
  content.height = std::max(0, content.height - progressHeight - statsHeight);
  return CalibratedThemeLayout::fitCover(content, MinimalMetrics::homeCoverWidth,
                                         MinimalMetrics::values.homeCoverHeight, true);
}

Rect coverImageRectForFrame(const Rect& coverRect) {
  const int imageW = std::min(coverRect.width, MinimalMetrics::homeCoverImageWidth);
  const int imageH = std::min(coverRect.height, MinimalMetrics::homeCoverImageHeight);
  return Rect{coverRect.x + (coverRect.width - imageW) / 2, coverRect.y + (coverRect.height - imageH) / 2, imageW,
              imageH};
}

Rect fittedBitmapRect(const Bitmap& bitmap, const Rect& target) {
  if (bitmap.getWidth() <= 0 || bitmap.getHeight() <= 0 || target.width <= 0 || target.height <= 0) {
    return target;
  }

  const float widthScale = static_cast<float>(target.width) / static_cast<float>(bitmap.getWidth());
  const float heightScale = static_cast<float>(target.height) / static_cast<float>(bitmap.getHeight());
  const float scale = std::min(1.0f, std::min(widthScale, heightScale));
  const int drawnW = std::min(target.width, std::max(1, static_cast<int>(std::ceil(bitmap.getWidth() * scale))));
  const int drawnH = std::min(target.height, std::max(1, static_cast<int>(std::ceil(bitmap.getHeight() * scale))));
  return Rect{target.x + (target.width - drawnW) / 2, target.y + (target.height - drawnH) / 2, drawnW, drawnH};
}

std::string coverPathForImageRect(const RecentBook& book, const Rect& imageRect) {
  if (book.coverBmpPath.empty()) {
    return {};
  }

  if (FsHelpers::hasEpubExtension(book.path)) {
    return Epub(book.path, "/.crosspoint").getAdaptiveThumbBmpPath(imageRect.width, imageRect.height);
  }

  return UITheme::getCoverThumbPath(book.coverBmpPath, imageRect.width, imageRect.height, false);
}

uint8_t selectedQuoteIndex() {
  static bool initialized = false;
  static uint8_t index = 0;
  if (!initialized) {
    index = static_cast<uint8_t>((millis() / 137u) % (sizeof(kQuotes) / sizeof(kQuotes[0])));
    initialized = true;
  }
  return index;
}

int centeredRowY(const int rowY, const int rowHeight, const int contentHeight) {
  return rowY + std::max(0, rowHeight - contentHeight) / 2;
}

void drawProgressBlock(const GfxRenderer& renderer, const Rect& coverRect, const BookReadingStats* stats,
                       float progressPercent, const bool inverted, const bool home = false) {
  if ((stats == nullptr || stats->totalReadingSeconds == 0) && progressPercent < 0.0f) {
    return;
  }

  const int barW = coverRect.width;
  const int barX = coverRect.x;
  const int fontId = home ? uiScaledFontId(RoundedRaffMetrics::subtitleFontId) : UI_10_FONT_ID;
  const int barHeight = home ? RoundedRaffMetrics::values.popupProgressBarHeight : kProgressBarHeight;
  const int durationY = coverRect.y + coverRect.height + kProgressBlockGap;
  const int barY = durationY + renderer.getLineHeight(fontId) + kProgressBarGap;
  const bool textBlack = !inverted;

  if (stats != nullptr && stats->totalReadingSeconds > 0) {
    char duration[32];
    BookReadingStats::formatDuration(stats->totalReadingSeconds, duration, sizeof(duration));
    const auto visible = renderer.truncatedText(fontId, duration, barW);
    renderer.drawText(fontId, barX, durationY, visible.c_str(), textBlack);
  }

  if (progressPercent < 0.0f) {
    return;
  }

  const int progress = std::clamp(static_cast<int>(progressPercent + 0.5f), 0, 100);
  const int fillW = (barW * progress) / 100;
  if (inverted) {
    renderer.drawRect(barX, barY, barW, barHeight, false);
    if (fillW > 0) {
      renderer.fillRect(barX, barY, fillW, barHeight, false);
    }
  } else {
    renderer.fillRectDither(barX, barY, barW, barHeight, Color::LightGray);
    if (fillW > 0) {
      renderer.fillRectDither(barX, barY, fillW, barHeight, home ? Color::Black : Color::DarkGray);
    }
  }

  char progressLabel[12];
  snprintf(progressLabel, sizeof(progressLabel), "%d%%", progress);
  const int labelW = renderer.getTextWidth(fontId, progressLabel);
  renderer.drawText(fontId, barX + barW - labelW, barY + barHeight + kProgressLabelGap, progressLabel, textBlack);
}

void drawMissingBookCover(const GfxRenderer& renderer, const Rect& coverRect, const RecentBook& book, const bool home,
                          const int radius) {
  constexpr int commonBookCoverHeightRatio = 3;
  constexpr int commonBookCoverWidthRatio = 2;
  const int placeholderHeight =
      std::min(coverRect.height, (coverRect.width * commonBookCoverHeightRatio) / commonBookCoverWidthRatio);
  const Rect placeholderRect{coverRect.x, coverRect.y + (coverRect.height - placeholderHeight) / 2, coverRect.width,
                             placeholderHeight};

  renderer.fillRoundedRect(placeholderRect.x, placeholderRect.y, placeholderRect.width, placeholderRect.height, radius,
                           Color::White);
  renderer.drawRoundedRect(placeholderRect.x, placeholderRect.y, placeholderRect.width, placeholderRect.height, 1,
                           radius, true);

  const int dividerY = placeholderRect.y + placeholderRect.height / 3;
  renderer.drawLine(placeholderRect.x, dividerY, placeholderRect.x + placeholderRect.width - 1, dividerY, true);

  constexpr int iconSize = 32;
  drawLucideIcon(renderer, icon_book_open_32, placeholderRect.x + (placeholderRect.width - iconSize) / 2,
                 placeholderRect.y + (placeholderRect.height / 3 - iconSize) / 2);

  constexpr int textPadding = 16;
  constexpr int textVerticalPadding = 22;
  constexpr int titleAuthorGap = 28;
  const int textW = placeholderRect.width - textPadding * 2;
  const std::string& titleText = book.title.empty() ? book.path : book.title;
  const int titleFontId =
      renderer.filenameFontId(home ? uiScaledFontId(RoundedRaffMetrics::titleFontId) : uiScaleSpec().bodyFontId);
  const int authorFontId =
      renderer.filenameFontId(home ? uiScaledFontId(RoundedRaffMetrics::subtitleFontId) : uiScaleSpec().hintFontId);
  const auto titleWeight = home ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR;
  const int titleLineHeight = renderer.getLineHeight(titleFontId);
  const int authorLineHeight = renderer.getLineHeight(authorFontId);
  const bool hasAuthor = !book.author.empty();
  auto authorLines =
      hasAuthor ? renderer.wrappedText(authorFontId, book.author.c_str(), textW, 2) : std::vector<std::string>{};
  const int lowerAreaHeight = placeholderRect.y + placeholderRect.height - dividerY;
  const int authorBlockHeight = authorLineHeight * static_cast<int>(authorLines.size());
  const int authorGap = authorLines.empty() ? 0 : titleAuthorGap;
  const int availableTitleHeight = lowerAreaHeight - textVerticalPadding * 2 - authorBlockHeight - authorGap;
  const int maxTitleLines = std::clamp(availableTitleHeight / titleLineHeight, 1, 4);
  auto titleLines = renderer.wrappedText(titleFontId, titleText.c_str(), textW, maxTitleLines, titleWeight);

  const int titleBlockHeight = titleLineHeight * static_cast<int>(titleLines.size());
  const int totalTextHeight = titleBlockHeight + authorBlockHeight + authorGap;
  int textY = dividerY + std::max(textVerticalPadding, (lowerAreaHeight - totalTextHeight) / 2);

  for (const auto& line : titleLines) {
    if (textY + titleLineHeight > placeholderRect.y + placeholderRect.height) break;
    const int lineW = renderer.getTextWidth(titleFontId, line.c_str(), titleWeight);
    renderer.drawText(titleFontId, placeholderRect.x + (placeholderRect.width - lineW) / 2, textY, line.c_str(), true,
                      titleWeight);
    textY += titleLineHeight;
  }

  if (!authorLines.empty()) {
    textY += titleAuthorGap;
    for (const auto& line : authorLines) {
      if (textY + authorLineHeight > placeholderRect.y + placeholderRect.height) break;
      const int lineW = renderer.getTextWidth(authorFontId, line.c_str());
      renderer.drawText(authorFontId, placeholderRect.x + (placeholderRect.width - lineW) / 2, textY, line.c_str());
      textY += authorLineHeight;
    }
  }
}

void drawBookCover(const GfxRenderer& renderer, const Rect& coverRect, const RecentBook& book,
                   const Color backgroundColor, const bool home = false) {
  const int radius = home ? RoundedRaffMetrics::coverRadius : kCoverCornerRadius;
  bool hasCover = false;
  if (!book.coverBmpPath.empty()) {
    const Rect imageRect = coverImageRectForFrame(coverRect);
    const std::string coverBmpPath = coverPathForImageRect(book, imageRect);
    if (!coverBmpPath.empty() && Storage.exists(coverBmpPath.c_str())) {
      FsFile file;
      if (Storage.openFileForRead("HOME", coverBmpPath, file)) {
        Bitmap bitmap(file);
        if (bitmap.parseHeaders() == BmpReaderError::Ok) {
          const Rect bitmapRect = fittedBitmapRect(bitmap, imageRect);
          renderer.fillRoundedRect(coverRect.x, coverRect.y, coverRect.width, coverRect.height, radius,
                                   backgroundColor);
          renderer.fillRoundedRect(bitmapRect.x, bitmapRect.y, bitmapRect.width, bitmapRect.height, radius,
                                   Color::White);
          renderer.drawBitmap(bitmap, bitmapRect.x, bitmapRect.y, bitmapRect.width, bitmapRect.height);
          renderer.maskRoundedRectOutsideCorners(bitmapRect.x, bitmapRect.y, bitmapRect.width, bitmapRect.height,
                                                 radius, backgroundColor);
          renderer.drawRoundedRect(bitmapRect.x, bitmapRect.y, bitmapRect.width, bitmapRect.height, 1, radius, true);
          hasCover = true;
        }
        file.close();
      }
    }
  }

  if (!hasCover) {
    drawMissingBookCover(renderer, coverRect, book, home, radius);
  }
}
}  // namespace

void MinimalTheme::setHomeButtonHintSelection(const int selectedIndex) { homeButtonHintSelection = selectedIndex; }

void MinimalTheme::drawButtonHints(GfxRenderer& renderer, const char* btn1, const char* btn2, const char* btn3,
                                   const char* btn4, const bool allowInvertedText, const bool overPage) const {
  // RoundedRaff hint bar; Home's rocker navigation shades the selected key (set just before this call).
  const int selectedIndex = homeButtonHintSelection;
  homeButtonHintSelection = -1;
  drawHintBar(renderer, btn1, btn2, btn3, btn4, allowInvertedText, selectedIndex, overPage);
}

Rect MinimalTheme::getHomeCoverRect(const GfxRenderer& renderer) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const auto safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  const int top = metrics.homeTopPadding + UITheme::getHeaderRect(renderer, 0).y - metrics.topPadding;
  const auto content =
      CalibratedThemeLayout::content(renderer, Rect{safe.x, top, safe.width, metrics.homeCoverTileHeight}, true);
  return coverImageRectForFrame(coverRectForScreen(renderer, content));
}

Rect MinimalTheme::getSleepCoverRect(const GfxRenderer& renderer, const bool statsSleep) {
  const auto content = CalibratedThemeLayout::sleep(renderer, MinimalMetrics::values.homeTopPadding);
  return coverImageRectForFrame(coverRectForScreen(renderer, content, statsSleep));
}

void MinimalTheme::drawRecentBookCover(GfxRenderer& renderer, Rect rect, const std::vector<RecentBook>& recentBooks,
                                       int selectorIndex, bool& coverRendered, bool& coverBufferStored,
                                       bool& bufferRestored, const std::function<bool()>& storeCoverBuffer,
                                       const BookReadingStats* stats, float progressPercent,
                                       const GlobalReadingStats* globalStats, const char* currentChapterTitle) const {
  (void)selectorIndex;
  (void)bufferRestored;
  (void)globalStats;
  (void)currentChapterTitle;

  const Rect content = CalibratedThemeLayout::content(renderer, rect, true);
  const Rect coverRect = coverRectForScreen(renderer, content);
  if (coverRect.width <= 0 || coverRect.height <= 0) return;
  if (recentBooks.empty()) {
    renderer.drawRoundedRect(coverRect.x, coverRect.y, coverRect.width, coverRect.height, 1,
                             RoundedRaffMetrics::coverRadius, true);

    const MinimalQuote& quote = kQuotes[selectedQuoteIndex()];
    constexpr int quotePadding = 18;
    const int textW = coverRect.width - quotePadding * 2;
    const int authorY = coverRect.y + coverRect.height - std::min(110, coverRect.height / 5);
    int lineY = coverRect.y + std::min(88, coverRect.height / 6);
    const int quoteFontId = uiScaledFontId(RoundedRaffMetrics::titleFontId);
    const int authorFontId = uiScaledFontId(RoundedRaffMetrics::subtitleFontId);
    const int lineH = renderer.getLineHeight(quoteFontId);
    const int maxLines = std::max(0, std::min(6, (authorY - lineY - lineH) / lineH));
    auto lines =
        maxLines > 0 ? renderer.wrappedText(quoteFontId, quote.text, textW, maxLines) : std::vector<std::string>{};
    for (const auto& line : lines) {
      renderer.drawText(quoteFontId, coverRect.x + quotePadding, lineY, line.c_str());
      lineY += lineH;
    }

    const auto author = renderer.truncatedText(authorFontId, quote.author, textW, EpdFontFamily::ITALIC);
    const int authorW = renderer.getTextWidth(authorFontId, author.c_str(), EpdFontFamily::ITALIC);
    renderer.drawText(authorFontId, coverRect.x + coverRect.width - quotePadding - authorW, authorY, author.c_str(),
                      true, EpdFontFamily::ITALIC);
    coverRendered = false;
    coverBufferStored = false;
    return;
  }

  if (!coverRendered) {
    drawBookCover(renderer, coverRect, recentBooks[0], Color::White, true);
    coverBufferStored = storeCoverBuffer();
    coverRendered = coverBufferStored;
  }

  drawProgressBlock(renderer, coverRect, stats, progressPercent, false, true);
}

void MinimalTheme::drawSleepScreen(const GfxRenderer& renderer, const RecentBook& book, const BookReadingStats* stats,
                                   const float progressPercent, const bool inverted) const {
  renderer.clearScreen(inverted ? 0xFF : 0x00);

  const Rect contentRect = CalibratedThemeLayout::sleep(renderer, MinimalMetrics::values.homeTopPadding);
  const Rect coverRect = coverRectForScreen(renderer, contentRect);
  if (coverRect.width <= 0 || coverRect.height <= 0) return;
  drawBookCover(renderer, coverRect, book, inverted ? Color::White : Color::Black);
  drawProgressBlock(renderer, coverRect, stats, progressPercent, !inverted);
}

void MinimalTheme::drawStatsSleepScreen(const GfxRenderer& renderer, const RecentBook& book,
                                        const BookReadingStats* stats, const GlobalReadingStats* globalStats,
                                        const float progressPercent, const bool inverted) const {
  renderer.clearScreen(inverted ? 0xFF : 0x00);
  const Rect content = CalibratedThemeLayout::sleep(renderer, MinimalMetrics::values.homeTopPadding);
  const bool showStats = globalStats != nullptr;
  const Rect coverRect = coverRectForScreen(renderer, content, showStats);
  if (coverRect.width <= 0 || coverRect.height <= 0) return;
  drawBookCover(renderer, coverRect, book, inverted ? Color::White : Color::Black);
  drawProgressBlock(renderer, coverRect, stats, progressPercent, !inverted);
  if (showStats) drawStatsOverlay(renderer, *globalStats, coverRect, inverted);
}

void MinimalTheme::drawButtonMenu(GfxRenderer& renderer, Rect, int buttonCount, int selectedIndex,
                                  const std::function<const char*(int index)>& buttonLabel,
                                  const std::function<UIIcon(int index)>&) const {
  if (buttonCount <= 0) return;
  const auto safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  const auto& style = RoundedRaffMetrics::values;
  const int panelW = std::min(kMenuPanelWidth, safe.width - 2 * style.popupMarginX);
  const int panelH =
      std::min(safe.height, buttonCount * (getMenuRowHeight(renderer) + style.menuSpacing) + 2 * style.popupMarginY);
  const int panelX = safe.x + (safe.width - panelW) / 2;
  const int panelY = safe.y + (safe.height - panelH) / 2;
  renderer.drawRoundedRect(panelX, panelY, panelW, panelH, style.popupFrameThickness, style.popupCornerRadius, true);
  drawHomeMenuRows(renderer, Rect{panelX, panelY + style.popupMarginY, panelW, panelH - 2 * style.popupMarginY},
                   buttonCount, selectedIndex, buttonLabel, true);
}
