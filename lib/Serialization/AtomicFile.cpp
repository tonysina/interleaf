#include "AtomicFile.h"

namespace atomic_file {
bool recover(const Operations& ops, const char* path, const char* backup) {
  if (!ops.exists(ops.context, backup)) return true;
  // publish() renames a synced, closed temporary into path, so a present path is complete and newer than backup.
  if (ops.exists(ops.context, path)) return ops.remove(ops.context, backup);
  return ops.rename(ops.context, backup, path);
}
bool publish(const Operations& ops, const char* path, const char* temporary, const char* backup) {
  const bool previous = ops.exists(ops.context, path);
  if (previous && !ops.rename(ops.context, path, backup)) return false;
  if (!ops.rename(ops.context, temporary, path)) {
    if (previous) recover(ops, path, backup);
    return false;
  }
  if (previous && !ops.remove(ops.context, backup)) {
    // Put the old copy back so false still means the previous content is kept.
    if (ops.remove(ops.context, path)) ops.rename(ops.context, backup, path);
    return false;
  }
  return true;
}
}  // namespace atomic_file
