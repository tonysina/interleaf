#pragma once

#include <cstddef>
#include <cstring>
#include <map>
#include <string>
#include <vector>

// Paths map to true for folders. Listing returns direct children in name order.
inline std::map<std::string, bool> g_files;
inline bool g_failNextRemove = false;
#include <set>
inline std::set<std::string> g_unreadable;      // Storage.open fails
inline std::set<std::string> g_iterationFails;  // listing ends early with iterationFailed()

class HalFile {
 public:
  HalFile() = default;
  explicit HalFile(std::string path) : path_(std::move(path)), open_(true) {
    if (!isDirectory()) return;
    const std::string prefix = path_ == "/" ? "/" : path_ + "/";
    for (const auto& [p, dir] : g_files) {
      if (p.size() > prefix.size() && p.compare(0, prefix.size(), prefix) == 0 &&
          p.find('/', prefix.size()) == std::string::npos)
        children_.push_back(p);
    }
  }
  explicit operator bool() const { return open_; }
  bool isDirectory() const { return open_ && g_files.count(path_) && g_files.at(path_); }
  bool allocationFailed() const { return false; }
  bool iterationFailed() const { return g_iterationFails.count(path_) > 0; }
  HalFile openNextFile() {
    if (iterationFailed() || next_ >= children_.size()) return HalFile();
    return HalFile(children_[next_++]);
  }
  void getName(char* out, size_t size) const {
    const std::string name = path_.substr(path_.rfind('/') + 1);
    std::strncpy(out, name.c_str(), size - 1);
    out[size - 1] = '\0';
  }
  void close() { open_ = false; }

 private:
  std::string path_;
  bool open_ = false;
  std::vector<std::string> children_;
  size_t next_ = 0;
};

class HalStorage {
 public:
  HalFile open(const char* path) {
    return g_files.count(path) && !g_unreadable.count(path) ? HalFile(path) : HalFile();
  }
  bool exists(const char* path) const { return g_files.count(path) > 0; }
  bool remove(const char* path) {
    if (g_failNextRemove) {
      g_failNextRemove = false;
      return false;
    }
    return g_files.erase(path) > 0;
  }
};

inline HalStorage Storage;
inline void yield() {}
