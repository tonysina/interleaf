#pragma once

#include <string>
#include <vector>

#include "HalStorage.h"

// Each clear call records "<what>:<book path>", with "(present)" when the book file still exists.
inline std::vector<std::string> g_stateLog;
inline void logStateClear(const std::string& what, const std::string& path) {
  g_stateLog.push_back(what + ":" + path + (Storage.exists(path.c_str()) ? "(present)" : ""));
}
