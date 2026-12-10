#ifdef SIMULATOR
#include "BookmarkListSmokeTest.h"

#include <Epub.h>
#include <I18n.h>
#include <Logging.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>

#include "BookmarkStore.h"
#include "ClippingStore.h"
#include "CrossPointSettings.h"
#include "CrossPointState.h"
#include "RecentBooksStore.h"
#include "activities/ActivityManager.h"
#include "activities/home/BookActions.h"
#include "activities/home/SavedItemsHomeActivity.h"
#include "activities/library/LibraryActivity.h"
#include "activities/reader/BookReadingStats.h"
#include "activities/reader/EpubReaderActivity.h"
#include "activities/reader/EpubReaderBookmarkListActivity.h"
#include "activities/reader/EpubReaderMenuModel.h"
#include "activities/reader/ReaderUtils.h"
#include "components/UITheme.h"
#include "components/UiAppHelpers.h"

extern ActivityManager activityManager;
extern GfxRenderer renderer;
extern MappedInputManager mappedInputManager;

struct BookmarkListSmokeTest {
  static constexpr size_t COUNT = 256;

  static void require(bool ok, const char* message) {
    if (ok) return;
    LOG_ERR("SMOKE", "Bookmarks: %s", message);
    std::_Exit(2);
  }

  template <typename T>
  static T& current() {
    auto* activity = dynamic_cast<T*>(activityManager.simulatorCurrentActivity());
    require(activity != nullptr, "unexpected activity");
    return *activity;
  }

  static void render() {
    require(activityManager.requestUpdateAndWait() == RequestUpdateResult::Rendered, "render failed");
  }

  static void capture(const char* name) {
    const char* output = std::getenv("CROSSINK_SIMULATOR_SMOKE_STATUS_BAR_CAPTURES");
    if (!output) return;
    RenderLock lock;
    std::filesystem::create_directories(output);
    const auto path = std::filesystem::path(output) / (std::string(name) + ".pgm");
    FILE* image = std::fopen(path.c_str(), "wb");
    require(image != nullptr, "capture failed");
    std::fprintf(image, "P5\n%d %d\n255\n", renderer.getScreenWidth(), renderer.getScreenHeight());
    for (int y = 0; y < renderer.getScreenHeight(); ++y) {
      for (int x = 0; x < renderer.getScreenWidth(); ++x) std::fputc(renderer.isPixelBlack(x, y) ? 0 : 255, image);
    }
    std::fclose(image);
  }

  static bool tick() {
    if (std::getenv("CROSSINK_SIMULATOR_SMOKE_CLIPPING_METADATA")) return tickClippingMetadata();
    if (const char* mode = std::getenv("CROSSINK_SIMULATOR_SMOKE_READ_FOLDER")) return tickReadFolder(mode);
    if (!std::getenv("CROSSINK_SIMULATOR_SMOKE_BOOKMARKS")) return false;
    static unsigned phase = 0;
    switch (phase++) {
      case 0: {
        const char* path = std::getenv("CROSSINK_SIMULATOR_SMOKE_BOOK");
        require(path && BOOKMARKS.loadForBook(path, "Bookmark fixture", "Author", "epub"), "fixture load failed");
        BOOKMARKS.clearAll();
        for (size_t i = 0; i < COUNT; ++i) {
          require(
              BOOKMARKS.addBookmark(0, static_cast<float>(i) / COUNT, 0, "Chapter title", static_cast<uint16_t>(i + 1),
                                    "A saved passage from this chapter") == BookmarkStore::AddResult::Added,
              "fixture add failed");
        }
        BOOKMARKS.unload();
        SETTINGS.uiTheme = 4;  // The reported carousel Home stays behind its child screens.
        UITheme::getInstance().reload();
        activityManager.goToLibrary();  // the saved-items row lives at the top of the Library
        break;
      }
      case 1:
        render();
        current<LibraryActivity>().simulatorOpenSavedItems();
        break;
      case 2: {
        render();
        auto& saved = current<SavedItemsHomeActivity>();
        require(saved.books.size() == 1 && saved.books[0].bookmarkCount == COUNT, "Home bookmark count");
        saved.openSavedItems(0);
        break;
      }
      case 3: {
        render();
        auto& list = current<EpubReaderBookmarkListActivity>();
        require(&list.bookmarks == &BOOKMARKS.getBookmarks(), "list copied the bookmark store");
        require(list.bookmarks.size() == COUNT, "list lost bookmarks");
        capture("bookmarks-home-first");
        {
          RenderLock lock;
          list.selectedIndex = COUNT - 1;
          list.topIndex = followListSelection(list.selectedIndex, 0, list.visibleRows, COUNT);
          freeink::ui::ListItem row;
          list.provideRow(&list, COUNT - 1, row);
          require(row.actionValue == COUNT - 1 && std::strcmp(row.value, "100%") == 0 &&
                      std::strcmp(row.subtitle, "Chapter title") == 0,
                  "last row lost its absolute index or label");
        }
        render();
        capture("bookmarks-home-last");
        // Button 4 = Delete: it asks first, with Cancel selected (one button rule).
        const auto tap = [](const MappedInputManager::Button button) {
          mappedInputManager.simulatorInjectPress(button);
          activityManager.loop();
          mappedInputManager.simulatorClearInputFrame();
          mappedInputManager.simulatorInjectRelease(button);
          activityManager.loop();
          mappedInputManager.simulatorClearInputFrame();
        };
        // A long hold of 2 does nothing: no delete prompt, and its release does not jump.
        mappedInputManager.simulatorInjectPress(MappedInputManager::Button::Confirm);
        activityManager.loop();
        mappedInputManager.simulatorClearInputFrame();
        delay(ReaderUtils::DELETE_HOLD_MS + 100);
        activityManager.loop();
        require(!list.confirmPopup.isActive(), "holding 2 opened the delete prompt");
        mappedInputManager.simulatorInjectRelease(MappedInputManager::Button::Confirm);
        activityManager.loop();
        mappedInputManager.simulatorClearInputFrame();
        require(&current<EpubReaderBookmarkListActivity>() == &list && !list.confirmPopup.isActive() &&
                    list.bookmarks.size() == COUNT,
                "releasing a long hold of 2 acted");
        tap(MappedInputManager::Button::Right);
        require(list.confirmPopup.isActive(), "button 4 did not ask before deleting");
        render();
        capture("bookmarks-delete-confirm");
        tap(MappedInputManager::Button::Confirm);
        require(!list.confirmPopup.isActive() && list.bookmarks.size() == COUNT, "Cancel was not the default");
        tap(MappedInputManager::Button::Right);
        tap(MappedInputManager::Button::Down);
        tap(MappedInputManager::Button::Confirm);
        require(list.bookmarks.size() == COUNT - 1 && list.selectedIndex == COUNT - 2,
                "button 4 deletion did not update the shared list/selection");
        render();
        ActivityResult result;
        result.isCancelled = true;
        list.setResult(std::move(result));
        list.finish();
        break;
      }
      case 4: {
        render();
        auto& saved = current<SavedItemsHomeActivity>();
        require(saved.books[0].bookmarkCount == COUNT - 1, "Home count not refreshed after deletion");
        saved.openSavedItems(0);
        break;
      }
      case 5: {
        render();
        auto& list = current<EpubReaderBookmarkListActivity>();
        require(list.bookmarks.size() == COUNT - 1, "deletion not persisted on reopen");
        RenderLock lock;
        list.selectedIndex = 32;
        list.selectBookmark();
        break;
      }
      case 6:
        // The bookmark result first returns to SavedItems, then replaces the stack with the reader.
        if (!activityManager.isCurrentActivityNamed("EpubReader")) {
          require(activityManager.isCurrentActivityNamed("SavedItemsHome") ||
                      activityManager.isCurrentActivityNamed("Reader"),
                  "bookmark jump lost its route");
          --phase;
          return true;
        }
        render();
        current<EpubReaderActivity>().onReaderMenuConfirm(EpubReaderMenuAction::VIEW_BOOKMARKS);
        break;
      case 7: {
        render();
        auto& list = current<EpubReaderBookmarkListActivity>();
        require(list.bookmarks.size() == COUNT - 1 && &list.bookmarks == &BOOKMARKS.getBookmarks(),
                "reader bookmark list lost shared data");
        capture("bookmarks-reader-first");
        {
          RenderLock lock;
          BOOKMARKS.clearAll();
          list.selectedIndex = 0;
          list.topIndex = 0;
        }
        render();
        capture("bookmarks-empty");
        {
          RenderLock lock;
          list.selectBookmark();
          list.deleteSelectedBookmark();  // Empty-list actions remain harmless.
          require(list.bookmarks.empty(), "empty list gained bookmarks");
        }
        LOG_INF("SMOKE",
                "Simulator smoke test passed: bookmarks Home/reader, shared data, last row, deletion, reopen, jump and "
                "empty list");
        std::_Exit(0);
      }
    }
    return true;
  }

  static bool inRecents(const std::string& path) {
    const auto& books = RECENT_BOOKS.getBooks();
    return std::any_of(books.begin(), books.end(), [&](const RecentBook& book) { return book.path == path; });
  }

  static bool hasBookmarksAt(const std::string& path) {
    std::vector<BookmarkedBookEntry> entries;
    return BookmarkStore::getAllBookmarkedBooks(entries) &&
           std::any_of(entries.begin(), entries.end(), [&](const auto& entry) { return entry.bookPath == path; });
  }

  // "Move to Read" from inside the reader (EpubReaderActivity::onExit) and from Home (toggleBookCompleted).
  // keep/remove: the book, its position, bookmarks and stats follow; Recents follows removeReadBooksFromRecents.
  // blocked: stale state at the destination makes the move fail; the book stays with its state.
  // stats-remove: finished from the stats screen, the one route that does not drop Recents before the move.
  static bool tickReadFolder(const std::string& mode) {
    static unsigned phase = 0;
    static std::string path, dst, oldCache, newCache;
    const bool blocked = mode == "blocked";
    const bool keep = mode == "keep";
    const bool viaStats = mode == "stats-remove";
    switch (phase++) {
      case 0: {
        path = std::getenv("CROSSINK_SIMULATOR_SMOKE_BOOK");
        const std::string name = path.substr(path.find_last_of('/') + 1);
        dst = "/Read/" + name;
        oldCache = Epub(path, "/.crosspoint").getCachePath();
        newCache = Epub(dst, "/.crosspoint").getCachePath();
        SETTINGS.moveFinishedToReadFolder = true;
        SETTINGS.removeReadBooksFromRecents = !keep;
        if (blocked) require(Storage.ensureDirectoryExists(newCache.c_str()), "stale destination fixture");

        if (!blocked) {
          // Home path first, on a copy of the fixture.
          const std::string copy = path.substr(0, path.find_last_of('/') + 1) + "home copy.epub";
          std::filesystem::copy_file("fs_" + path, "fs_" + copy);
          RECENT_BOOKS.addOrUpdateBook(copy, "Home copy", "Author", "");
          bool completed = false;
          require(BookActions::toggleBookCompleted(copy, "Home copy", completed) && completed, "home mark finished");
          const std::string copyDst = "/Read/home copy.epub";
          require(!Storage.exists(copy.c_str()) && Storage.exists(copyDst.c_str()), "home path did not move");
          require(BookActions::isBookCompleted(copyDst), "home path stats did not follow");
          require(!inRecents(copy) && inRecents(copyDst) == keep, "home path Recents ignores the setting");
        }
        activityManager.goToReader(path);
        break;
      }
      case 1: {
        if (!activityManager.isCurrentActivityNamed("EpubReader")) {
          --phase;
          return true;
        }
        render();
        auto& reader = current<EpubReaderActivity>();
        {
          RenderLock lock;
          if (!reader.section || reader.section->isBuilding()) {
            --phase;
            return true;
          }
          require(BOOKMARKS.addBookmark(0, 0.0f, 0, "Chapter", 1, "Saved passage") == BookmarkStore::AddResult::Added,
                  "reader bookmark");
          if (!viaStats) reader.setBookCompleted(true);
        }
        if (viaStats) {
          BookReadingStats edited = BookReadingStats::load(oldCache);
          edited.isCompleted = true;
          require(edited.save(oldCache), "stats screen edit");
          reader.handleBookStatsReturn(false);
        }
        activityManager.goHome();  // onExit saves progress and stats, then moves the book
        break;
      }
      case 2: {
        // A failed move queues the "move failed" alert, which opens over Home.
        if (!activityManager.isCurrentActivityNamed("Home") && !activityManager.isCurrentActivityNamed("Alert")) {
          --phase;
          return true;
        }
        render();
        if (blocked) {
          require(Storage.exists(path.c_str()) && !Storage.exists(dst.c_str()), "blocked book moved");
          require(Storage.exists((oldCache + "/progress.bin").c_str()), "blocked book lost its position");
          require(hasBookmarksAt(path) && BookActions::isBookCompleted(path), "blocked book lost bookmarks or stats");
          require(std::strcmp(APP_STATE.pendingAlertTitle, tr(STR_MOVE_TO_READ_FAILED_TITLE)) == 0,
                  "blocked move showed the wrong alert");
        } else {
          require(!Storage.exists(path.c_str()) && Storage.exists(dst.c_str()), "reader path did not move");
          require(!Storage.exists(oldCache.c_str()) && Storage.exists((newCache + "/progress.bin").c_str()),
                  "position did not follow");
          require(hasBookmarksAt(dst) && !hasBookmarksAt(path), "bookmarks did not follow");
          require(BookActions::isBookCompleted(dst), "stats did not follow");
          require(!inRecents(path) && inRecents(dst) == keep, "reader path Recents ignores the setting");
          require(APP_STATE.openEpubPath == dst, "open book path did not follow");
        }
        LOG_INF("SMOKE", "Simulator smoke test passed: read folder %s", mode.c_str());
        std::_Exit(0);
      }
    }
    return true;
  }

  static bool tickClippingMetadata() {
    static unsigned phase = 0;
    static std::string title;
    static std::string author;
    static std::string movedPath;
    constexpr char legacyPath[] = "/books/legacy.epub";
    constexpr char unreadablePath[] = "/books/unreadable.epub";
    switch (phase++) {
      case 0: {
        const char* path = std::getenv("CROSSINK_SIMULATOR_SMOKE_BOOK");
        require(path != nullptr, "missing metadata fixture");
        {
          Epub epub(path, "/.crosspoint");
          require(epub.getTitle().empty() && epub.getAuthor().empty(), "constructor unexpectedly loaded metadata");
          require(epub.loadMetadata(title, author) && !title.empty() && !author.empty(), "metadata fixture load");
        }
        require(CLIPPINGS.loadForBook(path, title, author, "epub"), "clipping fixture load");
        require(CLIPPINGS.addClipping(0, 0, 0, 1, 0, 1, 2, "Chapter", 0, "Saved passage", UINT16_MAX, 0) ==
                    ClippingStore::AddResult::Added,
                "clipping fixture save");
        CLIPPINGS.unload();
        require(BOOKMARKS.loadForBook(path, title, author, "epub"), "bookmark metadata fixture load");
        require(BOOKMARKS.addBookmark(0, 0.0f, 0, "Chapter", 1, "Saved passage") == BookmarkStore::AddResult::Added,
                "bookmark metadata fixture save");
        BOOKMARKS.unload();
        SETTINGS.moveFinishedToReadFolder = true;
        SETTINGS.removeReadBooksFromRecents = false;
        {
          // Stale state at the "Read" destination makes the cache move fail: the book must stay with its position.
          constexpr char blocked[] = "/books/blocked.epub";
          const std::string blockedCache = Epub(blocked, "/.crosspoint").getCachePath();
          const std::string staleCache = Epub("/Read/blocked.epub", "/.crosspoint").getCachePath();
          require(Storage.writeFile(blocked, "fixture") && Storage.ensureDirectoryExists(blockedCache.c_str()) &&
                      Storage.writeFile((blockedCache + "/progress.bin").c_str(), "position") &&
                      Storage.ensureDirectoryExists(staleCache.c_str()),
                  "blocked move fixture");
          bool blockedCompleted = false;
          require(BookActions::toggleBookCompleted(blocked, "Blocked", blockedCompleted) && blockedCompleted,
                  "mark blocked book finished");
          require(Storage.exists(blocked) && !Storage.exists("/Read/blocked.epub") &&
                      Storage.exists((blockedCache + "/progress.bin").c_str()),
                  "finished book moved without its position");
          APP_STATE.hasPendingAlert.store(false, std::memory_order_release);
          require(Storage.remove(blocked) && Storage.removeDir(blockedCache.c_str()) &&
                      Storage.removeDir(staleCache.c_str()),
                  "blocked move fixture cleanup");
        }
        bool completed = false;
        require(BookActions::toggleBookCompleted(path, "Filename label", completed) && completed,
                "mark finished failed");
        movedPath = "/Read/" + std::string(path).substr(std::string(path).find_last_of('/') + 1);
        require(!Storage.exists(path) && Storage.exists(movedPath.c_str()), "finished book did not move");
        std::vector<ClippedBookEntry> clips;
        require(ClippingStore::getAllClippedBooks(clips) && clips.size() == 1 && clips[0].bookTitle == title &&
                    clips[0].bookAuthor == author && clips[0].bookPath == movedPath && clips[0].count == 1,
                "completion move erased clipping metadata");
        std::vector<BookmarkedBookEntry> bookmarks;
        require(BookmarkStore::getAllBookmarkedBooks(bookmarks) && bookmarks.size() == 1 &&
                    bookmarks[0].bookTitle == title && bookmarks[0].bookAuthor == author &&
                    bookmarks[0].bookPath == movedPath,
                "completion move erased bookmark metadata");

        // Recreate a file written by the old completion path, plus an EPUB
        // whose metadata cannot be read, to exercise both recovery and fallback.
        std::filesystem::copy_file("fs_" + movedPath, std::string("fs_") + legacyPath);
        auto unreadable = Storage.open(unreadablePath, O_WRONLY | O_CREAT | O_TRUNC);
        require(bool(unreadable), "unreadable EPUB fixture creation");
        unreadable.close();
        for (const auto* book : {legacyPath, unreadablePath}) {
          require(CLIPPINGS.loadForBook(book, "", "", "epub"), "blank metadata fixture load");
          require(CLIPPINGS.addClipping(0, 0, 0, 1, 0, 1, 2, "Chapter", 0, "Legacy passage", UINT16_MAX, 0) ==
                      ClippingStore::AddResult::Added,
                  "blank metadata fixture save");
          CLIPPINGS.unload();
        }
        activityManager.goToLibrary();
        break;
      }
      case 1:
        render();
        current<LibraryActivity>().simulatorOpenSavedItems();
        break;
      case 2: {
        render();
        auto& saved = current<SavedItemsHomeActivity>();
        require(saved.books.size() == 3, "saved book count changed");
        for (const auto& entry : saved.books) {
          if (entry.bookPath == unreadablePath) {
            require(entry.bookTitle == "unreadable.epub", "missing filename fallback");
          } else {
            require(entry.bookTitle == title && entry.bookAuthor == author, "blank metadata not recovered");
          }
          require(entry.clippingCount == 1, "clipping count changed during recovery");
          require(CLIPPINGS.loadForBook(entry.bookPath, entry.bookTitle, entry.bookAuthor, "epub"),
                  "recovered clipping load");
          std::string text;
          require(CLIPPINGS.readClippingText(0, text) &&
                      text == (entry.bookPath == movedPath ? "Saved passage" : "Legacy passage"),
                  "recovery changed saved passage");
          CLIPPINGS.unload();
        }
        capture("clipping-book-metadata");
        saved.reloadSavedBooks();
        require(saved.books.size() == 3, "metadata recovery did not survive list reload");
        LOG_INF("SMOKE",
                "Simulator smoke test passed: clipping metadata move, recovery, filename fallback and passages");
        std::_Exit(0);
      }
    }
    return true;
  }
};

bool tickBookmarkListSmokeTest() { return BookmarkListSmokeTest::tick(); }
#endif
