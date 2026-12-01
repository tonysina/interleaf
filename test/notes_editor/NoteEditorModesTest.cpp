// Host tests for phase 7 slice C: writing-mode viewports, find, undo/redo.
#include <gtest/gtest.h>

#include <cstdio>
#include <cstring>
#include <string>

#include "notes/EditHistory.h"
#include "notes/NoteEditor.h"

namespace {
using Mode = NoteEditor::ViewMode;

// n hard lines "l00".."l(n-1)", 3 characters each, cursor at the end.
void fillLines(NoteEditor& ed, const int n) {
  std::string text;
  for (int i = 0; i < n; ++i) {
    char line[8];
    std::snprintf(line, sizeof(line), "l%02d", i);
    text += line;
    if (i + 1 < n) text += '\n';
  }
  ed.openNote(text.c_str(), text.size());
}

void typeText(NoteEditor& ed, const char* text) {
  for (const char* p = text; *p; ++p) {
    if (*p == '\n')
      ed.newline();
    else
      ed.insertChar(*p);
  }
}
}  // namespace

// --- Writing modes ---

TEST(NoteEditorModes, PaginationTurnsWholePagesAtTheEdges) {
  NoteEditor ed;
  ed.setCharsPerLine(10);
  ed.setVisibleLines(4);
  ed.setViewMode(Mode::Pagination);
  fillLines(ed, 10);  // lines 0-9: pages 0-3, 4-7, 8-9
  EXPECT_EQ(ed.cursorLine(), 9);
  EXPECT_EQ(ed.viewportStartLine(), 8);  // end of text: the last (short) page, not the last 4 lines
  EXPECT_EQ(ed.page(), 3);
  EXPECT_EQ(ed.pageCount(), 3);
  ed.moveUp();  // line 8: still page 3
  EXPECT_EQ(ed.viewportStartLine(), 8);
  ed.moveUp();  // line 7: last line of page 2
  EXPECT_EQ(ed.viewportStartLine(), 4);
  EXPECT_EQ(ed.page(), 2);
  for (int i = 0; i < 3; ++i) ed.moveUp();  // line 4: first line of page 2
  EXPECT_EQ(ed.viewportStartLine(), 4);
  ed.moveUp();  // line 3
  EXPECT_EQ(ed.viewportStartLine(), 0);
  ed.moveDown();  // line 4 again: a whole page forward
  EXPECT_EQ(ed.viewportStartLine(), 4);
}

TEST(NoteEditorModes, PaginationAfterADeletionThatRemovesAPage) {
  NoteEditor ed;
  ed.setCharsPerLine(10);
  ed.setVisibleLines(4);
  ed.setViewMode(Mode::Pagination);
  fillLines(ed, 5);  // line 4 alone on page 2
  EXPECT_EQ(ed.pageCount(), 2);
  EXPECT_EQ(ed.viewportStartLine(), 4);
  for (int i = 0; i < 4; ++i) ed.backspace();  // "l04" and its newline
  EXPECT_EQ(ed.lineCount(), 4);
  EXPECT_EQ(ed.pageCount(), 1);
  EXPECT_EQ(ed.page(), 1);
  EXPECT_EQ(ed.viewportStartLine(), 0);
}

TEST(NoteEditorModes, TypewriterKeepsTheCursorOnTheMiddleRow) {
  NoteEditor ed;
  ed.setCharsPerLine(10);
  ed.setVisibleLines(5);
  ed.setViewMode(Mode::Typewriter);
  fillLines(ed, 10);
  EXPECT_EQ(ed.viewportStartLine(), 9 - 2);  // end of text: blank rows below
  ed.moveUp();
  EXPECT_EQ(ed.viewportStartLine(), 8 - 2);
  for (int i = 0; i < 9; ++i) ed.moveUp();
  EXPECT_EQ(ed.cursorLine(), 0);
  EXPECT_EQ(ed.viewportStartLine(), -2);  // start of text: blank rows above
  ed.setViewMode(Mode::Normal);
  EXPECT_EQ(ed.viewportStartLine(), 0);
}

TEST(NoteEditorModes, NormalScrollsALineAtATime) {
  NoteEditor ed;
  ed.setCharsPerLine(10);
  ed.setVisibleLines(4);
  fillLines(ed, 10);
  EXPECT_EQ(ed.viewportStartLine(), 6);
  for (int i = 0; i < 4; ++i) ed.moveUp();  // line 5
  EXPECT_EQ(ed.viewportStartLine(), 5);
}

// --- Find ---

TEST(NoteEditorFind, CaseInsensitiveAndWrapsAround) {
  const char* text = "Alpha beta ALPHA gamma";
  const size_t len = std::strlen(text);
  EXPECT_EQ(NoteEditor::find(text, len, "alpha", 0), 0);
  EXPECT_EQ(NoteEditor::find(text, len, "alpha", 1), 11);
  EXPECT_EQ(NoteEditor::find(text, len, "alpha", 12), 0);  // wraps to the start
  EXPECT_EQ(NoteEditor::find(text, len, "GAMMA", 0), 17);  // match at the very end
  EXPECT_EQ(NoteEditor::find(text, len, "gamma", 18), 17);
}

TEST(NoteEditorFind, NoMatchEmptyQueryAndUtf8) {
  const char* text = "caf\xC3\xA9 na\xC3\xAFve \xC3\xA9t\xC3\xA9";
  const size_t len = std::strlen(text);
  EXPECT_EQ(NoteEditor::find(text, len, "zebra", 0), -1);
  EXPECT_EQ(NoteEditor::find(text, len, "", 0), -1);
  EXPECT_EQ(NoteEditor::find(text, len, "a much longer query than the text itself", 0), -1);
  EXPECT_EQ(NoteEditor::find(text, len, "\xC3\xA9t", 0), 13);  // UTF-8 bytes match as they are
  EXPECT_EQ(NoteEditor::find(text, len, "NA\xC3\xAF", 0), 6);  // ASCII part case-insensitive
  EXPECT_EQ(NoteEditor::find(text, len, "\xC3\xA9", 4), 13);   // next after the first é
  EXPECT_EQ(NoteEditor::find(text, len, "\xC3\xA9", 17), 3);   // wraps
}

TEST(NoteEditorFind, SetCursorMovesTheViewport) {
  NoteEditor ed;
  ed.setCharsPerLine(10);
  ed.setVisibleLines(3);
  fillLines(ed, 10);
  const int at = NoteEditor::find(ed.buffer(), ed.length(), "L02", 0);
  ASSERT_EQ(at, 8);
  ed.setCursor(at);
  EXPECT_EQ(ed.cursorLine(), 2);
  EXPECT_EQ(ed.viewportStartLine(), 2);
}

// --- Undo / redo ---

TEST(NoteEditorUndo, TypingUndoesAWordAtATime) {
  NoteEditor ed;
  ASSERT_TRUE(ed.undoAvailable());
  typeText(ed, "hello big world");
  EXPECT_EQ(ed.history().stepCount(), 3);  // "hello ", "big ", "world"
  ASSERT_TRUE(ed.undo());
  EXPECT_STREQ(ed.buffer(), "hello big ");
  EXPECT_EQ(ed.cursorPos(), 10);
  ASSERT_TRUE(ed.undo());
  EXPECT_STREQ(ed.buffer(), "hello ");
  ASSERT_TRUE(ed.redo());
  EXPECT_STREQ(ed.buffer(), "hello big ");
  EXPECT_EQ(ed.cursorPos(), 10);
  ASSERT_TRUE(ed.undo());
  ASSERT_TRUE(ed.undo());
  EXPECT_STREQ(ed.buffer(), "");
  EXPECT_FALSE(ed.undo());
  ASSERT_TRUE(ed.redo());
  ASSERT_TRUE(ed.redo());
  ASSERT_TRUE(ed.redo());
  EXPECT_STREQ(ed.buffer(), "hello big world");
  EXPECT_FALSE(ed.redo());
}

TEST(NoteEditorUndo, BackspaceRunUndoesAWordAtATime) {
  NoteEditor ed;
  ed.openNote("one two three", 13);
  for (int i = 0; i < 8; ++i) ed.backspace();  // "three", " ", "o" : "one t"
  EXPECT_STREQ(ed.buffer(), "one t");
  ASSERT_TRUE(ed.undo());  // the "wo " part
  EXPECT_STREQ(ed.buffer(), "one two ");
  EXPECT_EQ(ed.cursorPos(), 8);
  ASSERT_TRUE(ed.undo());  // "three"
  EXPECT_STREQ(ed.buffer(), "one two three");
  EXPECT_EQ(ed.cursorPos(), 13);
  EXPECT_FALSE(ed.undo());  // the opened text is not a step
  ASSERT_TRUE(ed.redo());
  EXPECT_STREQ(ed.buffer(), "one two ");
}

TEST(NoteEditorUndo, DeleteForwardAndNewlineAreSteps) {
  NoteEditor ed;
  ed.openNote("abc def", 7);
  ed.setCursor(0);
  ed.deleteForward();
  ed.deleteForward();
  EXPECT_STREQ(ed.buffer(), "c def");
  ed.moveEnd();
  ed.newline();
  typeText(ed, "x");
  EXPECT_STREQ(ed.buffer(), "c def\nx");
  ASSERT_TRUE(ed.undo());
  EXPECT_STREQ(ed.buffer(), "c def\n");
  ASSERT_TRUE(ed.undo());  // the newline alone
  EXPECT_STREQ(ed.buffer(), "c def");
  ASSERT_TRUE(ed.undo());  // both forward deletes, cursor where it was
  EXPECT_STREQ(ed.buffer(), "abc def");
  EXPECT_EQ(ed.cursorPos(), 0);
}

TEST(NoteEditorUndo, MixedEditsRoundTrip) {
  NoteEditor ed;
  ed.setCharsPerLine(8);
  typeText(ed, "first line\nsecond");
  ed.moveLeft();
  ed.moveLeft();
  ed.backspace();
  typeText(ed, "XY");
  ed.insertText("    ");  // Tab: one step
  const std::string after = ed.buffer();
  int steps = 0;
  while (ed.undo()) steps++;
  EXPECT_STREQ(ed.buffer(), "");
  EXPECT_EQ(ed.lineCount(), 1);
  for (int i = 0; i < steps; ++i) ASSERT_TRUE(ed.redo());
  EXPECT_EQ(after, ed.buffer());
  // The line table matches a full wrap of the restored text.
  NoteEditor fresh;
  fresh.setCharsPerLine(8);
  fresh.openNote(ed.buffer(), ed.length());
  ASSERT_EQ(fresh.lineCount(), ed.lineCount());
  for (int i = 0; i < ed.lineCount(); ++i) EXPECT_EQ(fresh.lineStart(i), ed.lineStart(i));
}

TEST(NoteEditorUndo, NewEditEndsTheRedoChain) {
  NoteEditor ed;
  typeText(ed, "ab cd");
  ASSERT_TRUE(ed.undo());
  typeText(ed, "z");
  EXPECT_FALSE(ed.redo());
  EXPECT_STREQ(ed.buffer(), "ab z");
}

TEST(NoteEditorUndo, FullHistoryDropsTheOldestSteps) {
  NoteEditor ed;
  // 400 words of "wNNN " (5 B + 8 B header = 13 B a step): ~157 fit in 2 KB.
  std::string typed;
  for (int i = 0; i < 400; ++i) {
    char word[8];
    std::snprintf(word, sizeof(word), "w%03d ", i);
    typeText(ed, word);
    typed += word;
  }
  EXPECT_LE(ed.history().usedBytes(), NoteEditor::kUndoBytes);
  const int kept = ed.history().stepCount();
  EXPECT_GE(kept, 50);
  EXPECT_LT(kept, 400);
  int undone = 0;
  while (ed.undo()) undone++;
  EXPECT_EQ(undone, kept);
  // The newest `kept` words are gone, the oldest stay.
  EXPECT_EQ(std::string(ed.buffer()), typed.substr(0, static_cast<size_t>(400 - kept) * 5));
}

TEST(EditHistory, StepLargerThanTheHistoryClearsIt) {
  EditHistory h;
  ASSERT_TRUE(h.allocate(32));
  h.record(0, nullptr, 0, "a", 1, 0);
  EXPECT_TRUE(h.canUndo());
  const std::string big(40, 'x');
  h.record(1, nullptr, 0, big.c_str(), static_cast<int>(big.size()), 1);
  EXPECT_FALSE(h.canUndo());
  EXPECT_EQ(h.usedBytes(), 0u);
}
