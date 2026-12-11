#pragma once

#include <string>

#include "StateLog.h"

class BookSyncFile {
 public:
  static void onDeleted(const std::string& bookPath) { logStateClear("sync-id", bookPath); }
};
