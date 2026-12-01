// A1/A5: the note save path (OwnedFileSwap::save with buffer + length, no String
// copy) and orphan .bak recovery, against a fake card.
#include <OwnedFileSwap.h>
#include <gtest/gtest.h>

#include <string>

#include "notes/NoteFiles.h"

namespace {
const std::string kPath = "/notes/idea.md";
const std::string kOld = "old text that must survive";
const std::string kNew = "new text, typed in the editor";

bool save(const std::string& text) {
  return OwnedFileSwap::save("NOTES", kPath, reinterpret_cast<const uint8_t*>(text.data()), text.size());
}

class NoteSave : public ::testing::Test {
  void SetUp() override {
    Storage = FakeStorage{};
    Storage.files[kPath] = kOld;
  }
};
}  // namespace

TEST_F(NoteSave, CompleteSaveReplacesTheFile) {
  ASSERT_TRUE(save(kNew));
  EXPECT_EQ(Storage.files[kPath], kNew);
  EXPECT_FALSE(Storage.exists((kPath + ".bak").c_str()));
  EXPECT_FALSE(Storage.exists((kPath + ".tmp").c_str()));
}

TEST_F(NoteSave, ZeroLengthWriteIsRefusedAndKeepsTheOldFile) {
  Storage.writeLimit = 0;
  EXPECT_FALSE(save(kNew));
  EXPECT_EQ(Storage.files[kPath], kOld);
  EXPECT_FALSE(Storage.exists((kPath + ".tmp").c_str()));
}

TEST_F(NoteSave, ShortWriteIsRefusedAndKeepsTheOldFile) {
  Storage.writeLimit = kNew.size() - 1;
  EXPECT_FALSE(save(kNew));
  EXPECT_EQ(Storage.files[kPath], kOld);
}

TEST_F(NoteSave, OrphanBackupComesBackUnderItsName) {
  // Power loss after "note -> note.bak" and before "tmp -> note".
  ASSERT_TRUE(Storage.rename(kPath.c_str(), (kPath + ".bak").c_str()));
  char target[64];
  ASSERT_TRUE(note::backupTarget("idea.md.bak", target, sizeof(target)));
  EXPECT_STREQ(target, "idea.md");
  ASSERT_TRUE(OwnedFileSwap::recover(kPath));
  EXPECT_EQ(Storage.files[kPath], kOld);
  EXPECT_FALSE(Storage.exists((kPath + ".bak").c_str()));
}

TEST(NoteFiles, BackupTargetOnlyForVisibleNotes) {
  char out[64];
  EXPECT_TRUE(note::backupTarget("old.txt.bak", out, sizeof(out)));
  EXPECT_STREQ(out, "old.txt");
  EXPECT_FALSE(note::backupTarget("idea.md", out, sizeof(out)));
  EXPECT_FALSE(note::backupTarget("idea.md.tmp", out, sizeof(out)));
  EXPECT_FALSE(note::backupTarget("settings.bin.bak", out, sizeof(out)));
  EXPECT_FALSE(note::backupTarget(".bak", out, sizeof(out)));
}

TEST(NoteFiles, RenameKeepsTheExtension) {
  char out[note::kMaxFileNameLen];
  EXPECT_EQ(note::renameTarget("old_idea.txt", "Shopping List", out, sizeof(out)), note::RenameCheck::Ok);
  EXPECT_STREQ(out, "shopping_list.txt");
  EXPECT_EQ(note::renameTarget("draft.md", "  My Draft! ", out, sizeof(out)), note::RenameCheck::Ok);
  EXPECT_STREQ(out, "my_draft.md");
}

TEST(NoteFiles, RenameRefusesAnEmptyTitle) {
  char out[note::kMaxFileNameLen] = "unchanged";
  EXPECT_EQ(note::renameTarget("a.md", "", out, sizeof(out)), note::RenameCheck::Empty);
  EXPECT_EQ(note::renameTarget("a.md", " -_!? ", out, sizeof(out)), note::RenameCheck::Empty);
  EXPECT_STREQ(out, "unchanged");
}

TEST(NoteFiles, RenameRefusesANameThatDoesNotFit) {
  char out[note::kMaxFileNameLen];
  // 43 + ".txt" = 47 bytes + NUL = 48: fits exactly; one more letter does not.
  const std::string fits(43, 'a');
  EXPECT_EQ(note::renameTarget("n.txt", fits.c_str(), out, sizeof(out)), note::RenameCheck::Ok);
  EXPECT_EQ(std::string(out), fits + ".txt");
  EXPECT_EQ(note::renameTarget("n.txt", (fits + "a").c_str(), out, sizeof(out)), note::RenameCheck::TooLong);
  const std::string huge(400, 'x');
  EXPECT_EQ(note::renameTarget("n.md", huge.c_str(), out, sizeof(out)), note::RenameCheck::TooLong);
}
