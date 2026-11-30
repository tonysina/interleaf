#include "FilenameFontSystem.h"

#include <FontFileTypes.h>
#include <FsHelpers.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <Logging.h>
#include <Memory.h>
#include <strings.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "CrossPointSettings.h"
#include "fontIds.h"

FilenameFontSystem filenameFontSystem;

void FilenameFontSystem::invalidateForPath(const char* path) {
  if (!path) return;
  const size_t length = std::strlen(FONT_DIR);
  if (strncasecmp(path, FONT_DIR, length) == 0 && (path[length] == '/' || path[length] == '\0')) invalidate();
}

void FilenameFontSystem::release(GfxRenderer& renderer) { invalidate(); }

bool FilenameFontSystem::ensureLoaded(GfxRenderer& renderer) { return true; }

void FilenameFontSystem::suspend(GfxRenderer& renderer) {}

void FilenameFontSystem::resume() {}

uint32_t FilenameFontSystem::fingerprint() const { return 0; }
