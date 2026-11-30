#include "IntervalSelectionActivity.h"

#include <FontCacheManager.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cstdio>
#include <utility>

#include "CrossPointSettings.h"
#include "SdCardFontSystem.h"
#include "components/SliderValue.h"
#include "components/TouchActionButtons.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "util/InputReleaseGuard.h"

namespace {
constexpr int TOUCH_STEP_BUTTON_SIZE = 56;
constexpr int TOUCH_STEP_BUTTON_GAP = 32;
constexpr int TOUCH_STEP_LABEL_HEIGHT = 56;

Rect touchStepButtonRect(const Rect& screen, const int index, const int top) {
  const int totalWidth = TOUCH_STEP_BUTTON_SIZE * 4 + TOUCH_STEP_BUTTON_GAP * 3;
  const int x = screen.x + (screen.width - totalWidth) / 2 + index * (TOUCH_STEP_BUTTON_SIZE + TOUCH_STEP_BUTTON_GAP);
  return Rect{x, top, TOUCH_STEP_BUTTON_SIZE, TOUCH_STEP_BUTTON_SIZE};
}

Rect touchStepLabelRect(const Rect& screen, const int index, const int top) {
  const int width = screen.width / 4;
  const int x = screen.x + index * width;
  const int right = index == 3 ? screen.x + screen.width : x + width;
  return Rect{x, top, right - x, TOUCH_STEP_LABEL_HEIGHT};
}

TouchActionButtons::Layout touchActionLayout(const Rect& screen) {
  constexpr int sideMargin = 24;
  constexpr int bottomMargin = 12;
  constexpr int totalHeight = TouchActionButtons::kDefaultHeight * 2 + TouchActionButtons::kDefaultGap;
  return TouchActionButtons::vertical(Rect{screen.x + sideMargin, screen.y + screen.height - bottomMargin - totalHeight,
                                           std::max(1, screen.width - sideMargin * 2), totalHeight},
                                      2);
}

bool contains(const Rect& rect, const int x, const int y) {
  return x >= rect.x && x < rect.x + rect.width && y >= rect.y && y < rect.y + rect.height;
}

void formatCompactSeconds(const int seconds, char* buf, const size_t len) {
  if (seconds < 60) {
    snprintf(buf, len, "%ds", seconds);
  } else if (seconds % 60 == 0) {
    snprintf(buf, len, "%dm", seconds / 60);
  } else {
    snprintf(buf, len, "%dm %ds", seconds / 60, seconds % 60);
  }
}
}  // namespace

IntervalSelectionActivity::IntervalSelectionActivity(
    GfxRenderer& renderer, MappedInputManager& mappedInput, const char* activityName, const StrId titleId,
    const int initialValue, const int minValue, const int maxValue, const int smallStep, const int largeStep,
    const StrId valueFormatId, const bool readerActivity, const bool allowPowerAsConfirm,
    const bool ignoreInitialConfirmRelease, const bool showPercentValue, const StrId maxBoundaryLabelId,
    const bool overrideDisabledReaderTouchscreen, const bool showTouchHeaderBackButton, ValueFormatter valueFormatter,
    const int tapStep, const bool useReaderSlider, const ReaderPreviewSetting readerPreviewSetting)
    : Activity(activityName, renderer, mappedInput),
      titleId(titleId),
      valueFormatId(valueFormatId),
      maxBoundaryLabelId(maxBoundaryLabelId),
      value(initialValue),
      minValue(minValue),
      maxValue(maxValue),
      smallStep(smallStep),
      largeStep(largeStep),
      readerActivity(readerActivity),
      allowPowerAsConfirm(allowPowerAsConfirm),
      ignoreConfirmRelease(ignoreInitialConfirmRelease),
      showPercentValue(showPercentValue),
      overrideDisabledReaderTouchscreen(overrideDisabledReaderTouchscreen),
      showTouchHeaderBackButton(showTouchHeaderBackButton),
      valueFormatter(valueFormatter),
      tapStep(tapStep),
      useReaderSlider(useReaderSlider),
      readerPreviewSetting(readerPreviewSetting) {}

int IntervalSelectionActivity::clampedValue(const int candidate) const {
  return std::clamp(candidate, minValue, maxValue);
}

int IntervalSelectionActivity::tappedValue(const int candidate) const {
  if (tapStep <= 1) return clampedValue(candidate);
  return snapSliderTapValue(candidate, minValue, maxValue, tapStep);
}

bool IntervalSelectionActivity::usesReaderSlider() const { return false; }

void IntervalSelectionActivity::formatValue(char* const buf, const size_t len) const {
  if (valueFormatter != nullptr) {
    valueFormatter(value, buf, len);
  } else if (maxBoundaryLabelId != StrId::STR_NONE_OPT && value == maxValue) {
    snprintf(buf, len, "%s", I18N.get(maxBoundaryLabelId));
  } else if (showPercentValue) {
    snprintf(buf, len, "%d%%", value);
  } else if (valueFormatId == StrId::STR_SECONDS_VALUE_FORMAT) {
    formatCompactSeconds(value, buf, len);
  } else if (valueFormatId != StrId::STR_NONE_OPT) {
    snprintf(buf, len, I18N.get(valueFormatId), static_cast<unsigned int>(value));
  } else {
    snprintf(buf, len, "%d", value);
  }
}

bool IntervalSelectionActivity::usesTextTouchStepControls() const {
  return titleId == StrId::STR_TIME_TO_SLEEP || titleId == StrId::STR_AUTO_TURN_INTERVAL_SECONDS ||
         titleId == StrId::STR_LINE_SPACING || titleId == StrId::STR_TOP_BOTTOM || titleId == StrId::STR_LEFT_RIGHT;
}

void IntervalSelectionActivity::onEnter() {
  Activity::onEnter();
  if (readerPreviewSetting != ReaderPreviewSetting::None) {
    previewModel = makeUniqueNoThrow<SampleReaderPreviewModel>();
    if (!previewModel || !previewModel->captureParagraph(READER_PREVIEW_PARAGRAPH)) {
      LOG_ERR("INTV", "Could not prepare reader settings preview");
      previewModel.reset();
    }
    RenderLock lock;
    sdFontSystem.ensureLoaded(renderer);
    if (auto* fcm = renderer.getFontCacheManager(); previewModel && fcm) {
      // Cold SD bitmap fonts need their glyphs prepared before measuring or drawing the sample.
      const char* previewText = READER_PREVIEW_PARAGRAPH;
      std::unique_ptr<char[]> guideText;
      if (SETTINGS.guideReadingEnabled) {
        constexpr char guideDot[] = "\xc2\xb7";
        constexpr size_t guideTextSize = sizeof(READER_PREVIEW_PARAGRAPH) + sizeof(guideDot) - 1;
        // Keep the combined paragraph off the activity's limited stack; free it after prewarming.
        guideText = makeUniqueNoThrow<char[]>(guideTextSize);
        if (guideText) {
          snprintf(guideText.get(), guideTextSize, "%s%s", READER_PREVIEW_PARAGRAPH, guideDot);
          previewText = guideText.get();
        } else {
          LOG_ERR("INTV", "Could not allocate guide reading preview text");
        }
      }
      const uint8_t styles = SETTINGS.focusReadingEnabled ? 0x03 : 0x01;
      if (!fcm->prewarmCache(SETTINGS.getReaderFontId(), previewText, styles)) {
        LOG_ERR("INTV", "Could not prepare reader settings preview glyphs");
      }
    }
  }
  ignoreConfirmRelease = ignoreConfirmRelease || mappedInput.isPressed(MappedInputManager::Button::Confirm);
  ignoreBackRelease = mappedInput.isPressed(MappedInputManager::Button::Back);
  ignorePowerRelease = mappedInput.isPressed(MappedInputManager::Button::Power);
  if (overrideDisabledReaderTouchscreen) {
    mappedInput.setReaderTouchscreenOverride(true);
  }
  value = clampedValue(value);
  requestUpdate();
}

void IntervalSelectionActivity::onExit() {
  previewModel.reset();
  if (overrideDisabledReaderTouchscreen) {
    mappedInput.setReaderTouchscreenOverride(false);
  }
  Activity::onExit();
}

void IntervalSelectionActivity::adjustValue(const int delta) {
  value = clampedValue(value + delta);
  requestUpdate();
}

void IntervalSelectionActivity::drawStepHintLine(const int y, const StrId labelId, const int step) {
  char stepText[24];
  if (valueFormatId != StrId::STR_NONE_OPT) {
    snprintf(stepText, sizeof(stepText), I18N.get(valueFormatId), static_cast<unsigned int>(step));
  } else {
    snprintf(stepText, sizeof(stepText), "%d", step);
  }
  char line[64];
  snprintf(line, sizeof(line), "%s: %s", I18N.get(labelId), stepText);
  renderer.drawCenteredText(SMALL_FONT_ID, y, line, true);
}

void IntervalSelectionActivity::renderReaderPreview(const Rect& area) {
  if (readerPreviewSetting == ReaderPreviewSetting::None || area.width <= 0 || area.height <= 0) return;
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int labelHeight = renderer.getTextHeight(UI_10_FONT_ID);
  const bool isMarginPreview = readerPreviewSetting == ReaderPreviewSetting::VerticalMargin ||
                               readerPreviewSetting == ReaderPreviewSetting::HorizontalMargin;
  // Margin previews measure from the header bottom, without an extra UI gap.
  const int topPadding = isMarginPreview ? 0 : metrics.verticalSpacing + metrics.previewPadding;
  const int textHeight = area.height - labelHeight - topPadding - metrics.previewPadding - 4;
  if (textHeight <= 0) return;
  const int labelY = area.y + area.height - metrics.previewPadding - labelHeight;
  renderer.drawLine(area.x, labelY - 4, area.x + area.width - 1, labelY - 4);
  renderer.drawText(UI_10_FONT_ID, area.x + metrics.previewPadding, labelY, tr(STR_PREVIEW));
  if (!previewModel) {
    renderer.drawCenteredText(UI_12_FONT_ID, area.y + area.height / 2, tr(STR_PREVIEW_UNAVAILABLE));
    return;
  }

  const int fontId = SETTINGS.getReaderFontId();
  const uint8_t lineHeight = readerPreviewSetting == ReaderPreviewSetting::LineSpacing
                                 ? CrossPointSettings::clampedLineHeightPercent(static_cast<uint8_t>(value))
                                 : SETTINGS.lineHeightPercent;
  const uint8_t wordSpacing =
      readerPreviewSetting == ReaderPreviewSetting::WordSpacing ? WordSpacing::fromSlider(value) : SETTINGS.wordSpacing;
  const int marginX =
      readerPreviewSetting == ReaderPreviewSetting::HorizontalMargin ? value : SETTINGS.screenMarginHorizontal;
  const int marginVertical =
      readerPreviewSetting == ReaderPreviewSetting::VerticalMargin ? value : SETTINGS.screenMarginVertical;
  const int marginY = marginVertical * textHeight / std::max(1, static_cast<int>(renderer.getScreenHeight()));
  const int left = area.x + metrics.previewPadding + marginX;
  const int top = area.y + topPadding + marginY;
  const int width = std::max(1, area.width - metrics.previewPadding * 2 - marginX * 2);
  const int height = std::max(0, textHeight - marginY * 2);
  renderer.beginTextClip(left, top, width, height);
  previewModel->renderText(
      renderer, fontId, left, top, width, lineHeight, wordSpacing, SETTINGS.paragraphAlignment,
      SETTINGS.focusReadingEnabled, SETTINGS.guideReadingEnabled, true, top + height,
      CrossPointSettings::characterSpacingLevel(
          readerPreviewSetting == ReaderPreviewSetting::CharacterSpacing ? value : SETTINGS.characterSpacing),
      SETTINGS.ruledLines);
  renderer.endTextClip();
}

Rect IntervalSelectionActivity::pickerHeaderRect() const {
  Rect header = showTouchHeaderBackButton ? TouchHeaderBackButton::headerRect(renderer, mappedInput)
                                          : TouchHeaderBackButton::standardHeaderRect(renderer);
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, !mappedInput.hasTouchHardware(), false);
  header.x = safe.x;
  header.width = safe.width;
  return header;
}

IntervalSelectionLayout IntervalSelectionActivity::legacyLayout() const {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const bool touch = mappedInput.hasTouchHardware();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, !touch, false);
  const Rect header = pickerHeaderRect();
  const int gap = std::max(4, metrics.verticalSpacing);
  const int top = std::max(safe.y, header.y + header.height) + gap;
  const int bottom = (touch ? touchActionLayout(safe).buttons[0].y : safe.y + safe.height) - gap;
  const int stepsHeight = touch ? TOUCH_STEP_BUTTON_SIZE : 2 * renderer.getLineHeight(SMALL_FONT_ID) + 4;
  return intervalSelectionLayout(top, bottom, renderer.getLineHeight(UI_12_FONT_ID), stepsHeight, gap,
                                 readerPreviewSetting != ReaderPreviewSetting::None);
}

Rect IntervalSelectionActivity::legacyBarRect() const {
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, !mappedInput.hasTouchHardware(), false);
  const int width = std::min(360, std::max(0, safe.width - 40));
  return Rect{safe.x + (safe.width - width) / 2, legacyLayout().barY, width, IntervalSelectionLayout::barHeight};
}

void IntervalSelectionActivity::loop() {
  if (InputReleaseGuard::consumeInitialRelease(mappedInput, MappedInputManager::Button::Back, ignoreBackRelease) ||
      InputReleaseGuard::consumeInitialRelease(mappedInput, MappedInputManager::Button::Power, ignorePowerRelease)) {
    return;
  }
  if (ignoreConfirmRelease) {
    (void)InputReleaseGuard::consumeInitialRelease(mappedInput, MappedInputManager::Button::Confirm,
                                                   ignoreConfirmRelease);
    return;
  }

  if (showTouchHeaderBackButton && TouchHeaderBackButton::wasTapped(mappedInput, renderer)) {
    ActivityResult result;
    result.isCancelled = true;
    setResult(std::move(result));
    finish();
    return;
  }

  int tx = 0;
  int ty = 0;
  const Rect touchScreen = UITheme::getInstance().getScreenSafeArea(renderer, !mappedInput.hasTouchHardware(), false);

  // Cancel and Confirm act on touch-down. Unlike the adjustment controls, these
  // are terminal actions, so waiting for a release can make a perfectly still
  // tap feel ignored while the controller settles its release event.
  if (mappedInput.hasTouch() && mappedInput.wasScreenTouchDown(tx, ty)) {
    const auto actions = touchActionLayout(touchScreen);
    const int touchedAction = TouchActionButtons::indexAt(actions, tx, ty);
    if (touchedAction == 0) {
      // This activity closes on touch-down, so keep its matching release from
      // activating a settings row or gesture after the parent resumes.
      mappedInput.suppressCurrentTouchContact();
      setResult(IntervalResult{static_cast<uint32_t>(value)});
      finish();
      return;
    }
    if (touchedAction == 1) {
      mappedInput.suppressCurrentTouchContact();
      ActivityResult result;
      result.isCancelled = true;
      setResult(std::move(result));
      finish();
      return;
    }
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    ActivityResult result;
    result.isCancelled = true;
    setResult(std::move(result));
    finish();
    return;
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    setResult(IntervalResult{static_cast<uint32_t>(value)});
    finish();
    return;
  }

  // Back cancels on release, but a front-button remap can also expose its
  // press as a directional input. Let the pending cancel own the entire hold
  // so it cannot adjust the value before the release exits.
  if (mappedInput.isPressed(MappedInputManager::Button::Back)) {
    return;
  }

  buttonNavigator.onPressAndContinuous({MappedInputManager::Button::Left}, [this] { adjustValue(-smallStep); });
  buttonNavigator.onPressAndContinuous({MappedInputManager::Button::Right}, [this] { adjustValue(smallStep); });

  buttonNavigator.onPressAndContinuous({mappedInput.sliderIncreaseButton()}, [this] { adjustValue(largeStep); });
  buttonNavigator.onPressAndContinuous({mappedInput.sliderDecreaseButton()}, [this] { adjustValue(-largeStep); });
}

void IntervalSelectionActivity::render(RenderLock&&) {
  renderer.clearScreen();

  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, !mappedInput.hasTouchHardware(), false);
  const Rect touchScreen = safe;

  const Rect header = pickerHeaderRect();
  if (showTouchHeaderBackButton && mappedInput.hasTouchHardware()) {
    TouchHeaderBackButton::draw(renderer, header, I18N.get(titleId), readerActivity);
  } else {
    GUI.drawHeader(renderer, header, I18N.get(titleId), nullptr, readerActivity);
  }

  char formattedValue[32] = {};
  formatValue(formattedValue, sizeof(formattedValue));

  const bool hasButtonReaderPreview =
      readerPreviewSetting != ReaderPreviewSetting::None && !mappedInput.hasTouchHardware();
  const auto layout = legacyLayout();
  const Rect bar = legacyBarRect();
  const int valueY = layout.valueY;
  const int barY = bar.y;
  const int barX = bar.x;
  const int barWidth = bar.width;
  const int barHeight = bar.height;
  if (layout.visible && barWidth >= 8) {
    renderer.drawCenteredText(UI_12_FONT_ID, valueY, formattedValue, true, EpdFontFamily::BOLD);

    renderer.drawRect(barX, barY, barWidth, barHeight);

    const int range = std::max(1, maxValue - minValue);
    const int fillWidth = (barWidth - 4) * (value - minValue) / range;
    if (fillWidth > 0) {
      renderer.fillRect(barX + 2, barY + 2, fillWidth, barHeight - 4);
    }

    const int knobX = std::max(barX + 2, barX + 2 + fillWidth - 2);
    renderer.fillRect(knobX, barY - 4, 4, barHeight + 8, true);

    if (hasButtonReaderPreview) {
      const int previewTop = header.y + header.height;
      const int previewBottom = valueY - metrics.verticalSpacing;
      renderReaderPreview(Rect{safe.x, previewTop, safe.width, std::max(0, previewBottom - previewTop)});
    }
  }

  if (mappedInput.hasTouch()) {
    if (layout.showSteps && usesTextTouchStepControls()) {
      char labels[4][12];
      snprintf(labels[0], sizeof(labels[0]), "%+d", -largeStep);
      snprintf(labels[1], sizeof(labels[1]), "%+d", -smallStep);
      snprintf(labels[2], sizeof(labels[2]), "%+d", smallStep);
      snprintf(labels[3], sizeof(labels[3]), "%+d", largeStep);
      for (int index = 0; index < 4; ++index) {
        const Rect rect = touchStepLabelRect(touchScreen, index, layout.stepsY);
        const int textWidth = renderer.getTextWidth(UI_10_FONT_ID, labels[index]);
        const int textY = rect.y + (rect.height - renderer.getLineHeight(UI_10_FONT_ID)) / 2;
        renderer.drawText(UI_10_FONT_ID, rect.x + (rect.width - textWidth) / 2, textY, labels[index]);
      }
    } else if (layout.showSteps) {
      auto drawButton = [&](const Rect& rect) {
        renderer.fillRectDither(rect.x, rect.y, rect.width, rect.height, Color::White);
        renderer.drawRect(rect.x, rect.y, rect.width, rect.height, true);
      };
      auto drawChevron = [&](const Rect& rect, const bool pointsRight, const bool doubleChevron) {
        const int centreY = rect.y + rect.height / 2;
        const int halfHeight = 12;
        const int firstX = rect.x + (doubleChevron ? 13 : 20);
        const int spacing = 14;
        const int chevronCount = doubleChevron ? 2 : 1;
        for (int i = 0; i < chevronCount; ++i) {
          const int x = firstX + i * spacing;
          if (pointsRight) {
            renderer.drawLine(x, centreY - halfHeight, x + 12, centreY, 2, true);
            renderer.drawLine(x + 12, centreY, x, centreY + halfHeight, 2, true);
          } else {
            renderer.drawLine(x + 12, centreY - halfHeight, x, centreY, 2, true);
            renderer.drawLine(x, centreY, x + 12, centreY + halfHeight, 2, true);
          }
        }
      };

      for (int index = 0; index < 4; ++index) {
        const Rect rect = touchStepButtonRect(touchScreen, index, layout.stepsY);
        drawButton(rect);
        drawChevron(rect, index >= 2, index == 0 || index == 3);
      }
    }

    const auto actions = touchActionLayout(touchScreen);
    const char* labels[] = {tr(STR_CONFIRM), tr(STR_CANCEL)};
    TouchActionButtons::draw(renderer, actions, labels, 0, -1, UI_10_FONT_ID);
  } else {
    // Two-line step hint: front buttons do the small step, side buttons the large step. Built from
    // separate label + value strings (rather than splitting one localized sentence) so the layout
    // doesn't depend on translators preserving a hidden separator.
    if (layout.showSteps) {
      drawStepHintLine(layout.stepsY, StrId::STR_FRONT_BUTTONS, smallStep);
      drawStepHintLine(layout.stepsY + renderer.getLineHeight(SMALL_FONT_ID) + 4, StrId::STR_SIDE_BUTTONS, largeStep);
    }

    char decreaseLabel[12];
    char increaseLabel[12];
    snprintf(decreaseLabel, sizeof(decreaseLabel), "%+d", -smallStep);
    snprintf(increaseLabel, sizeof(increaseLabel), "%+d", smallStep);
    const auto labels =
        mappedInput.mapLabels(mappedInput.withBackArrow(tr(STR_BACK)), tr(STR_SELECT), decreaseLabel, increaseLabel);
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4, readerActivity);
  }

  renderer.displayBuffer();
}
