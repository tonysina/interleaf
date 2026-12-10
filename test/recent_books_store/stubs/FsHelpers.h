#pragma once
// Test stub: extension checks only.
#include <string>

namespace FsHelpers {
inline bool hasSuffix(const std::string& path, const char* suffix) {
  const std::string tail(suffix);
  return path.size() >= tail.size() && path.compare(path.size() - tail.size(), tail.size(), tail) == 0;
}
inline bool hasEpubExtension(const std::string& path) { return hasSuffix(path, ".epub"); }
inline bool hasXtcExtension(const std::string& path) { return hasSuffix(path, ".xtc"); }
inline bool hasTxtExtension(const std::string& path) { return hasSuffix(path, ".txt"); }
inline bool hasMarkdownExtension(const std::string& path) { return hasSuffix(path, ".md"); }
}  // namespace FsHelpers
