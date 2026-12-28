#include "SleepBookSync.h"

#include <Arduino.h>
#include <FsHelpers.h>
#include <KOReaderCredentialStore.h>
#include <Logging.h>

#include "BookmarkSync.h"
#include "ClippingsUpload.h"
#include "CrossPointSettings.h"
#include "ReadingSyncUpload.h"
#include "SleepProgressPolicy.h"
#include "sync/BookSyncFile.h"
#include "sync/SyncPending.h"

namespace {
constexpr size_t SESSIONS_PER_SLEEP = 4;

struct SyncRun {
  uint32_t started;
  bool (*wakeRequested)(void*);
  void* context;
};

bool shouldStop(void* const context) {
  const auto& run = *static_cast<const SyncRun*>(context);
  return SleepProgressPolicy::sleepSyncStop(millis() - run.started, run.wakeRequested(run.context));
}

void syncProgress(const KOReaderProgress& local, SyncRun& sync) {
  if (shouldStop(&sync)) return;
  KOReaderProgress remote{};
  const auto result = KOReaderSyncClient::getProgress(local.document, remote, shouldStop, &sync);
  using Remote = SleepProgressPolicy::Remote;
  const auto remoteState = result == KOReaderSyncClient::OK          ? Remote::Present
                           : result == KOReaderSyncClient::NOT_FOUND ? Remote::Absent
                                                                     : Remote::Unavailable;
  if (!SleepProgressPolicy::mayUpload(local.percentage, remoteState, remote.percentage) || shouldStop(&sync)) {
    LOG_INF("SleepSync", "Position left unchanged (read result=%d)", static_cast<int>(result));
    return;
  }
  const auto uploaded = KOReaderSyncClient::updateProgress(local, shouldStop, &sync);
  LOG_INF("SleepSync", "Position result=%d", static_cast<int>(uploaded));
}
}  // namespace

void SleepBookSync::run(const std::string& path, const bool progressSafe, bool (*ensureConnected)(void*),
                        bool (*wakeRequested)(void*), void* const context) {
  if (!ensureConnected || !wakeRequested || !KOREADER_STORE.getAutoSync() || !KOREADER_STORE.hasCredentials() ||
      !FsHelpers::hasEpubExtension(path)) {
    return;
  }
  SyncRun sync{static_cast<uint32_t>(millis()), wakeRequested, context};
  const bool bookmarks =
      KOREADER_STORE.getSyncBookmarks() && KOREADER_STORE.getServerType() != KOReaderServerType::KOSYNC;
  // Like manual Sync Book, try opted-in uploads on an unprobed custom server.
  // The credential getters already exclude servers known to lack extensions.
  const bool clippings = KOREADER_STORE.getSyncClippings();
  const bool stats = KOREADER_STORE.getSyncStats() && SETTINGS.shouldTrackReadingStats();
  KOReaderProgress local{};
  const bool havePosition = progressSafe && ReadingSyncUpload::prepareProgress(path, local, nullptr, true);
  if (!havePosition && !bookmarks && !clippings && !stats) return;
  const std::string document = havePosition ? local.document : BookSyncFile::documentId(path);
  if (document.empty() && !stats) return;
  if (shouldStop(&sync) || !ensureConnected(context) || shouldStop(&sync)) return;
  // Do not gate healthy progress on any optional stream or use stale local
  // progress if the last save failed. Each enabled stream can try independently.
  if (havePosition) {
    syncProgress(local, sync);
    local = {};
  }
  // Drain a bounded batch before per-book transfers can spend the budget.
  if (stats && !shouldStop(&sync)) {
    const auto result = ReadingSyncUpload::sessions(SESSIONS_PER_SLEEP, shouldStop, &sync);
    LOG_INF("SleepSync", "Sessions result=%d HTTP=%d", static_cast<int>(result), StatsUploadClient::lastHttpCode);
  }
  if (document.empty()) return;

  using Client = StatsUploadClient;
  // One book counter request fits ahead of the potentially long clipping replay.
  if (stats && !shouldStop(&sync)) {
    const auto result = ReadingSyncUpload::stats(path, document, nullptr, shouldStop, &sync, Client::SLEEP_TIMEOUT_MS);
    LOG_INF("SleepSync", "Book stats result=%d HTTP=%d", static_cast<int>(result), Client::lastHttpCode);
  }
  bool pullClippings = false;
  // Upload replays every clipping made here, one request each: only do it when one was added or deleted
  // since the last upload, or it eats the sleep budget and starves bookmarks and the clipping download.
  if (clippings && !(SyncPending::bitsFor(path) & SyncPending::CLIPPINGS_BIT)) {
    pullClippings = true;
  } else if (clippings && !shouldStop(&sync)) {
    const auto result = ClippingsUpload::upload(path, document, shouldStop, &sync, nullptr, Client::SLEEP_TIMEOUT_MS);
    LOG_INF("SleepSync", "Clippings upload result=%d HTTP=%d", static_cast<int>(result), Client::lastHttpCode);
    pullClippings = Client::settled(result);
    if (pullClippings) SyncPending::clearExisting(path, SyncPending::CLIPPINGS_BIT);
  }
  if (bookmarks && !shouldStop(&sync)) {
    const auto result = BookmarkSync::run(path, document, shouldStop, &sync);
    LOG_INF("SleepSync", "Bookmarks result=%d", static_cast<int>(result));
  }
  if (pullClippings && !shouldStop(&sync)) {
    const auto result = ClippingsUpload::download(path, document, shouldStop, &sync, nullptr, Client::SLEEP_TIMEOUT_MS);
    LOG_INF("SleepSync", "Clippings download result=%d HTTP=%d", static_cast<int>(result), Client::lastHttpCode);
  }
  if (shouldStop(&sync)) LOG_INF("SleepSync", "Stopped by the time budget or a power press; remaining sync deferred");
}
