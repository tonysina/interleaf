#pragma once

#include <string>

#include "StateLog.h"

class Txt {
 public:
  Txt(std::string path, const std::string&) : path_(std::move(path)) {}
  bool clearCache() const {
    logStateClear("txt-cache", path_);
    return true;
  }

 private:
  std::string path_;
};
