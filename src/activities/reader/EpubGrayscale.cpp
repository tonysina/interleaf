#include "EpubGrayscale.h"

#include <Arduino.h>
#include <Epub/Page.h>
#include <GfxRenderer.h>
#include <Logging.h>
#include <Memory.h>
#include <MemoryBudget.h>

#include <algorithm>
#include <cstring>

namespace EpubGrayscale {

HeapByteBuffer allocateScratch(const int widthBytes, const int height, size_t& size) {
  size = 0;
  if (widthBytes <= 0 || height <= 0) return {};

  const size_t stripBytes = static_cast<size_t>(widthBytes) * std::min(height, GRAYSCALE_STRIP_ROWS);
  auto buffer = makeHeapByteBufferNoThrow(stripBytes);
  if (buffer) {
    size = stripBytes;
#if defined(ENABLE_SERIAL_LOG) && defined(LOG_LEVEL) && LOG_LEVEL >= 2
    const auto internal = MemoryBudget::snapshot();
    LOG_DBG("EPS", "Grayscale scratch: allocated default-heap strip bytes=%u free=%u max=%u",
            static_cast<unsigned>(stripBytes), internal.freeHeap, internal.maxAllocHeap);
#endif
  } else {
    const auto internal = MemoryBudget::snapshot();
    LOG_ERR("EPS", "OOM: grayscale strip (%u bytes, free=%u max=%u); falling back to BW snapshot",
            static_cast<unsigned>(stripBytes), internal.freeHeap, internal.maxAllocHeap);
  }
  return buffer;
}

bool runTiledGrayscalePass(GfxRenderer& renderer, const Page& page, const int fontId, const int marginLeft,
                           const int marginTop, const bool foregroundBlack, const bool needsTextGrayscale,
                           const bool needsImageGrayscale, uint8_t* scratch, const size_t scratchSize,
                           const bool asyncRefreshPending, bool* imageReplayFailed) {
  if (imageReplayFailed) *imageReplayFailed = false;
  const auto failedImageReplay = [&]() {
    if (asyncRefreshPending) renderer.waitRefreshComplete();
    renderer.setRenderMode(GfxRenderer::BW);
    if (imageReplayFailed) *imageReplayFailed = true;
    return false;
  };
  if ((!needsTextGrayscale && !needsImageGrayscale) || !renderer.supportsStripGrayscale()) {
    return false;
  }

  const int displayHeight = renderer.getDisplayHeight();
  const int displayWidthBytes = renderer.getDisplayWidthBytes();
  const size_t planeBytes = static_cast<size_t>(displayWidthBytes) * displayHeight;

  const auto renderPlaneToBuffer = [&](const GfxRenderer::RenderMode mode, uint8_t* buffer) {
    renderer.setRenderMode(mode);
    // A complete scratch plane needs only one page traversal. The target is
    // separate from the live BW framebuffer, just like an 80-row strip.
    renderer.beginStripTarget(buffer, 0, displayHeight);
    renderer.clearScreen(0x00);
    if (needsTextGrayscale) {
      page.renderText(renderer, fontId, marginLeft, marginTop, foregroundBlack);
    }
    const bool ok = !needsImageGrayscale || page.renderImages(renderer, fontId, marginLeft, marginTop);
    renderer.endStripTarget();
    return ok;
  };

  // Async overlap uses up to two additional whole-plane buffers (~48 KB each).
  // Keep these transient and off the task stack, leaving enough total and
  // contiguous heap for the next render allocations.
  constexpr size_t PLANE_BUFFER_FREE_HEAP_RESERVE = 60000;
  constexpr size_t PLANE_BUFFER_MAX_ALLOC_RESERVE = 16 * 1024;
  const auto planeBufferFits = [planeBytes] {
    return ESP.getFreeHeap() >= planeBytes + PLANE_BUFFER_FREE_HEAP_RESERVE &&
           ESP.getMaxAllocHeap() >= planeBytes + PLANE_BUFFER_MAX_ALLOC_RESERVE;
  };
  const auto allocatePlane = [planeBytes] { return makeHeapByteBufferNoThrow(planeBytes); };
  auto lsbPlaneBuf = (asyncRefreshPending && planeBufferFits()) ? allocatePlane() : HeapByteBuffer{};
  auto msbPlaneBuf = (lsbPlaneBuf && planeBufferFits()) ? allocatePlane() : HeapByteBuffer{};

  if (lsbPlaneBuf) {
#if defined(ENABLE_SERIAL_LOG) && defined(LOG_LEVEL) && LOG_LEVEL >= 2
    const auto heap = MemoryBudget::snapshot();
    LOG_DBG("EPS", "Using internal grayscale planes: bytes=%u count=%u free=%u max=%u",
            static_cast<unsigned>(planeBytes), msbPlaneBuf ? 2U : 1U, heap.freeHeap, heap.maxAllocHeap);
#endif
    if (!renderPlaneToBuffer(GfxRenderer::GRAYSCALE_LSB, lsbPlaneBuf.get())) return failedImageReplay();
    if (msbPlaneBuf && !renderPlaneToBuffer(GfxRenderer::GRAYSCALE_MSB, msbPlaneBuf.get())) return failedImageReplay();

    renderer.waitRefreshComplete();
    renderer.writeGrayscalePlaneStrip(true, lsbPlaneBuf.get(), 0, displayHeight);
    if (msbPlaneBuf) {
      renderer.writeGrayscalePlaneStrip(false, msbPlaneBuf.get(), 0, displayHeight);
    } else {
      if (!renderPlaneToBuffer(GfxRenderer::GRAYSCALE_MSB, lsbPlaneBuf.get())) return failedImageReplay();
      renderer.writeGrayscalePlaneStrip(false, lsbPlaneBuf.get(), 0, displayHeight);
    }

    renderer.setRenderMode(GfxRenderer::BW);
    renderer.displayGrayBuffer();
    renderer.cleanupGrayscaleWithFrameBuffer();
    return true;
  }

  if (asyncRefreshPending) {
    // Controller writes and the BW snapshot fallback both need the refresh to
    // be complete when the whole-plane allocation cannot be satisfied.
    renderer.waitRefreshComplete();
#if defined(ENABLE_SERIAL_LOG) && defined(LOG_LEVEL) && LOG_LEVEL >= 2
    const auto internal = MemoryBudget::snapshot();
    LOG_DBG("EPS", "Grayscale plane staging unavailable; using strip scratch (plane=%u internal=%u/%u)",
            static_cast<unsigned>(planeBytes), internal.freeHeap, internal.maxAllocHeap);
#endif
  }

  const size_t requiredScratchSize =
      static_cast<size_t>(displayWidthBytes) * std::min(displayHeight, GRAYSCALE_STRIP_ROWS);
  if (!scratch || scratchSize < requiredScratchSize) {
    if (asyncRefreshPending) {
      // The shadow-free async update does not rebuild the controller's
      // differential baseline. Re-sync it even when grayscale is skipped.
      renderer.cleanupGrayscaleWithFrameBuffer();
    }
    return false;
  }

  // Use all available scratch rows. The live BW framebuffer and the
  // display/cleanup sequence remain unchanged.
  const int scratchRows =
      static_cast<int>(std::min(scratchSize / displayWidthBytes, static_cast<size_t>(displayHeight)));
  // Capture complete line bounds on the first strip; later strips skip all
  // word shaping, font lookups and decorations for lines they cannot touch.
  const GfxRenderer::TextCullingScope textCulling(renderer, scratchRows < displayHeight);
  const auto renderPlane = [&](const GfxRenderer::RenderMode mode, const bool lsbPlane) {
    renderer.setRenderMode(mode);
    for (int y = 0; y < displayHeight; y += scratchRows) {
      const int rows = std::min(scratchRows, displayHeight - y);
      renderer.beginStripTarget(scratch, y, rows);
      renderer.clearScreen(0x00);
      if (needsTextGrayscale) {
        page.renderText(renderer, fontId, marginLeft, marginTop, foregroundBlack);
      }
      const bool ok = !needsImageGrayscale || page.renderImages(renderer, fontId, marginLeft, marginTop);
      renderer.endStripTarget();
      if (!ok) return false;
      renderer.writeGrayscalePlaneStrip(lsbPlane, scratch, y, rows);
    }
    return true;
  };

  if (!renderPlane(GfxRenderer::GRAYSCALE_LSB, true) || !renderPlane(GfxRenderer::GRAYSCALE_MSB, false))
    return failedImageReplay();

  renderer.setRenderMode(GfxRenderer::BW);
  renderer.displayGrayBuffer();
  renderer.cleanupGrayscaleWithFrameBuffer();
  return true;
}

}  // namespace EpubGrayscale
