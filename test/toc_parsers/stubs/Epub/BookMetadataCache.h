#pragma once

#include <cstdint>
#include <string>
#include <vector>

// Records what the TOC parsers hand to the cache.
class BookMetadataCache {
 public:
  std::vector<std::string> titles;
  void createTocEntry(const std::string& title, const std::string&, const std::string&, uint8_t) {
    titles.push_back(title);
  }
};
