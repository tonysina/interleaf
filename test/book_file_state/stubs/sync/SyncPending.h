#pragma once

#include <string>

#include "StateLog.h"

namespace SyncPending {
inline bool removePath(const std::string& path) {
  logStateClear("sync-pending", path);
  return true;
}
}  // namespace SyncPending
