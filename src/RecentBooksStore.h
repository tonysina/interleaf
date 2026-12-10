#pragma once
#include <ArduinoJson.h>
#include <PersistableStore.h>

#include <string>
#include <vector>

struct RecentBook {
  // Unknown failures stay retryable; Missing is set only after EPUB metadata has no cover image.
  enum class CoverState : uint8_t { Unknown = 0, Missing = 1 };

  std::string path;
  std::string title;
  std::string author;
  std::string coverBmpPath;
  CoverState coverState = CoverState::Unknown;
  // Pinned entries come first in the list, in pin order, and are never evicted.
  bool pinned = false;

  bool operator==(const RecentBook& other) const { return path == other.path; }
};

class RecentBooksStore : public PersistableStore<RecentBooksStore> {
 private:
  std::vector<RecentBook> recentBooks;
  // The book opened last. Opening a pinned book does not move it, so the list order alone cannot tell.
  std::string lastOpenedPath;

  RecentBooksStore() = default;
  ~RecentBooksStore() = default;
  bool loadFromBinaryFile();

  friend class PersistableStore<RecentBooksStore>;

 public:
  static constexpr int MAX_RECENT_BOOKS = 18;

  static const char* getFilePath() { return "/.crosspoint/recent.json"; }
  void toJson(JsonDocument& doc) const;
  bool fromJson(JsonVariantConst doc);
  bool saveToFile() const;
  bool loadFromFile();

  // Add a new book after the pinned books, or refresh an existing entry and promote it
  // there. Pinned entries keep their place. Past the cap the oldest unpinned entry goes.
  void addOrUpdateBook(const std::string& path, const std::string& title, const std::string& author,
                       const std::string& coverBmpPath,
                       RecentBook::CoverState coverState = RecentBook::CoverState::Unknown);

  // updateBook updates metadata for an existing book only and must not change
  // recent-books ordering. Use addOrUpdateBook when the touched book should
  // become most recent. Returns false if the book does not exist.
  [[nodiscard]] bool updateBook(const std::string& path, const std::string& title, const std::string& author,
                                const std::string& coverBmpPath, RecentBook::CoverState coverState);

  // Remove the entry whose path matches (used when a book is removed from recents or finished/read).
  // Returns true if an entry was found and removed (no-op + false otherwise).
  // Persistence is best-effort: a failed save is logged, not reflected in the return.
  bool removeByPath(const std::string& path);

  // Repoint an entry's path (and coverBmpPath, if it lived under the old cache dir) after the
  // backing file and cache dir were moved on disk. No-op if no entry matches oldPath.
  // Persists on success. Keeps the entry's list position (does not reorder).
  [[nodiscard]] bool updatePath(const std::string& oldPath, const std::string& newPath, const std::string& oldCachePath,
                                const std::string& newCachePath);

  // Pin a book after the books already pinned, adding it if it is not in the list.
  // Returns false (nothing changes) when every slot is pinned. A failed save is logged.
  [[nodiscard]] bool pin(const RecentBook& book);
  // Unpin a book; it becomes the most recent unpinned entry. False if it was not pinned.
  [[nodiscard]] bool unpin(const std::string& path);
  bool isPinned(const std::string& path) const;

  // Index of the book opened last (the Continue Reading book), or -1 when the list is empty. Without a
  // remembered path (older files, or that book was removed) it is the newest unpinned entry.
  int mostRecentIndex() const;
  // Home order: slot 0 is the most recent book, then the list order (pins, then recents) without it.
  // Returns the list index for Home slot n.
  static size_t homeIndex(const size_t slot, const size_t mostRecent) {
    return slot == 0 ? mostRecent : (slot <= mostRecent ? slot - 1 : slot);
  }

  // True if the book's backing file is no longer present on the SD card.
  static bool isMissing(const RecentBook& book);

  // Remove entries whose backing file is no longer on the SD card.
  // Returns true if any entry was removed. Does not persist — caller decides.
  bool pruneMissing();

  // Get the list of recent books: pinned books in pin order, then the rest most recent first
  const std::vector<RecentBook>& getBooks() const {
    ensureLoaded();
    return recentBooks;
  }

  // Get the count of recent books
  int getCount() const {
    ensureLoaded();
    return static_cast<int>(recentBooks.size());
  }

  RecentBook getDataFromBook(std::string path) const;
};

// Helper macro to access recent books store
#define RECENT_BOOKS RecentBooksStore::getInstance()
