#include "HalDisplay.h"

#include "esp_heap_caps.h"

// Keep the font dependency visible to PlatformIO across the renderer/HAL cycle.
#include <EpdFontFamily.h>
#include <GfxRenderer.h>
#include <SDL.h>
#include <signal.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "HalGPIO.h"
#include "SimulatorInput.h"

static SDL_Window* window = nullptr;
static SDL_Renderer* sdl_renderer = nullptr;
static SDL_Texture* texture = nullptr;
// Render the simulator at full panel size. The previous 0.5x window was too
// small. With 1:1 pixel mapping, the simulator can be used for testing fine
// details.
static constexpr int SIMULATOR_WINDOW_SCALE = 1;
// Physical bezels can cover the outermost panel pixels. Keep the framebuffer at
// the real panel size, but crop the visible SDL viewport to mimic that.
static constexpr int SIMULATOR_BEZEL_INSET = 2;
static constexpr int SIMULATOR_VISIBLE_PANEL_WIDTH = HalDisplay::DISPLAY_WIDTH - (SIMULATOR_BEZEL_INSET * 2);
static constexpr int SIMULATOR_VISIBLE_PANEL_HEIGHT = HalDisplay::DISPLAY_HEIGHT - (SIMULATOR_BEZEL_INSET * 2);
static constexpr int SIMULATOR_VISIBLE_WINDOW_WIDTH = SIMULATOR_VISIBLE_PANEL_WIDTH * SIMULATOR_WINDOW_SCALE;
static constexpr int SIMULATOR_VISIBLE_WINDOW_HEIGHT = SIMULATOR_VISIBLE_PANEL_HEIGHT * SIMULATOR_WINDOW_SCALE;
// Portrait: the panel sits in a drawn X3 body with clickable buttons. Proportions measured from a front photo of the
// X3 (97.6 x 63.7 mm), scaled so the screen is the panel's 524 x 788: bezels 60 side / 52 top, a 165 px chin
// holding the two front rockers, one button on each side near the top, power on the top edge toward the right.
static constexpr int kFrameMargin = 12;  // desk around the body; the side and power buttons stick out into it
static constexpr int kBezelSide = 60;
static constexpr int kBezelTop = 52;
static constexpr int kChin = 165;
static constexpr int kBodyWidth = 524 + 2 * kBezelSide;
static constexpr int kBodyHeight = kBezelTop + 788 + kChin;
static constexpr int kPanelX = kFrameMargin + kBezelSide;  // portrait panel origin in the window
static constexpr int kPanelY = kFrameMargin + kBezelTop;
static constexpr int kFrameWidth = kBodyWidth + 2 * kFrameMargin;
static constexpr int kFrameHeight = kBodyHeight + 2 * kFrameMargin;
static_assert(SIMULATOR_VISIBLE_PANEL_WIDTH > 0, "Simulator bezel inset is too large for display width");
static_assert(SIMULATOR_VISIBLE_PANEL_HEIGHT > 0, "Simulator bezel inset is too large for display height");
static_assert(SIMULATOR_VISIBLE_WINDOW_HEIGHT == 524 && SIMULATOR_VISIBLE_WINDOW_WIDTH == 788,
              "The drawn X3 body is measured around a 524 x 788 portrait panel");

// Pixel buffer written by the render task, read by the main thread for
// SDL_RenderPresent. On macOS, SDL calls must happen on the main thread.
static uint32_t pixelBuf[HalDisplay::DISPLAY_WIDTH * HalDisplay::DISPLAY_HEIGHT];
static std::atomic<bool> pendingPresent{false};
// Written by HalGPIO::update() (which owns SDL event polling); read by
// shouldQuit().
std::atomic<bool> quitRequested{false};

static int currentWindowWidth = 0;
static int currentWindowHeight = 0;

void simulatorWindowPointToPanelNormalized(const int windowX, const int windowY, float& nx, float& ny) {
  extern GfxRenderer renderer;
  const bool portrait =
      renderer.getOrientation() == GfxRenderer::Portrait || renderer.getOrientation() == GfxRenderer::PortraitInverted;
  const int logicalX = windowX - (portrait ? kPanelX : 0) + SIMULATOR_BEZEL_INSET;
  const int logicalY = windowY - (portrait ? kPanelY : 0) + SIMULATOR_BEZEL_INSET;
  int panelX = 0;
  int panelY = 0;

  switch (renderer.getOrientation()) {
    case GfxRenderer::Portrait:
      panelX = logicalY;
      panelY = HalDisplay::DISPLAY_HEIGHT - 1 - logicalX;
      break;
    case GfxRenderer::PortraitInverted:
      panelX = HalDisplay::DISPLAY_WIDTH - 1 - logicalY;
      panelY = logicalX;
      break;
    case GfxRenderer::LandscapeClockwise:
      panelX = HalDisplay::DISPLAY_WIDTH - 1 - logicalX;
      panelY = HalDisplay::DISPLAY_HEIGHT - 1 - logicalY;
      break;
    case GfxRenderer::LandscapeCounterClockwise:
    default:
      panelX = logicalX;
      panelY = logicalY;
      break;
  }

  panelX = std::clamp(panelX, 0, static_cast<int>(HalDisplay::DISPLAY_WIDTH) - 1);
  panelY = std::clamp(panelY, 0, static_cast<int>(HalDisplay::DISPLAY_HEIGHT) - 1);
  nx = static_cast<float>(panelX) / (HalDisplay::DISPLAY_WIDTH - 1);
  ny = static_cast<float>(panelY) / (HalDisplay::DISPLAY_HEIGHT - 1);
}

namespace {

struct GrayscalePreviewState {
  std::array<uint8_t, HalDisplay::BUFFER_SIZE> bwBase{};
  std::array<uint8_t, HalDisplay::BUFFER_SIZE> lsbPlane{};
  std::array<uint8_t, HalDisplay::BUFFER_SIZE> msbPlane{};
  bool bwBaseValid = false;
  bool lsbValid = false;
  bool msbValid = false;
};

constexpr uint8_t kGrayWhite = 255;
constexpr uint8_t kGrayLight = 200;
constexpr uint8_t kGrayDark = 96;
constexpr uint8_t kGrayBlack = 0;

GrayscalePreviewState grayscalePreviewState;
std::array<uint8_t, HalDisplay::BUFFER_SIZE> frameBufferStorage{};
bool frameBufferLent = false;

struct ScreenshotEvent {
  unsigned long atMs;
  std::string path;
  bool handled = false;
};

std::vector<ScreenshotEvent> screenshotEvents;
bool screenshotEventsInitialized = false;

void initializeScreenshotEvents() {
  if (screenshotEventsInitialized) return;
  screenshotEventsInitialized = true;

  const char* schedule = std::getenv("CROSSPOINT_SIM_SCREENSHOTS");
  if (!schedule || schedule[0] == '\0') return;

  const std::string spec(schedule);
  size_t start = 0;
  while (start < spec.size()) {
    const size_t end = spec.find(';', start);
    const std::string item = spec.substr(start, end == std::string::npos ? std::string::npos : end - start);
    const size_t colon = item.find(':');
    if (colon != std::string::npos && colon + 1 < item.size()) {
      screenshotEvents.push_back({std::strtoul(item.substr(0, colon).c_str(), nullptr, 10), item.substr(colon + 1)});
    }
    if (end == std::string::npos) break;
    start = end + 1;
  }
}

bool hasDueScreenshot() {
  initializeScreenshotEvents();
  const unsigned long now = millis();
  for (const auto& event : screenshotEvents) {
    if (!event.handled && event.atMs <= now) return true;
  }
  return false;
}

bool saveRendererBmp(const std::string& path) {
  // The 1.65 MB pixel copy is the simulator's, not the firmware's: keep it out of the modelled X3 heap.
  simulator_heap::BusyScope uncounted;
  int width = 0;
  int height = 0;
  if (SDL_GetRendererOutputSize(sdl_renderer, &width, &height) != 0 || width <= 0 || height <= 0) {
    std::cerr << "[SIM] Cannot determine screenshot size: " << SDL_GetError() << std::endl;
    return false;
  }

  // Keep only the panel: the drawn X3 body around a portrait panel is not part of the screen.
  SDL_Rect panel = {0, 0, width, height};
  if (currentWindowWidth == kFrameWidth && currentWindowHeight == kFrameHeight) {
    const int scale = width / kFrameWidth;  // Retina output pixels per window point
    panel = {kPanelX * scale, kPanelY * scale, SIMULATOR_VISIBLE_WINDOW_HEIGHT * scale,
             SIMULATOR_VISIBLE_WINDOW_WIDTH * scale};
    width = panel.w;
    height = panel.h;
  }
  std::vector<uint32_t> pixels(static_cast<size_t>(width) * height);
  if (SDL_RenderReadPixels(sdl_renderer, &panel, SDL_PIXELFORMAT_ARGB8888, pixels.data(), width * sizeof(uint32_t)) !=
      0) {
    std::cerr << "[SIM] Cannot read screenshot pixels: " << SDL_GetError() << std::endl;
    return false;
  }

  SDL_Surface* surface = SDL_CreateRGBSurfaceWithFormatFrom(pixels.data(), width, height, 32, width * sizeof(uint32_t),
                                                            SDL_PIXELFORMAT_ARGB8888);
  if (!surface) {
    std::cerr << "[SIM] Cannot create screenshot surface: " << SDL_GetError() << std::endl;
    return false;
  }

  const bool saved = SDL_SaveBMP(surface, path.c_str()) == 0;
  if (!saved) {
    std::cerr << "[SIM] Cannot save screenshot " << path << ": " << SDL_GetError() << std::endl;
  } else {
    std::cerr << "[SIM] Saved screenshot: " << path << std::endl;
  }
  SDL_FreeSurface(surface);
  return saved;
}

bool sendScreenshotRequest(const std::string& path);  // below, with the viewer link

void captureDueScreenshots() {
  const unsigned long now = millis();
  for (auto& event : screenshotEvents) {
    if (event.handled || event.atMs > now) continue;
    event.handled = true;
    sendScreenshotRequest(event.path);
  }
}

uint32_t argbGray(uint8_t level) {
  return 0xFF000000u | (static_cast<uint32_t>(level) << 16) | (static_cast<uint32_t>(level) << 8) | level;
}

bool getBit(const uint8_t* buffer, int x, int y) {
  const int byteIdx = (y * HalDisplay::DISPLAY_WIDTH + x) / 8;
  const int bitIdx = 7 - (x % 8);
  return (buffer[byteIdx] & (1 << bitIdx)) != 0;
}

void renderBwPixels(const uint8_t* fb) {
  const bool invert = display.isInverted();
  for (int y = 0; y < HalDisplay::DISPLAY_HEIGHT; y++) {
    for (int x = 0; x < HalDisplay::DISPLAY_WIDTH; x++) {
      const bool white = getBit(fb, x, y);
      pixelBuf[y * HalDisplay::DISPLAY_WIDTH + x] = (white != invert) ? 0xFFFFFFFFu : 0xFF000000u;
    }
  }
  pendingPresent.store(true);
}

void clearGrayscalePlanes() {
  grayscalePreviewState.lsbPlane.fill(0);
  grayscalePreviewState.msbPlane.fill(0);
  grayscalePreviewState.lsbValid = false;
  grayscalePreviewState.msbValid = false;
}

void snapshotBwBase(const uint8_t* fb) {
  memcpy(grayscalePreviewState.bwBase.data(), fb, HalDisplay::BUFFER_SIZE);
  grayscalePreviewState.bwBaseValid = true;
  clearGrayscalePlanes();
}

void copyPlane(std::array<uint8_t, HalDisplay::BUFFER_SIZE>& dst, const uint8_t* src, bool& valid) {
  if (!src) {
    valid = false;
    dst.fill(0);
    return;
  }
  memcpy(dst.data(), src, HalDisplay::BUFFER_SIZE);
  valid = true;
}

void composeGrayscalePreview() {
  const uint8_t* bwBase =
      grayscalePreviewState.bwBaseValid ? grayscalePreviewState.bwBase.data() : display.getFrameBuffer();
  for (int y = 0; y < HalDisplay::DISPLAY_HEIGHT; y++) {
    for (int x = 0; x < HalDisplay::DISPLAY_WIDTH; x++) {
      const bool baseWhite = getBit(bwBase, x, y);
      const bool lsbActive = grayscalePreviewState.lsbValid && getBit(grayscalePreviewState.lsbPlane.data(), x, y);
      const bool msbActive = grayscalePreviewState.msbValid && getBit(grayscalePreviewState.msbPlane.data(), x, y);

      uint8_t level = kGrayWhite;
      if (!baseWhite) {
        if (msbActive) {
          level = lsbActive ? kGrayDark : kGrayLight;
        } else if (lsbActive) {
          level = kGrayDark;
        } else {
          level = kGrayBlack;
        }
      }

      if (display.isInverted()) level = static_cast<uint8_t>(255 - level);
      pixelBuf[y * HalDisplay::DISPLAY_WIDTH + x] = argbGray(level);
    }
  }
  pendingPresent.store(true);
}

}  // namespace

static bool isPortraitOrientation(GfxRenderer::Orientation orientation) {
  return orientation == GfxRenderer::Portrait || orientation == GfxRenderer::PortraitInverted;
}

static void getLogicalWindowSize(GfxRenderer::Orientation orientation, int* width, int* height) {
  const bool isPortrait = isPortraitOrientation(orientation);
  *width = isPortrait ? kFrameWidth : SIMULATOR_VISIBLE_WINDOW_WIDTH;
  *height = isPortrait ? kFrameHeight : SIMULATOR_VISIBLE_WINDOW_HEIGHT;
}

// Key legend under the portrait panel: which Mac key presses which X3 button. A tiny built-in
// 5x7 font keeps it free of a font library. Window-only: screenshots crop it off.
static const char* legendGlyph(char c) {
  switch (c) {
    case 'A':
      return "01110100011000111111100011000110001";
    case 'C':
      return "01110100011000010000100001000101110";
    case 'D':
      return "11110100011000110001100011000111110";
    case 'E':
      return "11111100001000011110100001000011111";
    case 'H':
      return "10001100011000111111100011000110001";
    case 'M':
      return "10001110111010110101100011000110001";
    case 'I':
      return "01110001000010000100001000010001110";
    case 'L':
      return "10000100001000010000100001000011111";
    case 'N':
      return "10001110011010110011100011000110001";
    case 'O':
      return "01110100011000110001100011000101110";
    case 'P':
      return "11110100011000111110100001000010000";
    case 'R':
      return "11110100011000111110101001001010001";
    case 'S':
      return "01111100001000001110000010000111110";
    case 'T':
      return "11111001000010000100001000010000100";
    case 'U':
      return "10001100011000110001100011000101110";
    case 'W':
      return "10001100011000110101101011010101010";
    case '<':
      return "00000001000100011111010000010000000";  // left arrow
    case '>':
      return "00000001000001011111000100010000000";  // right arrow
    case '^':
      return "00100011101010100100001000010000000";  // up arrow
    case 'v':
      return "00000001000010000100101010111000100";  // down arrow
    case '/':
      return "00001000100001000100010000100010000";
    default:
      return nullptr;
  }
}

static void drawLegendText(int x, int y, const char* text, bool centered) {
  constexpr int px = 2;
  constexpr int advance = 6 * px;
  if (centered) x -= (static_cast<int>(strlen(text)) * advance - px) / 2;
  for (const char* c = text; *c != '\0'; ++c, x += advance) {
    const char* g = legendGlyph(*c);
    if (!g) continue;
    for (int i = 0; i < 35; ++i) {
      if (g[i] != '1') continue;
      const SDL_Rect r = {x + (i % 5) * px, y + (i / 5) * px, px, px};
      SDL_RenderFillRect(sdl_renderer, &r);
    }
  }
}

// A clickable X3 button: its drawn shape, its click area (larger, so thin edge buttons are easy to hit) and its key.
struct DeviceButton {
  int button;  // HalGPIO::BTN_*
  SDL_Rect shape;
  SDL_Rect hit;
  const char* label;
  int labelX;
  int labelY;
};
static constexpr int kBodyX = kFrameMargin;
static constexpr int kBodyY = kFrameMargin;
static constexpr int kRockerY = kBodyY + 944;  // the two front rockers: 198 x 24, 28 apart, centred in the chin
static constexpr int kRockerLeftX = kBodyX + 112;
static constexpr int kRockerRightX = kBodyX + 338;
static constexpr int kSideY = kBodyY + 160;  // side buttons: 123 px tall, 16-28 % down the body
static constexpr int kPowerX = kBodyX + 481;
// Side buttons follow the firmware's naming (docs/controls.md): Left/Up on the left, Right/Down on the right.
static constexpr DeviceButton kDeviceButtons[] = {
    {HalGPIO::BTN_BACK,
     {kRockerLeftX, kRockerY, 99, 24},
     {kRockerLeftX, kRockerY - 8, 99, 40},
     "ESC",
     kRockerLeftX + 50,
     kRockerY + 5},
    {HalGPIO::BTN_CONFIRM,
     {kRockerLeftX + 99, kRockerY, 99, 24},
     {kRockerLeftX + 99, kRockerY - 8, 99, 40},
     "RETURN",
     kRockerLeftX + 149,
     kRockerY + 5},
    {HalGPIO::BTN_LEFT,
     {kRockerRightX, kRockerY, 99, 24},
     {kRockerRightX, kRockerY - 8, 99, 40},
     "<",
     kRockerRightX + 50,
     kRockerY + 5},
    {HalGPIO::BTN_RIGHT,
     {kRockerRightX + 99, kRockerY, 99, 24},
     {kRockerRightX + 99, kRockerY - 8, 99, 40},
     ">",
     kRockerRightX + 149,
     kRockerY + 5},
    {HalGPIO::BTN_UP, {kBodyX - 6, kSideY, 6, 123}, {0, kSideY, kBodyX + 30, 123}, "^", kBodyX + 24, kSideY + 55},
    {HalGPIO::BTN_DOWN,
     {kBodyX + kBodyWidth, kSideY, 6, 123},
     {kBodyX + kBodyWidth - 30, kSideY, kBodyX + 30, 123},
     "v",
     kBodyX + kBodyWidth - 24,
     kSideY + 55},
    {HalGPIO::BTN_POWER, {kPowerX, kBodyY - 6, 76, 6}, {kPowerX, 0, 76, kBodyY + 30}, "P", kPowerX + 38, kBodyY + 14},
};

// Fill a rectangle with rounded corners, one scanline at a time (SDL2 has no rounded primitive).
static void fillRoundedRect(const SDL_Rect& r, const int radius) {
  for (int dy = 0; dy < r.h; ++dy) {
    int edge = -1;  // rows from the corner circles' centre line, inside a corner band only
    if (dy < radius) edge = radius - dy;
    if (dy >= r.h - radius) edge = dy - (r.h - radius - 1);
    const int inset =
        edge < 0 ? 0 : radius - static_cast<int>(std::sqrt(static_cast<float>(radius * radius - edge * edge)));
    SDL_RenderDrawLine(sdl_renderer, r.x + inset, r.y + dy, r.x + r.w - 1 - inset, r.y + dy);
  }
}

// Draw the X3 body under the portrait panel (the panel is copied on top). Screenshots read the panel rect only.
static void drawDeviceFrame() {
  // Edge buttons first (they stick out from under the body), then the body and the front rockers.
  SDL_SetRenderDrawColor(sdl_renderer, 58, 58, 62, 255);
  for (const auto& b : kDeviceButtons) {
    if (b.button == HalGPIO::BTN_UP || b.button == HalGPIO::BTN_DOWN || b.button == HalGPIO::BTN_POWER)
      fillRoundedRect(b.shape, 2);
  }
  SDL_SetRenderDrawColor(sdl_renderer, 30, 30, 32, 255);
  fillRoundedRect({kBodyX, kBodyY, kBodyWidth, kBodyHeight}, 28);
  SDL_SetRenderDrawColor(sdl_renderer, 52, 52, 56, 255);  // each front rocker is one bar holding two buttons
  fillRoundedRect({kRockerLeftX, kRockerY, 198, 24}, 10);
  fillRoundedRect({kRockerRightX, kRockerY, 198, 24}, 10);
  SDL_SetRenderDrawColor(sdl_renderer, 20, 20, 22, 255);  // the seam between each rocker's two halves
  SDL_RenderDrawLine(sdl_renderer, kRockerLeftX + 99, kRockerY + 3, kRockerLeftX + 99, kRockerY + 20);
  SDL_RenderDrawLine(sdl_renderer, kRockerRightX + 99, kRockerY + 3, kRockerRightX + 99, kRockerY + 20);
  // Mac keys, in grey: which key presses each button (clicking it works too).
  SDL_SetRenderDrawColor(sdl_renderer, 150, 150, 155, 255);
  for (const auto& b : kDeviceButtons) drawLegendText(b.labelX, b.labelY, b.label, true);
  drawLegendText(kBodyX + kBodyWidth / 2, kRockerY + 34, "H HOME   S SLEEP", true);
}

int simulatorDeviceButtonAt(const int windowX, const int windowY) {
  extern GfxRenderer renderer;
  if (!isPortraitOrientation(renderer.getOrientation())) return -1;  // the body is drawn in portrait only
  const SDL_Point p = {windowX, windowY};
  for (const auto& b : kDeviceButtons) {
    if (SDL_PointInRect(&p, &b.hit)) return b.button;
  }
  return -1;
}

static void applyWindowGeometryIfNeeded(GfxRenderer::Orientation orientation) {
  if (!window || !sdl_renderer) return;

  int winW = 0;
  int winH = 0;
  getLogicalWindowSize(orientation, &winW, &winH);
  if (winW == currentWindowWidth && winH == currentWindowHeight) return;

  SDL_SetWindowSize(window, winW, winH);
  SDL_RenderSetLogicalSize(sdl_renderer, winW, winH);
  currentWindowWidth = winW;
  currentWindowHeight = winH;
}

// ---- Viewer process -----------------------------------------------------------------------------------------------
// The window lives in a viewer process that stays open while the firmware relaunches itself: a simulated deep-sleep
// wake or restart execs a fresh firmware process (the X3 reboots), and the window must not close and reopen with it.
// Two pipes, inherited across that exec, join the processes: the viewer sends SDL input events to the firmware, the
// firmware sends finished frames and screenshot requests to the viewer. The firmware process never opens a window.
// The launched process stays the firmware (scripts keep its PID and exit code); the viewer is a fresh exec of the same
// binary (a forked child must not use Cocoa: it lost Retina scaling) and exits when the firmware's pipe closes.
namespace {

constexpr const char* WINDOW_TITLE = "InterLeaf X3 Simulator";
constexpr const char* kViewerFdsEnv = "CROSSPOINT_SIM_VIEWER_FDS";    // firmware: "eventRead,frameWrite"
constexpr const char* kViewerRoleEnv = "CROSSPOINT_SIM_VIEWER_ROLE";  // viewer: "eventWrite,frameRead"
constexpr Uint32 kScreenshotSavedEvent = SDL_USEREVENT + 0x5153;      // viewer -> firmware: screenshot written
enum : uint32_t { kLinkFrame = 1, kLinkScreenshot = 2 };
struct LinkHeader {
  uint32_t type;
  int32_t orientation;
  uint32_t length;
};
int eventReadFd = -1;   // firmware: SDL events from the viewer
int frameWriteFd = -1;  // firmware: frames and screenshot requests to the viewer
std::atomic<bool> hostKeyDown[SDL_NUM_SCANCODES];
std::atomic<uint16_t> hostKeyMods{0};
// Forwarded input waits here, not in SDL's queue: SDL_PushEvent of a text event with no window in the process
// crashes the SDL2-on-SDL3 compatibility library (SIGSEGV in SDL_PushEvent_REAL, 2026-12-01).
std::mutex forwardedMutex;
std::array<SDL_Event, 256> forwarded;  // fixed ring: no heap; a full ring drops input (a 256-event backlog)
size_t forwardedHead = 0;
size_t forwardedCount = 0;
std::mutex screenshotMutex;
std::condition_variable screenshotSaved;
int screenshotsSaved = 0;

bool writeAll(const int fd, const void* data, size_t size) {
  const auto* p = static_cast<const uint8_t*>(data);
  while (size > 0) {
    const ssize_t n = write(fd, p, size);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) return false;
    p += n;
    size -= static_cast<size_t>(n);
  }
  return true;
}

bool readAll(const int fd, void* data, size_t size) {
  auto* p = static_cast<uint8_t*>(data);
  while (size > 0) {
    const ssize_t n = read(fd, p, size);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) return false;  // EOF: the other process is gone
    p += n;
    size -= static_cast<size_t>(n);
  }
  return true;
}

// Firmware: queue the viewer's input for HalGPIO (simulatorPollForwardedEvent). SDL's keyboard state only follows a
// window's events, so the keys held are tracked here too (simulatorKeyDown). SDL_INIT_EVENTS keeps SDL's own queue
// for events the smoke tests push.
void startFirmwareLink() {
  static bool started = false;
  if (started) return;
  started = true;
  simulator_heap::BusyScope uncounted;
  if (SDL_Init(SDL_INIT_EVENTS) < 0) {
    std::cerr << "SDL could not initialize! SDL_Error: " << SDL_GetError() << std::endl;
    return;
  }
  if (eventReadFd < 0) return;  // no viewer: headless
  std::thread([] {
    simulator_heap::BusyScope uncountedThread;
    SDL_Event e;
    while (readAll(eventReadFd, &e, sizeof(e))) {
      if (e.type == kScreenshotSavedEvent) {
        std::lock_guard<std::mutex> lock(screenshotMutex);
        ++screenshotsSaved;
        screenshotSaved.notify_all();
        continue;
      }
      if (e.type == SDL_KEYDOWN || e.type == SDL_KEYUP) {
        if (e.key.keysym.scancode < SDL_NUM_SCANCODES) hostKeyDown[e.key.keysym.scancode] = e.type == SDL_KEYDOWN;
        hostKeyMods = e.key.keysym.mod;
      }
      std::lock_guard<std::mutex> lock(forwardedMutex);
      if (forwardedCount < forwarded.size()) forwarded[(forwardedHead + forwardedCount++) % forwarded.size()] = e;
    }
    quitRequested.store(true);  // the viewer closed
  }).detach();
}

void sendFrame(const GfxRenderer::Orientation orientation) {
  if (frameWriteFd < 0) return;
  const LinkHeader header{kLinkFrame, static_cast<int32_t>(orientation), sizeof(pixelBuf)};
  writeAll(frameWriteFd, &header, sizeof(header)) && writeAll(frameWriteFd, pixelBuf, sizeof(pixelBuf));
}

// Waits until the viewer has written the file, as when the firmware saved it itself: scripts read it right after.
bool sendScreenshotRequest(const std::string& path) {
  if (frameWriteFd < 0) return false;
  std::unique_lock<std::mutex> lock(screenshotMutex);
  const int target = screenshotsSaved + 1;
  const LinkHeader header{kLinkScreenshot, 0, static_cast<uint32_t>(path.size())};
  if (!writeAll(frameWriteFd, &header, sizeof(header)) || !writeAll(frameWriteFd, path.data(), path.size())) {
    return false;
  }
  return screenshotSaved.wait_for(lock, std::chrono::seconds(10), [&] { return screenshotsSaved >= target; });
}

// Viewer: draw one frame of the firmware's panel pixels inside the drawn X3 (the caller presents it).
void renderWindow(const GfxRenderer::Orientation orientation, const uint32_t* pixels) {
  applyWindowGeometryIfNeeded(orientation);
  SDL_UpdateTexture(texture, nullptr, pixels, HalDisplay::DISPLAY_WIDTH * sizeof(uint32_t));
  SDL_SetRenderDrawColor(sdl_renderer, 228, 228, 226, 255);  // desk around the drawn body
  SDL_RenderClear(sdl_renderer);
  if (isPortraitOrientation(orientation)) drawDeviceFrame();

  const SDL_Rect src = {SIMULATOR_BEZEL_INSET, SIMULATOR_BEZEL_INSET, SIMULATOR_VISIBLE_PANEL_WIDTH,
                        SIMULATOR_VISIBLE_PANEL_HEIGHT};
  const SDL_Rect landscapeDst = {0, 0, SIMULATOR_VISIBLE_WINDOW_WIDTH, SIMULATOR_VISIBLE_WINDOW_HEIGHT};

  // For portrait modes the landscape panel texture must be rotated to fill the
  // portrait window. SDL_RenderCopyEx rotates around the centre of dst, so dst
  // must stay landscape-oriented and be offset so its centre coincides with the
  // window centre. After rotation the result fills the portrait window.
  //
  // Portrait rotateCoordinates stores content rotated 90° CCW in the physical
  // buffer, so we rotate +90° CW here to undo it. PortraitInverted stores
  // content rotated 90° CW → undo with -90°.
  switch (orientation) {
    case GfxRenderer::Portrait: {
      // dst centre = window centre, landscape-sized panel texture.
      SDL_Rect dst = {kPanelX + (SIMULATOR_VISIBLE_WINDOW_HEIGHT - SIMULATOR_VISIBLE_WINDOW_WIDTH) / 2,
                      kPanelY + (SIMULATOR_VISIBLE_WINDOW_WIDTH - SIMULATOR_VISIBLE_WINDOW_HEIGHT) / 2,
                      SIMULATOR_VISIBLE_WINDOW_WIDTH, SIMULATOR_VISIBLE_WINDOW_HEIGHT};
      SDL_RenderCopyEx(sdl_renderer, texture, &src, &dst, 90.0, nullptr, SDL_FLIP_NONE);
      break;
    }
    case GfxRenderer::PortraitInverted: {
      SDL_Rect dst = {kPanelX + (SIMULATOR_VISIBLE_WINDOW_HEIGHT - SIMULATOR_VISIBLE_WINDOW_WIDTH) / 2,
                      kPanelY + (SIMULATOR_VISIBLE_WINDOW_WIDTH - SIMULATOR_VISIBLE_WINDOW_HEIGHT) / 2,
                      SIMULATOR_VISIBLE_WINDOW_WIDTH, SIMULATOR_VISIBLE_WINDOW_HEIGHT};
      SDL_RenderCopyEx(sdl_renderer, texture, &src, &dst, -90.0, nullptr, SDL_FLIP_NONE);
      break;
    }
    case GfxRenderer::LandscapeClockwise: {
      SDL_RenderCopyEx(sdl_renderer, texture, &src, &landscapeDst, 180.0, nullptr, SDL_FLIP_NONE);
      break;
    }
    default: {
      SDL_RenderCopy(sdl_renderer, texture, &src, &landscapeDst);
      break;
    }
  }
}

[[noreturn]] void runViewer(const int eventWriteFd, const int frameReadFd) {
  simulator_heap::BusyScope uncounted;  // the viewer models nothing: all of its memory is the Mac's
  signal(SIGPIPE, SIG_IGN);             // a firmware that exits mid-write must not kill the window
  if (SDL_Init(SDL_INIT_VIDEO) < 0) {
    std::cerr << "SDL could not initialize! SDL_Error: " << SDL_GetError() << std::endl;
    _exit(1);  // the firmware sees its event pipe close and quits
  }
  GfxRenderer::Orientation orientation = GfxRenderer::Portrait;

  int winW = 0;
  int winH = 0;
  getLogicalWindowSize(orientation, &winW, &winH);

  // SDL_WINDOW_ALLOW_HIGHDPI lets the renderer use full Retina/HiDPI pixels on
  // macOS so we get crisp 1:1 rendering instead of a blurry upscale.
  // A click on the window while another app is in front presses the button instead of only focusing the window.
  SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
  window = SDL_CreateWindow(WINDOW_TITLE, SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, winW, winH,
                            SDL_WINDOW_SHOWN | SDL_WINDOW_ALLOW_HIGHDPI);
  sdl_renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED);

  // Keep all rendering logic in logical (winW×winH) coordinates; SDL maps to
  // drawable pixels.
  SDL_RenderSetLogicalSize(sdl_renderer, winW, winH);
  currentWindowWidth = winW;
  currentWindowHeight = winH;

  // Linear filtering: Bayer-dithered pixels average to correct gray at scaled
  // sizes rather than showing harsh black/white patterns.
  SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
  texture = SDL_CreateTexture(sdl_renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING,
                              HalDisplay::DISPLAY_WIDTH, HalDisplay::DISPLAY_HEIGHT);

  std::vector<uint32_t> pixels(HalDisplay::DISPLAY_WIDTH * HalDisplay::DISPLAY_HEIGHT, 0xFFFFFFFFu);
  renderWindow(orientation, pixels.data());
  SDL_RenderPresent(sdl_renderer);

  // Frames arrive on a reader thread (a 1.6 MB frame must not stall the event loop); SDL draws on this thread only.
  struct Message {
    LinkHeader header;
    std::vector<uint8_t> payload;
  };
  std::mutex queueMutex;
  std::deque<Message> queue;
  std::atomic<bool> firmwareGone{false};
  std::thread reader([&] {
    simulator_heap::BusyScope uncountedThread;
    Message m;
    while (readAll(frameReadFd, &m.header, sizeof(m.header))) {
      m.payload.resize(m.header.length);
      if (!readAll(frameReadFd, m.payload.data(), m.payload.size())) break;
      std::lock_guard<std::mutex> lock(queueMutex);
      queue.push_back(std::move(m));
      m = Message{};
    }
    firmwareGone = true;  // EOF: the firmware process exited (an exec for a wake keeps the pipe open)
  });

  while (true) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      const bool forward = e.type == SDL_QUIT || e.type == SDL_KEYDOWN || e.type == SDL_KEYUP ||
                           e.type == SDL_TEXTINPUT || e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP ||
                           (e.type == SDL_MOUSEMOTION && (e.motion.state & SDL_BUTTON_LMASK) != 0);
      if (forward) writeAll(eventWriteFd, &e, sizeof(e));
    }
    std::deque<Message> batch;
    {
      std::lock_guard<std::mutex> lock(queueMutex);
      batch.swap(queue);
    }
    for (auto& m : batch) {
      if (m.header.type == kLinkFrame && m.payload.size() == pixels.size() * sizeof(uint32_t)) {
        orientation = static_cast<GfxRenderer::Orientation>(m.header.orientation);
        std::memcpy(pixels.data(), m.payload.data(), m.payload.size());
        renderWindow(orientation, pixels.data());
        SDL_RenderPresent(sdl_renderer);
      } else if (m.header.type == kLinkScreenshot) {
        renderWindow(orientation, pixels.data());  // read back before present: the back buffer holds this frame
        saveRendererBmp(std::string(m.payload.begin(), m.payload.end()));
        SDL_RenderPresent(sdl_renderer);
        SDL_Event saved{};
        saved.type = kScreenshotSavedEvent;
        writeAll(eventWriteFd, &saved, sizeof(saved));
      }
    }
    if (firmwareGone && batch.empty()) {
      std::lock_guard<std::mutex> lock(queueMutex);
      if (queue.empty()) break;
    }
    SDL_Delay(2);
  }
  reader.join();
  SDL_Quit();
  _exit(0);
}

}  // namespace

void simulatorStartViewer(char** argv) {
  if (const char* role = std::getenv(kViewerRoleEnv)) {  // this process is the viewer
    int eventWriteFd = -1;
    int frameReadFd = -1;
    std::sscanf(role, "%d,%d", &eventWriteFd, &frameReadFd);
    runViewer(eventWriteFd, frameReadFd);
  }
  if (const char* fds = std::getenv(kViewerFdsEnv)) {  // the firmware relaunched itself (wake, restart)
    std::sscanf(fds, "%d,%d", &eventReadFd, &frameWriteFd);
    return;
  }
  int events[2];
  int frames[2];
  if (pipe(events) != 0 || pipe(frames) != 0) {
    std::perror("[SIM] viewer pipes");
    return;  // run without a window
  }
  const pid_t viewer = fork();
  if (viewer < 0) {
    std::perror("[SIM] viewer fork");
    return;
  }
  if (viewer == 0) {
    close(events[0]);
    close(frames[1]);
    char value[32];
    std::snprintf(value, sizeof(value), "%d,%d", events[1], frames[0]);
    setenv(kViewerRoleEnv, value, 1);
    execvp(argv[0], argv);
    std::perror("[SIM] viewer exec");
    _exit(1);
  }
  close(events[1]);
  close(frames[0]);
  eventReadFd = events[0];
  frameWriteFd = frames[1];
  char value[32];
  std::snprintf(value, sizeof(value), "%d,%d", eventReadFd, frameWriteFd);
  setenv(kViewerFdsEnv, value, 1);  // kept across the firmware's own relaunches
}

bool simulatorKeyDown(const int scancode) {
  return scancode >= 0 && scancode < SDL_NUM_SCANCODES && hostKeyDown[scancode].load();
}

uint16_t simulatorKeyMods() { return hostKeyMods.load(); }

bool simulatorPollForwardedEvent(SDL_Event* e) {
  std::lock_guard<std::mutex> lock(forwardedMutex);
  if (forwardedCount == 0) return false;
  *e = forwarded[forwardedHead];
  forwardedHead = (forwardedHead + 1) % forwarded.size();
  --forwardedCount;
  return true;
}

HalDisplay::HalDisplay() {}
HalDisplay::~HalDisplay() {}

void HalDisplay::begin() {
  // The device mallocs its frame buffer here (FreeInkDisplay::allocFrameBufferStorage,
  // single-buffer mode); the simulator keeps it static, so charge the device pool once.
  static void* const frameBufferCharge = heap_caps_malloc(BUFFER_SIZE, MALLOC_CAP_INTERNAL);
  (void)frameBufferCharge;
  // The window now lives in the viewer process (simulatorStartViewer). Opening it here used to cost 5,196 B of the
  // modelled heap on a normal launch, and the device calibration in device/tools/sim_x3.sh includes that: keep it.
  static void* const calibratedWindowCharge = heap_caps_malloc(5196, MALLOC_CAP_INTERNAL);
  (void)calibratedWindowCharge;
  startFirmwareLink();
}

void HalDisplay::begin(bool /*seamless*/) { begin(); }

void HalDisplay::clearScreen(uint8_t color) const { memset(getFrameBuffer(), color, BUFFER_SIZE); }

void HalDisplay::drawImage(const uint8_t* imageData, uint16_t x, uint16_t y, uint16_t w, uint16_t h, bool) const {
  uint8_t* fb = getFrameBuffer();
  const uint16_t imageWidthBytes = w / 8;
  for (uint16_t row = 0; row < h; row++) {
    const uint16_t destY = y + row;
    if (destY >= DISPLAY_HEIGHT) break;
    const uint16_t destOffset = destY * DISPLAY_WIDTH_BYTES + (x / 8);
    const uint16_t srcOffset = row * imageWidthBytes;
    for (uint16_t col = 0; col < imageWidthBytes; col++) {
      if ((x / 8 + col) >= DISPLAY_WIDTH_BYTES) break;
      fb[destOffset + col] = imageData[srcOffset + col];
    }
  }
}

void HalDisplay::drawImageTransparent(const uint8_t* imageData, uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                                      bool) const {
  uint8_t* fb = getFrameBuffer();
  const uint16_t imageWidthBytes = w / 8;
  for (uint16_t row = 0; row < h; row++) {
    const uint16_t destY = y + row;
    if (destY >= DISPLAY_HEIGHT) break;
    const uint16_t destOffset = destY * DISPLAY_WIDTH_BYTES + (x / 8);
    const uint16_t srcOffset = row * imageWidthBytes;
    for (uint16_t col = 0; col < imageWidthBytes; col++) {
      if ((x / 8 + col) >= DISPLAY_WIDTH_BYTES) break;
      fb[destOffset + col] &= imageData[srcOffset + col];
    }
  }
}

void HalDisplay::setInverted(bool value) { inverted = value; }

bool HalDisplay::toggleInverted() {
  inverted = !inverted;
  return inverted;
}

bool HalDisplay::isInverted() const { return inverted; }

void HalDisplay::displayBuffer(RefreshMode mode, bool turnOffScreen) { refreshDisplay(mode, turnOffScreen); }

void HalDisplay::displayBufferAsync(RefreshMode mode) {
  // SDL presentation is already handed off to the main thread. The framebuffer
  // conversion itself remains synchronous, so advertise no genuine overlap.
  refreshDisplay(mode, false);
}

void HalDisplay::waitRefreshComplete() {}

bool HalDisplay::supportsAsyncRefresh() const { return false; }

bool HalDisplay::supportsAsyncGrayscaleBase() const { return false; }

void HalDisplay::displayWindow(int, int, int, int) { refreshDisplay(RefreshMode::FAST_REFRESH, false); }

// Called from the render task (background thread): convert framebuffer to
// pixels and flag for present.
void HalDisplay::refreshDisplay(RefreshMode /*mode*/, bool /*turnOffScreen*/) {
  const uint8_t* fb = getFrameBuffer();
  snapshotBwBase(fb);
  renderBwPixels(fb);
}

// Called from the main thread (simulator_main.cpp): send the finished frame and any due screenshots to the viewer.
void HalDisplay::presentIfNeeded() {
  simulator_heap::BusyScope uncounted;  // the link is the Mac's, not the X3's
  const bool screenshotDue = hasDueScreenshot();
  if (!pendingPresent.load() && !screenshotDue) return;
  pendingPresent.store(false);
  extern GfxRenderer renderer;
  sendFrame(renderer.getOrientation());
  if (screenshotDue) captureDueScreenshots();  // after the frame: the viewer captures what it just drew
}

bool HalDisplay::shouldQuit() const { return quitRequested.load(); }

void HalDisplay::deepSleep() { presentIfNeeded(); }

uint8_t* HalDisplay::getFrameBuffer() const {
  if (frameBufferLent) {
    return nullptr;
  }
  return frameBufferStorage.data();
}

uint8_t* HalDisplay::lendFrameBufferStorage(uint32_t* sizeOut) {
  if (sizeOut) {
    *sizeOut = frameBufferLent ? 0 : BUFFER_SIZE;
  }
  if (frameBufferLent) {
    return nullptr;
  }
  frameBufferLent = true;
  return frameBufferStorage.data();
}

void HalDisplay::returnFrameBufferStorage() {
  if (!frameBufferLent) {
    return;
  }
  frameBufferStorage.fill(0xFF);
  frameBufferLent = false;
}

void HalDisplay::copyGrayscaleBuffers(const uint8_t* lsbBuffer, const uint8_t* msbBuffer) {
  copyGrayscaleLsbBuffers(lsbBuffer);
  copyGrayscaleMsbBuffers(msbBuffer);
}
void HalDisplay::displayGrayscaleBase(RefreshMode fallback, bool turnOffScreen) {
  displayBuffer(fallback, turnOffScreen);
}
void HalDisplay::preconditionGrayscale() {}
void HalDisplay::preconditionGrayscale(uint16_t, uint16_t, uint16_t, uint16_t) {}
void HalDisplay::copyGrayscaleLsbBuffers(const uint8_t* lsbBuffer) {
  copyPlane(grayscalePreviewState.lsbPlane, lsbBuffer, grayscalePreviewState.lsbValid);
}
void HalDisplay::copyGrayscaleMsbBuffers(const uint8_t* msbBuffer) {
  copyPlane(grayscalePreviewState.msbPlane, msbBuffer, grayscalePreviewState.msbValid);
}
void HalDisplay::cleanupGrayscaleBuffers(const uint8_t* bwBuffer) {
  if (bwBuffer) {
    snapshotBwBase(bwBuffer);
  } else {
    grayscalePreviewState.bwBaseValid = false;
    grayscalePreviewState.bwBase.fill(0);
    clearGrayscalePlanes();
  }
}
void HalDisplay::displayGrayBuffer(bool, const unsigned char*, bool) { composeGrayscalePreview(); }
void HalDisplay::displayFactoryGrayBuffer(bool) { composeGrayscalePreview(); }

void HalDisplay::writeGrayscalePlaneStrip(bool lsbPlane, const uint8_t* rows, uint16_t yStart, uint16_t numRows) {
  if (!rows || numRows == 0 || yStart >= DISPLAY_HEIGHT) {
    return;
  }

  const uint16_t rowsToCopy = (yStart + numRows > DISPLAY_HEIGHT) ? (DISPLAY_HEIGHT - yStart) : numRows;
  const size_t offset = static_cast<size_t>(yStart) * DISPLAY_WIDTH_BYTES;
  const size_t byteCount = static_cast<size_t>(rowsToCopy) * DISPLAY_WIDTH_BYTES;
  auto& plane = lsbPlane ? grayscalePreviewState.lsbPlane : grayscalePreviewState.msbPlane;
  memcpy(plane.data() + offset, rows, byteCount);
  if (lsbPlane) {
    grayscalePreviewState.lsbValid = true;
  } else {
    grayscalePreviewState.msbValid = true;
  }
}
bool HalDisplay::supportsStripGrayscale() const { return true; }

uint16_t HalDisplay::getDisplayWidth() const { return DISPLAY_WIDTH; }
uint16_t HalDisplay::getDisplayHeight() const { return DISPLAY_HEIGHT; }
uint16_t HalDisplay::getDisplayWidthBytes() const { return DISPLAY_WIDTH_BYTES; }
uint32_t HalDisplay::getBufferSize() const { return BUFFER_SIZE; }

HalDisplay display;
