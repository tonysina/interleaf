#pragma once

// The X3 is button-only. Firmware builds must keep the SDK board selection in
// lockstep: a touch-capable board config would need the removed touch UI.
#if !defined(SIMULATOR)
#include <BoardConfig.h>
#if FREEINK_CAP_TOUCH
#error "InterLeaf supports only the button-only X3 board (FREEINK_CAP_TOUCH must be 0)"
#endif
#endif
