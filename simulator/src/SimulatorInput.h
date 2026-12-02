#pragma once

#include <cstdint>

// Convert SDL window coordinates back into the panel-native normalized frame
// expected by the firmware's GfxRenderer::tapToLogical().
void simulatorWindowPointToPanelNormalized(int windowX, int windowY, float& nx, float& ny);

// The X3 button (HalGPIO::BTN_*) drawn at this window point on the portrait device body, or -1.
int simulatorDeviceButtonAt(int windowX, int windowY);

// Run the window in a viewer process that outlives the firmware's relaunches (simulated wake or restart). Call first
// in main(): the first launch starts the viewer as a second process; in the viewer process this never returns.
void simulatorStartViewer(char** argv);

// Host keys held, as forwarded from the viewer (this process has no window, so SDL's own keyboard state stays empty).
bool simulatorKeyDown(int scancode);
uint16_t simulatorKeyMods();
// Next input event forwarded from the viewer, if any (HalGPIO reads these before SDL's own queue).
union SDL_Event;
bool simulatorPollForwardedEvent(SDL_Event* e);

// Capture queue for the Bluetooth keyboard mode (simulator only). While
// capture is on, HalGPIO's SDL event loop and the scripted `KEY:` input push
// host keystrokes here instead of the device's own keyboard; the fake radio
// (src/KeyboardRadio.cpp) pops them into KeyEvents. Buttons keep working in
// parallel: keys that double as button presses are delivered to both.
namespace simulatorKeyboard {
// Special key codes, mirroring keyboardradio::SpecialKey; 0 = a character.
// CapsLock is the fake radio's own: it toggles Caps Lock there and never reaches the app.
enum : int { None = 0, Enter, Backspace, Tab, Escape, Left, Right, Up, Down, CapsLock };
void captureSet(bool enabled);
// A note or text field reads typed keys: host arrows, Return and Esc go to the fake keyboard only. Otherwise they
// press the X3 buttons, exactly as outside the keyboard mode (the legend under the window).
void textOwnsKeys(bool owns);
bool capturing();
// Dropped while capture is off or the queue is full. `ch` = printable ASCII or
// 0 for a special key; `mods` = keyboardradio::Mod bits (Ctrl = 0x01).
void push(char ch, int special, uint8_t mods = 0);
bool pop(char& ch, int& special, uint8_t& mods);
}  // namespace simulatorKeyboard
