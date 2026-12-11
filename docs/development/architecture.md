# Architecture Overview

InterLeaf is e-reader firmware for the Xteink X3 (ESP32-C3, no PSRAM, button-only, no frontlight, no touch, no OTA, no plugins, no USB drive mode).

```mermaid
flowchart LR
    Boot["src/main.cpp (setup / loop)"] --> AM["ActivityManager + Render Task"]
    AM --> Home["Home / Library / Settings"]
    AM --> Reader["Reader (EPUB / TXT / XTC)"]
    AM --> Notes["Notes + BLE Keyboard"]
    AM --> Net["Web Server / Sync / OPDS"]
    Reader --> Epub["lib/Epub + SD Cache"]
    Net --> Sync["KOReaderSync + src/sync"]
```

## Boot and main loop

- **Owns**: Hardware init, reset/wake routing, input polling, tilt sensor updates, sleep policy, and periodic `[MEM]` logging.
- **Entry file**: `src/main.cpp` (`setup()`, `loop()`).
- **Flow**: `setup()` holds power rails (`BoardConfig::holdPowerRails()`), starts `HalSystem::begin()`, checks `silentRebootMagic`/`silentRebootTarget` for clean-heap restarts (reader, network, or notes), initializes storage/settings/display/fonts, calls `ActivityManager::begin()`, and pushes the initial activity. `loop()` calls `mappedInputManager.update()`, `halTiltSensor.update()`, and `activityManager.loop()`.

## ActivityManager, render task, and RenderLock

- **Owns**: Activity stack (`std::unique_ptr<Activity>`), lifecycle transitions (`onEnter()`, `onExit()`, `startActivityForResult()`), and thread-safe rendering.
- **Entry files**: `src/activities/Activity.h`, `src/activities/ActivityManager.h`, `src/activities/ActivityManager.cpp`, `src/activities/RenderLock.h`.
- **Key types**: `Activity`, `ActivityManager`, `RenderLock`.
- **Details**: State changes happen on the main loop; drawing runs on a dedicated FreeRTOS task (`ActivityManagerRender`, 16 KB stack) guarded by `RenderLock`. See [Activity & ActivityManager](../activity-manager.md).

## Activity groups

Screen controllers live under `src/activities/`:

- `boot_sleep/`: `BootActivity`, `SleepActivity` (boot splash and sleep cover screens).
- `home/`: `HomeActivity`, `FileBrowserActivity`, `SavedItemsHomeActivity`.
- `library/`: `LibraryActivity`, `LibrarySettingsActivity`.
- `reader/`: `ReaderActivity` and format-specific readers.
- `keyboard/`: `NotesActivity`, `NoteEditorActivity`, `NoteEditorMenuActivity`.
- `network/`: `CrossPointWebServerActivity`, `WifiSelectionActivity`, `CalibreConnectActivity`, `NearbyBookTransferActivity`, `NearbyStatsSyncActivity`, `StatsUploadActivity`.
- `browser/`: `OpdsBookBrowserActivity`.
- `settings/`: `SettingsActivity` and sub-menus (display, controls, sync, fonts, dictionary, calibration).
- `util/`: `KeyboardEntryActivity`, `ConfirmationActivity`, `OptionSelectionActivity`, `BmpViewerActivity`.

## Reader stack and EPUB engine

- **Owns**: Book loading, pagination, rendering, and reader overlays (dictionary, clippings, bookmarks, TOC).
- **Entry files**: `src/activities/reader/ReaderActivity.h`, `EpubReaderActivity.h`, `TxtReaderActivity.h`, `XtcReaderActivity.h`, `lib/Epub/Epub.h`.
- **Key types**: `ReaderActivity`, `Epub`, `BookMetadataCache`, `Section`, `SectionPageIndex`, `Page`.
- **Details**: `ReaderActivity` dispatches by file extension. For EPUBs, `lib/Epub/` parses ZIP/OPF/HTML/CSS and caches `book.bin`, `css_rules.cache`, and `layout/<bucket>/*.bin` under `/.crosspoint/epub_<hash>/`. Large chapters spill `SectionPageIndex` chunks to `<section>.pidx` on SD to stay within heap limits. See [EPUB Indexing](../epub-indexing.md) and [EPUB Render Modes](../epub-render-modes.md).

## Notes and Bluetooth keyboard

- **Owns**: Standalone SD-card note taking (`/notes/`) over a Bluetooth LE HID keyboard.
- **Entry files**: `src/activities/keyboard/NotesActivity.h`, `src/activities/keyboard/NoteEditorActivity.h`, `src/notes/NoteEditor.h`, `src/KeyboardRadio.h`, `src/KeyboardRadioPolicy.h`, `src/KeyboardBridge.h`.
- **Key types**: `NotesActivity`, `NoteEditorActivity`, `NoteEditor` (16 KB edit buffer + 2 KB `EditHistory` undo), `keyboardradio::Radio`, `keyboardradio::CpuLockHold`.
- **Details**: `KeyboardRadio` wraps the SDK `BleKeyboardHost` (NimBLE) on the device and a fake keyboard in the simulator. `KeyboardRadioPolicy.h` enforces the heap gate (`canStart`: 81,920 B free, 32,768 B block) and holds `HalPowerManager::Lock` while the radio runs so the CPU does not drop to 10 MHz idle. See [Keyboard layouts](../keyboard-layouts.md).

## KOReader sync and Auto Sync

- **Owns**: Progress, stats, and clippings sync with KOReader sync servers (`http://` only; `https://` is refused because certificate checks are not enabled for sync).
- **Entry files**: `lib/KOReaderSync/KOReaderSyncClient.h`, `src/activities/reader/KOReaderSyncActivity.h`, `src/network/SleepBookSync.h`, `src/sync/SyncState.h`, `src/sync/SyncPending.h`, `src/sync/KeptPosition.h`.
- **Key types**: `KOReaderSyncClient`, `KOReaderCredentialStore`, `ProgressMapper`, `SyncState`, `SyncPending`, `SyncParked`, `KeptPosition`.
- **Details**: `SyncPending` (`/.crosspoint/sync_pending.bin`) tracks dirty books; `SyncState` (`/.crosspoint/sync_state.bin`) tracks prepared scopes and catch-ups; `KeptPosition` (`sync_parked.bin`) holds remote positions pulled on wake/sleep to offer when a book opens. See [Reading Stats Sync](../reading-stats-sync.md).

## Bookmarks, clippings, and stats stores

- **Owns**: Per-book bookmarks, text clippings, recent book history/pins, and reading session stats.
- **Entry files**: `src/BookmarkStore.h`, `src/ClippingStore.h`, `src/RecentBooksStore.h`, `src/activities/reader/ReadingSessionJournal.h`.
- **Key types**: `BookmarkStore`, `ClippingStore`, `RecentBooksStore`, `ReadingSessionJournal::Session`.

## Button input (one-button-per-action rule)

- **Owns**: Logical button mapping, orientation-aware navigation, release suppression, and injected keyboard/chord events.
- **Entry files**: `src/MappedInputManager.h`, `src/MappedInputManager.cpp`, `src/QuickActions.h`.
- **Key types**: `MappedInputManager`, `MappedInputManager::Button`.
- **Details**: X3 is button-only (`include/AppCapabilities.h` enforces `FREEINK_CAP_TOUCH == 0`). Activities use logical `Button` enums rather than raw GPIO pins. See [Controls](../controls.md).

## Web server, WebDAV, and WebSocket

- **Owns**: Wi-Fi file transfer portal (`http://interleaf.local/` or device IP, AP hotspot `InterLeaf`), WebDAV, WebSocket uploads, and Calibre/OPDS/Nearby transfers.
- **Entry files**: `src/activities/network/CrossPointWebServerActivity.h`, `src/network/CrossPointWebServer.h`, `src/network/WebDAVHandler.h`, `src/network/WebSocketOrigin.h`.
- **Key types**: `CrossPointWebServer`, `WebDAVHandler`.
- **Details**: HTTP runs on port 80 and WebSocket upload on port 81. Mutating HTTP/WebDAV requests check `webtransfer::isForeignOrigin` (`src/network/CrossPointWebServer.cpp`) and WebSocket handshakes check `originNamesAnyHost` (`src/network/WebSocketOrigin.h`) to reject cross-site browser requests while allowing non-browser clients (curl, Calibre, WebDAV apps). See [Webserver Endpoints](../webserver-endpoints.md).

## Persistence and atomic saves

- **Owns**: User preferences, runtime state, and crash-safe SD file writes.
- **Entry files**: `src/CrossPointSettings.h` (`SETTINGS`), `src/CrossPointState.h` (`APP_STATE`), `lib/Serialization/PersistableStore.h`, `lib/Serialization/AtomicFile.h`, `src/activities/reader/ProgressRecord.h`.
- **Details**: Stores use `AtomicFile` or `OwnedFileSwap` (`.tmp` + `.bak` recovery) to survive power cuts. EPUB reading progress uses `progress_record` two-slot rotation (`progress.bin` and `progress.bin.bak` with CRC-32) to minimize sector writes. See [Data Cache](../data-cache.md) and [File Formats](../file-formats.md).

## SDK boundary

- **Owns**: Hardware abstraction between app code and `freeink-sdk/`.
- **Entry files**: `lib/hal/` (`HalDisplay`, `HalStorage`, `HalGPIO`, `HalPowerManager`, `HalSystem`, `HalClock`, `HalTiltSensor`, `HalWifi`, `InputWake`), `include/AppCapabilities.h`, `include/DeviceCapabilities.h`, `freeink-sdk/`.
- **Details**: App code uses `lib/hal/` and `FreeInkUI` abstractions; hardware drivers and NimBLE `BleKeyboardHost` live in `freeink-sdk/`.

## Build-time generated assets

Do not edit generated headers directly; edit their sources and run the generator scripts:

- Web portal (`web/` -> `src/network/html/*.generated.h`): `scripts/build_web.py` (preview locally with `python3 scripts/preview_web.py`).
- I18n (`lib/I18n/translations/english.yaml` -> `lib/I18n/I18nKeys.h`, `I18nStrings.*`): `scripts/gen_i18n.py`.
- Icons (`src/components/icons/*.manifest`): `scripts/generate_icons.py`.
- Hyphenation tries (`lib/Epub/Epub/hyphenation/generated/`): `scripts/generate_hyphenation_trie.py`.
