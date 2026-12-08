#include "StatusBarSettingsActivity.h"

#include <GfxRenderer.h>
#include <HalClock.h>
#include <I18n.h>

#include <algorithm>
#include <array>
#include <iterator>
#include <string>
#include <vector>

#include "CrossPointSettings.h"
#include "MappedInputManager.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "components/UiAppHelpers.h"
#include "fontIds.h"
#include "util/SettingValue.h"

namespace fui = freeink::ui;

namespace {
enum BarItem {
  SLOT_LEFT_1,
  SLOT_LEFT_2,
  SLOT_LEFT_3,
  SLOT_CENTER,
  SLOT_RIGHT_1,
  SLOT_RIGHT_2,
  SLOT_RIGHT_3,
  BATTERY_STYLE,
  PERCENTAGE_FORMAT,
  PROGRESS_BAR,
  PROGRESS_BAR_THICKNESS,
  HIDE_BAR,
  CENTER_ITEMS,
  SEPARATOR,
};

// The display (UI header) bar has three slots, then its own option rows.
constexpr int DISPLAY_BATTERY_ROW = 3;
constexpr int DISPLAY_TEXT_SIZE_ROW = 4;
constexpr int ROOT_TEXT_SIZE_ROW = 3;

constexpr ReaderStatusBarItem pickerItems[] = {
    ReaderStatusBarItem::Clock,
    ReaderStatusBarItem::Date,
    ReaderStatusBarItem::Battery,
    ReaderStatusBarItem::TimeLeftBook,
    ReaderStatusBarItem::TimeLeftChapter,
    ReaderStatusBarItem::ChapterPageCount,
    ReaderStatusBarItem::BookPageCount,
    ReaderStatusBarItem::StablePageNumber,
    ReaderStatusBarItem::BookProgressPercentage,
    ReaderStatusBarItem::ChapterProgressPercentage,
    ReaderStatusBarItem::TitleBook,
    ReaderStatusBarItem::TitleChapter,
    ReaderStatusBarItem::Empty,
};

std::string itemLabel(const ReaderStatusBarItem item) {
  switch (item) {
    case ReaderStatusBarItem::Date:
      return tr(STR_DATE);
    case ReaderStatusBarItem::Clock:
      return tr(STR_STATUS_BAR_CLOCK);
    case ReaderStatusBarItem::Battery:
      return tr(STR_BATTERY);
    case ReaderStatusBarItem::TimeLeftBook:
      return std::string(tr(STR_TIME_LEFT)) + " (" + tr(STR_BOOK) + ")";
    case ReaderStatusBarItem::TimeLeftChapter:
      return std::string(tr(STR_TIME_LEFT)) + " (" + tr(STR_CHAPTER) + ")";
    case ReaderStatusBarItem::ChapterPageCount:
      return tr(STR_CHAPTER_PAGE_COUNT);
    case ReaderStatusBarItem::BookPageCount:
      return tr(STR_BOOK_PAGE_COUNT);
    case ReaderStatusBarItem::StablePageNumber:
      return tr(STR_STABLE_PAGE_NUMBERS);
    case ReaderStatusBarItem::BookProgressPercentage:
      return tr(STR_BOOK_PROGRESS_PERCENTAGE);
    case ReaderStatusBarItem::ChapterProgressPercentage:
      return tr(STR_CHAPTER_PROGRESS_PERCENTAGE);
    case ReaderStatusBarItem::TitleBook:
      return std::string(tr(STR_TITLE)) + " (" + tr(STR_BOOK) + ")";
    case ReaderStatusBarItem::TitleChapter:
      return std::string(tr(STR_TITLE)) + " (" + tr(STR_CHAPTER) + ")";
    default:
      return tr(STR_STATUS_BAR_EMPTY);
  }
}

const char* xtcModeLabel(const uint8_t mode) {
  switch (mode) {
    case CrossPointSettings::XTC_STATUS_BAR_BOTTOM:
      return tr(STR_BOTTOM);
    case CrossPointSettings::XTC_STATUS_BAR_TOP:
      return tr(STR_TOP);
    case CrossPointSettings::XTC_STATUS_BAR_BOTH:
      return tr(STR_STATUS_BAR_BOTH);
    default:
      return tr(STR_HIDE);
  }
}

const char* progressModeLabel(const uint8_t mode) {
  switch (mode) {
    case CrossPointSettings::BOOK_PROGRESS:
      return tr(STR_BOOK);
    case CrossPointSettings::CHAPTER_PROGRESS:
      return tr(STR_CHAPTER);
    default:
      return tr(STR_HIDE);
  }
}

const char* thicknessLabel(const uint8_t thickness) {
  switch (thickness) {
    case CrossPointSettings::PROGRESS_BAR_THIN:
      return tr(STR_PROGRESS_BAR_THIN);
    case CrossPointSettings::PROGRESS_BAR_THICK:
      return tr(STR_PROGRESS_BAR_THICK);
    default:
      return tr(STR_PROGRESS_BAR_MEDIUM);
  }
}

constexpr StrId xtcModeNames[] = {StrId::STR_HIDE, StrId::STR_BOTTOM, StrId::STR_TOP, StrId::STR_STATUS_BAR_BOTH};
constexpr StrId progressModeNames[] = {StrId::STR_HIDE, StrId::STR_BOOK, StrId::STR_CHAPTER};
constexpr uint8_t progressModeValues[] = {CrossPointSettings::HIDE_PROGRESS, CrossPointSettings::BOOK_PROGRESS,
                                          CrossPointSettings::CHAPTER_PROGRESS};
constexpr StrId thicknessNames[] = {StrId::STR_PROGRESS_BAR_THIN, StrId::STR_PROGRESS_BAR_MEDIUM,
                                    StrId::STR_PROGRESS_BAR_THICK};
constexpr StrId textSizeNames[] = {StrId::STR_SMALL, StrId::STR_MEDIUM, StrId::STR_LARGE};
constexpr StrId rootLabels[] = {StrId::STR_TOP_STATUS_BAR, StrId::STR_BOTTOM_STATUS_BAR, StrId::STR_XTC_STATUS_BAR,
                                StrId::STR_STATUS_BAR_TEXT_SIZE};

constexpr StrId batteryStyleNames[] = {StrId::STR_BATTERY_ICON_AND_PERCENT, StrId::STR_BATTERY_ICON_ONLY,
                                       StrId::STR_BATTERY_PERCENT_ONLY};

const char* batteryStyleLabel(const ReaderStatusBarBatteryStyle style) {
  const auto index = static_cast<size_t>(style);
  return I18N.get(batteryStyleNames[index < std::size(batteryStyleNames) ? index : 0]);
}

const StrId percentageFormatNames[] = {StrId::STR_PERCENTAGE_FORMAT_WHOLE, StrId::STR_PERCENTAGE_FORMAT_ONE_DECIMAL,
                                       StrId::STR_PERCENTAGE_FORMAT_TWO_DECIMALS};
}  // namespace

void StatusBarSettingsActivity::onEnter() {
  Activity::onEnter();
  view = displayContext ? View::Top : View::Root;
  selectedIndex = 0;
  topIndex = 0;
  visibleRows = 1;
  listNav.reset();
  uiReady = false;
  refreshItemCount();
  applySharedUiTheme(app, uiTarget);
  app.on(ACTION_ROW, &StatusBarSettingsActivity::onRowEvent, this);
  app.setScreen(&StatusBarSettingsActivity::settingsScreen, this);
  requestUpdate();
}

void StatusBarSettingsActivity::onExit() { Activity::onExit(); }

bool StatusBarSettingsActivity::handleHomeGesture() {
  if (mappedInput.wasBottomEdgeUpSwipe()) {
    onGoHome();
  } else {
    goBack();
  }
  return true;
}

void StatusBarSettingsActivity::goBack() {
  if (displayContext || view == View::Root) {
    finishAfterBackPress();
  } else {
    view = View::Root;
    selectedIndex = 0;
    topIndex = 0;
    listNav.reset();
    refreshItemCount();
    requestUpdate();
  }
}

ReaderStatusBarPosition StatusBarSettingsActivity::selectedPosition() const {
  return view == View::Top ? ReaderStatusBarPosition::Top : ReaderStatusBarPosition::Bottom;
}

void StatusBarSettingsActivity::refreshItemCount() {
  visibleItemCount = displayContext ? DISPLAY_TEXT_SIZE_ROW + 1
                     : view == View::Root
                         ? ROOT_TEXT_SIZE_ROW + 1
                         : (SETTINGS.readerStatusBar(selectedPosition()).centered ? SEPARATOR : CENTER_ITEMS) + 1;
  selectedIndex = std::clamp(selectedIndex, 0, visibleItemCount - 1);
}

int StatusBarSettingsActivity::previewHeight() const {
  if (view == View::Root || (!displayContext && SETTINGS.readerStatusBar(selectedPosition()).hidden)) return 0;
  const auto& metrics = UITheme::getInstance().getMetrics();
  return renderer.getLineHeight(UI_10_FONT_ID) + 18 +
         (displayContext ? UITheme::getDisplayStatusBarTextHeight(renderer) + ReaderStatusBarConfig::TOP_TEXT_INSET
                         : UITheme::getReaderStatusBarHeight(selectedPosition(), renderer)) +
         metrics.verticalSpacing;
}

int StatusBarSettingsActivity::topPreviewOriginY() const { return UITheme::getTopStatusBarY(renderer); }

Rect StatusBarSettingsActivity::settingsHeaderRect() const {
  const auto safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  Rect header = TouchHeaderBackButton::headerRect(renderer, mappedInput, safe);
  if (view == View::Top) header.y = topPreviewOriginY() + previewHeight();
  return header;
}

void StatusBarSettingsActivity::loop() {
  if (optionPopup.handleInput(mappedInput, [this] { requestUpdate(); })) return;
  if (TouchHeaderBackButton::wasTapped(mappedInput, settingsHeaderRect())) {
    goBack();
    return;
  }
  if (uiReady) {
    const fui::InputSnapshot snap = touchSnapshotFrom(mappedInput);
    if (snap.touchPressed || snap.touchReleased) {
      const auto event = app.route(snap);
      if (app.invalidated()) requestUpdate();
      if (event) return;
    }
  }
  if (mappedInput.hasTouch()) {
    const auto swipe = mappedInput.wasSwipe();
    if (swipe == MappedInputManager::SwipeDir::Up || swipe == MappedInputManager::SwipeDir::Down) {
      const int delta = swipe == MappedInputManager::SwipeDir::Up ? visibleRows : -visibleRows;
      const int next = scrollListBy(topIndex, delta, visibleRows, visibleItemCount);
      if (next != topIndex) {
        topIndex = next;
        requestUpdate();
      }
      return;
    }
  }
  if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
    goBack();
    return;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    handleSelection();
    requestUpdate();
    return;
  }
  if (const int direction = settingValueDirection(mappedInput); direction && hasValueRow()) {
    openOptionPicker(direction);
    return;
  }
  const auto move = [this](const int next) {
    selectedIndex = next;
    topIndex = followListSelection(selectedIndex, topIndex, visibleRows, visibleItemCount);
    requestUpdate();
  };
  buttonNavigator.onNext(
      [&](const bool repeat) { move(ButtonNavigator::nextIndex(selectedIndex, visibleItemCount, repeat)); });
  buttonNavigator.onPrevious(
      [&](const bool repeat) { move(ButtonNavigator::previousIndex(selectedIndex, visibleItemCount, repeat)); });
}

void StatusBarSettingsActivity::handleSelection() {
  if (!displayContext && view == View::Root && selectedIndex < 2) {
    view = selectedIndex == 0 ? View::Top : View::Bottom;
    selectedIndex = 0;
    topIndex = 0;
    listNav.reset();
    refreshItemCount();
    requestUpdate();
    return;
  }
  openOptionPicker();
}

bool StatusBarSettingsActivity::hasValueRow() const {
  return displayContext || view != View::Root || selectedIndex >= 2;
}

bool StatusBarSettingsActivity::hasToggleRow() const {
  return !displayContext && view != View::Root && (selectedIndex == HIDE_BAR || selectedIndex == CENTER_ITEMS);
}

void StatusBarSettingsActivity::openOptionPicker(const int direction) {
  const auto choose = [this, direction](const StrId title, const StrId* names, const int count, const int current,
                                        const auto& apply) {
    if (direction) {
      const int next = stepSettingValue(current, direction, 0, count - 1);
      if (next != current) apply(next);
    } else {
      optionPopup.show(title, names, count, current, apply);
      requestUpdate();
    }
  };
  const auto position = selectedPosition();
  const int item = selectedIndex;
  const auto config = SETTINGS.readerStatusBar(position);
  const auto refresh = [this] {
    SETTINGS.saveToFile();
    refreshItemCount();
    listNav.requestSelection(selectedIndex);
    requestUpdate();
  };
  if ((displayContext && item == DISPLAY_TEXT_SIZE_ROW) ||
      (!displayContext && view == View::Root && item == ROOT_TEXT_SIZE_ROW)) {
    auto* size = displayContext ? &SETTINGS.displayStatusBarTextSize : &SETTINGS.statusBarTextSize;
    choose(StrId::STR_STATUS_BAR_TEXT_SIZE, textSizeNames, std::size(textSizeNames), *size,
           [size, refresh](const int next) {
             *size = static_cast<uint8_t>(next);
             refresh();
           });
    return;
  }
  if (view == View::Root) {
    choose(StrId::STR_XTC_STATUS_BAR, xtcModeNames, std::size(xtcModeNames), SETTINGS.xtcStatusBarMode,
           [refresh](const int next) {
             if (SETTINGS.xtcStatusBarMode != next) SETTINGS.legacyXtcTopUsesBottom = 0;
             SETTINGS.xtcStatusBarMode = static_cast<uint8_t>(next);
             refresh();
           });
    return;
  }
  if (displayContext ? item == DISPLAY_BATTERY_ROW : item == BATTERY_STYLE) {
    const auto current = displayContext ? SETTINGS.displayStatusBar.batteryStyle : config.batteryStyle;
    choose(StrId::STR_BATTERY, batteryStyleNames, std::size(batteryStyleNames), static_cast<int>(current),
           [this, position, refresh](const int next) {
             const auto style = static_cast<ReaderStatusBarBatteryStyle>(next);
             if (displayContext) {
               SETTINGS.displayStatusBar.batteryStyle = style;
             } else {
               auto updated = SETTINGS.readerStatusBar(position);
               updated.batteryStyle = style;
               SETTINGS.setReaderStatusBar(position, updated);
             }
             refresh();
           });
    return;
  }
  if (hasToggleRow()) {
    auto updated = config;
    auto& value = item == HIDE_BAR ? updated.hidden : updated.centered;
    const bool next = direction ? stepSettingValue(value, direction, 0, 1) != 0 : !value;
    if (next == value) return;
    value = next;
    SETTINGS.setReaderStatusBar(position, updated);
    refresh();
    return;
  }
  if (!displayContext && item == SEPARATOR) {
    const int current = static_cast<int>(config.separator);
    const int count = static_cast<int>(ReaderStatusBarSeparator::Count);
    const auto apply = [position, refresh](const int next) {
      auto updated = SETTINGS.readerStatusBar(position);
      updated.separator = static_cast<ReaderStatusBarSeparator>(next);
      SETTINGS.setReaderStatusBar(position, updated);
      refresh();
    };
    if (direction) {
      const int next = stepSettingValue(current, direction, 0, count - 1);
      if (next != current) apply(next);
    } else {
      std::vector<std::string> glyphs;
      glyphs.reserve(count);
      for (int i = 0; i < count; ++i) {
        glyphs.emplace_back(readerStatusBarSeparatorGlyph(static_cast<ReaderStatusBarSeparator>(i)));
      }
      optionPopup.show(StrId::STR_SEPARATOR, glyphs, current, apply);
      requestUpdate();
    }
    return;
  }
  if (item <= SLOT_RIGHT_3) {
    const auto current = displayContext ? SETTINGS.displayStatusBar.slots[item] : config.slots[item];
    std::array<ReaderStatusBarItem, std::size(pickerItems)> choices{};
    int count = 0;
    int currentIndex = 0;
    for (const auto choice : pickerItems) {
      if (displayContext && !validDisplayStatusBarItemValue(static_cast<int>(choice), halClock.isAvailable())) continue;
      if ((choice == ReaderStatusBarItem::Clock || choice == ReaderStatusBarItem::Date) && !halClock.isAvailable())
        continue;
      if (current == choice) currentIndex = count;
      choices[count++] = choice;
    }
    const auto apply = [this, position, item, refresh](const ReaderStatusBarItem next) {
      if (displayContext) {
        SETTINGS.displayStatusBar.slots[item] = next;
      } else {
        auto updated = SETTINGS.readerStatusBar(position);
        LOG_DBG("SBS", "%s slot %d = item %u", position == ReaderStatusBarPosition::Top ? "Top" : "Bottom", item,
                static_cast<unsigned>(next));
        updated.slots[item] = next;
        SETTINGS.setReaderStatusBar(position, updated);
      }
      refresh();
    };
    if (direction) {
      const int next = stepSettingValue(currentIndex, direction, 0, count - 1);
      if (next != currentIndex) apply(choices[next]);
    } else {
      std::vector<std::string> options;
      options.reserve(count);
      for (int i = 0; i < count; ++i) options.push_back(itemLabel(choices[i]));
      const StrId title = displayContext      ? StrId::STR_STATUS_BAR
                          : view == View::Top ? StrId::STR_TOP_STATUS_BAR
                                              : StrId::STR_BOTTOM_STATUS_BAR;
      optionPopup.show(title, options, currentIndex, [choices, apply](const int next) { apply(choices[next]); });
      requestUpdate();
    }
    return;
  }

  if (item == PERCENTAGE_FORMAT) {
    choose(StrId::STR_PERCENTAGE_FORMAT, percentageFormatNames, std::size(percentageFormatNames),
           config.percentageFormat, [position, refresh](const int next) {
             auto updated = SETTINGS.readerStatusBar(position);
             updated.percentageFormat = static_cast<uint8_t>(next);
             SETTINGS.setReaderStatusBar(position, updated);
             refresh();
           });
  } else if (item == PROGRESS_BAR) {
    const auto found = std::find(std::begin(progressModeValues), std::end(progressModeValues), config.progressBar);
    const int current = found == std::end(progressModeValues) ? 0 : found - std::begin(progressModeValues);
    choose(StrId::STR_PROGRESS_BAR, progressModeNames, std::size(progressModeNames), current,
           [position, refresh](const int next) {
             auto updated = SETTINGS.readerStatusBar(position);
             updated.progressBar = progressModeValues[next];
             SETTINGS.setReaderStatusBar(position, updated);
             refresh();
           });
  } else {
    choose(StrId::STR_PROGRESS_BAR_THICKNESS, thicknessNames, std::size(thicknessNames), config.progressBarThickness,
           [position, refresh](const int next) {
             auto updated = SETTINGS.readerStatusBar(position);
             updated.progressBarThickness = static_cast<uint8_t>(next);
             SETTINGS.setReaderStatusBar(position, updated);
             refresh();
           });
  }
}

void StatusBarSettingsActivity::settingsScreen(UiApp::ScreenType& screen, void* user) {
  static_cast<StatusBarSettingsActivity*>(user)->buildSettingsScreen(screen);
}

void StatusBarSettingsActivity::onRowEvent(const fui::ActionEvent& event, void* user) {
  auto* self = static_cast<StatusBarSettingsActivity*>(user);
  if (self->optionPopup.isActive() || event.value < 0 || event.value >= self->visibleItemCount) return;
  self->selectedIndex = event.value;
  self->app.clearTapFlash();
  self->handleSelection();
}

void StatusBarSettingsActivity::buildSettingsScreen(UiApp::ScreenType& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int pageWidth = renderer.getScreenWidth();
  const int pageHeight = renderer.getScreenHeight();
  const auto orientation = renderer.getOrientation();
  const bool landscape = orientation == GfxRenderer::Orientation::LandscapeClockwise ||
                         orientation == GfxRenderer::Orientation::LandscapeCounterClockwise;
  const int hintGutterWidth = landscape ? UITheme::getButtonHintsReserve(renderer) : 0;
  const int contentX = orientation == GfxRenderer::Orientation::LandscapeClockwise ? hintGutterWidth : 0;
  const int contentWidth = pageWidth - hintGutterWidth;
  const Rect header = settingsHeaderRect();
  const int contentTop = header.y + header.height + metrics.verticalSpacing;
  const int bottomPreviewHeight = view == View::Bottom ? previewHeight() : 0;
  const int contentHeight = pageHeight - contentTop - UITheme::getButtonHintsReserve(renderer) - bottomPreviewHeight -
                            metrics.verticalSpacing * 2;
  setUiContentMargin(
      screen, renderer,
      fui::Insets{static_cast<int16_t>(contentTop), static_cast<int16_t>(pageWidth - (contentX + contentWidth)),
                  static_cast<int16_t>(pageHeight - (contentTop + contentHeight)), static_cast<int16_t>(contentX)});

  const auto config = view == View::Root ? ReaderStatusBarConfig{} : SETTINGS.readerStatusBar(selectedPosition());
  std::vector<std::string> labels(visibleItemCount);
  std::vector<std::string> values(visibleItemCount);
  std::vector<fui::ListItem> items;
  items.reserve(visibleItemCount);
  for (int i = 0; i < visibleItemCount; ++i) {
    fui::ListItem row;
    row.actionValue = static_cast<int16_t>(i);
    if (displayContext && i == DISPLAY_TEXT_SIZE_ROW) {
      row.label = tr(STR_STATUS_BAR_TEXT_SIZE);
      row.value = I18N.get(textSizeNames[std::min<uint8_t>(SETTINGS.displayStatusBarTextSize, 2)]);
    } else if (displayContext && i == DISPLAY_BATTERY_ROW) {
      row.label = tr(STR_BATTERY);
      row.value = batteryStyleLabel(SETTINGS.displayStatusBar.batteryStyle);
      row.sectionHeading = tr(STR_OPTIONS);
    } else if (displayContext) {
      row.label = i == 0 ? tr(STR_DIR_LEFT) : i == 1 ? tr(STR_CENTER) : tr(STR_DIR_RIGHT);
      values[i] = itemLabel(SETTINGS.displayStatusBar.slots[i]);
      row.value = values[i].c_str();
      if (i == 0) row.sectionHeading = tr(STR_LAYOUT);
    } else if (view == View::Root) {
      row.label = I18N.get(rootLabels[i]);
      row.value = i == 2   ? xtcModeLabel(SETTINGS.xtcStatusBarMode)
                  : i == 3 ? I18N.get(textSizeNames[std::min<uint8_t>(SETTINGS.statusBarTextSize, 2)])
                           : ">";
    } else {
      const int item = i;
      if (item <= SLOT_RIGHT_3) {
        values[i] = itemLabel(config.slots[item]);
        if (item <= SLOT_LEFT_3) {
          labels[i] = std::string(tr(STR_DIR_LEFT)) + " " + std::to_string(item + 1);
        } else if (item == SLOT_CENTER) {
          labels[i] = tr(STR_CENTER);
        } else {
          labels[i] = std::string(tr(STR_DIR_RIGHT)) + " " + std::to_string(item - SLOT_RIGHT_1 + 1);
        }
        row.label = labels[i].c_str();
        row.value = values[i].c_str();
        if (item == SLOT_LEFT_1) row.sectionHeading = tr(STR_DIR_LEFT);
        if (item == SLOT_CENTER) row.sectionHeading = tr(STR_CENTER);
        if (item == SLOT_RIGHT_1) row.sectionHeading = tr(STR_DIR_RIGHT);
      } else if (item == BATTERY_STYLE) {
        row.label = tr(STR_BATTERY);
        row.value = batteryStyleLabel(config.batteryStyle);
        row.sectionHeading = tr(STR_OPTIONS);
      } else if (item == PERCENTAGE_FORMAT) {
        row.label = tr(STR_PERCENTAGE_FORMAT);
        row.value = I18N.get(percentageFormatNames[config.percentageFormat]);
      } else if (item == PROGRESS_BAR) {
        row.label = tr(STR_PROGRESS_BAR);
        row.value = progressModeLabel(config.progressBar);
      } else if (item == HIDE_BAR) {
        row.label = tr(STR_HIDE);
        row.toggle = true;
        row.toggleChecked = config.hidden;
      } else if (item == CENTER_ITEMS) {
        row.label = tr(STR_CENTER_STATUS_BAR);
        row.toggle = true;
        row.toggleChecked = config.centered;
      } else if (item == SEPARATOR) {
        row.label = tr(STR_SEPARATOR);
        row.value = readerStatusBarSeparatorGlyph(config.separator);
      } else {
        row.label = tr(STR_PROGRESS_BAR_THICKNESS);
        row.value = thicknessLabel(config.progressBarThickness);
      }
    }
    items.push_back(row);
  }
  fui::ListProps props;
  props.items = items.data();
  props.count = static_cast<uint16_t>(items.size());
  props.selectedIndex = static_cast<int16_t>(selectedIndex);
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;
  props.valueInset = 8;
  props.labelText = screen.theme().bodyText;
  props.labelText.maxLines = 2;
  props.headerText = screen.theme().smallText;
  props.headerText.bold = true;
  const auto rows = configureUiList(props, screen.theme(), screen.body());
  // Section headings and wrapped values can fit fewer rows than this fixed-height estimate.
  visibleRows = listNav.trusts(visibleItemCount) ? listNav.pageRowsFor(visibleItemCount) : std::max<int>(rows, 1);
  topIndex = scrollListBy(topIndex, 0, visibleRows, visibleItemCount);
  props.topIndex = static_cast<uint16_t>(topIndex);
  if (listNav.selected.load() != selectedIndex) listNav.requestSelection(selectedIndex);
  listNav.top = topIndex;
  screen.syncListViewport(listNav, props, visibleItemCount);
  screen.list(props);
#ifdef SIMULATOR
  simulatorSelectedRowVisible = selectedIndex >= listNav.top && selectedIndex < listNav.top + listNav.drawnRows;
#endif
  visibleRows = listNav.pageRowsFor(visibleItemCount);
  topIndex = listNav.top;
}

void StatusBarSettingsActivity::render(RenderLock&&) {
  if (optionPopup.processRender(renderer, mappedInput)) return;
  const auto& metrics = UITheme::getInstance().getMetrics();
  const auto safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  const char* headerTitle = displayContext       ? tr(STR_STATUS_BAR)
                            : view == View::Root ? tr(STR_STATUS_BARS)
                            : view == View::Top  ? tr(STR_TOP_STATUS_BAR)
                                                 : tr(STR_BOTTOM_STATUS_BAR);
  const bool value = hasValueRow();
  const bool toggle = hasToggleRow();
  const auto labels = mappedInput.mapLabels(mappedInput.withBackArrow(tr(STR_BACK)), tr(STR_SELECT),
                                            value ? (toggle ? tr(STR_OFF) : tr(STR_PREVIOUS_VALUE)) : nullptr,
                                            value ? (toggle ? tr(STR_ON) : tr(STR_NEXT_VALUE)) : nullptr);
  const Rect header = settingsHeaderRect();
  const bool showHeaderStatus = view == View::Root;
  uiReady = false;
  // Wrapped rows and section headings can make the measured page shorter than
  // its estimate. Finish following the selection before displaying the frame,
  // including the last Hide row on compact or translated screens.
  for (int pass = 0; pass < 8; ++pass) {
    renderer.clearScreen();
    if (mappedInput.hasTouchHardware()) {
      TouchHeaderBackButton::draw(renderer, uiTarget, header, headerTitle, readerContext, 0, nullptr,
                                  TouchHeaderBackButton::TITLE_VERTICAL_OFFSET, showHeaderStatus);
    } else {
      GUI.drawHeader(renderer, header, headerTitle, nullptr, readerContext, showHeaderStatus);
    }
    renderUiApp(app, uiTarget);
    if (!listNav.consumeRebuildNeeded()) break;
    if (pass == 7) LOG_DBG("SBS", "Status bar list did not settle after 8 passes");
  }
  uiReady = true;
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4, true);
  if (view != View::Root && (displayContext || !SETTINGS.readerStatusBar(selectedPosition()).hidden)) {
    const auto position = selectedPosition();
    const int barHeight = displayContext
                              ? UITheme::getDisplayStatusBarTextHeight(renderer) + ReaderStatusBarConfig::TOP_TEXT_INSET
                              : UITheme::getReaderStatusBarHeight(position, renderer);
    const int previewOriginY =
        view == View::Top ? topPreviewOriginY() : safe.y + safe.height - metrics.verticalSpacing - barHeight;
    const int labelY = view == View::Top ? previewOriginY + barHeight + 9
                                         : previewOriginY - renderer.getLineHeight(UI_10_FONT_ID) - 18;
    renderer.drawText(UI_10_FONT_ID, safe.x + metrics.contentSidePadding, labelY, tr(STR_PREVIEW));
    ReaderStatusBarContent content;
    content.outsideReader = displayContext;
    content.bookProgress = 75.12f;
    content.chapterProgress = 35.0f;
    content.chapterPage = 8;
    content.chapterPageCount = 32;
    content.stablePage = 120;
    content.stablePageCount = 540;
    content.bookPage = 930;  // 75 % of the book, like bookProgress
    content.bookPageCount = 1240;
    content.bookTitle = tr(STR_EXAMPLE_BOOK);
    content.chapterTitle = tr(STR_EXAMPLE_CHAPTER);
    content.timeLeftBook = "3h 40m";
    content.timeLeftChapter = "1h 20m";
    content.previewClock = "12:34";
    content.previewOriginY = previewOriginY;
    const auto displayConfig = SETTINGS.displayStatusBar.asReaderConfig();
    GUI.drawReaderStatusBar(renderer, position, content, displayContext ? &displayConfig : nullptr);
  }
  renderer.displayBuffer();
}
