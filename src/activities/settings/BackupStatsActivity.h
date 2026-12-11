#pragma once

#include <cstring>

#include "activities/Activity.h"

class BackupStatsActivity final : public Activity {
 public:
  explicit BackupStatsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity("BackupStats", renderer, mappedInput) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  bool skipLoopDelay() override { return true; }
  void render(RenderLock&&) override;

 private:
#ifdef SIMULATOR
  friend struct SyncDiagnosticsSmokeTest;
#endif
  enum State { WARNING, SUCCESS, FAILED };

  State state = WARNING;
  bool confirmSelected = true;
  char backupFileName[64] = {};  // Recovery holds the full SD path; a new backup holds only the file name.
  bool recovering = false;

  const char* displayName() const {
    const char* slash = strrchr(backupFileName, '/');
    return slash ? slash + 1 : backupFileName;
  }

  void goBack() { finish(); }
  void runBackup();
};
