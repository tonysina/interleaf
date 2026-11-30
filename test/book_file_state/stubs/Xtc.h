#pragma once

#include <string>

#include "StateLog.h"

class Xtc {
 public:
  Xtc(std::string path, const std::string&) : path_(std::move(path)) {}
  bool clearCache() const {
    logStateClear("xtc-cache", path_);
    return true;
  }

 private:
  std::string path_;
};
