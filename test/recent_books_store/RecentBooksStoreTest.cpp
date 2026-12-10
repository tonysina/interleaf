#include <HalStorage.h>
#include <RecentBooksStore.h>
#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

namespace {
std::string book(const int n) { return "/b" + std::to_string(n) + ".txt"; }

RecentBook entry(const int n) { return RecentBook{book(n), "Book " + std::to_string(n), "", ""}; }

std::vector<std::string> order() {
  std::vector<std::string> paths;
  for (const auto& recent : RECENT_BOOKS.getBooks()) paths.push_back(recent.path);
  return paths;
}

void open(const int n) { RECENT_BOOKS.addOrUpdateBook(book(n), "Book " + std::to_string(n), "", ""); }

void appendPod(std::string& out, const void* value, const size_t size) {
  out.append(static_cast<const char*>(value), size);
}
void appendString(std::string& out, const std::string& value) {
  const uint32_t length = value.size();
  appendPod(out, &length, sizeof(length));
  out += value;
}
}  // namespace

class RecentBooksStoreTest : public testing::Test {
 protected:
  void SetUp() override {
    Storage.reset();
    for (int n = 0; n < 40; ++n) Storage.put(book(n), "");
    JsonDocument empty;
    RECENT_BOOKS.fromJson(empty.as<JsonVariantConst>());
    RECENT_BOOKS.ensureLoaded();
  }
};

TEST_F(RecentBooksStoreTest, PinnedBooksComeFirstInPinOrder) {
  for (int n = 1; n <= 4; ++n) open(n);  // b4 b3 b2 b1
  ASSERT_TRUE(RECENT_BOOKS.pin(entry(2)));
  ASSERT_TRUE(RECENT_BOOKS.pin(entry(1)));
  EXPECT_EQ(order(), (std::vector<std::string>{book(2), book(1), book(4), book(3)}));
  EXPECT_TRUE(RECENT_BOOKS.isPinned(book(1)));
  EXPECT_FALSE(RECENT_BOOKS.isPinned(book(4)));
  // Opening a pinned book keeps its place; an unpinned one goes right after the pins.
  open(1);
  open(3);
  EXPECT_EQ(order(), (std::vector<std::string>{book(2), book(1), book(3), book(4)}));
}

TEST_F(RecentBooksStoreTest, UnpinMakesTheBookTheMostRecentUnpinned) {
  for (int n = 1; n <= 4; ++n) open(n);
  ASSERT_TRUE(RECENT_BOOKS.pin(entry(1)));
  ASSERT_TRUE(RECENT_BOOKS.pin(entry(2)));
  ASSERT_TRUE(RECENT_BOOKS.unpin(book(1)));
  EXPECT_EQ(order(), (std::vector<std::string>{book(2), book(1), book(4), book(3)}));
  EXPECT_FALSE(RECENT_BOOKS.isPinned(book(1)));
  EXPECT_FALSE(RECENT_BOOKS.unpin(book(1)));
}

TEST_F(RecentBooksStoreTest, PinningABookNotInRecentsAddsIt) {
  open(1);
  ASSERT_TRUE(RECENT_BOOKS.pin(entry(9)));
  EXPECT_EQ(order(), (std::vector<std::string>{book(9), book(1)}));
  EXPECT_EQ(RECENT_BOOKS.getBooks().front().title, "Book 9");
}

TEST_F(RecentBooksStoreTest, EvictionSkipsPinnedBooks) {
  open(1);
  ASSERT_TRUE(RECENT_BOOKS.pin(entry(1)));  // oldest, but pinned
  for (int n = 2; n <= 30; ++n) open(n);
  const auto paths = order();
  ASSERT_EQ(paths.size(), static_cast<size_t>(RecentBooksStore::MAX_RECENT_BOOKS));
  EXPECT_EQ(paths.front(), book(1));
  EXPECT_EQ(paths[1], book(30));
  EXPECT_EQ(paths.back(), book(14));  // 30..14 = 17 unpinned
  // Pinning a book not in recents on a full list drops the oldest unpinned one.
  ASSERT_TRUE(RECENT_BOOKS.pin(entry(35)));
  EXPECT_EQ(order()[1], book(35));
  EXPECT_EQ(order().back(), book(15));
}

TEST_F(RecentBooksStoreTest, PinRefusedWhenEverySlotIsPinned) {
  for (int n = 0; n < RecentBooksStore::MAX_RECENT_BOOKS; ++n) ASSERT_TRUE(RECENT_BOOKS.pin(entry(n)));
  EXPECT_FALSE(RECENT_BOOKS.pin(entry(30)));
  open(31);  // nothing unpinned to evict but the new book itself
  EXPECT_EQ(RECENT_BOOKS.getCount(), RecentBooksStore::MAX_RECENT_BOOKS);
  EXPECT_FALSE(RECENT_BOOKS.isPinned(book(31)));
  EXPECT_EQ(order().front(), book(0));
}

TEST_F(RecentBooksStoreTest, RemoveFromRecentsUnpins) {
  open(1);
  open(2);
  ASSERT_TRUE(RECENT_BOOKS.pin(entry(1)));
  ASSERT_TRUE(RECENT_BOOKS.removeByPath(book(1)));
  EXPECT_FALSE(RECENT_BOOKS.isPinned(book(1)));
  open(1);
  EXPECT_FALSE(RECENT_BOOKS.isPinned(book(1)));
}

TEST_F(RecentBooksStoreTest, PinsSurviveSaveAndLoadAndPathMoves) {
  open(1);
  open(2);
  ASSERT_TRUE(RECENT_BOOKS.pin(entry(1)));
  Storage.put("/moved/b1.txt", "");
  ASSERT_TRUE(RECENT_BOOKS.updatePath(book(1), "/moved/b1.txt", "", ""));
  open(3);
  ASSERT_TRUE(RECENT_BOOKS.loadFromFile());
  EXPECT_EQ(order(), (std::vector<std::string>{"/moved/b1.txt", book(3), book(2)}));
  EXPECT_TRUE(RECENT_BOOKS.isPinned("/moved/b1.txt"));
}

TEST_F(RecentBooksStoreTest, FileWithoutPinsLoadsUnchanged) {
  Storage.put(RecentBooksStore::getFilePath(),
              R"({"books":[{"path":"/b1.txt","title":"One"},{"path":"/b2.txt","title":"Two"}]})");
  ASSERT_TRUE(RECENT_BOOKS.loadFromFile());
  EXPECT_EQ(order(), (std::vector<std::string>{book(1), book(2)}));
  EXPECT_FALSE(RECENT_BOOKS.isPinned(book(1)));
  EXPECT_FALSE(RECENT_BOOKS.isPinned(book(2)));
}

TEST_F(RecentBooksStoreTest, HandEditedPinsAreMovedFirst) {
  Storage.put(RecentBooksStore::getFilePath(),
              R"({"books":[{"path":"/b1.txt"},{"path":"/b2.txt","pinned":true},{"path":"/b3.txt"}]})");
  ASSERT_TRUE(RECENT_BOOKS.loadFromFile());
  EXPECT_EQ(order(), (std::vector<std::string>{book(2), book(1), book(3)}));
}

TEST_F(RecentBooksStoreTest, LegacyVersion3BinaryMigratesWithoutPins) {
  std::string bin;
  const uint8_t version = 3;
  const uint8_t count = 2;
  appendPod(bin, &version, 1);
  appendPod(bin, &count, 1);
  for (const auto* path : {"/b1.txt", "/b2.txt"}) {
    appendString(bin, path);
    appendString(bin, std::string("Title ") + path);
    appendString(bin, "Author");
    appendString(bin, "");
  }
  Storage.put("/.crosspoint/recent.bin", bin);
  ASSERT_TRUE(RECENT_BOOKS.loadFromFile());
  EXPECT_EQ(order(), (std::vector<std::string>{book(1), book(2)}));
  EXPECT_FALSE(RECENT_BOOKS.isPinned(book(1)));
  EXPECT_TRUE(Storage.exists(RecentBooksStore::getFilePath()));
  EXPECT_TRUE(Storage.exists("/.crosspoint/recent.bin.bak"));
}

namespace {
// Home slots as HomeActivity::loadRecentBooks builds them.
std::vector<std::string> homeOrder() {
  const auto& books = RECENT_BOOKS.getBooks();
  const int mostRecent = RECENT_BOOKS.mostRecentIndex();
  std::vector<std::string> paths;
  for (size_t slot = 0; slot < books.size(); ++slot) {
    paths.push_back(books[RecentBooksStore::homeIndex(slot, static_cast<size_t>(mostRecent))].path);
  }
  return paths;
}
}  // namespace

TEST_F(RecentBooksStoreTest, HomeKeepsTheBookBeingReadFirstThenPinsThenRecents) {
  EXPECT_EQ(RECENT_BOOKS.mostRecentIndex(), -1);
  for (int n = 1; n <= 4; ++n) open(n);  // b4 b3 b2 b1
  ASSERT_TRUE(RECENT_BOOKS.pin(entry(2)));
  ASSERT_TRUE(RECENT_BOOKS.pin(entry(1)));
  // Reading b4 (unpinned): it stays first, then the pins, then the rest.
  EXPECT_EQ(homeOrder(), (std::vector<std::string>{book(4), book(2), book(1), book(3)}));
  // Reading a pinned book: it is first and not repeated among the pins.
  open(1);
  EXPECT_EQ(homeOrder(), (std::vector<std::string>{book(1), book(2), book(4), book(3)}));
  // Library order (store order) keeps pins first in pin order.
  EXPECT_EQ(order(), (std::vector<std::string>{book(2), book(1), book(4), book(3)}));
}

TEST_F(RecentBooksStoreTest, MostRecentBookSurvivesReloadAndMoves) {
  open(1);
  open(2);
  ASSERT_TRUE(RECENT_BOOKS.pin(entry(1)));
  open(1);
  Storage.put("/moved/b1.txt", "");
  ASSERT_TRUE(RECENT_BOOKS.updatePath(book(1), "/moved/b1.txt", "", ""));
  ASSERT_TRUE(RECENT_BOOKS.loadFromFile());
  EXPECT_EQ(homeOrder(), (std::vector<std::string>{"/moved/b1.txt", book(2)}));
  // Once that book is gone from the list, the newest unpinned one is first.
  ASSERT_TRUE(RECENT_BOOKS.removeByPath("/moved/b1.txt"));
  EXPECT_EQ(homeOrder(), (std::vector<std::string>{book(2)}));
}

TEST_F(RecentBooksStoreTest, FileWithoutLastOpenedStartsWithTheNewestUnpinnedBook) {
  Storage.put(RecentBooksStore::getFilePath(),
              R"({"books":[{"path":"/b1.txt","pinned":true},{"path":"/b2.txt"},{"path":"/b3.txt"}]})");
  ASSERT_TRUE(RECENT_BOOKS.loadFromFile());
  EXPECT_EQ(homeOrder(), (std::vector<std::string>{book(2), book(1), book(3)}));
}
