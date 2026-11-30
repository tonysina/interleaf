#include <FontCatalogIndex.h>
#include <FontInstaller.h>
#include <HalStorage.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

using Bytes = std::vector<uint8_t>;
static Bytes read(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(f), {}};
}
static void put(const char* path, const Bytes& bytes) {
  const auto dest = testRoot + path;
  std::filesystem::create_directories(std::filesystem::path(dest).parent_path());
  std::ofstream f(dest, std::ios::binary);
  f.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
  assert(f.good());
}
int main(int argc, char** argv) {
  assert(argc == 3 || argc == 4);
  char temp[] = "/tmp/crossink-otf-XXXXXX";
  testRoot = mkdtemp(temp);
  assert(!testRoot.empty());
  const std::string fonts = std::string(argv[1]) + "/lib/EpdFont/scalableFonts/";
  const Bytes valid = read(fonts + "bitter_regular.ttf");
  const Bytes cff = read(argv[2]);
  assert(valid.size() > 100 && cff.size() > 100);
  assert(!std::memcmp(cff.data(), "OTTO", 4));
  const char* names[] = {"Regular.otf", "Bold.OTF", "Italic.TtF", "BoldItalic.oTf"};
  const char* sources[] = {"bitter_regular.ttf", "bitter_bold.ttf", "bitter_italic.ttf", "bitter_bolditalic.ttf"};
  for (int i = 0; i < 4; ++i) {
    assert(!FontInstaller::isValidCpfontFilename(names[i]));
    put((std::string("/fonts/Bitter/") + names[i]).c_str(), read(fonts + sources[i]));
  }
  for (const char* name : {"../Bad.otf", "A/Bad.otf", "A\\Bad.otf", "Bad.otf.tmp", ".otf", ".ttc"})
    assert(!FontInstaller::isValidCpfontFilename(name));
  assert(FontInstaller::isValidCpfontFilename("Bitmap_14.cpfont"));
  put("/fonts/Bitmap/Bitmap_14.cpfont", Bytes{'C', 'P', 'F', 'O', 'N', 'T', 0, 0});
  assert(FontInstaller::validateCpfontFile("/fonts/Bitmap/Bitmap_14.cpfont"));
  put("/fonts/Cff/Cff.otf", cff);
  put("/fonts/CffNamedTtf/Cff.ttf", cff);
  SdCardFontRegistry registry;
  assert(registry.loadNames());
  assert(registry.findFamily("Bitmap"));
  assert(!registry.findFamily("Cff"));
  assert(!registry.findFamily("Bitter"));
  assert(!FontInstaller::validateCpfontFile("/fonts/Bitter/Regular.otf"));
  assert(!FontInstaller::validateCpfontFile("/fonts/Bitter/Italic.TtF"));
  std::puts("PASS: C3 gate excludes TTF/OTF, preserves bitmap discovery and validation");
  std::filesystem::remove_all(testRoot);
}
