#pragma once

#include <memory>

#include "KeyboardRadio.h"
#include "activities/Activity.h"

// Bluetooth keyboard mode: root activity of the silent-restart keyboard boot
// target. Pairs a BLE keyboard (scan list, connect, passkey shown on screen,
// forget), reconnects to the last bonded keyboard on entry, and shows a
// "type to test" area fed by the radio's key events. Buttons stay live:
// Confirm connects the selected row, Left forgets a bonded row, Back leaves
// the mode (silent restart to home).
class KeyboardActivity final : public Activity {
 public:
  KeyboardActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity("Keyboard", renderer, mappedInput) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;

 private:
  enum class Phase : uint8_t { Starting, Failed, Paired, Typing };

  void handleKeys();
  void appendText(const char* s);
  void leaveMode();

  std::unique_ptr<keyboardradio::Radio> radio;
  Phase phase = Phase::Starting;
  int selection = 0;
  // Status line; rebuilt by render from live radio state.
  char passkeyBuf[48] = {0};
  bool passkeyPending = false;
  char connName[32] = {0};
  // Typed text shown in the typing view, terminated at textLen.
  char text[1200] = {0};
  size_t textLen = 0;
  uint32_t keyVersion = 0;  // bumped on every applied key, drives repaints
  unsigned long reconnectArmedMs = 0;
};
