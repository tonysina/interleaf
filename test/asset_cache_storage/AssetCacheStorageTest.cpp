#include <AssetCacheStorage.h>
#include <unistd.h>

#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

int main() {
  char temporary[] = "/tmp/crossink-assets-XXXXXX";
  assert(mkdtemp(temporary));
  const std::filesystem::path root(temporary);
  const auto flashPath = root / "factory.bin";
  assert(setenv("CROSSINK_LANGUAGE_FLASH", flashPath.c_str(), 1) == 0);
  assert(setenv("CROSSINK_TEST_SD", temporary, 1) == 0);
  const std::string factory(0x14000, '\x5a');
  std::ofstream(flashPath, std::ios::binary).write(factory.data(), factory.size());
  // A small factory partition is refused. The X3 has no PSRAM to back an SD
  // substitute, so nothing is written to SD or flash.
  AssetCacheStorage storage;
  assert(!storage.begin(true));
  assert(!std::filesystem::exists(root / ".crosspoint/asset-cache.bin"));
  std::ifstream file(flashPath, std::ios::binary);
  const std::string actual((std::istreambuf_iterator<char>(file)), {});
  file.close();
  assert(actual == factory);
  std::filesystem::remove_all(root);
}
