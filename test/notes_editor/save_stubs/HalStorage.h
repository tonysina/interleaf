#pragma once

// Host-test stand-in for lib/hal/HalStorage.h: just enough for OwnedFileSwap
// (open for write, write, sync, close, exists, remove, rename). `writeLimit`
// caps the bytes one write() accepts, to model a full card or an SD error.
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>

class HalFile {
 public:
  std::string path;
  bool isOpen = false;
  explicit operator bool() const { return isOpen; }
  size_t write(const uint8_t* data, size_t len);
  bool sync() { return isOpen; }
  bool close() {
    const bool was = isOpen;
    isOpen = false;
    return was;
  }
};

struct FakeStorage {
  std::map<std::string, std::string> files;
  size_t writeLimit = SIZE_MAX;
  bool exists(const char* p) const { return files.count(p) != 0; }
  bool remove(const char* p) { return files.erase(p) != 0; }
  bool rename(const char* from, const char* to) {
    if (!exists(from) || exists(to)) return false;
    files[to] = files[from];
    files.erase(from);
    return true;
  }
  bool openFileForWrite(const char*, const char* p, HalFile& f) {
    files[p].clear();
    f.path = p;
    f.isOpen = true;
    return true;
  }
};

inline FakeStorage Storage;

inline size_t HalFile::write(const uint8_t* data, size_t len) {
  if (!isOpen) return 0;
  const size_t n = len < Storage.writeLimit ? len : Storage.writeLimit;
  Storage.files[path].append(reinterpret_cast<const char*>(data), n);
  return n;
}
