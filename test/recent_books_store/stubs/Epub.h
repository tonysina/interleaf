#pragma once
// Test stub: RecentBooksStore only reads EPUB cover paths and metadata.
#include <string>

class Epub {
 public:
  enum class XLocationLoadMode { Skip };
  Epub(const std::string&, const std::string&) {}
  bool load(bool, bool, XLocationLoadMode) { return false; }
  std::string getTitle() const { return {}; }
  std::string getAuthor() const { return {}; }
  std::string getThumbBmpPath() const { return "/.crosspoint/epub_1/thumb.bmp"; }
};
