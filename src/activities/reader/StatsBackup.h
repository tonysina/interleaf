#pragma once

#include <cstddef>

inline constexpr const char* STATS_BACKUP_DIR = "/.interleaf-stats-backup";
// Read-only: CrossInk-era backups stay restorable after the rename.
inline constexpr const char* LEGACY_STATS_BACKUP_DIR = "/.crossink-stats-backup";

// Exports the newest valid local stats payload to STATS_BACKUP_DIR using a dated or
// incrementing filename. Returns true on success. When outFileName is provided,
// it receives the written filename without the directory prefix.
bool backupGlobalStats(bool manual, char* outFileName = nullptr, size_t outFileNameLen = 0);

// Keeps at least one backup, and up to keep in each daily/manual/clockless set.
// Returns the number removed; negative keep disables pruning.
int pruneBackups(int keep = 7);

// Find a readable dated snapshot for the existing backup/recovery screen, preferring
// STATS_BACKUP_DIR over LEGACY_STATS_BACKUP_DIR. outPath receives the full SD path.
// A backup is restored only after the user confirms its displayed filename.
bool findLatestStatsBackup(char* outPath, size_t capacity);
