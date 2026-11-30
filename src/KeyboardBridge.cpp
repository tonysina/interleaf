#include "KeyboardBridge.h"

namespace keyboardbridge {
namespace {
keyboardradio::Radio* attached = nullptr;
bool editorOwns = false;
}  // namespace

void attach(keyboardradio::Radio* radio) { attached = radio; }
void detach() {
  attached = nullptr;
  editorOwns = false;
}
void setEditorOwnsKeys(const bool owns) { editorOwns = owns; }

void pump(const MappedInputManager& input) {
  input.clearInjectedKeys();
  if (attached == nullptr || editorOwns) return;
  using B = MappedInputManager::Button;
  using S = keyboardradio::SpecialKey;
  attached->poll();  // a dialog on top of Notes does not poll the radio itself
  keyboardradio::KeyEvent k;
  while (attached->popKey(k)) {
    if (k.ch != 0) continue;
    switch (k.special) {
      case S::Up:
        input.injectKey(input.menuButton(B::Up));
        break;
      case S::Down:
        input.injectKey(input.menuButton(B::Down));
        break;
      case S::Left:
        input.injectKey(input.menuButton(B::Left));  // the side-rocker role: switch tab
        break;
      case S::Right:
        input.injectKey(input.menuButton(B::Right));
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
