#include "KeyboardBridge.h"

#ifdef SIMULATOR
#include <SimulatorInput.h>
#endif

namespace keyboardbridge {
namespace {
keyboardradio::Radio* attached = nullptr;
bool editorOwns = false;
bool tabKey = false;  // Left/Right typed this pass
}  // namespace

void attach(keyboardradio::Radio* radio) { attached = radio; }
void setEditorOwnsKeys(const bool owns) {
  editorOwns = owns;
#ifdef SIMULATOR
  simulatorKeyboard::textOwnsKeys(owns);  // host arrows act as X3 buttons except while text is typed
#endif
}
void detach() {
  attached = nullptr;
  setEditorOwnsKeys(false);
}
keyboardradio::Radio* attachedRadio() { return attached; }
bool tabKeyPressed() { return tabKey; }

void pump(const MappedInputManager& input) {
  input.clearInjectedKeys();
  tabKey = false;
  if (attached == nullptr || editorOwns) return;
  using B = MappedInputManager::Button;
  using S = keyboardradio::SpecialKey;
  attached->poll();  // a dialog on top of Notes does not poll the radio itself
  keyboardradio::KeyEvent k;
  while (attached->popKey(k)) {
    if (k.ch != 0) continue;
    switch (k.special) {
      case S::Up:
        input.injectKey(B::Up);  // the side rocker's job: move the selection (option C)
        break;
      case S::Down:
        input.injectKey(B::Down);
        break;
      case S::Left:
      case S::Right:
        tabKey = true;  // a rocker hold switches tab; a typed key cannot hold, so it is a flag
        break;
      case S::Enter:
        input.injectKey(B::Confirm);
        break;
      case S::Escape:
        input.injectKey(B::Back);
        break;
      default:
        break;
    }
  }
}

}  // namespace keyboardbridge
