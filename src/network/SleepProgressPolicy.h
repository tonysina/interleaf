#pragma once

#include <cmath>
#include <cstdint>

namespace SleepProgressPolicy {
enum class Remote { Absent, Present, Unavailable };

// Unattended sync only moves the server forward. Equivalent positions, malformed
// values, or an unreadable remote are left to the normal interactive Sync Book flow.
inline bool mayUpload(const float local, const Remote remote, const float server) {
  constexpr float MIN_ADVANCE = 0.001f;  // Same 0.1 percentage-point tolerance as manual sync.
  if (!std::isfinite(local) || local < 0.0f || local > 1.0f) return false;
  if (remote == Remote::Absent) return true;
  return remote == Remote::Present && std::isfinite(server) && server >= 0.0f && server <= 1.0f &&
         local - server > MIN_ADVANCE;
}

// The sync before sleep stops at its budget or as soon as a power press asks to wake.
constexpr uint32_t SLEEP_SYNC_BUDGET_MS = 15000;
inline bool sleepSyncStop(const uint32_t elapsedMs, const bool wakeRequested) {
  return wakeRequested || elapsedMs >= SLEEP_SYNC_BUDGET_MS;
}

// Pull on wake (Auto Sync): a fresh boot fetches the open book's position before the reader opens.
constexpr uint32_t WAKE_PULL_BUDGET_MS = 5000;     // Wi-Fi join + request; the book opens after at most this
constexpr int64_t WAKE_PULL_INTERVAL_S = 10 * 60;  // after a successful pull, skip wakes for this long
constexpr uint16_t WAKE_PULL_MIN_BATTERY = 20;     // percent; same floor as the sleep push
enum class WakePull { Run, Off, NotEpub, Recent, LowBattery, NoNetwork };

// The fetch stops at the budget or at once on any button press: the user's input wins.
inline bool wakePullStop(const uint32_t elapsedMs, const bool buttonPressed) {
  return buttonPressed || elapsedMs >= WAKE_PULL_BUDGET_MS;
}

// lastPullS is 0 when no pull succeeded since power-on. A clock that went
// backwards (nowS < lastPullS) counts as elapsed: a skipped pull is the worse error.
inline WakePull wakePull(const bool autoSync, const bool epub, const int64_t nowS, const int64_t lastPullS,
                         const bool batteryKnown, const uint16_t battery, const bool savedNetwork) {
  if (!autoSync) return WakePull::Off;
  if (!epub) return WakePull::NotEpub;
  if (lastPullS != 0 && nowS >= lastPullS && nowS - lastPullS < WAKE_PULL_INTERVAL_S) return WakePull::Recent;
  if (batteryKnown && battery < WAKE_PULL_MIN_BATTERY) return WakePull::LowBattery;
  if (!savedNetwork) return WakePull::NoNetwork;
  return WakePull::Run;
}

// Never backwards: jump only when the remote position is further than ours. An unknown local
// position (negative) defers to the reader, which compares against the page it opens on.
inline bool mayJump(const float local, const float remote) {
  constexpr float MIN_ADVANCE = 0.001f;
  if (!std::isfinite(remote) || remote < 0.0f || remote > 1.0f) return false;
  if (!std::isfinite(local) || local < 0.0f) return true;
  return remote - local > MIN_ADVANCE;
}
}  // namespace SleepProgressPolicy
