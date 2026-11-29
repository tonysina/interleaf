// Host tests for the notes mode: the editor core (insert, delete, cursor,
// word wrap, viewport, dirty flag), filename-from-title and the list filter.
#include <gtest/gtest.h>

#include <cstring>
#include <vector>

#include "notes/NoteEditor.h"
#include "notes/NoteFiles.h"

namespace {

std::vector<std::string> kTakenNotes = {"my_idea.md", "my_idea_2.md"};
bool noteExists(const char* name) {
  for (const auto& t : kTakenNotes)
    if (std::strcmp(t.c_str(), name) == 0) return true;
  return false;
}

}  // namespace

// --- Editor core ---

TEST(NoteEditor, InsertMovesCursorAndSetsDirty) {
  NoteEditor ed;
  ASSERT_TRUE(ed.ready());
  ASSERT_FALSE(ed.isDirty());
  ASSERT_TRUE(ed.insertText("hello"));
  EXPECT_STREQ(ed.buffer(), "hello");
  EXPECT_EQ(ed.length(), 5u);
  EXPECT_EQ(ed.cursorPos(), 5);
  EXPECT_TRUE(ed.isDirty());
  ed.clearDirty();
  EXPECT_FALSE(ed.isDirty());
}

TEST(NoteEditor, InsertInTheMiddle) {
  NoteEditor ed;
  ed.insertText("hllo");
  ed.moveLeft();
  ed.moveLeft();
  ed.moveLeft();
  ASSERT_TRUE(ed.insertChar('e'));
  EXPECT_STREQ(ed.buffer(), "hello");
  EXPECT_EQ(ed.cursorPos(), 2);
}

TEST(NoteEditor, RefusesToGrowPastTheBuffer) {
  NoteEditor ed;
  char block[1025];
  std::memset(block, 'a', 1024);
  block[1024] = '\0';
  for (size_t i = 0; i + 1 < NoteEditor::kBufferSize / 1024; ++i) ASSERT_TRUE(ed.insertText(block));
  char small[1024];
  std::memset(small, 'b', 1023);  // 15*1024 + 1023 = kBufferSize - 1
  small[1023] = '\0';
  ASSERT_TRUE(ed.insertText(small));  // fills the buffer to kBufferSize - 1
  ASSERT_EQ(ed.length(), NoteEditor::kBufferSize - 1);
  ASSERT_FALSE(ed.insertChar('b'));  // no room; buffer untouched
  EXPECT_EQ(ed.length(), NoteEditor::kBufferSize - 1u);
}

TEST(NoteEditor, BackspaceAndDeleteForwardRespectUtf8) {
  const char euro[4] = {static_cast<char>(0xE2), static_cast<char>(0x82), static_cast<char>(0xAC), 0};
  NoteEditor ed;
  ed.insertText("a");
  ed.insertText(euro);
  ed.backspace();  // at the end: deletes the whole euro, not one byte
  EXPECT_STREQ(ed.buffer(), "a");
  ed.insertText(euro);
  ed.insertText("b");
  ASSERT_EQ(ed.length(), 5u);
  ed.moveHome();
  ed.deleteForward();  // deletes the "a"
  EXPECT_EQ(ed.buffer()[0], static_cast<char>(0xE2));
  EXPECT_EQ(ed.length(), 4u);
}

TEST(NoteEditor, NewlineSetsParagraphBreak) {
  NoteEditor ed;
  ed.insertText("one");
  ASSERT_FALSE(ed.hasParagraphBreakPending());
  ASSERT_TRUE(ed.newline());
  ASSERT_TRUE(ed.hasParagraphBreakPending());
  ed.clearParagraphBreak();
  ASSERT_FALSE(ed.hasParagraphBreakPending());
  ed.insertText("two");
  ASSERT_FALSE(ed.hasParagraphBreakPending());  // plain text sets no flag
}

TEST(NoteEditor, WordWrapBreaksAtSpacesFirst) {
  NoteEditor ed;
  ed.setCharsPerLine(5);
  ed.insertText("one two three");
  // Lines fill to 5 chars including the space, so: "one " / "two " / "three".
  ASSERT_EQ(ed.lineCount(), 3);
  EXPECT_EQ(ed.lineEnd(0) - ed.lineStart(0), 4);
  EXPECT_EQ(ed.lineEnd(1) - ed.lineStart(1), 4);
  EXPECT_EQ(ed.lineEnd(2) - ed.lineStart(2), 5);
  // The wrap points sit right after a space.
  EXPECT_EQ(ed.buffer()[ed.lineStart(1) - 1], ' ');
  EXPECT_EQ(ed.buffer()[ed.lineStart(2) - 1], ' ');
}

TEST(NoteEditor, WordWrapHardBreaksLongWords) {
  NoteEditor ed;
  ed.setCharsPerLine(3);
  ed.insertText("abcdef");
  ASSERT_EQ(ed.lineCount(), 2);
  EXPECT_EQ(ed.lineEnd(0) - ed.lineStart(0), 3);
  EXPECT_EQ(ed.lineEnd(1) - ed.lineStart(1), 3);
}

TEST(NoteEditor, HardNewlinesAndWrappedLinesMix) {
  NoteEditor ed;
  ed.setCharsPerLine(4);
  ed.insertText("abcd ef\ngh");
  // "abcd" (full width, no empty line before the \n) / " ef" (wrap) / "gh".
  ASSERT_EQ(ed.lineCount(), 3);
  EXPECT_EQ(ed.lineEnd(0) - ed.lineStart(0), 4);
  EXPECT_EQ(ed.lineEnd(1) - ed.lineStart(1), 3);
  EXPECT_EQ(ed.lineEnd(2) - ed.lineStart(2), 2);
}

TEST(NoteEditor, CursorMovesAcrossLines) {
  NoteEditor ed;
  ed.setCharsPerLine(4);
  ed.insertText("ab\ncd");
  ASSERT_EQ(ed.lineCount(), 2);  // "ab" / "cd"
  // Cursor at the end (line 1, col 2: "cd|").
  ASSERT_EQ(ed.cursorLine(), 1);
  ed.moveHome();
  ASSERT_EQ(ed.cursorLine(), 1);
  ASSERT_EQ(ed.cursorCol(), 0);
  ASSERT_EQ(ed.cursorPos(), 3);
  ed.moveEnd();
  ASSERT_EQ(ed.cursorPos(), 5);
  ed.moveUp();
  ASSERT_EQ(ed.cursorLine(), 0);
  ASSERT_EQ(ed.cursorCol(), 2);  // same column on the wrapped/hard line above
  ASSERT_EQ(ed.cursorPos(), 2);
  ed.moveDown();
  ASSERT_EQ(ed.cursorPos(), 5);
  ed.moveLeft();
  ASSERT_EQ(ed.cursorPos(), 4);
  ed.moveRight();
  ASSERT_EQ(ed.cursorPos(), 5);
}

TEST(NoteEditor, ViewportFollowsTheCursor) {
  NoteEditor ed;
  ed.setCharsPerLine(4);
  ed.setVisibleLines(3);
  for (int i = 0; i < 20; ++i) {
    ed.insertText("line");
    if (i != 19) ed.newline();
  }
  // Cursor is at the very end: the viewport must end on the last line.
  const int lines = ed.lineCount();
  ASSERT_GT(lines, 3);
  EXPECT_EQ(ed.viewportStartLine(), lines - 3);
  // Jump to the top.
  ed.moveHome();
  // moveHome only moves within a line; walk up.
  for (int i = 0; i < lines; ++i) ed.moveUp();
  EXPECT_EQ(ed.viewportStartLine(), 0);
  EXPECT_EQ(ed.cursorLine(), 0);
}

TEST(NoteEditor, OpenNotePutsCursorAtEndAndIsNotDirty) {
  NoteEditor ed;
  ed.openNote("saved\ntext", 10);
  EXPECT_FALSE(ed.isDirty());
  EXPECT_EQ(ed.length(), 10u);
  EXPECT_EQ(ed.cursorPos(), 10);
  ASSERT_EQ(ed.lineCount(), 2);
}

TEST(NoteEditor, FirstLineSkipsBlankLinesAndTrims) {
  NoteEditor ed;
  ed.insertText("\n\n   My Title   \nbody");
  char out[64] = {0};
  ed.firstLine(out, sizeof(out));
  EXPECT_STREQ(out, "My Title");
  ed.clear();
  out[0] = 'x';
  ed.firstLine(out, sizeof(out));
  EXPECT_STREQ(out, "");
}

// --- Filenames ---

TEST(NoteFiles, TitleToFilenameLowercasesAndUnderscores) {
  char out[64];
  note::titleToFilename("My First Idea", out, sizeof(out));
  EXPECT_STREQ(out, "my_first_idea.md");
  note::titleToFilename("Note - 42", out, sizeof(out));
  EXPECT_STREQ(out, "note_42.md");
  note::titleToFilename("  \t  ", out, sizeof(out));
  EXPECT_STREQ(out, "note.md");
  note::titleToFilename("", out, sizeof(out));
  EXPECT_STREQ(out, "note.md");
}

TEST(NoteFiles, DeriveUniqueFilenameSuffixesCollisions) {
  char out[64];
  note::deriveUniqueFilename("My Idea", noteExists, out, sizeof(out));
  EXPECT_STREQ(out, "my_idea_3.md");
  note::deriveUniqueFilename("Fresh", noteExists, out, sizeof(out));
  EXPECT_STREQ(out, "fresh.md");
}

TEST(NoteFiles, FilenameToTitleCapitalizes) {
  char out[64];
  note::filenameToTitle("untitled.txt", out, sizeof(out));
  EXPECT_STREQ(out, "Untitled");
  note::filenameToTitle("the_test_2.md", out, sizeof(out));
  EXPECT_STREQ(out, "The Test 2");
  note::filenameToTitle("", out, sizeof(out));
  EXPECT_STREQ(out, "Untitled");
}

// --- List filter ---

TEST(NoteFiles, ListShowsMdAndTxtOnly) {
  EXPECT_TRUE(note::filenameVisible("note.md"));
  EXPECT_TRUE(note::filenameVisible("untitled.txt"));
  EXPECT_TRUE(note::filenameVisible("NOTES.MD"));
  EXPECT_FALSE(note::filenameVisible("note.md.bak"));
  EXPECT_FALSE(note::filenameVisible("untitled.txt.bak"));
  EXPECT_FALSE(note::filenameVisible("note.tmp"));
  EXPECT_FALSE(note::filenameVisible(".hidden.md"));
  EXPECT_FALSE(note::filenameVisible("README"));
  EXPECT_FALSE(note::filenameVisible(""));
}
