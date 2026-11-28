// Count malloc/new from code linked into the simulator program in the device heap pool.
//
// Defining malloc/free here works because ld64 binds a symbol to its definition in the same
// image first: firmware code and its libraries (all linked into `program`) call these, while
// SDL and libSystem dylibs keep the system allocator. The real allocator is reached through
// malloc zones, which these definitions do not replace.
// C++ operator new is replaced process-wide (macOS frameworks call it too), so new counts
// only when its caller is in the program or in libc++ (std::string growth runs there).
// Counting starts in main() (simulatorHeapStartCounting), so static constructors stay
// uncounted; the [MEM] Boot calibration in device/tools/sim_x3.sh absorbs that.
// shortcut: strdup/asprintf and other libSystem functions that allocate internally are not
// counted (they call the system malloc); count them if a calibration shows a gap.

#include <execinfo.h>
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <malloc/malloc.h>

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

#include "esp_heap_caps.h"

namespace {
std::atomic<bool> counting{false};

bool shouldCount() { return counting.load(std::memory_order_relaxed) && !simulator_heap::busy; }

struct TextRange {
  uintptr_t start = 0, end = 0;
};
TextRange countedImages[3];  // program, libc++, libc++abi; filled before counting starts

void findCountedImages() {
  int found = 0;
  for (uint32_t i = 0; i < _dyld_image_count() && found < 3; ++i) {
    const char *name = _dyld_get_image_name(i);
    const bool wanted = i == 0 || std::strstr(name, "/libc++.1.dylib") || std::strstr(name, "/libc++abi.dylib");
    if (!wanted) continue;
    unsigned long size = 0;
    const auto *header = reinterpret_cast<const struct mach_header_64 *>(_dyld_get_image_header(i));
    const uint8_t *text = getsegmentdata(header, "__TEXT", &size);
    if (text) countedImages[found++] = {reinterpret_cast<uintptr_t>(text), reinterpret_cast<uintptr_t>(text) + size};
  }
}

bool callerCounts(const void *returnAddress) {
  const auto address = reinterpret_cast<uintptr_t>(returnAddress);
  for (const auto &range : countedImages)
    if (address >= range.start && address < range.end) return true;
  return false;
}

void reportOom(size_t bytes) {
  simulator_heap::BusyScope scope;
  std::fprintf(stderr, "SIMRESOURCE oom bytes=%zu free=%u largest=%u\n", bytes,
               static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
               static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
  std::fflush(stderr);
}

// CROSSINK_SIMULATOR_TRACE_ALLOC_MIN=<bytes>: print a backtrace for each counted block this big.
size_t traceMin() {
  static const size_t value = [] {
    const char *text = std::getenv("CROSSINK_SIMULATOR_TRACE_ALLOC_MIN");
    return text && *text ? static_cast<size_t>(std::strtoull(text, nullptr, 10)) : SIZE_MAX;
  }();
  return value;
}

void trace(size_t bytes) {
  simulator_heap::BusyScope scope;
  void *frames[12];
  const int count = backtrace(frames, 12);
  std::fprintf(stderr, "SIMRESOURCE alloc bytes=%zu free=%u\n", bytes,
               static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
  backtrace_symbols_fd(frames + 2, count - 2, 2);
}

void *countedAlloc(size_t bytes, size_t alignment, bool callerIsCounted = true) {
  if (bytes == 0) bytes = 1;  // malloc(0)/new(0) must return a unique pointer
  if (!callerIsCounted || !shouldCount())
    return alignment <= alignof(std::max_align_t) ? simRealMalloc(bytes) : simRealAlignedAlloc(alignment, bytes);
  void *pointer = alignment <= alignof(std::max_align_t) ? simulator_heap::defaultMalloc(bytes)
                                                         : simulator_heap::defaultAlignedAlloc(alignment, bytes);
  if (!pointer) reportOom(bytes);
  else if (bytes >= traceMin()) trace(bytes);
  return pointer;
}

void countedFree(void *pointer) {
  if (!pointer) return;
  if (simulator_heap::busy || !counting.load(std::memory_order_relaxed))
    simRealFree(pointer);  // counted blocks are real allocations too; only bookkeeping is skipped
  else
    simulator_heap::release(pointer);
}

void *newOrAbort(size_t bytes, size_t alignment, const void *returnAddress) {
  if (void *pointer = countedAlloc(bytes, alignment, callerCounts(returnAddress))) return pointer;
  std::abort();  // the device build has no exceptions: a failed new aborts
}
}  // namespace

void *simRealMalloc(size_t bytes) { return malloc_zone_malloc(malloc_default_zone(), bytes); }
void *simRealAlignedAlloc(size_t alignment, size_t bytes) {
  return malloc_zone_memalign(malloc_default_zone(), alignment, bytes);
}
void simRealFree(void *pointer) {
  if (!pointer) return;
  malloc_zone_t *zone = malloc_zone_from_ptr(pointer);
  malloc_zone_free(zone ? zone : malloc_default_zone(), pointer);
}

void simulatorHeapStartCounting() {
  {
    simulator_heap::BusyScope scope;
    findCountedImages();
  }
  counting.store(true);
}

extern "C" {
void *malloc(size_t bytes) { return countedAlloc(bytes, alignof(std::max_align_t)); }
void free(void *pointer) { countedFree(pointer); }
void *calloc(size_t count, size_t size) {
  if (size && count > SIZE_MAX / size) return nullptr;
  void *pointer = countedAlloc(count * size, alignof(std::max_align_t));
  if (pointer) std::memset(pointer, 0, count * size);
  return pointer;
}
void *realloc(void *pointer, size_t bytes) {
  if (!pointer) return countedAlloc(bytes, alignof(std::max_align_t));
  if (bytes == 0) {
    countedFree(pointer);
    return nullptr;
  }
  const size_t oldSize = counting.load() && !simulator_heap::busy ? simulator_heap::countedSize(pointer) : 0;
  if (oldSize == 0) {  // not counted: let the system allocator resize it
    malloc_zone_t *zone = malloc_zone_from_ptr(pointer);
    return malloc_zone_realloc(zone ? zone : malloc_default_zone(), pointer, bytes);
  }
  void *resized = countedAlloc(bytes, alignof(std::max_align_t));
  if (!resized) return nullptr;  // the old block stays valid, as realloc requires
  std::memcpy(resized, pointer, oldSize < bytes ? oldSize : bytes);
  countedFree(pointer);
  return resized;
}
int posix_memalign(void **out, size_t alignment, size_t bytes) {
  if (alignment < sizeof(void *) || (alignment & (alignment - 1))) return EINVAL;
  void *pointer = countedAlloc(bytes, alignment);
  if (!pointer) return ENOMEM;
  *out = pointer;
  return 0;
}
void *aligned_alloc(size_t alignment, size_t bytes) { return countedAlloc(bytes, alignment); }
}

void *operator new(size_t bytes) { return newOrAbort(bytes, alignof(std::max_align_t), __builtin_return_address(0)); }
void *operator new[](size_t bytes) { return newOrAbort(bytes, alignof(std::max_align_t), __builtin_return_address(0)); }
void *operator new(size_t bytes, std::align_val_t a) { return newOrAbort(bytes, static_cast<size_t>(a), __builtin_return_address(0)); }
void *operator new[](size_t bytes, std::align_val_t a) { return newOrAbort(bytes, static_cast<size_t>(a), __builtin_return_address(0)); }
void *operator new(size_t bytes, const std::nothrow_t &) noexcept { return countedAlloc(bytes, alignof(std::max_align_t), callerCounts(__builtin_return_address(0))); }
void *operator new[](size_t bytes, const std::nothrow_t &) noexcept { return countedAlloc(bytes, alignof(std::max_align_t), callerCounts(__builtin_return_address(0))); }
void *operator new(size_t bytes, std::align_val_t a, const std::nothrow_t &) noexcept {
  return countedAlloc(bytes, static_cast<size_t>(a), callerCounts(__builtin_return_address(0)));
}
void *operator new[](size_t bytes, std::align_val_t a, const std::nothrow_t &) noexcept {
  return countedAlloc(bytes, static_cast<size_t>(a), callerCounts(__builtin_return_address(0)));
}
void operator delete(void *p) noexcept { countedFree(p); }
void operator delete[](void *p) noexcept { countedFree(p); }
void operator delete(void *p, size_t) noexcept { countedFree(p); }
void operator delete[](void *p, size_t) noexcept { countedFree(p); }
void operator delete(void *p, std::align_val_t) noexcept { countedFree(p); }
void operator delete[](void *p, std::align_val_t) noexcept { countedFree(p); }
void operator delete(void *p, size_t, std::align_val_t) noexcept { countedFree(p); }
void operator delete[](void *p, size_t, std::align_val_t) noexcept { countedFree(p); }
void operator delete(void *p, const std::nothrow_t &) noexcept { countedFree(p); }
void operator delete[](void *p, const std::nothrow_t &) noexcept { countedFree(p); }
void operator delete(void *p, std::align_val_t, const std::nothrow_t &) noexcept { countedFree(p); }
void operator delete[](void *p, std::align_val_t, const std::nothrow_t &) noexcept { countedFree(p); }
