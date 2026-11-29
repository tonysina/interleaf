#include "KeyboardActivity.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "I18nKeys.h"
#include "MappedInputManager.h"
#include "SilentRestart.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "fontIds.h"

namespace {
constexpr size_t kTextMax = 1200;  // must match the buffer in the header
constexpr int kRowHeight = 28;
constexpr int kLineChars = 44;  // display wrap for the typed text
constexpr uint32_t kReconnectGiveUpMs = 20000;
}  // namespace

void KeyboardActivity::onEnter() {
  Activity::onEnter();
  LOG_INF("BLE", "[MEM] keyboard mode entry: free=%u maxAlloc=%u", static_cast<uint32_t>(ESP.getFreeHeap()),
          static_cast<uint32_t>(ESP.getMaxAllocHeap()));
  radio = keyboardradio::createRadio();
  if (!radio) {
    LOG_ERR("BLE", "No radio implementation available");
    phase = Phase::Failed;
    requestUpdate();
    return;
  }
  radio->setActive(true);
  if (!radio->start()) {
    phase = Phase::Failed;
    requestUpdate();
    return;
  }
  requestUpdate();
}

void KeyboardActivity::onExit() {
  if (radio) {
    radio->setActive(false);
    radio->stop();  // device: tears down the NimBLE stack and returns its RAM
    radio.reset();
  }
  Activity::onExit();
}

void KeyboardActivity::leaveMode() {
  // Leaving the mode is a silent restart back to home (like File Transfer).
  silentRestart();
}

void KeyboardActivity::handleKeys() {
  keyboardradio::KeyEvent k;
  while (radio->popKey(k)) {
    if (phase != Phase::Typing) continue;  // the pairing screen uses the buttons
    const size_t room = kTextMax - 1 - textLen;
    if (room == 0) continue;
    if (k.ch != 0) {
      text[textLen++] = k.ch;
    } else {
      switch (k.special) {
        case keyboardradio::SpecialKey::Enter:
          text[textLen++] = '\n';
          break;
        case keyboardradio::SpecialKey::Backspace:
          if (textLen > 0) {
            --textLen;
            while (textLen > 0 && text[textLen - 1] == '\n') --textLen;
          }
          break;
        case keyboardradio::SpecialKey::Tab:
          appendText("    ");
          break;
        case keyboardradio::SpecialKey::Escape:
          appendText("[Esc]");
          break;
        case keyboardradio::SpecialKey::Left:
          appendText("[Left]");
          break;
        case keyboardradio::SpecialKey::Right:
          appendText("[Right]");
          break;
        case keyboardradio::SpecialKey::Up:
          appendText("[Up]");
          break;
        case keyboardradio::SpecialKey::Down:
          appendText("[Down]");
          break;
        default:
          break;
      }
    }
    text[textLen] = '\0';
    ++keyVersion;
    requestUpdate();
  }
}

void KeyboardActivity::appendText(const char* s) {
  while (*s && textLen + 1 < kTextMax) text[textLen++] = *s++;
}

void KeyboardActivity::loop() {
  if (!radio) return;
  radio->poll();

  if (phase == Phase::Starting) {
    if (radio->isRunning()) {
      phase = Phase::Paired;
      if (radio->bondedCount() > 0) {
        const auto& bond = radio->bonded(0);
        if (!radio->armBondedReconnect(bond.addr)) radio->scan(5000);
        reconnectArmedMs = millis();
      } else {
        radio->scan(5000);
      }
      requestUpdate();
    } else if (radio->startFailed()) {
      phase = Phase::Failed;
      requestUpdate();
    }
    return;
  }

  // Cache the connected name on the main task; render reads it on the render task.
  if (radio->isConnected()) {
    std::snprintf(connName, sizeof(connName), "%s", radio->connectedName());
  } else {
    connName[0] = '\0';
  }
  uint32_t passkey = 0;
  if (radio->takePairingPasskey(passkey) && !passkeyPending) {
    std::snprintf(passkeyBuf, sizeof(passkeyBuf), tr(STR_BT_PASSKEY_FORMAT), static_cast<unsigned>(passkey));
    passkeyPending = true;
    LOG_INF("BLE", "Pairing passkey: %u", static_cast<unsigned>(passkey));
    requestUpdate();
  }

  handleKeys();

  if (phase == Phase::Paired && radio->isConnected()) {
    phase = Phase::Typing;
    requestUpdate();
  }

  if (phase == Phase::Paired) {
    const int rows = static_cast<int>(radio->bondedCount() + radio->deviceCount());
    if (rows == 0) {
      selection = 0;
    } else if (selection >= rows) {
      selection = rows - 1;
    }
    // X3 side buttons: the menu Up/Down roles sit on the physical Left/Right
    // keys, so go through menuButton() exactly like the rest of the lists do.
    if (mappedInput.wasPressed(mappedInput.menuButton(MappedInputManager::Button::Up))) {
      if (rows > 0) selection = (selection + rows - 1) % rows;
      requestUpdate();
    }
    if (mappedInput.wasPressed(mappedInput.menuButton(MappedInputManager::Button::Down))) {
      if (rows > 0) selection = (selection + 1) % rows;
      requestUpdate();
    }
    if (mappedInput.wasPressed(mappedInput.menuButton(MappedInputManager::Button::Left))) {
      // "Previous" direction forgets the selected bonded row (remapped per device).
      if (selection < radio->bondedCount()) {
        char addr[18];
        std::snprintf(addr, sizeof(addr), "%s", radio->bonded(selection).addr);
        radio->forget(addr);
        requestUpdate();
      }
    }
    if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
      const int rows2 = static_cast<int>(radio->bondedCount() + radio->deviceCount());
      if (selection < rows2) {
        char addr[18];
        if (selection < radio->bondedCount()) {
          std::snprintf(addr, sizeof(addr), "%s", radio->bonded(selection).addr);
        } else {
          std::snprintf(addr, sizeof(addr), "%s", radio->device(selection - radio->bondedCount()).addr);
        }
        radio->scan(0);
        radio->connect(addr);
        requestUpdate();
      }
    }
    if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
      leaveMode();
    }
  } else if (phase == Phase::Typing) {
    if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
      // Disconnect first: the auto-Typing switch re-fires while connected.
      radio->disconnect();
      LOG_INF("BLE", "Typing session ended: %u chars captured", static_cast<unsigned>(textLen));
      phase = Phase::Paired;
      selection = 0;
      requestUpdate();
    }
  }
}

void KeyboardActivity::render(RenderLock&&) {
  renderer.clearScreen();
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int pageH = renderer.getScreenHeight();
  const int x = metrics.contentSidePadding;

  const char* title = tr(STR_BLUETOOTH_KEYBOARD);
  if (phase == Phase::Typing && connName[0] != '\0') title = connName;
  const Rect header = TouchHeaderBackButton::headerRect(renderer, mappedInput);
  if (mappedInput.hasTouchHardware()) {
    TouchHeaderBackButton::draw(renderer, header, title, false);
  } else {
    GUI.drawHeader(renderer, header, title);
  }

  const char* status = nullptr;
  if (phase == Phase::Starting) {
    status = tr(STR_BT_STARTING);
  } else if (phase == Phase::Failed) {
    status = tr(STR_BT_START_FAILED);
  } else if (passkeyPending) {
    status = passkeyBuf;
  } else if (radio->isConnecting()) {
    status = tr(STR_CONNECTING);
  } else if (radio->isConnected()) {
    status = connName;
  } else if (radio->isScanning()) {
    status = tr(STR_SCANNING);
  } else if (reconnectArmedMs != 0 && millis() - reconnectArmedMs < kReconnectGiveUpMs) {
    status = tr(STR_BT_RECONNECTING);
  } else if (phase == Phase::Paired && radio->bondedCount() > 0) {
    status = tr(STR_BT_NOT_CONNECTED);
  }

  int y = header.y + header.height + metrics.verticalSpacing;
  if (status && status[0] != '\0') {
    renderer.drawText(UI_10_FONT_ID, x, y, status, false);
    y += 22;
  }

  if (phase == Phase::Failed) {
    renderer.drawText(UI_10_FONT_ID, x, y + 8, tr(STR_BT_START_FAILED_HINT), false);
  } else if (phase == Phase::Typing) {
    // The type-to-test area: one row per line, wrapped for display.
    if (textLen == 0) {
      renderer.drawText(UI_10_FONT_ID, x, y, tr(STR_BT_TYPE_TO_TEST), false);
      y += 22;
    }
    const char* p = text;
    int lines = 0;
    while (p < text + textLen && lines < 15) {
      const char* lineEnd = text + textLen;
      for (const char* q = p; q < text + textLen; ++q) {
        if (*q == '\n') {
          lineEnd = q;
          break;
        }
      }
      const size_t lineLen = static_cast<size_t>(lineEnd - p);
      for (size_t off = 0; off < lineLen; off += kLineChars) {
        if (lines >= 15) break;
        char line[kLineChars + 2];
        const size_t chunk = std::min<size_t>(kLineChars, lineLen - off);
        std::memcpy(line, p + off, chunk);
        line[chunk] = ' ';
        // The cursor marks the end of the typed text.
        if (lineEnd == text + textLen && off + chunk == lineLen) std::strcat(line, "_");
        renderer.drawText(UI_12_FONT_ID, x, y + lines * kRowHeight, line, true);
        ++lines;
      }
      p = lineEnd + 1;
    }
  } else {
    // Pairing list: bonded keyboards first, then the scan results.
    const int bonded = radio ? static_cast<int>(radio->bondedCount()) : 0;
    const int found = radio ? static_cast<int>(radio->deviceCount()) : 0;
    const int rows = bonded + found;
    if (rows == 0) {
      renderer.drawCenteredText(UI_12_FONT_ID, pageH / 2, tr(STR_BT_NO_KEYBOARDS), true);
    } else {
      char line[72];
      for (int i = 0; i < rows && i < 12; ++i) {
        const char* name;
        const bool isBonded = i < bonded;
        if (isBonded) {
          name = radio->bonded(i).name;
        } else {
          name = radio->device(i - bonded).name;
        }
        std::snprintf(line, sizeof(line), "%s%s%s", i == selection ? "* " : "  ", name,
                      isBonded ? tr(STR_BT_PAIRED_TAG) : "");
        renderer.drawText(UI_12_FONT_ID, x, y + i * kRowHeight, line, true);
      }
    }
  }

  const auto labels = (phase == Phase::Typing)
                          ? mappedInput.mapLabels(tr(STR_BACK), "", "", "")
                          : mappedInput.mapLabels(tr(STR_EXIT), tr(STR_SELECT), tr(STR_FORGET_BUTTON), "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  renderer.displayBuffer();
}
