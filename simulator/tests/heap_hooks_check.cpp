// Self-check for SimulatorHeapHooks.cpp. Run from the repo root:
//   c++ -std=gnu++2a -Isimulator/src simulator/tests/heap_hooks_check.cpp simulator/src/SimulatorHeapHooks.cpp -o
//   /tmp/hhc CROSSINK_SIMULATOR_RESOURCE_MODE=on CROSSINK_SIMULATOR_INTERNAL_TOTAL=65536 /tmp/hhc
//   CROSSINK_SIMULATOR_RESOURCE_MODE=on CROSSINK_SIMULATOR_INTERNAL_POOLS=84,68,140 /tmp/hhc
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>
#include <vector>

#include "esp_heap_caps.h"

void simulatorHeapStartCounting();

static size_t freeBytes() { return heap_caps_get_free_size(MALLOC_CAP_INTERNAL); }

static int checkPools() {
  constexpr auto caps = MALLOC_CAP_INTERNAL;
  assert(heap_caps_get_total_size(caps) == 249088);
  assert(freeBytes() == 256);
  assert(heap_caps_get_largest_free_block(caps) == 116);  // C rounds 140 down to 128

  void* small = heap_caps_malloc(1, caps);  // C first, despite B having less free space
  assert(small && simulator_heap::countedSize(small) == 1);
  assert(freeBytes() == 240);                             // one byte costs 16
  assert(heap_caps_get_largest_free_block(caps) == 108);  // C rounds 124 down to 120

  void* whole = heap_caps_malloc(101, caps);  // 116 + 8-byte tail takes all of C
  multi_heap_info_t info;
  heap_caps_get_info(&info, caps);
  assert(whole && info.free_blocks == 2 && info.allocated_blocks == 2);
  assert(freeBytes() == 128 && heap_caps_get_largest_free_block(caps) == 72);
  assert(heap_caps_malloc(90, caps) == nullptr);  // enough bytes in A + B, no single fit

  heap_caps_free(small);
  heap_caps_free(whole);
  assert(freeBytes() == 256 && heap_caps_get_largest_free_block(caps) == 116);
  void* split = heap_caps_malloc(116, caps);  // a 12-byte tail is large enough to split
  heap_caps_get_info(&info, caps);
  assert(split && info.free_blocks == 3);
  heap_caps_free(split);
  assert(freeBytes() == 256);
  // 128 costs 140: an exact fit for C's 140-byte block, but TLSF rounds the request up to class 144 and C's
  // block is in class 128, so C is skipped (and A, B are too small).
  assert(heap_caps_malloc(128, caps) == nullptr);
  assert(freeBytes() == 256);
  std::printf("heap_hooks_check (X3 pools): ok\n");
  return 0;
}

int main() {
  if (std::getenv("CROSSINK_SIMULATOR_INTERNAL_POOLS")) return checkPools();

  const size_t before = freeBytes();
  assert(before == 65536);
  void* early = std::malloc(100);  // before counting: not charged
  assert(freeBytes() == before);
  simulatorHeapStartCounting();

  int* value = new int(7);
  assert(freeBytes() == before - sizeof(int));
  delete value;
  assert(freeBytes() == before);

  struct alignas(64) Wide {
    char bytes[64];
  };
  Wide* wide = new Wide();
  assert(reinterpret_cast<uintptr_t>(wide) % 64 == 0);
  assert(freeBytes() == before - sizeof(Wide));
  delete wide;

  char* text = static_cast<char*>(std::malloc(8));
  std::strcpy(text, "abcdefg");
  text = static_cast<char*>(std::realloc(text, 4000));
  assert(std::strcmp(text, "abcdefg") == 0);
  assert(freeBytes() == before - 4000);
  std::free(text);
  assert(freeBytes() == before);

  auto* zeros = static_cast<unsigned char*>(std::calloc(16, 4));
  for (int i = 0; i < 64; ++i) assert(zeros[i] == 0);
  std::free(zeros);

  std::vector<std::string> strings(50, std::string(100, 'x'));  // libc++ paths count too
  assert(freeBytes() < before);
  strings.clear();
  strings.shrink_to_fit();
  assert(freeBytes() == before);

  void* direct = heap_caps_malloc(1000, MALLOC_CAP_INTERNAL);  // bookkeeping must not recurse
  assert(direct && freeBytes() == before - 1000);
  heap_caps_free(direct);

  // larger than the pool: NULL, as on the device (volatile: clang may elide unused allocations)
  void* volatile tooBig = std::malloc(1 << 20);
  assert(tooBig == nullptr);
  char* volatile tooBigNew = new (std::nothrow) char[1 << 20];
  assert(tooBigNew == nullptr);
  assert(freeBytes() == before);

  std::free(early);                         // uncounted pointer from before counting
  char* system = strdup("from libSystem");  // libSystem's own malloc
  std::free(system);
  assert(freeBytes() == before);

  std::printf("heap_hooks_check: ok\n");
  return 0;
}
