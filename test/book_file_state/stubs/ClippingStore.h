#pragma once

#include <string>

#include "StateLog.h"

class ClippingStore {
 public:
  static void deleteForFilePath(const std::string& path, const std::string& type) {
    logStateClear("clipping-" + type, path);
  }
};
