#include "BookFileState.h"

#include <Epub.h>
#include <FsHelpers.h>
#include <HalStorage.h>
#include <Logging.h>
#include <Txt.h>
#include <Xtc.h>

#include "BookmarkStore.h"
#include "ClippingStore.h"
#include "sync/BookSyncFile.h"
#include "sync/SyncPending.h"

namespace BookActions {
namespace {

std::string childPath(const std::string& dirPath, const char* name) {
  return dirPath.back() == '/' ? dirPath + name : dirPath + "/" + name;
}

// With refuseMove set it stops at the first book and counts a folder it cannot read as holding one,
// so a move is refused rather than orphaning books it could not see.
bool scanBooks(const std::string& dirPath, std::vector<std::string>* paths, const bool refuseMove) {
  auto dir = Storage.open(dirPath.c_str());
  if (!dir || !dir.isDirectory()) {
    LOG_ERR("BookState", "Failed to scan directory: %s", dirPath.c_str());
    return refuseMove;
  }
  char name[256];
  bool found = false;
  for (auto file = dir.openNextFile(); file; file = dir.openNextFile()) {
    file.getName(name, sizeof(name));
    const std::string path = childPath(dirPath, name);
    if (file.isDirectory()) {
      found = scanBooks(path, paths, refuseMove) || found;
    } else if (isBookFile(path)) {
      found = true;
      if (paths) paths->push_back(path);
    }
    file.close();
    if (found && refuseMove) break;
  }
  if (refuseMove && (dir.iterationFailed() || dir.allocationFailed())) {
    LOG_ERR("BookState", "Incomplete directory scan: %s", dirPath.c_str());
    found = true;
  }
  dir.close();
  return found;
}

}  // namespace

bool isBookFile(const std::string& path) {
  return FsHelpers::hasEpubExtension(path) || FsHelpers::hasXtcExtension(path) || FsHelpers::hasTxtExtension(path) ||
         FsHelpers::hasMarkdownExtension(path);
}

void clearFileMetadata(const std::string& fullPath) {
  if (FsHelpers::hasEpubExtension(fullPath)) {
    Epub(fullPath, "/.crosspoint").clearCache();
    BookmarkStore::deleteForFilePath(fullPath, "epub");
    ClippingStore::deleteForFilePath(fullPath, "epub");
  } else if (FsHelpers::hasXtcExtension(fullPath)) {
    Xtc(fullPath, "/.crosspoint").clearCache();
    BookmarkStore::deleteForFilePath(fullPath, "xtc");
  } else if (FsHelpers::hasTxtExtension(fullPath) || FsHelpers::hasMarkdownExtension(fullPath)) {
    Txt(fullPath, "/.crosspoint").clearCache();
    BookmarkStore::deleteForFilePath(fullPath, "txt");
  }
}

bool removeBookFile(const std::string& path) {
  if (!Storage.remove(path.c_str())) return false;
  clearFileMetadata(path);
  if (isBookFile(path)) {
    // A deleted book has nothing left to upload or pull.
    SyncPending::removePath(path);
    BookSyncFile::onDeleted(path);
  }
  return true;
}

void collectBookPaths(const std::string& dirPath, std::vector<std::string>& paths) {
  scanBooks(dirPath, &paths, false);
}

bool folderHoldsBook(const std::string& dirPath) { return scanBooks(dirPath, nullptr, true); }

}  // namespace BookActions
