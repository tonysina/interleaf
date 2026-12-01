#include "BookPageCounts.h"

#include <Epub.h>
#include <HalStorage.h>
#include <Logging.h>

#include <algorithm>
#include <cstring>

#include "Section.h"

namespace book_page_counts_file {
namespace {

std::string layoutDir(const Epub& epub) { return epub.getCachePath() + "/layout"; }

// Whole-file read: the image is 36 B + 3 B per spine (300 spines: 936 B). Freed before return;
// runs once per book open or identity change, never on a page turn.
bool readFile(const std::string& path, const BookPageCounts::Identity& identity, BookPageCounts& counts) {
  HalFile file;
  if (!Storage.openFileForRead("BPC", path, file)) return false;
  const size_t size = BookPageCounts::encodedSize(identity.spineCount);
  auto buffer = file.fileSize() == size ? makeUniqueNoThrow<uint8_t[]>(size) : nullptr;
  const bool read = buffer && file.read(buffer.get(), size) == static_cast<int>(size);
  file.close();
  return read && counts.decode(buffer.get(), size, identity);
}

// Highest stamp among this book's count files, and removes all but the newest `keep - 1`
// so the file about to be written makes `keep`.
uint32_t pruneOldIdentities(const Epub& epub, const std::string& keepName) {
  constexpr size_t MAX_FILES = 16;
  char names[MAX_FILES][24];
  uint32_t stamps[MAX_FILES];
  size_t count = 0;
  uint32_t newest = 0;
  const auto dirPath = layoutDir(epub);
  auto dir = Storage.open(dirPath.c_str());
  if (!dir || !dir.isDirectory()) {
    if (dir) dir.close();
    return 0;
  }
  for (auto entry = dir.openNextFile(); entry; entry = dir.openNextFile()) {
    char name[24];
    const auto len = entry.getName(name, sizeof(name));
    uint8_t header[BookPageCounts::HEADER_BYTES];
    uint32_t stamp = 0;
    const bool countsFile = !entry.isDirectory() && len == 18 && std::strncmp(name, "pages_", 6) == 0 &&
                            std::strcmp(name + 14, ".bin") == 0 && keepName != name;
    const bool readable = countsFile && entry.read(header, sizeof(header)) == static_cast<int>(sizeof(header)) &&
                          BookPageCounts::readStamp(header, sizeof(header), stamp);
    entry.close();
    if (!countsFile) continue;
    if (count < MAX_FILES) {
      std::memcpy(names[count], name, sizeof(name));
      stamps[count++] = readable ? stamp : 0;  // A torn file is the first to go.
    }
    newest = std::max(newest, stamp);
  }
  dir.close();
  bool evict[MAX_FILES];
  BookPageCounts::selectEvictions(stamps, count, BookPageCounts::KEPT_IDENTITIES - 1, evict);
  for (size_t i = 0; i < count; ++i) {
    if (!evict[i]) continue;
    const auto path = dirPath + "/" + names[i];
    if (Storage.remove(path.c_str())) {
      LOG_DBG("BPC", "Removed old page counts: %s", path.c_str());
    } else {
      LOG_ERR("BPC", "Could not remove old page counts: %s", path.c_str());
    }
  }
  return newest;
}

}  // namespace

BookPageCounts::Identity identify(const Epub& epub, const ReaderRenderSpec& spec, const char* cacheSuffix) {
  BookPageCounts::Identity identity;
  identity.layout = Section::completedLayoutIdentity(epub, spec);
  identity.suffixHash = BookPageCounts::hashText(cacheSuffix);
  identity.bookBytes = static_cast<uint32_t>(epub.getBookSize());
  identity.spineCount = static_cast<uint16_t>(std::clamp(epub.getSpineItemsCount(), 0, 0xFFFF));
  return identity;
}

bool load(const Epub& epub, const BookPageCounts::Identity& identity, BookPageCounts& counts, bool& fromFile) {
  const auto path = layoutDir(epub) + "/" + BookPageCounts::fileName(identity.key());
  // A crash between the remove and the rename below leaves only the .tmp copy.
  fromFile = readFile(path, identity, counts) || readFile(path + ".tmp", identity, counts);
  if (fromFile) return true;
  if (!counts.reset(identity)) {
    LOG_ERR("BPC", "Cannot allocate page counts for %u spines", identity.spineCount);
    return false;
  }
  return true;
}

bool save(const Epub& epub, BookPageCounts& counts, const bool newIdentity) {
  if (!counts.loaded()) return false;
  const auto name = BookPageCounts::fileName(counts.identity().key());
  if (newIdentity) counts.setStamp(pruneOldIdentities(epub, name) + 1);
  const auto dirPath = layoutDir(epub);
  const auto path = dirPath + "/" + name;
  const auto tmpPath = path + ".tmp";
  const size_t size = counts.encodedSize();
  // Same bound and lifetime as readFile(): one small buffer per chapter that becomes exact.
  auto buffer = makeUniqueNoThrow<uint8_t[]>(size);
  if (!buffer || !counts.encode(buffer.get(), size)) {
    LOG_ERR("BPC", "Cannot encode page counts (%u bytes)", static_cast<unsigned>(size));
    return false;
  }
  Storage.mkdir(dirPath.c_str());
  HalFile file;
  if (!Storage.openFileForWrite("BPC", tmpPath, file)) {
    LOG_ERR("BPC", "Cannot open %s", tmpPath.c_str());
    return false;
  }
  const bool written = file.write(buffer.get(), size) == size;
  const bool closed = file.close();
  if (!written || !closed) {
    LOG_ERR("BPC", "Cannot write %s", tmpPath.c_str());
    Storage.remove(tmpPath.c_str());
    return false;
  }
  if (Storage.exists(path.c_str())) Storage.remove(path.c_str());
  if (!Storage.rename(tmpPath.c_str(), path.c_str())) {
    LOG_ERR("BPC", "Cannot rename %s", tmpPath.c_str());
    return false;
  }
  return true;
}

}  // namespace book_page_counts_file
