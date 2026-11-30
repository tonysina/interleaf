#pragma once

#include <string>

#include "StateLog.h"

class Epub {
 public:
  Epub(std::string path, const std::string&) : path_(std::move(path)) {}
  bool clearCache() const {
    logStateClear("epub-cache", path_);
    return true;
  }

 private:
  std::string path_;
};
