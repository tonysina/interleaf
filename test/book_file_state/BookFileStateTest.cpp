#include <gtest/gtest.h>

#include "BookFileState.h"
#include "StateLog.h"

class BookFileStateTest : public ::testing::Test {
 protected:
  void SetUp() override {
    g_files = {{"/", true}};
    g_failNextRemove = false;
    g_stateLog.clear();
    g_unreadable.clear();
    g_iterationFails.clear();
  }
};

// C1/C3: a failed remove keeps the book with its position, bookmarks and highlights.
TEST_F(BookFileStateTest, FailedRemoveKeepsBookState) {
  g_files["/a.epub"] = false;
  g_failNextRemove = true;
  EXPECT_FALSE(BookActions::removeBookFile("/a.epub"));
  EXPECT_TRUE(g_files.count("/a.epub"));
  EXPECT_TRUE(g_stateLog.empty());
}

TEST_F(BookFileStateTest, StateIsClearedOnlyAfterTheFileIsGone) {
  g_files["/a.epub"] = false;
  EXPECT_TRUE(BookActions::removeBookFile("/a.epub"));
  EXPECT_EQ(g_stateLog, (std::vector<std::string>{"epub-cache:/a.epub", "bookmark-epub:/a.epub",
                                                  "clipping-epub:/a.epub", "sync-pending:/a.epub", "sync-id:/a.epub"}));
}

// C5: XTC and TXT deletes clear the cache dir (progress, stats) as well as bookmarks.
TEST_F(BookFileStateTest, XtcAndTxtDeleteClearTheirCacheDir) {
  BookActions::clearFileMetadata("/b.xtc");
  BookActions::clearFileMetadata("/c.txt");
  BookActions::clearFileMetadata("/d.md");
  EXPECT_EQ(g_stateLog, (std::vector<std::string>{"xtc-cache:/b.xtc", "bookmark-xtc:/b.xtc", "txt-cache:/c.txt",
                                                  "bookmark-txt:/c.txt", "txt-cache:/d.md", "bookmark-txt:/d.md"}));
}

TEST_F(BookFileStateTest, NonBookFileHasNoState) {
  g_files["/p.png"] = false;
  EXPECT_TRUE(BookActions::removeBookFile("/p.png"));
  EXPECT_TRUE(g_stateLog.empty());
}

// C2: a folder move is refused only when a book is somewhere inside.
TEST_F(BookFileStateTest, FolderHoldsBookAtAnyDepth) {
  g_files["/empty"] = true;
  g_files["/pics"] = true;
  g_files["/pics/a.png"] = false;
  g_files["/pics/sub"] = true;
  g_files["/pics/sub/notes.json"] = false;
  g_files["/lib"] = true;
  g_files["/lib/x"] = true;
  g_files["/lib/x/y"] = true;
  g_files["/lib/x/y/book.EPUB"] = false;
  EXPECT_FALSE(BookActions::folderHoldsBook("/empty"));
  EXPECT_FALSE(BookActions::folderHoldsBook("/pics"));
  EXPECT_TRUE(BookActions::folderHoldsBook("/lib"));
}

TEST_F(BookFileStateTest, CollectsEveryBookUnderAFolder) {
  g_files["/lib"] = true;
  g_files["/lib/a.epub"] = false;
  g_files["/lib/cover.png"] = false;
  g_files["/lib/sub"] = true;
  g_files["/lib/sub/b.xtc"] = false;
  g_files["/lib/sub/c.txt"] = false;
  std::vector<std::string> paths;
  BookActions::collectBookPaths("/lib", paths);
  EXPECT_EQ(paths, (std::vector<std::string>{"/lib/a.epub", "/lib/sub/b.xtc", "/lib/sub/c.txt"}));
}

// Fail closed: a folder that cannot be fully read may hide books, so the move is refused.
TEST_F(BookFileStateTest, UnreadableSubfolderRefusesTheMove) {
  g_files["/lib"] = true;
  g_files["/lib/a.png"] = false;
  g_files["/lib/locked"] = true;
  g_files["/lib/locked/hidden.epub"] = false;
  g_unreadable.insert("/lib/locked");
  EXPECT_TRUE(BookActions::folderHoldsBook("/lib"));
  g_unreadable.insert("/lib");
  EXPECT_TRUE(BookActions::folderHoldsBook("/lib"));
}

TEST_F(BookFileStateTest, IncompleteListingRefusesTheMove) {
  g_files["/lib"] = true;
  g_files["/lib/a.png"] = false;
  g_iterationFails.insert("/lib");
  EXPECT_TRUE(BookActions::folderHoldsBook("/lib"));
}

// collectBookPaths keeps its behaviour: it collects what it can read and skips the rest.
TEST_F(BookFileStateTest, CollectSkipsUnreadableSubfolder) {
  g_files["/lib"] = true;
  g_files["/lib/a.epub"] = false;
  g_files["/lib/locked"] = true;
  g_files["/lib/locked/hidden.epub"] = false;
  g_unreadable.insert("/lib/locked");
  std::vector<std::string> paths;
  BookActions::collectBookPaths("/lib", paths);
  EXPECT_EQ(paths, (std::vector<std::string>{"/lib/a.epub"}));
}
