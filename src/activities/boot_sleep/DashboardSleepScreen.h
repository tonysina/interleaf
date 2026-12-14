#pragma once

#include "components/themes/BaseTheme.h"

class GfxRenderer;
struct BookReadingStats;
struct GlobalReadingStats;
struct RecentBook;

// The Dashboard sleep screen (Sleep Screen > Dashboard): cover, book stats, title and reading footer. It was the
// Dashboard theme's Home layout; the theme is gone, the sleep screen stays.
namespace DashboardSleepScreen {
// Where the cover goes; SleepCoverAssets sizes the cached cover to it.
Rect coverRect(const GfxRenderer& renderer);
void draw(const GfxRenderer& renderer, const RecentBook& book, const BookReadingStats* stats,
          const GlobalReadingStats* globalStats, float progressPercent = -1.0f,
          const char* currentChapterTitle = nullptr, bool inverted = false);
}  // namespace DashboardSleepScreen
