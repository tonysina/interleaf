#pragma once

#include <string>

#include "StateLog.h"

class BookmarkStore {
 public:
  static void deleteForFilePath(const std::string& path, const std::string& type) {
    logStateClear("bookmark-" + type, path);
  }
};
