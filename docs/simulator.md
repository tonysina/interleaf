---
title: Simulator
nav_order: 15
---

# Development Device Simulator

CrossInk can run in the [CrossPoint simulator](https://github.com/uxjulia/crosspoint-simulator), which renders the e-ink display in an SDL2 window. Use it for quick sanity checks without flashing firmware every time.

## Platform Support

The X3 simulator uses SDL2 and PlatformIO’s native platform.

## Prerequisites

```sh
# macOS
brew install sdl2

# Linux (Debian/Ubuntu)
sudo apt install libsdl2-dev
```

## Setup

Place EPUB books in `./fs_/books/` relative to the project root. That maps to the SD-card `/books/` path on device.

## Build And Run

```sh
PLATFORMIO_BUILD_DIR=.pio/build-sim pio run -e simulator-X3
.pio/build-sim/simulator-X3/program
```

## Keyboard Controls

| Key | Action |
| --- | --- |
| Up / Down | Page back / forward (side buttons) |
| Left / Right | Left / right front buttons |
| Return | Confirm / Select |
| Escape | Back |
| P | Power |

In portrait, the screen sits in a drawing of the X3 (front rockers, side buttons, power on top): click or hold a drawn button to press or hold it. The grey letters name its Mac key.

The window runs in its own viewer process. A simulated wake or restart relaunches only the firmware process (as the X3 reboots), so the window stays open and in place.

## Cache Note

On first open of an EPUB, an **Indexing...** popup appears while the section cache is built in `.crosspoint/`.

If rendering looks stale after a code change, delete `./fs_/.crosspoint/` to clear simulator caches.
