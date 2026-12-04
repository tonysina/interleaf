#include "SdCardFontManager.h"

#include <EpdFontFamily.h>
#include <FontCacheManager.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <Logging.h>
#include <SdCardFont.h>
#include <SdCardFontRegistry.h>

#include <algorithm>
#include <cstdlib>

SdCardFontManager::~SdCardFontManager() {
  for (auto& lf : loaded_) {
    delete lf.font;
  }
}

// FNV-1a continuation: seeds with contentHash, then hashes family name + point size.
// Produces a deterministic ID that is stable across load/unload cycles and reboots,
// and changes when font content changes (different header/TOC = different contentHash).
int SdCardFontManager::computeFontId(uint32_t contentHash, const char* familyName, uint8_t pointSize) {
  static constexpr uint32_t FNV_PRIME = 16777619u;
  uint32_t hash = contentHash;
  while (*familyName) {
    hash ^= static_cast<uint8_t>(*familyName++);
    hash *= FNV_PRIME;
  }
  hash ^= pointSize;
  hash *= FNV_PRIME;
  int id = static_cast<int>(hash);
  return id != 0 ? id : 1;  // 0 is reserved as "not found" sentinel
}

int SdCardFontManager::loadFile(const SdCardFontFileInfo& file, const char* familyName, GfxRenderer& renderer) {
  return loadFilePath(file.path.c_str(), familyName, file.pointSize, renderer);
}

int SdCardFontManager::loadFilePath(const char* path, const char* familyName, uint8_t pointSize, GfxRenderer& renderer,
                                    const size_t residentLimit, const size_t freeHeapReserve,
                                    const size_t maxAllocHeapReserve) {
  auto font = makeUniqueNoThrow<SdCardFont>();
  if (!font) {
    LOG_ERR("SDMGR", "Failed to allocate SdCardFont for %s", path);
    return 0;
  }

  if (!font->load(path, residentLimit, freeHeapReserve, maxAllocHeapReserve)) {
    LOG_ERR("SDMGR", "Failed to load %s", path);
    return 0;
  }

  int fontId = computeFontId(font->contentHash(), familyName, pointSize);
  // Guard against collision with built-in font IDs (astronomically unlikely
  // with FNV-1a hashes, but provides a safety net)
  if (renderer.getFontMap().count(fontId) != 0) {
    LOG_ERR("SDMGR", "Font ID %d collides with existing font, skipping %s", fontId, path);
    return 0;
  }
  renderer.registerSdCardFont(fontId, font.get());
  loaded_.push_back({font.get(), fontId, pointSize});

  LOG_DBG("SDMGR", "Loaded %s size=%u id=%d styles=%u", path, pointSize, fontId, font->styleCount());

  EpdFontFamily fontFamily(font->getEpdFont(0), font->getEpdFont(1), font->getEpdFont(2), font->getEpdFont(3));
  // Dictionary-only extra sizes must not change the reader's available set
  // behind its cache identity; only body and budgeted content sizes participate.
  if (loaded_.size() == 1 || residentLimit) fontFamily = fontFamily.withSize(loaded_.front().fontId, pointSize);
  renderer.insertFont(fontId, fontFamily);
  // Transfer to the manager's existing LoadedFont owner list; unloadAll/dtor free it.
  font.release();
  return fontId;
}

bool SdCardFontManager::loadFamilyClosest(const SdCardFontFamilyInfo& family, GfxRenderer& renderer,
                                          uint8_t targetPointSize) {
  if (!loadedFamilyName_.empty()) {
    unloadAll(renderer);
  }

  const SdCardFontFileInfo* selected = family.findClosestFile(targetPointSize);
  if (!selected) {
    LOG_ERR("SDMGR", "Family %s has no files near %u pt", family.name.c_str(), targetPointSize);
    return false;
  }

  // Body plus two optional sizes; allocate this tiny owner list once at load.
  loaded_.reserve(3);
  if (loadFile(*selected, family.name.c_str(), renderer) == 0) {
    return false;
  }

  loadedFamilyName_ = family.name;
  loadedPointSize_ = selected->pointSize;
  loadContentSizes(family, renderer);
  return true;
}

std::array<uint8_t, 2> SdCardFontManager::contentSizeTargets(const uint8_t bodySize,
                                                             const std::array<uint16_t, 2> scales) {
  std::array<uint8_t, 2> sizes{};
  for (size_t i = 0; i < sizes.size(); ++i) {
    const auto target = static_cast<uint8_t>(std::clamp<unsigned>((unsigned(bodySize) * scales[i] + 128) / 256, 8, 44));
    // C3 enlarges the loaded bitmap. Skip larger file lookups both here
    // and when restoring the reader font after a dictionary lookup.
    if (target >= bodySize) continue;
    sizes[i] = target;
  }
  return sizes;
}

namespace {
std::array<uint8_t, 2> contentSizeKey(const std::array<const SdCardFontFileInfo*, 2>& files) {
  std::array<uint8_t, 2> sizes{files[0] ? files[0]->pointSize : uint8_t{0},
                               files[1] ? files[1]->pointSize : uint8_t{0}};
  std::sort(sizes.begin(), sizes.end());
  return sizes;
}
}  // namespace

std::array<const SdCardFontFileInfo*, 2> SdCardFontManager::selectContentFiles(
    const SdCardFontFamilyInfo& family) const {
  std::array<const SdCardFontFileInfo*, 2> files{};
  if (loadedPointSize_ < 8 || loadedPointSize_ > 44) return files;
  const auto targets = contentSizeTargetsForBody(loadedPointSize_);
  for (size_t i = 0; i < targets.size(); ++i) {
    const auto target = targets[i];
    if (!target) continue;
    const auto* file = family.findClosestFile(target);
    if (!file || file->pointSize < 8 || file->pointSize > 44 || file->pointSize == loadedPointSize_) continue;
    if (i && files[0] && files[0]->pointSize == file->pointSize) continue;
    files[i] = file;
  }
  return files;
}

bool SdCardFontManager::matchesContentSizeRequests(const SdCardFontFamilyInfo& family) const {
  return !loaded_.empty() && family.name == loadedFamilyName_ &&
         contentSizeKey(selectContentFiles(family)) == requestedContentSizes_;
}

bool SdCardFontManager::hasMissingContentSizes() const {
  if (loaded_.empty()) return false;
  for (const auto size : requestedContentSizes_) {
    if (size && std::none_of(loaded_.begin(), loaded_.end(), [size](const auto& font) { return font.size == size; })) {
      return true;
    }
  }
  return false;
}

void SdCardFontManager::loadContentSizes(const SdCardFontFamilyInfo& family, GfxRenderer& renderer) {
  if (loadedPointSize_ < 8 || loadedPointSize_ > 44) return;
  // At most 24KB internal RAM for two optional font objects, tables and reusable
  // glyph scratch. PSRAM bitmap caches have a separate pool reserve.
  // Body font ownership/caches keep their existing policy.
  constexpr size_t SIZE_BUDGET = 12U * 1024U;
  constexpr size_t FREE_RESERVE = 96U * 1024U;
  constexpr size_t BLOCK_RESERVE = 48U * 1024U;
  // Covers allocator headers/alignment and both renderer map registrations;
  // the loader accounts for its object, tables and glyph scratch.
  constexpr size_t REGISTRATION_BYTES = 512;
  const auto files = selectContentFiles(family);
  requestedContentSizes_ = contentSizeKey(files);
  for (const auto* file : files) {
    if (!file) continue;
    bool present = false;
    for (const auto& loaded : loaded_) present |= loaded.size == file->pointSize;
    if (present) continue;
    const auto hasHeadroom = [&](const size_t bytes) {
      if (ESP.getFreeHeap() >= FREE_RESERVE + bytes && ESP.getMaxAllocHeap() >= BLOCK_RESERVE + bytes) return true;
      LOG_DBG("SDMGR", "Skipping optional size %u: preserving heap reserve", file->pointSize);
      return false;
    };
    // Avoid scanning a file when even the empty font object cannot fit.
    if (!hasHeadroom(sizeof(SdCardFont) + REGISTRATION_BYTES)) continue;
    // The loader scans glyphs once and checks actual residency before allocating.
    if (!loadFilePath(file->path.c_str(), family.name.c_str(), file->pointSize, renderer,
                      SIZE_BUDGET - REGISTRATION_BYTES, FREE_RESERVE + REGISTRATION_BYTES,
                      BLOCK_RESERVE + REGISTRATION_BYTES))
      continue;
    // Recheck actual allocator state before publishing this size to layout.
    // Unexpected overhead or concurrent allocations must preserve both reserves.
    if (ESP.getFreeHeap() < FREE_RESERVE || ESP.getMaxAllocHeap() < BLOCK_RESERVE) {
      auto& extra = loaded_.back();
      renderer.removeFont(extra.fontId);
      delete extra.font;
      loaded_.pop_back();
      LOG_DBG("SDMGR", "Released optional size %u: preserving heap reserve", file->pointSize);
    }
  }
  if (loaded_.size() < 2) return;

  // Cache identity includes the sizes actually loaded and their content. A
  // reboot under memory pressure must rebuild pages instead of drawing cached
  // large text with body metrics. Changed extra-size files invalidate too.
  // Admission order expresses CSS priority; identity depends only on the
  // physical set that was admitted, not which hint mentioned a size first.
  std::sort(loaded_.begin() + 1, loaded_.end(), [](const auto& a, const auto& b) { return a.size < b.size; });
  // Revision 1 keeps optional ligatures resident through layout/cache release.
  // Rebuild old SD-size layouts without invalidating unrelated built-in/body-only caches.
  constexpr uint32_t CONTENT_LAYOUT_REVISION = 1;
  uint32_t hash = (static_cast<uint32_t>(loaded_.front().fontId) * 16777619U) ^ CONTENT_LAYOUT_REVISION;
  for (size_t i = 1; i < loaded_.size(); ++i) hash = (hash * 16777619U) ^ uint32_t(loaded_[i].fontId);
  const int oldId = loaded_.front().fontId;
  const int newId = computeFontId(hash, family.name.c_str(), loadedPointSize_);
  if (newId != oldId && renderer.getFontMap().count(newId)) {
    LOG_ERR("SDMGR", "Content font identity collision; keeping body size");
    while (loaded_.size() > 1) {
      auto& extra = loaded_.back();
      renderer.removeFont(extra.fontId);
      delete extra.font;
      loaded_.pop_back();
    }
    return;
  }
  renderer.removeFont(oldId);
  loaded_.front().fontId = newId;
  for (const auto& loaded : loaded_) {
    auto* font = loaded.font;
    // insertFont rejects duplicate IDs; replace the old family registration
    // before publishing the final body identity shared by all content sizes.
    renderer.removeFont(loaded.fontId);
    renderer.registerSdCardFont(loaded.fontId, font);
    renderer.insertFont(
        loaded.fontId, EpdFontFamily(font->getEpdFont(0), font->getEpdFont(1), font->getEpdFont(2), font->getEpdFont(3))
                           .withSize(newId, loaded.size));
  }
  // Optional sizes draw one glyph at a time. Keep only the largest fallback
  // scratch allocation; its owner tag prevents reuse after another size draws.
  // Consolidate after admission/rollback so no borrower can outlive its owner.
  auto* scratchOwner = loaded_[1].font;
  for (size_t i = 2; i < loaded_.size(); ++i)
    if (loaded_[i].font->contentBitmapBytes_ > scratchOwner->contentBitmapBytes_) scratchOwner = loaded_[i].font;
  for (size_t i = 1; i < loaded_.size(); ++i) loaded_[i].font->shareContentScratchWith(*scratchOwner);
}

bool SdCardFontManager::loadFamilyFile(const char* path, const char* familyName, uint8_t pointSize,
                                       GfxRenderer& renderer) {
  if (!loadedFamilyName_.empty()) {
    unloadAll(renderer);
  }
  if (loadFilePath(path, familyName, pointSize, renderer) == 0) {
    return false;
  }
  loadedFamilyName_ = familyName;
  loadedPointSize_ = pointSize;
  return true;
}

int SdCardFontManager::loadFamilyExtraSize(const SdCardFontFamilyInfo& family, GfxRenderer& renderer,
                                           uint8_t pointSize) {
  const SdCardFontFileInfo* file = family.findFile(pointSize);
  if (!file) return 0;  // family has no .cpfont at this exact size

  // Reuse an already-loaded font of the same size (e.g. when a reader size
  // happens to match a UI size) instead of double-loading the file.
  for (const auto& lf : loaded_) {
    if (lf.size == pointSize) return lf.fontId;
  }

  return loadFile(*file, family.name.c_str(), renderer);
}

int SdCardFontManager::loadFamilyExtraFile(const char* path, const char* familyName, uint8_t pointSize,
                                           GfxRenderer& renderer) {
  for (const auto& lf : loaded_) {
    if (lf.size == pointSize) return lf.fontId;
  }
  return loadFilePath(path, familyName, pointSize, renderer);
}

void SdCardFontManager::unloadAll(GfxRenderer& renderer) {
  renderer.clearSdCardFonts();
  for (auto& lf : loaded_) {
    renderer.removeFont(lf.fontId);
    delete lf.font;
  }
  loaded_.clear();
  loadedFamilyName_.clear();
  loadedPointSize_ = 0;
  requestedContentSizes_ = {};
}

int SdCardFontManager::getFontId(const std::string& familyName) const {
  if (familyName != loadedFamilyName_ || loaded_.empty()) return 0;
  return loaded_.front().fontId;
}
