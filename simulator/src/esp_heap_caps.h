#pragma once

// Logical device heap accounting. heap_caps_* always counts; malloc/new from
// code linked into the program count too once main() starts (SimulatorHeapHooks.cpp).
// SDL and libSystem keep their own allocations, which are host details, not ESP32 RAM.

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

constexpr uint32_t MALLOC_CAP_DEFAULT = 1;
constexpr uint32_t MALLOC_CAP_INTERNAL = 2;
constexpr uint32_t MALLOC_CAP_SPIRAM = 4;
constexpr uint32_t MALLOC_CAP_8BIT = 8;

// The process allocator, bypassing the counting malloc/free this program defines.
void* simRealMalloc(size_t bytes);
void* simRealAlignedAlloc(size_t alignment, size_t bytes);
void simRealFree(void* pointer);

namespace simulator_heap {
// Set while simulator_heap runs: its own bookkeeping allocations go to the real allocator.
inline thread_local bool busy = false;
struct BusyScope {
  bool previous = busy;
  BusyScope() { busy = true; }
  ~BusyScope() { busy = previous; }
};
inline size_t blockOverhead = 0;
constexpr size_t poisonOverhead = 12;
struct Range {
  size_t start;
  size_t size;
};
struct Pool {
  size_t total = 0;
  size_t free = 0;
  size_t minimumFree = 0;
  size_t largest = 0;
  size_t allocatedBlocks = 0;
  bool failNext = false;
  size_t tlsfLists = 0;
  std::vector<Range> freeRanges;
};
struct Allocation {
  Pool* pool;
  size_t start;
  size_t size;
  size_t requested;
};

inline std::mutex mutex;
inline std::map<void*, Allocation> live;
inline std::once_flag initializeOnce;
inline size_t defaultPsramThreshold = 0;
inline Pool internal;
inline Pool psram;
inline std::array<Pool, 3> x3Pools;
inline bool useX3Pools = false;

inline size_t environmentSize(const std::string& name, const size_t fallback) {
  const char* value = std::getenv(name.c_str());
  if (!value || !*value) return fallback;
  char* end = nullptr;
  const unsigned long long parsed = std::strtoull(value, &end, 10);
  return end && *end == '\0' ? static_cast<size_t>(parsed) : fallback;
}

inline bool environmentIs(const std::string& name, const char* expected) {
  const char* value = std::getenv(name.c_str());
  return value && std::strcmp(value, expected) == 0;
}

inline constexpr size_t align4(size_t bytes) { return (bytes + 3) & ~size_t{3}; }

inline size_t withoutPoison(size_t bytes) { return bytes > poisonOverhead ? bytes - poisonOverhead : 0; }

inline size_t tlsfFit(size_t raw, size_t lists) {
  if (!raw) return 0;
  if (raw < 4 * lists) return std::max(align4(raw), size_t{8});
  const size_t interval = std::bit_floor(raw) / lists;
  return raw & ~(interval - 1);
}

inline void refreshX3Stats() {
  internal.free = 0;
  internal.largest = 0;
  internal.allocatedBlocks = 0;
  for (const auto& pool : x3Pools) {
    internal.free += withoutPoison(pool.free);
    internal.largest = std::max(internal.largest, withoutPoison(tlsfFit(pool.largest, pool.tlsfLists)));
    internal.allocatedBlocks += pool.allocatedBlocks;
  }
  internal.minimumFree = std::min(internal.minimumFree, internal.free);
}

inline void initializeX3Pools(std::string_view values) {
  // X3 usable capacities after metadata, in A/B/C order (heap-model-notes.md §5).
  constexpr std::array<size_t, 3> capacity{168576 - 820, 78216 - 752, 2296 - 252};
  useX3Pools = true;
  internal.total = 249088;
  internal.minimumFree = internal.total;
  internal.failNext = environmentIs("CROSSINK_SIMULATOR_FAIL_NEXT_INTERNAL", "1");
  for (size_t i = 0; i < x3Pools.size(); ++i) {
    auto& pool = x3Pools[i];
    pool.tlsfLists = i == 2 ? 8 : 16;
    const size_t comma = values.find(',');
    const auto entry = values.substr(0, comma);
    const auto result = std::from_chars(entry.data(), entry.data() + entry.size(), pool.free);
    if (result.ec != std::errc{} || result.ptr != entry.data() + entry.size() || pool.free > capacity[i] ||
        pool.free % 4 || (i == x3Pools.size() - 1 && comma != values.npos)) {
      std::fprintf(stderr,
                   "Invalid CROSSINK_SIMULATOR_INTERNAL_POOLS: expected A,B,C free bytes within X3 pool capacities, "
                   "aligned to 4\n");
      std::abort();
    }
    // Wake boot leaves a largest raw span of 0x1C000 in A (heap-model-notes.md §4).
    pool.largest = i == 0 ? std::min(pool.free, size_t{0x1C000}) : pool.free;
    if (pool.largest) pool.freeRanges.push_back({0, pool.largest});
    if (pool.free > pool.largest) pool.freeRanges.push_back({pool.largest + 4, pool.free - pool.largest});
    if (comma == values.npos) break;
    values.remove_prefix(comma + 1);
  }
  refreshX3Stats();
}

inline void initializePool(Pool& pool, const char* prefix, const size_t defaultTotal) {
  const bool disabled = environmentIs("CROSSINK_SIMULATOR_RESOURCE_MODE", "off");
  const std::string name(prefix);
  const size_t total = environmentSize(name + "_TOTAL", defaultTotal);
  const size_t free = disabled ? defaultTotal : environmentSize(name + "_FREE", total);
  const size_t largest = disabled ? defaultTotal : environmentSize(name + "_LARGEST", free);
  pool.total = total;
  pool.free = std::min(free, total);
  pool.minimumFree = pool.free;
  pool.largest = std::min(largest, pool.free);
  pool.failNext = environmentIs(std::string("CROSSINK_SIMULATOR_FAIL_NEXT_") +
                                    (std::strcmp(prefix, "CROSSINK_SIMULATOR_PSRAM") == 0 ? "PSRAM" : "INTERNAL"),
                                "1");
  size_t offset = 0;
  size_t remaining = pool.free;
  const size_t chunk = pool.largest == 0 ? pool.free : pool.largest;
  while (remaining) {
    const size_t size = std::min(chunk, remaining);
    pool.freeRanges.push_back({offset, size});
    offset += size + 1;  // A gap models unavailable/fragmented backing storage.
    remaining -= size;
  }
}

inline void initializeOnceBody() {
  const bool resourceEnabled = !environmentIs("CROSSINK_SIMULATOR_RESOURCE_MODE", "off");
  if (const char* pools = std::getenv("CROSSINK_SIMULATOR_INTERNAL_POOLS"))
    initializeX3Pools(pools);
  else
    initializePool(internal, "CROSSINK_SIMULATOR_INTERNAL", 1024 * 1024);
  initializePool(psram, "CROSSINK_SIMULATOR_PSRAM", 0);
  defaultPsramThreshold = environmentSize("CROSSINK_SIMULATOR_DEFAULT_PSRAM_THRESHOLD", 0);
  blockOverhead = environmentSize("CROSSINK_SIMULATOR_BLOCK_OVERHEAD", 0);
  if (resourceEnabled) {
    const char* mode = std::getenv("CROSSINK_SIMULATOR_RESOURCE_MODE");
    const char* calibrated = std::getenv("CROSSINK_SIMULATOR_RESOURCE_CALIBRATED");
    std::fprintf(stderr,
                 "SIMRESOURCE mode=%s calibrated=%s internal=%zu/%zu "
                 "largest=%zu psram=%zu/%zu largest=%zu\n",
                 mode ? mode : "off", calibrated ? calibrated : "0", internal.free, internal.total, internal.largest,
                 psram.free, psram.total, psram.largest);
    std::fflush(stderr);
  }
}

inline void initialize() {
  BusyScope scope;
  std::call_once(initializeOnce, initializeOnceBody);
}

inline bool usesDefaultPool(const uint32_t caps) {
  return (caps & (MALLOC_CAP_INTERNAL | MALLOC_CAP_SPIRAM)) == 0 && (caps & MALLOC_CAP_DEFAULT) != 0;
}

inline bool psramAvailable() {
  initialize();
  return psram.total != 0;
}

inline Pool& capabilityPoolFor(const uint32_t caps) {
  initialize();
  // ESP-IDF capability-default allocations prefer PSRAM whenever present.
  // CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL is a libc malloc policy, not a
  // heap_caps_malloc(MALLOC_CAP_DEFAULT) policy.
  return ((caps & MALLOC_CAP_SPIRAM) || (usesDefaultPool(caps) && psramAvailable())) ? psram : internal;
}

inline Pool& defaultMallocPoolFor(const size_t bytes) {
  initialize();
  return psramAvailable() && bytes > defaultPsramThreshold ? psram : internal;
}

inline void reportFinal() {
  initialize();
  BusyScope scope;
  std::lock_guard<std::mutex> lock(mutex);
  std::fprintf(stderr,
               "SIMRESOURCE final internal_current=%zu internal_minimum=%zu "
               "internal_largest=%zu internal_live=%zu "
               "psram_current=%zu psram_minimum=%zu psram_largest=%zu psram_live=%zu\n",
               internal.free, internal.minimumFree, internal.largest, internal.allocatedBlocks, psram.free,
               psram.minimumFree, psram.largest, psram.allocatedBlocks);
  std::fflush(stderr);
}

inline void recomputeLargest(Pool& pool) {
  pool.largest = 0;
  for (const auto& range : pool.freeRanges) pool.largest = std::max(pool.largest, range.size);
}

inline void freeRange(Pool& pool, Range freed) {
  auto position = pool.freeRanges.begin();
  while (position != pool.freeRanges.end() && position->start < freed.start) ++position;
  if (position != pool.freeRanges.begin()) {
    auto previous = position - 1;
    if (previous->start + previous->size == freed.start) {
      freed.start = previous->start;
      freed.size += previous->size;
      position = pool.freeRanges.erase(previous);
    }
  }
  if (position != pool.freeRanges.end() && freed.start + freed.size == position->start) {
    freed.size += position->size;
    position = pool.freeRanges.erase(position);
  }
  pool.freeRanges.insert(position, freed);
  recomputeLargest(pool);
}

inline void* allocateFromPool(Pool& pool, const size_t requested, const size_t alignment) {
  if (pool.failNext) {
    pool.failNext = false;
    return nullptr;
  }
  if (&pool == &internal && useX3Pools) {
    // Smallest pool first (heap-model-notes.md §5). ESP-IDF's caps priorities say A first, but the device
    // keeps A's 0x1C000 span whole in keyboard mode entry (interleaf_device6_cpulock.log 11:53:17, largest
    // 114,676 with 63 KB in use), so the frame buffer and render stack sit in B: B-first reproduces it, and
    // A-first does not (largest 73,716). Phase 6, tried and rejected 2026-11-30.
    for (auto it = x3Pools.rbegin(); it != x3Pools.rend(); ++it) {
      if (void* pointer = allocateFromPool(*it, requested, alignment)) {
        refreshX3Stats();
        return pointer;
      }
    }
    return nullptr;
  }
  const bool tlsf = pool.tlsfLists != 0;
  if (tlsf && requested > SIZE_MAX - poisonOverhead - 3) return nullptr;
  // Light heap poisoning and 4-byte target alignment (heap-model-notes.md §2).
  const size_t cost = tlsf ? align4(requested + poisonOverhead) : requested + blockOverhead;
  const size_t rangeAlignment = tlsf && alignment <= alignof(std::max_align_t) ? 4 : alignment;
  // TLSF good fit (heap-model-notes.md §3): mapping_search rounds a request >= the small block size up by one
  // second-level interval minus 1, then takes a block from the first non-empty class >= that class, so a block
  // in the request's own class is never used. tlsfFit gives a size's class floor, which orders classes. Within a
  // class the lowest address stands in for TLSF's LIFO list.
  auto best = pool.freeRanges.end();
  if (tlsf) {
    const size_t rounded = cost < 4 * pool.tlsfLists ? cost : cost + std::bit_floor(cost) / pool.tlsfLists - 1;
    const size_t wanted = tlsfFit(rounded, pool.tlsfLists);
    for (auto it = pool.freeRanges.begin(); it != pool.freeRanges.end(); ++it) {
      const size_t start = (it->start + rangeAlignment - 1) & ~(rangeAlignment - 1);
      const size_t fit = tlsfFit(it->size, pool.tlsfLists);
      if (start >= it->start && start - it->start <= it->size && cost <= it->size - (start - it->start) &&
          fit >= wanted && (best == pool.freeRanges.end() || fit < tlsfFit(best->size, pool.tlsfLists)))
        best = it;
    }
  }
  for (auto it = pool.freeRanges.begin(); it != pool.freeRanges.end(); ++it) {
    if (tlsf && it != best) continue;
    const size_t alignedStart = (it->start + rangeAlignment - 1) & ~(rangeAlignment - 1);
    if (alignedStart < it->start || alignedStart - it->start > it->size || cost > it->size - (alignedStart - it->start))
      continue;
    void* pointer = nullptr;
    if (alignment <= alignof(std::max_align_t))
      pointer = simRealMalloc(requested);
    else
      pointer = simRealAlignedAlloc(alignment, requested);
    if (!pointer) return nullptr;
    const Range original = *it;
    const size_t prefix = alignedStart - original.start;
    const size_t available = original.size - prefix;
    const size_t bytes = tlsf && available - cost < 12 ? available : cost;
    const size_t suffixStart = alignedStart + bytes;
    const size_t suffix = original.size - prefix - bytes;
    const size_t index = static_cast<size_t>(it - pool.freeRanges.begin());
    pool.freeRanges.erase(it);
    auto position = pool.freeRanges.begin() + static_cast<std::ptrdiff_t>(index);
    if (prefix) position = pool.freeRanges.insert(position, {original.start, prefix}) + 1;
    if (suffix) pool.freeRanges.insert(position, {suffixStart, suffix});
    pool.free -= bytes;
    pool.minimumFree = std::min(pool.minimumFree, pool.free);
    ++pool.allocatedBlocks;
    live.emplace(pointer, Allocation{&pool, alignedStart, bytes, requested});
    recomputeLargest(pool);
    return pointer;
  }
  return nullptr;
}

inline void* allocateWithFallback(Pool& preferred, const bool mayFallback, const size_t bytes, const size_t alignment) {
  if (void* pointer = allocateFromPool(preferred, bytes, alignment)) return pointer;
  if (mayFallback) {
    Pool& alternate = &preferred == &psram ? internal : psram;
    return allocateFromPool(alternate, bytes, alignment);
  }
  return nullptr;
}

inline void* allocate(const size_t bytes, const uint32_t caps, const size_t alignment = alignof(std::max_align_t)) {
  if (bytes == 0) return nullptr;
  initialize();
  BusyScope scope;
  std::lock_guard<std::mutex> lock(mutex);
  Pool& preferred = capabilityPoolFor(caps);
  // Only MALLOC_CAP_DEFAULT has no physical-pool requirement; explicit
  // INTERNAL/SPIRAM requests remain strict.
  return allocateWithFallback(preferred, usesDefaultPool(caps) && psramAvailable(), bytes, alignment);
}

// These simulator-only helpers model libc malloc/posix_memalign, whose
// size-based split is controlled by CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL.
inline void* allocateDefaultMalloc(const size_t bytes, const size_t alignment) {
  if (bytes == 0) return nullptr;
  initialize();
  BusyScope scope;
  std::lock_guard<std::mutex> lock(mutex);
  Pool& preferred = defaultMallocPoolFor(bytes);
  return allocateWithFallback(preferred, psramAvailable(), bytes, alignment);
}

inline void* defaultMalloc(const size_t bytes) { return allocateDefaultMalloc(bytes, alignof(std::max_align_t)); }

inline void* defaultAlignedAlloc(const size_t alignment, const size_t bytes) {
  return allocateDefaultMalloc(bytes, alignment);
}

inline void release(void* pointer) {
  if (!pointer) return;
  initialize();
  BusyScope scope;
  std::lock_guard<std::mutex> lock(mutex);
  const auto found = live.find(pointer);
  if (found == live.end()) {
    simRealFree(pointer);
    return;
  }
  Pool& pool = *found->second.pool;
  const size_t bytes = found->second.size;
  freeRange(pool, {found->second.start, bytes});
  pool.free += bytes;
  --pool.allocatedBlocks;
  if (pool.tlsfLists) refreshX3Stats();
  live.erase(found);
  simRealFree(pointer);
}

// Size the caller asked for, or 0 when the block is not counted.
inline size_t countedSize(void* pointer) {
  BusyScope scope;
  std::lock_guard<std::mutex> lock(mutex);
  const auto found = live.find(pointer);
  return found == live.end() ? 0 : found->second.requested;
}
}  // namespace simulator_heap

inline size_t heap_caps_get_total_size(const uint32_t caps) {
  simulator_heap::initialize();
  std::lock_guard<std::mutex> lock(simulator_heap::mutex);
  return simulator_heap::capabilityPoolFor(caps).total;
}
inline size_t heap_caps_get_free_size(const uint32_t caps) {
  simulator_heap::initialize();
  std::lock_guard<std::mutex> lock(simulator_heap::mutex);
  return simulator_heap::capabilityPoolFor(caps).free;
}
inline size_t heap_caps_get_largest_free_block(const uint32_t caps) {
  simulator_heap::initialize();
  std::lock_guard<std::mutex> lock(simulator_heap::mutex);
  return simulator_heap::capabilityPoolFor(caps).largest;
}
inline void* heap_caps_malloc(const size_t bytes, const uint32_t caps) { return simulator_heap::allocate(bytes, caps); }
inline void* heap_caps_aligned_alloc(const size_t alignment, const size_t bytes, const uint32_t caps) {
  return simulator_heap::allocate(bytes, caps, alignment);
}
inline void heap_caps_free(void* pointer) { simulator_heap::release(pointer); }

struct multi_heap_info_t {
  size_t free_blocks = 0;
  size_t allocated_blocks = 0;
};
inline void heap_caps_get_info(multi_heap_info_t* info, const uint32_t caps) {
  simulator_heap::initialize();
  std::lock_guard<std::mutex> lock(simulator_heap::mutex);
  const auto& pool = simulator_heap::capabilityPoolFor(caps);
  *info = {pool.freeRanges.size(), pool.allocatedBlocks};
  if (&pool == &simulator_heap::internal && simulator_heap::useX3Pools)
    for (const auto& region : simulator_heap::x3Pools) info->free_blocks += region.freeRanges.size();
}
