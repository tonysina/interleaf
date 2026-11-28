// Self-check for SimulatorHeapHooks.cpp. Run from the repo root:
//   c++ -std=gnu++2a -Isimulator/src simulator/tests/heap_hooks_check.cpp simulator/src/SimulatorHeapHooks.cpp -o /tmp/hhc
//   CROSSINK_SIMULATOR_RESOURCE_MODE=on CROSSINK_SIMULATOR_INTERNAL_TOTAL=65536 /tmp/hhc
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

int main() {
  const size_t before = freeBytes();
  assert(before == 65536);
  void *early = std::malloc(100);  // before counting: not charged
  assert(freeBytes() == before);
  simulatorHeapStartCounting();

  int *value = new int(7);
  assert(freeBytes() == before - sizeof(int));
  delete value;
  assert(freeBytes() == before);

  struct alignas(64) Wide { char bytes[64]; };
  Wide *wide = new Wide();
  assert(reinterpret_cast<uintptr_t>(wide) % 64 == 0);
  assert(freeBytes() == before - sizeof(Wide));
  delete wide;

  char *text = static_cast<char *>(std::malloc(8));
  std::strcpy(text, "abcdefg");
  text = static_cast<char *>(std::realloc(text, 4000));
  assert(std::strcmp(text, "abcdefg") == 0);
  assert(freeBytes() == before - 4000);
  std::free(text);
  assert(freeBytes() == before);

  auto *zeros = static_cast<unsigned char *>(std::calloc(16, 4));
  for (int i = 0; i < 64; ++i) assert(zeros[i] == 0);
  std::free(zeros);

  std::vector<std::string> strings(50, std::string(100, 'x'));  // libc++ paths count too
  assert(freeBytes() < before);
  strings.clear();
  strings.shrink_to_fit();
  assert(freeBytes() == before);

  void *direct = heap_caps_malloc(1000, MALLOC_CAP_INTERNAL);  // bookkeeping must not recurse
  assert(direct && freeBytes() == before - 1000);
  heap_caps_free(direct);

  // larger than the pool: NULL, as on the device (volatile: clang may elide unused allocations)
  void *volatile tooBig = std::malloc(1 << 20);
  assert(tooBig == nullptr);
  char *volatile tooBigNew = new (std::nothrow) char[1 << 20];
  assert(tooBigNew == nullptr);
  assert(freeBytes() == before);

  std::free(early);  // uncounted pointer from before counting
  char *system = strdup("from libSystem");  // libSystem's own malloc
  std::free(system);
  assert(freeBytes() == before);

  std::printf("heap_hooks_check: ok\n");
  return 0;
}
