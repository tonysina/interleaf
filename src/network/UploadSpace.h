#pragma once

#include <HalStorage.h>

#include <cstdint>

// Room an upload must leave free for the reader's own saves (progress, settings, section caches).
// Free space is cached for 20 s (SDCardManager), so back-to-back uploads can all see the same
// figure; 32 MB also covers about 20 s of Wi-Fi upload on the C3.
constexpr uint64_t UPLOAD_SD_RESERVE_BYTES = 32ull * 1024 * 1024;

// True when `bytes` fits on the card with the reserve left over, or when the card cannot report
// its capacity (the write then fails on its own).
inline bool uploadFitsOnCard(const uint64_t bytes) {
  const uint64_t total = Storage.totalBytes();
  if (total == 0) return true;
  const uint64_t used = Storage.usedBytes();
  const uint64_t free = total > used ? total - used : 0;
  return free >= UPLOAD_SD_RESERVE_BYTES && bytes <= free - UPLOAD_SD_RESERVE_BYTES;
}
