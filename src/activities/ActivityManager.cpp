#include "ActivityManager.h"

#include <Epub.h>
#include <FontCacheManager.h>
#include <FsHelpers.h>
#include <HalPowerManager.h>
#include <HalStorage.h>
#include <I18n.h>
#if defined(CROSSINK_LANGUAGE_BENCHMARK)
#include <LanguageBenchmark.h>
#endif
#include <Logging.h>
#include <Memory.h>
#include <Xtc.h>

#include <algorithm>

#include "CrossPointSettings.h"
#include "CrossPointState.h"
#include "FilenameFontSystem.h"
#include "GlobalActions.h"
#include "OpdsServerStore.h"
#include "RecentBooksStore.h"
#include "ReleaseNotes.h"
#include "SilentRestart.h"
#include "boot_sleep/BootActivity.h"
#include "boot_sleep/ChargingBookPreparation.h"
#include "boot_sleep/SleepActivity.h"
#include "browser/OpdsBookBrowserActivity.h"
#include "components/UITheme.h"
#include "home/AlertActivity.h"
#include "home/CrashActivity.h"
#include "home/FileBrowserActivity.h"
#include "home/HomeActivity.h"
#include "home/RecentBookProgress.h"
#include "library/LibraryActivity.h"
#include "network/CrossPointWebServerActivity.h"
#include "network/NearbyBookTransferActivity.h"
#include "network/NearbyStatsSyncActivity.h"
#include "reader/BookReadingStats.h"
#include "reader/BookStatsActivity.h"
#include "reader/BookStatsTracking.h"
#include "reader/EpubReaderActivity.h"
#include "reader/GlobalReadingStats.h"
#include "reader/ReaderActivity.h"
#include "settings/OpdsServerListActivity.h"
#include "settings/ReleaseNotesActivity.h"
#include "settings/SettingsActivity.h"
#include "util/FullScreenMessageActivity.h"

namespace {
constexpr uint32_t FILE_TRANSFER_MODE_MASK = 0xFF;
constexpr uint32_t FILE_TRANSFER_RETURN_TO_READER = 1U << 8;

uint32_t fileTransferBootPayload(const NetworkMode mode, const bool returnToReader) {
  return static_cast<uint32_t>(mode) | (returnToReader ? FILE_TRANSFER_RETURN_TO_READER : 0);
}

void restartToFileTransfer(const NetworkMode mode, const std::string& returnBookPath) {
  silentRestartToNetwork(NetworkBootTarget::FILE_TRANSFER, fileTransferBootPayload(mode, !returnBookPath.empty()));
}

std::string fileNameFromPath(const std::string& path) {
  const size_t slash = path.find_last_of('/');
  return slash == std::string::npos ? path : path.substr(slash + 1);
}

bool isNearbyTransferFile(const std::string& path) {
  return FsHelpers::hasEpubExtension(path) || FsHelpers::hasXtcExtension(path) || FsHelpers::hasTxtExtension(path);
}

}  // namespace

void ActivityManager::begin(const uint32_t renderTaskStackBytes) {
  hasReaderRenderStack = renderTaskStackBytes >= ReaderRenderStackBytes;
#if defined(configNUM_CORES) && configNUM_CORES > 1
  constexpr BaseType_t renderTaskCore = 1;
#else
  constexpr BaseType_t renderTaskCore = 0;
#endif
  xTaskCreatePinnedToCore(&renderTaskTrampoline, "ActivityManagerRender", renderTaskStackBytes,
                          this,               // Parameters
                          1,                  // Priority
                          &renderTaskHandle,  // Task handle
                          renderTaskCore  // Keep long renders/cover decodes off CPU 0's idle watchdog when available
  );
  assert(renderTaskHandle != nullptr && "Failed to create render task");
  LOG_DBG("ACT", "Render task started with %lu-byte stack", static_cast<unsigned long>(renderTaskStackBytes));
}

void ActivityManager::renderTaskTrampoline(void* param) {
  auto* self = static_cast<ActivityManager*>(param);
  self->renderTaskLoop();
}

void ActivityManager::renderTaskLoop() {
  while (true) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    // Acquire the lock before reading currentActivity to avoid a TOCTOU race
    // where the main task deletes the activity between the null-check and render().
    RenderLock lock;
    const uint8_t work = queuedRenderWork.exchange(0);
    if (!(work & FullRender)) {
      if ((work & IdleRender) && currentActivity && !enteringActivity && canUpdateBackdropInPlace()) {
        HalPowerManager::Lock powerLock;
        currentActivity->renderIdle();
      }
      continue;
    }
    if (enteringActivity && !entryRenderRequested) {
      requestedUpdate = true;
      continue;
    }
    entryRenderRequested = false;
    if (currentActivity) {
      HalPowerManager::Lock powerLock;  // Ensure we don't go into low-power mode while rendering
      // Apply Night Mode to each activity's normal-polarity frame. SleepActivity
      // preserves it for retained pages and clears it for generated sleep screens.
      display.setInverted(SETTINGS.screenInverted != 0);
      // Read per frame, like Night Mode, so the repaint after a change already uses the new level.
      renderer.setUiTextDarkness(SETTINGS.uiTextDarkness);
#if defined(CROSSINK_LANGUAGE_BENCHMARK)
      language_benchmark::beginFrame(currentActivity->name.c_str());
#endif
      mappedInput.setMenuMode(currentActivity->usesMenuButtonOrientation());
      currentActivity->render(std::move(lock));
#if defined(CROSSINK_LANGUAGE_BENCHMARK)
      language_benchmark::endFrame();
#endif
      restoredActivityNeedsRender = false;
    }
    // Notify any task blocked in requestUpdateAndWait() that the render is done.
    TaskHandle_t waiter = nullptr;
    taskENTER_CRITICAL(&renderStateMux);
    waiter = waitingTaskHandle;
    waitingTaskHandle = nullptr;
    taskEXIT_CRITICAL(&renderStateMux);
    if (waiter) {
      xTaskNotify(waiter, 1, eIncrement);
    }
  }
}

void ActivityManager::loop() {
  if (currentActivity && currentActivity->requiresExclusiveStorageLoop()) {
    currentActivity->loop();
    // USB Drive normally restarts the device rather than replacing itself. The
    // pending-action fallthrough keeps the simulator's stub lifecycle usable.
    if (pendingAction == PendingAction::None) {
      if (requestedUpdate.exchange(false)) notifyRenderTask(FullRender);
      return;
    }
  }

  if (currentActivity) {
    if (mappedInput.isMenuMode() != currentActivity->usesMenuButtonOrientation()) {
      RenderLock lock;
      mappedInput.setMenuMode(currentActivity->usesMenuButtonOrientation());
    }
    mappedInput.setPowerAsConfirmInReaderMode(currentActivity->allowPowerAsConfirmInReaderMode());

    // Note: do not hold a lock here, the loop() method must be responsible for acquire one if needed
    currentActivity->loop();
  } else {
    mappedInput.setPowerAsConfirmInReaderMode(false);
  }

  processPendingActivities();
}

void ActivityManager::processPendingActivities() {
  // A deferred full-stack replace waits until its requester has popped and every
  // result handler has settled, then runs as an ordinary Replace.
  while (pendingAction != PendingAction::None || (afterReturnActivity && afterReturnOwnerExited)) {
    if (pendingAction == PendingAction::None) {
      afterReturnOwnerExited = false;
      pendingActivity = std::move(afterReturnActivity);
      pendingAction = PendingAction::Replace;
    }
    if (pendingAction == PendingAction::Pop) {
      RenderLock lock;

      if (!currentActivity) {
        // Should never happen in practice
        LOG_ERR("ACT", "Pop set but currentActivity is null; ignoring pop request");
        pendingAction = PendingAction::None;
        continue;
      }

      ActivityResult pendingResult = std::move(currentActivity->result);
      if (afterReturnActivity && currentActivity.get() == afterReturnOwner) {
        afterReturnOwnerExited = true;
        afterReturnOwner = nullptr;
      }

      // Destroy the current activity
      exitActivity(lock);
      pendingAction = PendingAction::None;

      if (stackActivities.empty()) {
        lock.unlock();  // goHome may acquire its own lock
        goHome();
        continue;  // Will launch goHome immediately

      } else {
        currentActivity = std::move(stackActivities.back());
        stackActivities.pop_back();
        mappedInput.setMenuMode(currentActivity->usesMenuButtonOrientation());
        restoredActivityNeedsRender = true;

        // A file-transfer child may have released UI fonts. Restore them for
        // any parent (including Settings) before its first measurement/redraw.
        filenameFontSystem.ensureLoaded(renderer);

        // Handle result if necessary
        if (currentActivity->resultHandler) {
          // Move it here to avoid the case where handler calling another startActivityForResult()
          auto handler = std::move(currentActivity->resultHandler);
          currentActivity->resultHandler = nullptr;
          lock.unlock();  // Handler may acquire its own lock
          handler(pendingResult);
        }

        // Continue an explicit Home/Reader unwind through each child using
        // normal cancellation results. This lets every parent restore state.
        if (pendingAction == PendingAction::None) continueHomeReaderUnwind();

        // Queue an update to ensure the popped activity gets re-rendered. A
        // partial-screen overlay first restores the full-screen activity below
        // it now that the result handler has finished reconciling settings.
        if (pendingAction == PendingAction::None) {
          lock.unlock();
          if (currentActivity->requiresFreshBackdrop()) restoreBackdropBehindCurrentOverlay();
          requestUpdate();
        }

        // Handler may request another pending action, we will handle it in the next loop iteration
        continue;
      }

    } else if (pendingActivity) {
      if (pendingAction == PendingAction::Push && pendingActivity->requiresFreshBackdrop()) {
        if (restoredActivityNeedsRender.load()) {
          const RequestUpdateResult redraw = requestUpdateAndWait();
          if (redraw != RequestUpdateResult::Rendered) {
            LOG_ERR("ACT", "Could not restore source backdrop before opening %s", pendingActivity->name.c_str());
          }
        }
        // A queued render may already have refreshed the source and cleared
        // restoredActivityNeedsRender. Preserve the overlay's paused timing
        // state either way before it becomes current.
        if (currentActivity) currentActivity->onBackdropRenderedForOverlay();
      }
      // Current activity has requested a new activity to be launched
      RenderLock lock;

      if (pendingAction == PendingAction::Replace) {
        pendingHomeReaderTarget = nullptr;
        // A full-stack navigation while the requester is still open (Home
        // gesture, sleep) cancels the deferred one. After the requester has
        // exited (e.g. its pop fell back to Home) the deferred one still runs.
        if (afterReturnActivity && !afterReturnOwnerExited) {
          LOG_INF("ACT", "Dropping deferred %s for %s", afterReturnActivity->name.c_str(),
                  pendingActivity->name.c_str());
          afterReturnActivity.reset();
          afterReturnOwner = nullptr;
          afterReturnOwnerExited = false;
        }
        // Destroy the current activity
        exitActivity(lock);
        // Clear the stack
        while (!stackActivities.empty()) {
          stackActivities.back()->onExit();
          stackActivities.pop_back();
        }
      } else if (pendingAction == PendingAction::Push) {
        // Move current activity to stack
        stackActivities.push_back(std::move(currentActivity));
      }
      pendingAction = PendingAction::None;
      currentActivity = std::move(pendingActivity);
      enteringActivity = true;

      lock.unlock();  // onEnter may acquire its own lock or synchronously render a loading screen.
      enterCurrentActivity();

      if (pendingAction == PendingAction::None && pendingReaderMenuAction >= 0 &&
          currentActivity->isEpubReaderActivity()) {
        const uint8_t action = static_cast<uint8_t>(pendingReaderMenuAction);
        pendingReaderMenuAction = -1;
        currentActivity->handleExternalReaderMenuAction(action);
      }

      if (pendingAction == PendingAction::None && APP_STATE.pendingOverlayResume.valid()) {
        const PendingOverlayResume resume = APP_STATE.pendingOverlayResume;
        if (resume.returnHomeAfterReaderFlow && currentActivity->isEpubReaderActivity() &&
            (resume.bookPath.empty() || resume.bookPath == currentActivity->getCurrentBookPath())) {
          PendingOverlayResume homeResume = resume;
          homeResume.returnHomeAfterReaderFlow = false;
          APP_STATE.setPendingOverlayResume(std::move(homeResume));
          goHome();
          continue;
        }
        const bool readerReady = resume.origin == PendingOverlayOrigin::Reader &&
                                 currentActivity->isEpubReaderActivity() &&
                                 (resume.bookPath.empty() || resume.bookPath == currentActivity->getCurrentBookPath());
        const bool homeReady = resume.origin == PendingOverlayOrigin::Home && currentActivity->isHomeActivity();
        if (readerReady || homeReady) {
          if (resume.overlay == PendingOverlayType::ReaderDrawer && currentActivity->restorePendingOverlay(resume)) {
            PendingOverlayResume consumed;
            APP_STATE.consumePendingOverlayResume(consumed);
          }
        }
      }

      // Resume a targeted reader unwind only after onEnter has completed.
      if (pendingAction == PendingAction::None) continueHomeReaderUnwind();

      // onEnter may request another pending action, we will handle it in the next loop iteration
      continue;
    }
  }

  if (APP_STATE.hasPendingAlert.load(std::memory_order_acquire) && pendingAction == PendingAction::None) {
    APP_STATE.hasPendingAlert.store(false, std::memory_order_relaxed);
    pushActivity(std::make_unique<AlertActivity>(renderer, mappedInput));
  }

  // One-time What's New, only over Home so a wake into a book or a silent reboot into a network screen
  // never shows it. The flag is set when the screen actually enters, so a push that Home's own navigation
  // replaces before it applies is retried on the next visit to Home.
  if (!releaseNotesShown && APP_STATE.releaseNotesSeen < RELEASE_NOTES_REVISION &&
      pendingAction == PendingAction::None && currentActivity && currentActivity->isHomeActivity()) {
    if (auto notes =
            makeUniqueNoThrow<ReleaseNotesActivity>(renderer, mappedInput, ReleaseNotesActivity::Mode::FirstRun)) {
      pushActivity(std::move(notes));
    } else {
      releaseNotesShown = true;  // Don't retry every loop; it shows again next boot.
      LOG_ERR("ACT", "OOM: What's New activity; showing it next boot");
    }
  }

  if (currentActivity && mappedInput.isMenuMode() != currentActivity->usesMenuButtonOrientation()) {
    RenderLock lock;
    mappedInput.setMenuMode(currentActivity->usesMenuButtonOrientation());
  }
  if (requestedUpdate.exchange(false)) notifyRenderTask(FullRender);
}

bool ActivityManager::restoreBackdropBehindCurrentOverlay() {
  if (!currentActivity || !currentActivity->requiresFreshBackdrop() || stackActivities.empty()) return false;

  std::unique_ptr<Activity> overlay;
  {
    RenderLock lock;
    overlay = std::move(currentActivity);
    currentActivity = std::move(stackActivities.back());
    stackActivities.pop_back();
  }

  const RequestUpdateResult redraw = requestUpdateAndWait();
  if (redraw == RequestUpdateResult::Rendered && currentActivity) {
    currentActivity->onBackdropRenderedForOverlay();
  } else {
    LOG_ERR("ACT", "Could not restore backdrop behind %s", overlay->name.c_str());
  }

  {
    RenderLock lock;
    stackActivities.push_back(std::move(currentActivity));
    currentActivity = std::move(overlay);
  }
  return redraw == RequestUpdateResult::Rendered;
}

bool ActivityManager::handleHomeButtonBackOrHome() {
  if (!currentActivity || pendingAction != PendingAction::None || currentActivity->isHomeActivity()) {
    return false;
  }

  if (currentActivity->handleHomeGesture()) {
    return true;
  }

  if (!stackActivities.empty()) {
    ActivityResult result;
    result.isCancelled = true;
    currentActivity->setResult(std::move(result));
    popActivity();
    return true;
  }

  goHome();
  return true;
}

bool ActivityManager::openReaderMenuFromShortcut() {
  return currentActivity && pendingAction == PendingAction::None && currentActivity->openReaderSettingsMenu();
}

bool ActivityManager::handleShortcutAction(const uint8_t action) {
  return currentActivity && pendingAction == PendingAction::None && currentActivity->handleShortcutAction(action);
}

bool ActivityManager::handleQuickLockUnlock(const QuickLockTrigger trigger) {
  return currentActivity && pendingAction == PendingAction::None && currentActivity->handleQuickLockUnlock(trigger);
}

void ActivityManager::notifyInputLockChanged(const bool locked) {
  if (currentActivity) currentActivity->onInputLockChanged(locked);
  for (const auto& activity : stackActivities) {
    activity->onInputLockChanged(locked);
  }
}

void ActivityManager::notifyUserInput() {
  if (currentActivity) currentActivity->onUserInput();
}

void ActivityManager::exitActivity(const RenderLock& lock) {
  // Note: lock must be held by the caller
  if (currentActivity) {
    currentActivity->onExit();
    currentActivity.reset();
  }
}

void ActivityManager::enterCurrentActivity() {
  {
    RenderLock lock;
    mappedInput.setMenuMode(currentActivity->usesMenuButtonOrientation());
  }
  currentActivity->onEnter();
  RenderLock lock;
  mappedInput.setMenuMode(currentActivity->usesMenuButtonOrientation());
  enteringActivity = false;
  entryRenderRequested = false;
}

void ActivityManager::replaceActivity(std::unique_ptr<Activity>&& newActivity) {
  // Note: no lock here, this is usually called by loop() and we may run into deadlock
  if (currentActivity) {
    // Defer launch if we're currently in an activity, to avoid deleting the current activity
    // leading to the "delete this" problem
    pendingActivity = std::move(newActivity);
    pendingAction = PendingAction::Replace;
  } else {
    // No current activity, safe to launch immediately
    {
      RenderLock lock;
      currentActivity = std::move(newActivity);
      enteringActivity = true;
    }
    enterCurrentActivity();
  }
}

void ActivityManager::goToFileTransfer(std::string returnBookPath) {
  replaceActivity(std::make_unique<CrossPointWebServerActivity>(renderer, mappedInput, std::move(returnBookPath)));
}

bool ActivityManager::goToNearbyBookSend(std::string path, const bool returnToReader) {
  auto activity = makeUniqueNoThrow<NearbyBookTransferActivity>(
      renderer, mappedInput, NearbyBookTransferActivity::Mode::Send, std::move(path), returnToReader);
  if (!activity) {
    LOG_ERR("ACT", "OOM: nearby file sender");
    return false;
  }
  replaceActivity(std::move(activity));
  return true;
}

void ActivityManager::goToNearbyBookReceive() {
  auto activity =
      makeUniqueNoThrow<NearbyBookTransferActivity>(renderer, mappedInput, NearbyBookTransferActivity::Mode::Receive);
  if (!activity) {
    LOG_ERR("ACT", "OOM: nearby file receiver");
    return;
  }
  replaceActivity(std::move(activity));
}

void ActivityManager::goToCalibreWireless(const std::string& returnBookPath) {
  restartToFileTransfer(NetworkMode::CONNECT_CALIBRE, returnBookPath);
}

void ActivityManager::goToJoinNetworkFileTransfer(const std::string& returnBookPath) {
  restartToFileTransfer(NetworkMode::JOIN_NETWORK, returnBookPath);
}

void ActivityManager::goToHotspotFileTransfer(const std::string& returnBookPath) {
  restartToFileTransfer(NetworkMode::CREATE_HOTSPOT, returnBookPath);
}

bool ActivityManager::resumeFileTransferFromNetworkBoot(const uint32_t payload) {
  const uint32_t rawMode = payload & FILE_TRANSFER_MODE_MASK;
  if (rawMode > static_cast<uint32_t>(NetworkMode::CREATE_HOTSPOT)) {
    LOG_ERR("ACT", "Invalid file transfer network boot mode: %lu", static_cast<unsigned long>(rawMode));
    return false;
  }

  std::string returnBookPath;
  if ((payload & FILE_TRANSFER_RETURN_TO_READER) != 0) {
    if (!APP_STATE.openEpubPath.empty() && Storage.exists(APP_STATE.openEpubPath.c_str())) {
      returnBookPath = APP_STATE.openEpubPath;
    } else {
      LOG_ERR("ACT", "File transfer cannot return to missing reader path: %s", APP_STATE.openEpubPath.c_str());
    }
  }

  // The activity must outlive this boot function, so allocate its small control object on the heap; web buffers
  // remain owned and released by the activity lifecycle.
  auto activity = makeUniqueNoThrow<CrossPointWebServerActivity>(
      renderer, mappedInput, static_cast<NetworkMode>(rawMode), std::move(returnBookPath), true);
  if (!activity) {
    LOG_ERR("ACT", "OOM: file transfer after minimal boot (free=%u maxAlloc=%u)", ESP.getFreeHeap(),
            ESP.getMaxAllocHeap());
    return false;
  }

  replaceActivity(std::move(activity));
  return true;
}

void ActivityManager::goToNearbyStatsSync() {
  if (!SETTINGS.shouldTrackReadingStats()) return;
  replaceActivity(std::make_unique<NearbyStatsSyncActivity>(renderer, mappedInput));
}

void ActivityManager::goToSettings(const bool openLanguageDownloads) {
  preferredHomeBookPath.clear();
  returningHomeThroughSettings = false;
  if (currentActivity && currentActivity->isHomeActivity()) {
    preferredHomeBookPath = currentActivity->getCurrentBookPath();
    returningHomeThroughSettings = true;
  } else if (!stackActivities.empty() && stackActivities.back()->isHomeActivity()) {
    preferredHomeBookPath = stackActivities.back()->getCurrentBookPath();
    returningHomeThroughSettings = true;
  }
  auto settings = std::make_unique<SettingsActivity>(renderer, mappedInput);
  if (openLanguageDownloads) settings->openLanguageDownloadsOnEnter();
  replaceActivity(std::move(settings));
}

void ActivityManager::goToFileBrowser(std::string path) {
  replaceActivity(std::make_unique<FileBrowserActivity>(renderer, mappedInput, std::move(path)));
}

void ActivityManager::goToLibrary() {
  auto library = makeUniqueNoThrow<LibraryActivity>(renderer, mappedInput);
  if (!library) {
    LOG_ERR("ACT", "Cannot allocate Library activity");
    return;
  }
  replaceActivity(std::move(library));
}

void ActivityManager::goToBrowser() {
  const auto& servers = OPDS_STORE.getServers();
  // Skip the server picker when there's only one server configured
  if (servers.size() == 1) {
    goToOpdsServer(0);
  } else {
    replaceActivity(std::make_unique<OpdsServerListActivity>(renderer, mappedInput, true));
  }
}

bool ActivityManager::goToOpdsServer(const uint32_t serverIndex, const bool networkBootReady) {
#ifndef SIMULATOR
  if (!networkBootReady) {
    silentRestartToNetwork(NetworkBootTarget::OPDS, serverIndex);
    return true;
  }
#else
  // The desktop build has no fragmented WiFi heap to clear; keep the preview in-process.
  (void)networkBootReady;
#endif

  OPDS_STORE.loadFromFile();
  const auto* storedServer = OPDS_STORE.getServer(serverIndex);
  if (!storedServer) {
    LOG_ERR("ACT", "OPDS network boot server index out of range: %lu", static_cast<unsigned long>(serverIndex));
    return false;
  }

  OpdsServer server = *storedServer;
  OPDS_STORE.release();
  auto browser = makeUniqueNoThrow<OpdsBookBrowserActivity>(renderer, mappedInput, std::move(server));
  if (!browser) {
    LOG_ERR("ACT", "OOM: OPDS browser after minimal boot (free=%u maxAlloc=%u)", ESP.getFreeHeap(),
            ESP.getMaxAllocHeap());
    return false;
  }
  replaceActivity(std::move(browser));
  return true;
}

void ActivityManager::goToReader(std::string path, const bool suppressBackRelease, const bool allowFastInitialRefresh,
                                 const bool cleanImageBaseOnEntry, const ReaderOpeningNotice notice) {
  // OPDS credentials are unrelated to local reading and may contain several
  // heap-backed strings. Home reloads them lazily when it becomes active.
  OPDS_STORE.release();
  replaceActivity(std::make_unique<ReaderActivity>(renderer, mappedInput, std::move(path), suppressBackRelease,
                                                   allowFastInitialRefresh, cleanImageBaseOnEntry, notice));
}

void ActivityManager::goToReaderAndRunMenuAction(std::string path, const uint8_t action) {
  pendingReaderMenuAction = action;
  goToReader(std::move(path));
}

bool ActivityManager::goToSleep(SleepRequest request, ChargingBookPreparation* requestedPreparation,
                                SleepSyncBook* syncBook) {
  // A C3 network boot uses a smaller render task stack for the lifetime of the boot.
  auto* preparation = hasReaderRenderStack ? requestedPreparation : nullptr;
  // Picco needs a newly drawn frame as the backdrop for its charging status strip.
  const bool preserveSleepFrame = request.isCableBoot();
  // Hold the visible page steady from the first sleep indication through reader saves.
  RenderLock lock;
  const bool readerPage = canSnapshotForSleepOverlay();
  const bool allowTimeoutQuickResume = request.allowsTimeoutQuickResume();
  const bool quickResume = SETTINGS.usesQuickResumeSleep(allowTimeoutQuickResume);
  auto sleepActivity =
      makeUniqueNoThrow<SleepActivity>(renderer, mappedInput, readerPage, getCurrentBookPath(), allowTimeoutQuickResume,
                                       renderer.getOrientation(), preserveSleepFrame);
  // Image viewers can repaint on exit. Only these activities retain an early final frame.
  const bool fromReaderOrHome = readerPage || isHomeActivity();
  const bool earlyMoon = !preserveSleepFrame && !preparation && sleepActivity && quickResume && fromReaderOrHome;
  if (!sleepActivity) {
    LOG_ERR("ACT", "Could not allocate sleep activity; saving outgoing activities before sleep");
    if (!preserveSleepFrame) GUI.drawPopup(renderer, tr(STR_ENTERING_SLEEP));
  } else if (!preserveSleepFrame) {
    if (earlyMoon) {
      sleepActivity->onEnter();
    } else {
      sleepActivity->showSleepPopup();
    }
  }

  // Only the EPUB activity actually showing at sleep may supply a sync target.
  // In particular, an EPUB underneath a menu or a network activity does not
  // make that foreground activity eligible.
  if (syncBook) {
    *syncBook = {};
    if (currentActivity && currentActivity->isEpubReaderActivity()) {
      static_cast<EpubReaderActivity&>(*currentActivity).captureSyncBookOnExit(*syncBook);
    }
  }
  exitActivity(lock);
  while (!stackActivities.empty()) {
    stackActivities.back()->onExit();
    stackActivities.pop_back();
  }
  pendingHomeReaderTarget = nullptr;
  afterReturnActivity.reset();
  afterReturnOwner = nullptr;
  afterReturnOwnerExited = false;
  pendingActivity.reset();
  pendingAction = PendingAction::None;
  auto* sleepScreen = sleepActivity.get();
  currentActivity = std::move(sleepActivity);
  std::optional<RenderLock> finishLock;
  if (sleepScreen && preparation && !preparation->pollWake() && ChargingBookPreparation::hasExternalPower()) {
    sleepScreen->setChargingPreparation(preparation);
    entryRenderRequested = enteringActivity;
    lock.unlock();
    requestUpdate(true);
    preparation->wait();
    finishLock.emplace();
    sleepScreen->setChargingPreparation(nullptr);
  }
  if (sleepScreen && !preserveSleepFrame && !earlyMoon && !(requestedPreparation && requestedPreparation->pollWake())) {
    sleepScreen->onEnter();
  }
  return sleepScreen && sleepScreen->hasMonochromeFrame();
}

void ActivityManager::goToBoot() { replaceActivity(std::make_unique<BootActivity>(renderer, mappedInput)); }

void ActivityManager::goToFullScreenMessage(StrId title, StrId message) {
  replaceActivity(std::make_unique<FullScreenMessageActivity>(renderer, mappedInput, title, message));
}

void ActivityManager::goHome(HomeMenuItem initialMenuItem, const HalDisplay::RefreshMode initialRefreshMode) {
  std::string initialBookPath;
  if (returningHomeThroughSettings) {
    initialBookPath = std::move(preferredHomeBookPath);
  }
  preferredHomeBookPath.clear();
  returningHomeThroughSettings = false;

  if (initialMenuItem == HomeMenuItem::NONE && currentActivity) {
    const auto& activityName = currentActivity->name;
    if (activityName == "FileBrowser") {
      initialMenuItem = HomeMenuItem::FILE_BROWSER;
    } else if (activityName == "Library") {
      initialMenuItem = HomeMenuItem::LIBRARY;
    } else if (activityName == "OpdsBookBrowser") {
      initialMenuItem = HomeMenuItem::FILE_TRANSFER;
    } else if (activityName == "CrossPointWebServer") {
      initialMenuItem = HomeMenuItem::FILE_TRANSFER;
    } else if (activityName == "NearbyStatsSync") {
      initialMenuItem = HomeMenuItem::FILE_TRANSFER;
    } else if (activityName == "Settings") {
      initialMenuItem = HomeMenuItem::SETTINGS_MENU;
    }
  }
  replaceActivity(std::make_unique<HomeActivity>(renderer, mappedInput, initialMenuItem, initialRefreshMode,
                                                 std::move(initialBookPath)));
}
void ActivityManager::goToCrashReport() { replaceActivity(std::make_unique<CrashActivity>(renderer, mappedInput)); }

void ActivityManager::pushActivity(std::unique_ptr<Activity>&& activity) {
  if (pendingActivity) {
    // Should never happen in practice
    LOG_ERR("ACT", "pendingActivity while pushActivity is not expected");
    pendingActivity.reset();
  }
  pendingActivity = std::move(activity);
  pendingAction = PendingAction::Push;
}

void ActivityManager::replaceAfterReturn(std::unique_ptr<Activity>&& activity) {
  // Main-loop only, like replaceActivity(): no lock.
  afterReturnActivity = std::move(activity);
  afterReturnOwner = currentActivity.get();
  afterReturnOwnerExited = false;
}

void ActivityManager::popActivity() {
  if (pendingActivity) {
    // Should never happen in practice
    LOG_ERR("ACT", "pendingActivity while popActivity is not expected");
    pendingActivity.reset();
  }
  pendingAction = PendingAction::Pop;
}

bool ActivityManager::preventAutoSleep() const { return currentActivity && currentActivity->preventAutoSleep(); }
bool ActivityManager::readyToSleep() const { return !currentActivity || currentActivity->readyToSleep(); }

bool ActivityManager::requiresExclusiveStorageLoop() const {
  return currentActivity && currentActivity->requiresExclusiveStorageLoop();
}

bool ActivityManager::blocksGlobalInput() const { return currentActivity && currentActivity->blocksGlobalInput(); }

bool ActivityManager::isHomeActivity() const { return currentActivity && currentActivity->name == "Home"; }

bool ActivityManager::canSyncOpenEpubOverUsb() const {
  return pendingAction == PendingAction::None && currentActivity && currentActivity->isEpubReaderActivity();
}

bool ActivityManager::closeOpenEpubForUsbSync(std::string& path) {
  if (!canSyncOpenEpubOverUsb()) return false;
  auto& reader = static_cast<EpubReaderActivity&>(*currentActivity);
  path = reader.getCurrentBookPath();
  if (path.empty() || !reader.checkpointForUsbSync()) return false;
  goHome();
  return true;
}

bool ActivityManager::isReaderActivity() const {
  if (currentActivity && currentActivity->isReaderActivity()) {
    return true;
  }

  return std::any_of(stackActivities.begin(), stackActivities.end(),
                     [](const auto& activity) { return activity && activity->isReaderActivity(); });
}

bool ActivityManager::hasActivityNamed(const char* activityName) const {
  const auto matches = [activityName](const auto& activity) { return activity && activity->name == activityName; };
  if (matches(currentActivity) || matches(pendingActivity)) {
    return true;
  }

  return std::any_of(stackActivities.begin(), stackActivities.end(), matches);
}

#ifdef SIMULATOR
bool ActivityManager::isCurrentActivityNamed(const char* activityName) const {
  return currentActivity && currentActivity->name == activityName;
}
#endif

bool ActivityManager::canSnapshotForSleepOverlay() const {
  return currentActivity && currentActivity->canSnapshotForSleepOverlay();
}

bool ActivityManager::requestManualReaderRefresh() {
  RenderLock lock;
  if (!currentActivity || !currentActivity->isReaderActivity() || !currentActivity->prepareManualRefresh()) {
    return false;
  }

  lock.unlock();
  requestUpdate(true);
  return true;
}

bool ActivityManager::handleHomeReaderShortcut() {
  // Consume repeated presses while a pop or replacement is already queued.
  if (pendingAction != PendingAction::None || pendingHomeReaderTarget) return true;
  if (!currentActivity || currentActivity->isHomeActivity()) return true;

  if (currentActivity->isBookReaderActivity()) {
    goHome();
    return true;
  }

  const auto reader = std::find_if(stackActivities.rbegin(), stackActivities.rend(),
                                   [](const auto& activity) { return activity && activity->isBookReaderActivity(); });
  if (reader == stackActivities.rend()) {
    goHome();
    return true;
  }

  pendingHomeReaderTarget = reader->get();
  ActivityResult result;
  result.isCancelled = true;
  currentActivity->setResult(std::move(result));
  popActivity();
  return true;
}

bool ActivityManager::continueHomeReaderUnwind() {
  if (!pendingHomeReaderTarget) return false;
  if (!currentActivity) {
    pendingHomeReaderTarget = nullptr;
    return false;
  }
  if (currentActivity.get() == pendingHomeReaderTarget) {
    pendingHomeReaderTarget = nullptr;
    return false;
  }
  if (pendingAction != PendingAction::None) return false;

  const auto target = std::find_if(stackActivities.begin(), stackActivities.end(),
                                   [this](const auto& activity) { return activity.get() == pendingHomeReaderTarget; });
  if (target == stackActivities.end()) {
    pendingHomeReaderTarget = nullptr;
    return false;
  }

  ActivityResult result;
  result.isCancelled = true;
  currentActivity->setResult(std::move(result));
  popActivity();
  return true;
}

bool ActivityManager::handleShortcutAction(const CrossPointSettings::SHORT_PWRBTN action) {
  if (action == CrossPointSettings::SHORT_PWRBTN::BACK_HOME) {
    handleHomeButtonBackOrHome();
    return true;
  }
  if (action == CrossPointSettings::SHORT_PWRBTN::HOME_READER) return handleHomeReaderShortcut();
  return currentActivity && (currentActivity->isReaderActivity() || currentActivity->isHomeActivity()) &&
         currentActivity->handleShortcutAction(action);
}

Activity* ActivityManager::findEpubReader() const {
  if (currentActivity && currentActivity->isEpubReaderActivity()) return currentActivity.get();
  const auto reader = std::find_if(stackActivities.rbegin(), stackActivities.rend(),
                                   [](const auto& activity) { return activity && activity->isEpubReaderActivity(); });
  return reader != stackActivities.rend() ? reader->get() : nullptr;
}

void ActivityManager::persistGlobalSettings() {
  // A modal may be current while its EPUB reader, which owns the per-book
  // override, remains on the stack. Let that reader protect the global write.
  if (auto* reader = findEpubReader()) {
    reader->persistGlobalSettings();
  } else if (currentActivity) {
    currentActivity->persistGlobalSettings();
  } else {
    SETTINGS.saveToFile();
  }
}

bool ActivityManager::skipLoopDelay() const { return currentActivity && currentActivity->skipLoopDelay(); }

uint8_t ActivityManager::inputPollDelayMs() const { return currentActivity ? currentActivity->inputPollDelayMs() : 10; }

std::string ActivityManager::getCurrentBookPath() const {
  if (currentActivity) {
    const std::string path = currentActivity->getCurrentBookPath();
    if (!path.empty()) {
      return path;
    }
  }

  for (auto it = stackActivities.rbegin(); it != stackActivities.rend(); ++it) {
    if (*it) {
      const std::string path = (*it)->getCurrentBookPath();
      if (!path.empty()) {
        return path;
      }
    }
  }

  return {};
}

ScreenshotInfo ActivityManager::getScreenshotInfo() const {
  if (currentActivity) {
    const ScreenshotInfo info = currentActivity->getScreenshotInfo();
    if (info.readerType != ScreenshotInfo::ReaderType::None) {
      return info;
    }
  }

  // Reader overlays such as the dictionary are pushed above the book activity.
  // Keep their visible framebuffer, but inherit the book's screenshot filename.
  for (auto it = stackActivities.rbegin(); it != stackActivities.rend(); ++it) {
    if (*it) {
      const ScreenshotInfo info = (*it)->getScreenshotInfo();
      if (info.readerType != ScreenshotInfo::ReaderType::None) {
        return info;
      }
    }
  }

  return {};
}

void ActivityManager::notifyRenderTask(const RenderWork work) {
  if (!renderTaskHandle) return;
  queuedRenderWork.fetch_or(work);
  xTaskNotify(renderTaskHandle, 1, eIncrement);
}

void ActivityManager::requestUpdate(bool immediate) {
  if (immediate) {
    notifyRenderTask(FullRender);
  } else {
    // Deferring the update until current loop is finished
    // This is to avoid multiple updates being requested in the same loop
    requestedUpdate = true;
  }
}
RequestUpdateResult ActivityManager::requestUpdateAndWait() {
  if (!renderTaskHandle) {
    return RequestUpdateResult::Rejected;
  }

  // Atomic section to perform checks
  taskENTER_CRITICAL(&renderStateMux);
  auto currTaskHandler = xTaskGetCurrentTaskHandle();
  auto mutexHolder = xSemaphoreGetMutexHolder(renderingMutex);
  bool isRenderTask = (currTaskHandler == renderTaskHandle);
  bool alreadyWaiting = (waitingTaskHandle != nullptr);
  bool holdingRenderLock = (mutexHolder == currTaskHandler);
  if (!alreadyWaiting && !isRenderTask && !holdingRenderLock) {
    waitingTaskHandle = currTaskHandler;
  }
  taskEXIT_CRITICAL(&renderStateMux);

  if (isRenderTask) {
    LOG_ERR("ACT", "requestUpdateAndWait() called from render task; rejecting sync update");
    return RequestUpdateResult::Rejected;
  }

  if (alreadyWaiting) {
    LOG_ERR("ACT", "requestUpdateAndWait() called while another task is waiting; rejecting sync update");
    return RequestUpdateResult::Rejected;
  }

  // Cannot call while holding RenderLock or it will cause a deadlock
  if (holdingRenderLock) {
    LOG_ERR("ACT", "requestUpdateAndWait() called while holding RenderLock; rejecting sync update");
    return RequestUpdateResult::Rejected;
  }

  {
    RenderLock lock;
    // onEnter explicitly promises that its state is ready for this one render.
    entryRenderRequested = enteringActivity;
  }
  notifyRenderTask(FullRender);
  ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
  return RequestUpdateResult::Rendered;
}

// RenderLock

RenderLock::RenderLock(const Mode mode) {
  isLocked = xSemaphoreTake(activityManager.renderingMutex, mode == Mode::Try ? 0 : portMAX_DELAY) == pdTRUE;
  assert(mode == Mode::Try || isLocked);
}

RenderLock::RenderLock([[maybe_unused]] Activity&, const Mode mode) : RenderLock(mode) {}

RenderLock::~RenderLock() { unlock(); }

void RenderLock::unlock() {
  if (isLocked) {
    xSemaphoreGive(activityManager.renderingMutex);
    isLocked = false;
  }
}

/**
 * Checks if renderingMutex is held by any task, including the calling task.
 *
 * @return true if renderingMutex has an owner (any task), false otherwise.
 *
 * @note Must not be called from ISR context — xSemaphoreGetMutexHolder is not ISR-safe.
 */
bool RenderLock::peek() { return xSemaphoreGetMutexHolder(activityManager.renderingMutex) != nullptr; }

bool RenderLock::heldByCurrentTask() {
  return xSemaphoreGetMutexHolder(activityManager.renderingMutex) == xTaskGetCurrentTaskHandle();
}
