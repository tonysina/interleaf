#pragma once

#include "KeyboardRadio.h"
#include "MappedInputManager.h"

// Keyboard mode only: turns typed keys into button input for every screen except the editor's text
// (arrows = Up/Down rows, Left/Right = switch tab, Enter = Select, Esc = Back). NotesActivity attaches the
// radio for its lifetime; main() calls pump() once per loop pass, so the reader never sees these keys.
namespace keyboardbridge {

void attach(keyboardradio::Radio* radio);
void detach();
// The editor reads typed keys itself while it is open.
void setEditorOwnsKeys(bool owns);
void pump(const MappedInputManager& input);

}  // namespace keyboardbridge
