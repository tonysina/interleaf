#include "HalGPIO.h"

#include "esp_heap_caps.h"
// Keep the font dependency visible to PlatformIO across the renderer/HAL cycle.
#include <EpdFontFamily.h>
#include <GfxRenderer.h>
#include <SDL.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "HalDisplay.h"
#include "SimulatorInput.h"
#include "SimulatorLifecycle.h"

// Defined in HalDisplay.cpp — set here so all SDL event polling lives in one
// place.
extern std::atomic<bool> quitRequested;
extern GfxRenderer renderer;

// Keyboard mapping:
//   BTN_BACK    (0) → Escape
//   BTN_CONFIRM (1) → Return
//   BTN_LEFT    (2) → Left arrow
//   BTN_RIGHT   (3) → Right arrow
//   BTN_UP      (4) → Up arrow
//   BTN_DOWN    (5) → Down arrow
//   BTN_POWER   (6) → P
//   Simulator sleep shortcut → S

static constexpr int NUM_BUTTONS = 7;
static constexpr SDL_Scancode SIMULATOR_SLEEP_SCANCODE = SDL_SCANCODE_S;

static const SDL_Scancode buttonScancode[NUM_BUTTONS] = {
    SDL_SCANCODE_ESCAPE,  // BTN_BACK
    SDL_SCANCODE_RETURN,  // BTN_CONFIRM
    SDL_SCANCODE_LEFT,    // BTN_LEFT
    SDL_SCANCODE_RIGHT,   // BTN_RIGHT
    SDL_SCANCODE_UP,      // BTN_UP
    SDL_SCANCODE_DOWN,    // BTN_DOWN
    SDL_SCANCODE_P,       // BTN_POWER
};

static bool pressedThisFrame[NUM_BUTTONS] = {};
static bool hostKeyPressedButton[NUM_BUTTONS] = {};  // a host key's press reached this button (not the fake keyboard)
static bool releasedThisFrame[NUM_BUTTONS] = {};
static unsigned long buttonPressTime[NUM_BUTTONS] = {};
static bool syntheticButtonDown[NUM_BUTTONS] = {};
static int mouseHeldButton = -1;  // X3 button held by a click on its drawn button
static bool simulatorSleepRequested = false;

// Capture queue for the Bluetooth keyboard mode's fake radio (see
// SimulatorInput.h). Single-threaded: producers and consumer all run in the
// main loop. While off, push() drops everything.
bool keyboardCapturing = false;
constexpr uint8_t kCtrlMod = 0x01;   // keyboardradio::ModCtrl
constexpr uint8_t kShiftMod = 0x02;  // keyboardradio::ModShift
bool textOwning = false;             // set while the editor or a text field reads typed keys
struct KeySlot {
  char ch;
  int special;
  uint8_t mods;
};
constexpr int kKeyQueueSize = 64;
KeySlot keyQueue[kKeyQueueSize];
int keyQueueHead = 0;  // next write
int keyQueueCount = 0;

namespace simulatorKeyboard {
void captureSet(bool enabled) { keyboardCapturing = enabled; }
void textOwnsKeys(bool owns) { textOwning = owns; }
bool capturing() { return keyboardCapturing; }
void push(char ch, int special, uint8_t mods) {
  if (!keyboardCapturing || keyQueueCount == kKeyQueueSize) return;
  keyQueue[keyQueueHead] = {ch, special, mods};
  keyQueueHead = (keyQueueHead + 1) % kKeyQueueSize;
  ++keyQueueCount;
}
bool pop(char& ch, int& special, uint8_t& mods) {
  if (keyQueueCount == 0) return false;
  const int tail = (keyQueueHead - keyQueueCount + kKeyQueueSize) % kKeyQueueSize;
  ch = keyQueue[tail].ch;
  special = keyQueue[tail].special;
  mods = keyQueue[tail].mods;
  --keyQueueCount;
  return true;
}
}  // namespace simulatorKeyboard

namespace {

enum class SyntheticAction { KeyDown, KeyUp, Sleep, Quit, KeyInput };

struct SyntheticEvent {
  unsigned long atMs;
  SyntheticAction action;
  int button = -1;
  bool handled = false;
  std::string keySpec;  // KEY: action payload, interpreted when processed
};

std::vector<SyntheticEvent> syntheticEvents;
bool syntheticEventsInitialized = false;

void requestSimulatorSleep() {
  simulatorSleepRequested = true;
  // Current CrossPoint firmware sleeps on a held physical power button. Keep
  // the compatibility latch above for older consumers, and also drive the
  // current public HalGPIO state so the S shortcut follows the real firmware
  // sleep path.
  pressedThisFrame[HalGPIO::BTN_POWER] = true;
  syntheticButtonDown[HalGPIO::BTN_POWER] = true;
  buttonPressTime[HalGPIO::BTN_POWER] = SDL_GetTicks();
}

std::string uppercase(std::string value) {
  std::transform(value.begin(), value.end(), value.begin(),
                 [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
  return value;
}

int namedButton(const std::string& name) {
  if (name == "ESCAPE" || name == "BACK") return HalGPIO::BTN_BACK;
  if (name == "RETURN" || name == "ENTER" || name == "CONFIRM") return HalGPIO::BTN_CONFIRM;
  if (name == "LEFT") return HalGPIO::BTN_LEFT;
  if (name == "RIGHT") return HalGPIO::BTN_RIGHT;
  if (name == "UP") return HalGPIO::BTN_UP;
  if (name == "DOWN") return HalGPIO::BTN_DOWN;
  if (name == "P" || name == "POWER") return HalGPIO::BTN_POWER;
  return -1;
}

void initializeSyntheticEvents() {
  if (syntheticEventsInitialized) return;
  syntheticEventsInitialized = true;
  // The scripted input is simulator bookkeeping, not device RAM: keep it out of the device pool
  // (a 450-press script otherwise takes ~29 KB of it).
  simulator_heap::BusyScope uncounted;

  const char* script = std::getenv("CROSSPOINT_SIM_INPUT_SCRIPT");
  if (!script || script[0] == '\0') return;

  const std::string spec(script);
  size_t start = 0;
  while (start < spec.size()) {
    const size_t end = spec.find(';', start);
    const std::string item = spec.substr(start, end == std::string::npos ? std::string::npos : end - start);
    const size_t firstColon = item.find(':');
    const size_t secondColon = firstColon == std::string::npos ? std::string::npos : item.find(':', firstColon + 1);
    if (firstColon != std::string::npos) {
      const unsigned long atMs = std::strtoul(item.substr(0, firstColon).c_str(), nullptr, 10);
      const std::string key = uppercase(item.substr(
          firstColon + 1, secondColon == std::string::npos ? std::string::npos : secondColon - firstColon - 1));
      if (key == "QUIT") {
        syntheticEvents.push_back({atMs, SyntheticAction::Quit});
      } else if (key == "S" || key == "SLEEP") {
        syntheticEvents.push_back({atMs, SyntheticAction::Sleep});
      } else if (key == "KEY" && secondColon != std::string::npos) {
        // Host keystroke for the keyboard mode's fake radio: ENTER, BACKSPACE,
        // TAB, ESC, UP/DOWN/LEFT/RIGHT, or printable text. The spec keeps its
        // case and is interpreted when processed, because the push is dropped
        // until the mode is capturing.
        SyntheticEvent ev{atMs, SyntheticAction::KeyInput};
        ev.keySpec = item.substr(secondColon + 1);
        syntheticEvents.push_back(std::move(ev));
      } else {
        const int button = namedButton(key);
        if (button >= 0) {
          const unsigned long holdMs =
              secondColon == std::string::npos ? 80 : std::strtoul(item.substr(secondColon + 1).c_str(), nullptr, 10);
          syntheticEvents.push_back({atMs, SyntheticAction::KeyDown, button});
          syntheticEvents.push_back({atMs + holdMs, SyntheticAction::KeyUp, button});
        }
      }
    }

    if (end == std::string::npos) break;
    start = end + 1;
  }

  std::sort(syntheticEvents.begin(), syntheticEvents.end(),
            [](const SyntheticEvent& a, const SyntheticEvent& b) { return a.atMs < b.atMs; });
}

void processSyntheticEvents() {
  initializeSyntheticEvents();
  const unsigned long now = millis();
  for (auto& event : syntheticEvents) {
    if (event.handled || event.atMs > now) continue;
    event.handled = true;
    switch (event.action) {
      case SyntheticAction::KeyDown:
        pressedThisFrame[event.button] = true;
        syntheticButtonDown[event.button] = true;
        // Held-time calculations use SDL_GetTicks() for real keyboard events;
        // synthetic presses must use the same clock origin to avoid unsigned
        // underflow being mistaken for an immediate long press.
        buttonPressTime[event.button] = SDL_GetTicks();
        break;
      case SyntheticAction::KeyUp:
        releasedThisFrame[event.button] = true;
        syntheticButtonDown[event.button] = false;
        break;
      case SyntheticAction::Sleep:
        requestSimulatorSleep();
        break;
      case SyntheticAction::KeyInput: {
        const std::string upper = uppercase(event.keySpec);
        int special = simulatorKeyboard::None;
        if (upper == "ENTER" || upper == "RETURN")
          special = simulatorKeyboard::Enter;
        else if (upper == "BACKSPACE" || upper == "BS")
          special = simulatorKeyboard::Backspace;
        else if (upper == "TAB")
          special = simulatorKeyboard::Tab;
        else if (upper == "ESC" || upper == "ESCAPE")
          special = simulatorKeyboard::Escape;
        else if (upper == "UP")
          special = simulatorKeyboard::Up;
        else if (upper == "DOWN")
          special = simulatorKeyboard::Down;
        else if (upper == "LEFT")
          special = simulatorKeyboard::Left;
        else if (upper == "RIGHT")
          special = simulatorKeyboard::Right;
        else if (upper == "CAPSLOCK")
          special = simulatorKeyboard::CapsLock;
        if (special != simulatorKeyboard::None) {
          simulatorKeyboard::push(0, special);
        } else if (upper.size() == 6 && upper.compare(0, 5, "CTRL+") == 0) {
          // KEY:CTRL+S: a shortcut, as Ctrl+S on a Bluetooth keyboard (ch = the lowercase US letter, Ctrl set).
          const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(upper[5])));
          simulatorKeyboard::push(c, 0, kCtrlMod);
        } else if (upper.size() == 12 && upper.compare(0, 11, "CTRL+SHIFT+") == 0) {
          simulatorKeyboard::push(upper[11], 0, kCtrlMod | kShiftMod);  // KEY:CTRL+SHIFT+Z (uppercase, as shifted)
        } else {
          for (const char c : event.keySpec) {
            if (static_cast<unsigned char>(c) >= 0x20 && static_cast<unsigned char>(c) < 0x7F)
              simulatorKeyboard::push(c, 0);
          }
        }
        break;
      }
      case SyntheticAction::Quit:
        quitRequested.store(true);
        break;
    }
  }
}

}  // namespace

static void clearButtonState() {
  for (int i = 0; i < NUM_BUTTONS; i++) {
    pressedThisFrame[i] = false;
    releasedThisFrame[i] = false;
    buttonPressTime[i] = 0;
    syntheticButtonDown[i] = false;
  }
}

static int scancodeToButton(SDL_Scancode sc) {
  for (int i = 0; i < NUM_BUTTONS; i++) {
    if (buttonScancode[i] == sc) return i;
  }
  return -1;
}

// Keys the keyboard mode's fake radio takes as special keys. The button
// mapping keeps working in parallel; the activity decides which side it uses.
static int scancodeToKeyboardSpecial(SDL_Scancode sc) {
  namespace S = simulatorKeyboard;
  switch (sc) {
    case SDL_SCANCODE_RETURN:
      return S::Enter;
    case SDL_SCANCODE_BACKSPACE:
      return S::Backspace;
    case SDL_SCANCODE_TAB:
      return S::Tab;
    case SDL_SCANCODE_ESCAPE:
      return S::Escape;
    case SDL_SCANCODE_LEFT:
      return S::Left;
    case SDL_SCANCODE_RIGHT:
      return S::Right;
    case SDL_SCANCODE_UP:
      return S::Up;
    case SDL_SCANCODE_DOWN:
      return S::Down;
    default:
      return S::None;
  }
}

void HalGPIO::beginFrame() {
  // Clear the press/release edge latches once per frame. See update() for why
  // this is deliberately separate from the SDL poll.
  for (int i = 0; i < NUM_BUTTONS; i++) {
    pressedThisFrame[i] = false;
    releasedThisFrame[i] = false;
  }
}

// SDL's event queue and macOS input handling allocate on the Mac's heap, not the X3's: keep them out of the model.
// Only the poll itself: the loop bodies run firmware code whose allocations must stay counted.
static bool isLetterKey(const SDL_Scancode code) { return code >= SDL_SCANCODE_A && code <= SDL_SCANCODE_Z; }

static bool pollSdlEvent(SDL_Event* e) {
  simulator_heap::BusyScope uncounted;
  return simulatorPollForwardedEvent(e) || SDL_PollEvent(e) != 0;
}

void HalGPIO::update() {
  // Per-frame press/release edges are intentionally NOT cleared here; that
  // happens once per frame in beginFrame(). The firmware calls update() several
  // times within a single frame (e.g. CrossPointWebServerActivity polls input
  // between handleClient() bursts, on top of the top-of-loop gpio.update() in
  // main.cpp). If edges were cleared on every update(), a key press drained by
  // an earlier update() would be wiped before a later update()'s wasPressed()
  // check could observe it — which made Back/Exit require repeated presses.
  // Latching edges for the whole frame keeps wasPressed() stable across all
  // update() calls in that frame, matching the on-device InputManager.

  // HalGPIO owns all SDL event polling so keyboard and quit events are never
  // split between two callers (HalDisplay::presentIfNeeded only renders).
  SDL_Event e;
  while (pollSdlEvent(&e)) {
    if (e.type == SDL_QUIT) {
      quitRequested.store(true);
    } else if ((e.type == SDL_KEYDOWN || e.type == SDL_KEYUP) && keyboardCapturing &&
               isLetterKey(e.key.keysym.scancode) && (e.key.keysym.mod & KMOD_CTRL) != 0) {
      // Ctrl+letter in the keyboard mode is a shortcut for the fake Bluetooth keyboard (US key position), never
      // Sleep/Power and never text.
      if (e.type == SDL_KEYDOWN) {
        const bool shift = (e.key.keysym.mod & KMOD_SHIFT) != 0;
        const int letter = e.key.keysym.scancode - SDL_SCANCODE_A;
        simulatorKeyboard::push(static_cast<char>((shift ? 'A' : 'a') + letter), 0,
                                shift ? kCtrlMod | kShiftMod : kCtrlMod);
      }
      continue;
    } else if ((e.type == SDL_KEYDOWN || e.type == SDL_KEYUP) && keyboardCapturing && textOwning &&
               isLetterKey(e.key.keysym.scancode)) {
      continue;  // typing in the keyboard mode: S and P are letters there, not Sleep and Power
    } else if (e.type == SDL_KEYDOWN && !e.key.repeat) {
      if (e.key.keysym.scancode == SIMULATOR_SLEEP_SCANCODE) {
        requestSimulatorSleep();
        continue;
      }
      int btn = scancodeToButton(e.key.keysym.scancode);
      // In the keyboard mode a key that reaches the fake radio is turned into button input by
      // keyboardbridge::pump (as a real Bluetooth keyboard's would be): no direct button press for it.
      if (keyboardCapturing && textOwning &&
          scancodeToKeyboardSpecial(e.key.keysym.scancode) != simulatorKeyboard::None)
        btn = -1;
      if (btn >= 0) {
        hostKeyPressedButton[btn] = true;
        pressedThisFrame[btn] = true;
        buttonPressTime[btn] = SDL_GetTicks();
      }
      // While text is typed, the press reaches the fake radio as a special key instead.
      if (keyboardCapturing && textOwning) {
        const int special = scancodeToKeyboardSpecial(e.key.keysym.scancode);
        if (special != simulatorKeyboard::None) simulatorKeyboard::push(0, special);
      }
    } else if (e.type == SDL_KEYUP) {
      int btn = scancodeToButton(e.key.keysym.scancode);
      // Only a press that went to the button releases it: Esc that closed the find field in the
      // editor went to the fake keyboard, and its release must not also be an X3 Back.
      if (btn >= 0 && hostKeyPressedButton[btn]) {
        hostKeyPressedButton[btn] = false;
        releasedThisFrame[btn] = true;
      }
    } else if (e.type == SDL_TEXTINPUT) {
      // Printable host keystrokes for the keyboard mode's capture queue.
      // shortcut: ASCII only; multibyte UTF-8 is dropped for the test area.
      if (keyboardCapturing && (simulatorKeyMods() & KMOD_CTRL) == 0) {  // Ctrl+key is a shortcut, sent above
        for (const char* p = e.text.text; *p; ++p) {
          if (static_cast<unsigned char>(*p) >= 0x20 && static_cast<unsigned char>(*p) < 0x7F)
            simulatorKeyboard::push(*p, 0);
        }
      }
    } else if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT &&
               (mouseHeldButton = simulatorDeviceButtonAt(e.button.x, e.button.y)) >= 0) {
      // A held click is a held button, so long presses and the 600 ms rocker hold work with the mouse too.
      pressedThisFrame[mouseHeldButton] = true;
      syntheticButtonDown[mouseHeldButton] = true;
      buttonPressTime[mouseHeldButton] = SDL_GetTicks();
    } else if (e.type == SDL_MOUSEBUTTONUP && e.button.button == SDL_BUTTON_LEFT && mouseHeldButton >= 0) {
      releasedThisFrame[mouseHeldButton] = true;
      syntheticButtonDown[mouseHeldButton] = false;
      mouseHeldButton = -1;
    }
  }
  processSyntheticEvents();
}

void HalGPIO::setKeyboardCapture(bool enabled) { keyboardCapturing = enabled; }

bool HalGPIO::isPressed(uint8_t buttonIndex) const {
  if (buttonIndex >= NUM_BUTTONS) return false;
  return simulatorKeyDown(buttonScancode[buttonIndex]) || syntheticButtonDown[buttonIndex];
}

bool HalGPIO::wasPressed(uint8_t buttonIndex) const {
  if (buttonIndex >= NUM_BUTTONS) return false;
  return pressedThisFrame[buttonIndex];
}

bool HalGPIO::wasReleased(uint8_t buttonIndex) const {
  if (buttonIndex >= NUM_BUTTONS) return false;
  return releasedThisFrame[buttonIndex];
}

bool HalGPIO::wasAnyPressed() const {
  for (int i = 0; i < NUM_BUTTONS; i++) {
    if (pressedThisFrame[i]) return true;
  }
  return false;
}

bool HalGPIO::wasAnyReleased() const {
  for (int i = 0; i < NUM_BUTTONS; i++) {
    if (releasedThisFrame[i]) return true;
  }
  return false;
}

unsigned long HalGPIO::getHeldTime() const {
  // Return the longest held time among all currently pressed buttons
  unsigned long now = SDL_GetTicks();
  unsigned long maxHeld = 0;
  for (int i = 0; i < NUM_BUTTONS; i++) {
    if ((simulatorKeyDown(buttonScancode[i]) || syntheticButtonDown[i]) && buttonPressTime[i] > 0) {
      unsigned long held = now - buttonPressTime[i];
      if (held > maxHeld) maxHeld = held;
    }
  }
  return maxHeld;
}

unsigned long HalGPIO::getPowerButtonHeldTime() const {
  if ((!simulatorKeyDown(buttonScancode[BTN_POWER]) && !syntheticButtonDown[BTN_POWER]) ||
      buttonPressTime[BTN_POWER] == 0)
    return 0;
  return SDL_GetTicks() - buttonPressTime[BTN_POWER];
}

void HalGPIO::setSharedConfirmPowerShortPressEmitsPower(bool /*enabled*/) {}

bool HalGPIO::consumeSimulatorSleepRequest() {
  const bool requested = simulatorSleepRequested;
  simulatorSleepRequested = false;
  return requested;
}

HalGPIO::WakeupReason HalGPIO::getWakeupReason() const {
  if (SimulatorLifecycle::consumeWakeReason() == SimulatorLifecycle::WakeReason::PowerButton) {
    return WakeupReason::PowerButton;
  }
  return WakeupReason::Other;
}
bool HalGPIO::isUsbConnected() const { return true; }
bool HalGPIO::wasUsbStateChanged() const { return false; }
void HalGPIO::startDeepSleep() {
  clearButtonState();

  while (true) {
    processSyntheticEvents();
    if (quitRequested.load()) return;
    for (int button = 0; button < NUM_BUTTONS; button++) {
      if (syntheticButtonDown[button]) {
        clearButtonState();
        SimulatorLifecycle::rebootAsPowerWake();
      }
    }

    SDL_Event e;
    while (pollSdlEvent(&e)) {
      if (e.type == SDL_QUIT) {
        quitRequested.store(true);
        return;
      }

      const bool keyWake = e.type == SDL_KEYDOWN && !e.key.repeat && scancodeToButton(e.key.keysym.scancode) >= 0;
      const bool clickWake = e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT &&
                             simulatorDeviceButtonAt(e.button.x, e.button.y) >= 0;
      if (keyWake || clickWake) {
        clearButtonState();
        SimulatorLifecycle::rebootAsPowerWake();
      }
    }

    SDL_Delay(10);
  }
}
bool HalGPIO::verifyPowerButtonWakeup(uint16_t /*requiredDurationMs*/, bool /*shortPressAllowed*/) { return true; }

HalGPIO gpio;
