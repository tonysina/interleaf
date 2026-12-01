#pragma once

#include "KeyboardRadio.h"
#include "MappedInputManager.h"

// Keyboard mode only: turns typed keys into button input for every screen except the editor's text
// (Up/Down arrows = the side rocker, Left/Right = switch tab, Enter = Select, Esc = Back). NotesActivity attaches the
// radio for its lifetime; main() calls pump() once per loop pass, so the reader never sees these keys.
namespace keyboardbridge {

void attach(keyboardradio::Radio* radio);
void detach();
// The editor (or a text field) reads typed keys itself while it is open.
void setEditorOwnsKeys(bool owns);
// The attached radio, or nullptr outside keyboard mode. A text field reads it to take typed keys.
keyboardradio::Radio* attachedRadio();
void pump(const MappedInputManager& input);
// Left or Right was typed in this loop pass (cleared by the next pump): Notes switches tab.
bool tabKeyPressed();

}  // namespace keyboardbridge
