#include "ReleaseNotesActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "CrossPointState.h"
#include "MappedInputManager.h"
#include "activities/ActivityManager.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "fontIds.h"

namespace {
constexpr int MAX_LINES_PER_PARAGRAPH = 30;
constexpr int PATH_BOX_PADDING = 12;  // Left/right space between the menu path box and its text
constexpr int PATH_BOX_VPAD = 10;     // Top/bottom space inside the menu path box
constexpr int PATH_BOX_MARGIN = 8;    // Space between the box and the text around it
constexpr char PATH_SEPARATOR[] = " > ";
}  // namespace

ReleaseNotesActivity::ReleaseNotesActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const Mode mode)
    : Activity("ReleaseNotes", renderer, mappedInput), mode(mode) {}

Rect ReleaseNotesActivity::headerRect() const {
  // Keep the header beside the button hints, which sit on a side edge in landscape.
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  return UITheme::getHeaderRect(renderer, UITheme::getInstance().getMetrics().headerHeight, safe);
}

void ReleaseNotesActivity::onEnter() {
  Activity::onEnter();
  if (mode == Mode::FirstRun) activityManager.markReleaseNotesShown();
  page = 0;
  layout();
  requestUpdate();
}

void ReleaseNotesActivity::onExit() {
  markSeen();
  Activity::onExit();
}

void ReleaseNotesActivity::markSeen() {
  if (mode != Mode::FirstRun || seenMarked) return;
  seenMarked = true;
  if (APP_STATE.releaseNotesSeen >= RELEASE_NOTES_REVISION) return;
  APP_STATE.releaseNotesSeen = RELEASE_NOTES_REVISION;
  if (!APP_STATE.saveToFile()) LOG_ERR("NOTES", "Could not save release notes state");
}

void ReleaseNotesActivity::addGap(const int height) {
  if (height > 0) lines.push_back({std::string(), LineKind::Gap, static_cast<uint16_t>(height), false});
}

void ReleaseNotesActivity::addWrapped(const char* text, const LineKind kind, const int fontId, const int width,
                                      const EpdFontFamily::Style style) {
  if (!text) return;
  const uint16_t height = static_cast<uint16_t>(renderer.getLineHeight(fontId));
  const char* segment = text;
  while (true) {
    const char* end = std::strchr(segment, '\n');
    const std::string paragraph = end ? std::string(segment, end - segment) : std::string(segment);
    if (paragraph.empty()) {
      lines.push_back({std::string(), kind, height, false});
    } else {
      // Move wrapped strings into layout without copying their text.
      for (auto& wrapped : renderer.wrappedText(fontId, paragraph.c_str(), width, MAX_LINES_PER_PARAGRAPH, style)) {
        // cppcheck-suppress useStlAlgorithm
        lines.push_back({std::move(wrapped), kind, height, false});
      }
    }
    if (!end) break;
    segment = end + 1;
  }
}

void ReleaseNotesActivity::addItem(const char* title, const char* body, const StrId* path, const uint8_t pathLength,
                                   const char* literal, const int width) {
  const size_t first = lines.size();
  addWrapped(title, LineKind::Title, UI_10_FONT_ID, width, EpdFontFamily::BOLD);
  if (first < lines.size()) lines[first].startsItem = true;
  addWrapped(body, LineKind::Body, UI_10_FONT_ID, width, EpdFontFamily::REGULAR);
  if (path && pathLength > 0) {
    std::string joined;
    for (uint8_t i = 0; i < pathLength; ++i) {
      if (i > 0) joined += PATH_SEPARATOR;
      joined += I18N.get(path[i]);
    }
    addGap(PATH_BOX_MARGIN + PATH_BOX_VPAD);
    addWrapped(joined.c_str(), LineKind::Path, UI_10_FONT_ID, width - PATH_BOX_PADDING * 2, EpdFontFamily::REGULAR);
    addGap(PATH_BOX_VPAD + PATH_BOX_MARGIN);
  }
  addWrapped(literal, LineKind::Body, UI_10_FONT_ID, width, EpdFontFamily::REGULAR);
  addGap(renderer.getLineHeight(UI_10_FONT_ID) / 2);
}

// Builds every wrapped line and the page breaks once per enter or orientation change;
// render() only draws the slice for the current page.
void ReleaseNotesActivity::layout() {
  lines.clear();
  pageStarts.clear();
  layoutWidth = renderer.getScreenWidth();
  layoutHeight = renderer.getScreenHeight();
  layoutOrientation = renderer.getOrientation();

  const auto& metrics = UITheme::getInstance().getMetrics();
  const int lineHeight = renderer.getLineHeight(UI_10_FONT_ID);
  // Button hints sit on the bottom edge in portrait but on a side edge in landscape.
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  contentX = safe.x + metrics.contentSidePadding;
  contentWidth = std::max(1, safe.width - 2 * metrics.contentSidePadding);
  const int width = contentWidth;

  const Rect header = headerRect();
  bodyTop = header.y + header.height + metrics.verticalSpacing;
  bodyBottom = safe.y + safe.height - metrics.verticalSpacing;
  bodyBottom -= lineHeight + metrics.verticalSpacing;  // Reserved row for the page indicator.

  lines.reserve(48);
  for (size_t i = 0; i < RELEASE_NOTES_COUNT; ++i) {
    const ReleaseNoteItem& item = RELEASE_NOTES[i];
    addItem(I18N.get(item.title), item.body == StrId::_COUNT ? nullptr : I18N.get(item.body), item.path,
            item.pathLength, item.literal, width);
  }

  const int available = bodyBottom - bodyTop;
  const size_t count = lines.size();
  size_t i = 0;
  while (i < count) {
    while (i < count && lines[i].kind == LineKind::Gap) ++i;  // Pages never start with spacing.
    if (i >= count) break;
    const size_t start = i;
    int used = 0;
    while (i < count && used + lines[i].height <= available) used += lines[i++].height;
    if (i == start) ++i;  // A line taller than the page still gets its own page.
    size_t afterGaps = i;
    while (afterGaps < count && lines[afterGaps].kind == LineKind::Gap) ++afterGaps;
    if (afterGaps > i && (afterGaps >= count || lines[afterGaps].startsItem)) {
      i = afterGaps;  // Only an item's trailing spacing overflowed; the item itself fits.
    } else if (i < count && !lines[i].startsItem) {
      // Mid-item break: move the whole item to the next page when it fits on one page.
      size_t itemStart = i - 1;
      while (itemStart > start && !lines[itemStart].startsItem) --itemStart;
      int itemHeight = 0;
      for (size_t k = itemStart; k < count && (k == itemStart || !lines[k].startsItem); ++k)
        itemHeight += lines[k].height;
      if (itemStart > start && lines[itemStart].startsItem && itemHeight <= available) {
        i = itemStart;
      } else if (i - 1 > start && lines[i - 1].kind == LineKind::Title) {
        --i;  // At least keep a title with its body.
      }
    }
    pageStarts.push_back(static_cast<uint16_t>(start));
  }
  if (pageStarts.empty()) pageStarts.push_back(0);
  page = std::min(page, static_cast<int>(pageStarts.size()) - 1);
}

void ReleaseNotesActivity::nextPage() {
  if (page + 1 >= static_cast<int>(pageStarts.size())) return;
  ++page;
  requestUpdate();
}

void ReleaseNotesActivity::previousPage() {
  if (page <= 0) return;
  --page;
  requestUpdate();
}

void ReleaseNotesActivity::close() { finish(); }

void ReleaseNotesActivity::loop() {
  if (renderer.getScreenWidth() != layoutWidth || renderer.getScreenHeight() != layoutHeight ||
      renderer.getOrientation() != layoutOrientation) {
    {
      RenderLock lock(*this);
      layout();
    }
    requestUpdate();
  }

  buttonNavigator.onNextRelease([this] { nextPage(); });
  buttonNavigator.onPreviousRelease([this] { previousPage(); });

  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    close();
  }
}

void ReleaseNotesActivity::render(RenderLock&&) {
  renderer.clearScreen();

  const int x = contentX;

  char version[16];
  snprintf(version, sizeof(version), "%s", RELEASE_NOTES_VERSION);
  const char* title = mode == Mode::FirstRun ? tr(STR_WHATS_NEW) : tr(STR_RELEASE_NOTES);
  const Rect header = headerRect();
  GUI.drawHeader(renderer, header, title, version);

  const size_t first = pageStarts[page];
  const size_t last = page + 1 < static_cast<int>(pageStarts.size()) ? pageStarts[page + 1] : lines.size();
  int y = bodyTop;
  int boxTop = -1;
  int boxBottom = -1;
  const auto closeBox = [&] {
    if (boxTop >= 0) renderer.drawRect(x, boxTop, contentWidth, boxBottom + PATH_BOX_VPAD - boxTop);
    boxTop = -1;
  };
  for (size_t i = first; i < last; ++i) {
    const Line& line = lines[i];
    if (line.kind != LineKind::Path) closeBox();
    switch (line.kind) {
      case LineKind::Title:
        renderer.drawText(UI_10_FONT_ID, x, y, line.text.c_str(), true, EpdFontFamily::BOLD);
        break;
      case LineKind::Body:
        renderer.drawText(UI_10_FONT_ID, x, y, line.text.c_str());
        break;
      case LineKind::Path:
        if (boxTop < 0) boxTop = y - PATH_BOX_VPAD;
        boxBottom = y + line.height;
        renderer.drawText(UI_10_FONT_ID, x + PATH_BOX_PADDING, y, line.text.c_str());
        break;
      case LineKind::Gap:
        break;
    }
    y += line.height;
  }
  closeBox();

  const int footerY = bodyBottom;
  if (pageStarts.size() > 1) {
    char indicator[32];
    snprintf(indicator, sizeof(indicator), tr(STR_SYNC_PAGE_TOTAL_FORMAT), page + 1,
             static_cast<int>(pageStarts.size()));
    const int width = renderer.getTextWidth(UI_10_FONT_ID, indicator);
    renderer.drawText(UI_10_FONT_ID, x + contentWidth - width, footerY, indicator);
  }

  const auto hints = mappedInput.mapLabels(
      mappedInput.withBackArrow(mode == Mode::FirstRun ? tr(STR_DONE) : tr(STR_BACK)), nullptr, nullptr, nullptr);
  GUI.drawButtonHints(renderer, hints.btn1, hints.btn2, hints.btn3, hints.btn4);

  renderer.displayBuffer();
}
