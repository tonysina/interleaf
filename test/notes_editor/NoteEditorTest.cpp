// Host tests for the notes mode: the editor core (insert, delete, cursor,
// word wrap, viewport, dirty flag), filename-from-title and the list filter.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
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

// --- Phase 5b data-loss fixes ---

namespace {
bool allTaken(const char*) { return true; }
std::vector<std::string> gSaved;
bool savedExists(const char* name) {
  for (const auto& s : gSaved)
    if (s == name) return true;
  return false;
}
}  // namespace

// A3: once _2 .. _99 are taken, no name is returned (the 100th note used to overwrite _99).
TEST(NoteFiles, DeriveUniqueFilenameGivesUpAfter99) {
  char out[note::kMaxFileNameLen];
  note::deriveUniqueFilename("My Idea", allTaken, out, sizeof(out));
  EXPECT_STREQ(out, "");
  gSaved.clear();
  for (int i = 0; i < 100; ++i) {
    note::deriveUniqueFilename("Привет", savedExists, out, sizeof(out));
    if (out[0] != '\0') gSaved.push_back(out);
  }
  EXPECT_EQ(gSaved.size(), 99u);  // no name handed out twice
  EXPECT_EQ(gSaved.back(), "note_99.md");
}

// A4: a long title still gives a visible .md name with a collision suffix.
TEST(NoteFiles, LongTitleCollisionKeepsTheExtension) {
  const char* title = "A very long title for a meeting note about the quarterly plan";
  char out[note::kMaxFileNameLen];
  gSaved.clear();
  for (int i = 0; i < 99; ++i) {
    note::deriveUniqueFilename(title, savedExists, out, sizeof(out));
    ASSERT_TRUE(note::filenameVisible(out)) << out;
    ASSERT_LT(std::strlen(out), sizeof(out));
    gSaved.push_back(out);
  }
  EXPECT_EQ(gSaved[1].substr(gSaved[1].size() - 5), "_2.md");
  EXPECT_EQ(gSaved.back().substr(gSaved.back().size() - 6), "_99.md");
}

// A6: with more entries than the list holds, the newest ones are kept, newest first.
TEST(NoteList, KeepsTheNewest48Of60) {
  note::ListEntry list[48];
  int count = 0;
  for (int k = 0; k < 60; ++k) {
    const int t = (k * 37) % 60;  // every time once, in directory (not time) order
    char name[32];
    std::snprintf(name, sizeof(name), "n%02d.md", t);
    ASSERT_TRUE(note::addNewest(list, count, 48, name, static_cast<uint32_t>(1000 + t)));
  }
  ASSERT_EQ(count, 48);
  for (int i = 0; i < 48; ++i) EXPECT_EQ(list[i].modTime, static_cast<uint32_t>(1059 - i)) << i;
  EXPECT_STREQ(list[0].filename, "n59.md");
  EXPECT_STREQ(list[47].filename, "n12.md");
}

// A10: a name that does not fit the entry is refused (and skipped), never stored cut.
TEST(NoteList, RefusesNamesThatDoNotFit) {
  note::ListEntry list[4];
  int count = 0;
  const std::string fits(note::kMaxFileNameLen - 4, 'a');
  const std::string tooLong(note::kMaxFileNameLen - 3, 'b');
  EXPECT_TRUE(note::addNewest(list, count, 4, (fits + ".md").c_str(), 1));
  EXPECT_FALSE(note::addNewest(list, count, 4, (tooLong + ".md").c_str(), 2));
  ASSERT_EQ(count, 1);
  EXPECT_EQ(std::string(list[0].filename), fits + ".md");
}

// A2: a note opens only when every byte of the file was read.
namespace {
struct FakeRead {
  std::string data;
  size_t pos = 0;
  int chunk = 0;    // >0: at most this many bytes per call
  int failAt = -1;  // call number that returns -1
  int stopAt = -1;  // byte offset where the file "ends" early (returns 0)
  int calls = 0;
};
int fakeRead(void* ctx, char* buf, size_t len) {
  auto& r = *static_cast<FakeRead*>(ctx);
  if (r.calls++ == r.failAt) return -1;
  size_t n = std::min(len, r.data.size() - r.pos);
  if (r.chunk > 0) n = std::min(n, static_cast<size_t>(r.chunk));
  if (r.stopAt >= 0) n = std::min(n, static_cast<size_t>(r.stopAt) - std::min(r.pos, static_cast<size_t>(r.stopAt)));
  std::memcpy(buf, r.data.data() + r.pos, n);
  r.pos += n;
  return static_cast<int>(n);
}
}  // namespace

TEST(NoteRead, OpensOnlyACompleteRead) {
  char buf[64];
  FakeRead ok{"line one\nline two", 0, 5};
  ASSERT_TRUE(note::readWhole(fakeRead, &ok, ok.data.size(), buf, sizeof(buf)));
  EXPECT_STREQ(buf, "line one\nline two");

  FakeRead error{"line one\nline two"};
  error.failAt = 0;
  EXPECT_FALSE(note::readWhole(fakeRead, &error, error.data.size(), buf, sizeof(buf)));

  FakeRead errorLater{"line one\nline two", 0, 4};
  errorLater.failAt = 2;
  EXPECT_FALSE(note::readWhole(fakeRead, &errorLater, errorLater.data.size(), buf, sizeof(buf)));

  FakeRead shortRead{"line one\nline two"};
  shortRead.stopAt = 9;
  EXPECT_FALSE(note::readWhole(fakeRead, &shortRead, shortRead.data.size(), buf, sizeof(buf)));

  FakeRead tooBig{std::string(64, 'x')};
  EXPECT_FALSE(note::readWhole(fakeRead, &tooBig, tooBig.data.size(), buf, sizeof(buf)));
}

// --- Slice B: wrap by glyph width, incremental re-wrap, word count ---

namespace {
// Fake font: 'W' and 'M' are 3 units wide, ' ' 1, every other character 2 (multi-byte ones too).
int32_t fakeAdvance(void*, uint32_t cp) {
  if (cp == 'W' || cp == 'M') return 3;
  if (cp == ' ') return 1;
  return 2;
}

std::vector<int> lineStarts(const NoteEditor& ed) {
  std::vector<int> v;
  for (int i = 0; i < ed.lineCount(); ++i) v.push_back(ed.lineStart(i));
  return v;
}
}  // namespace

TEST(NoteEditorWrap, WideLettersWrapEarlier) {
  NoteEditor ed;
  ed.setWrapWidth(12, fakeAdvance, nullptr);
  ed.insertText("abcdefgh");  // 2 each: 6 fit in 12
  ASSERT_EQ(ed.lineCount(), 2);
  EXPECT_EQ(ed.lineStart(1), 6);
  NoteEditor wide;
  wide.setWrapWidth(12, fakeAdvance, nullptr);
  wide.insertText("WWWWWWWW");  // 3 each: 4 fit
  ASSERT_EQ(wide.lineCount(), 2);
  EXPECT_EQ(wide.lineStart(1), 4);
}

TEST(NoteEditorWrap, WordWrapByWidthAndMultiByteNeverSplit) {
  NoteEditor ed;
  ed.setWrapWidth(10, fakeAdvance, nullptr);
  ed.insertText("ab cd\xC3\xA9\xC3\xA9");  // "ab " = 5, "cdéé" = 8: the word moves to line 2
  ASSERT_EQ(ed.lineCount(), 2);
  EXPECT_EQ(ed.lineStart(1), 3);
  NoteEditor hard;
  hard.setWrapWidth(5, fakeAdvance, nullptr);
  hard.insertText("\xC3\xA9\xC3\xA9\xC3\xA9");  // é = 2 bytes, 2 units: two per line, break between codepoints
  ASSERT_EQ(hard.lineCount(), 2);
  EXPECT_EQ(hard.lineStart(1), 4);
}

TEST(NoteEditorWrap, CharacterWiderThanTheLineStillAdvances) {
  NoteEditor ed;
  ed.setWrapWidth(2, fakeAdvance, nullptr);
  ed.insertText("WWW");
  EXPECT_EQ(ed.lineCount(), 3);
}

TEST(NoteEditorWrap, IncrementalRewrapMatchesAFullWrap) {
  // Random edits anywhere in a text with paragraphs; after each one the line table must equal a fresh wrap.
  NoteEditor ed;
  ed.setWrapWidth(17, fakeAdvance, nullptr);
  unsigned seed = 12345;
  auto rnd = [&seed](unsigned n) {
    seed = seed * 1103515245u + 12345u;
    return (seed >> 16) % n;
  };
  const char* pieces[] = {"word ", "W", "\n", " ", "M M ", "\xC3\xA9t\xC3\xA9 ", "longwordwithoutspaces", "a"};
  for (int step = 0; step < 600; ++step) {
    const int len = static_cast<int>(ed.length());
    // Move the cursor to a random character boundary.
    ed.moveEnd();
    while (ed.cursorPos() > 0 && static_cast<int>(rnd(4)) != 0) ed.moveLeft();
    if (len > 0 && rnd(3) == 0) {
      ed.backspace();
    } else if (len > 0 && rnd(5) == 0) {
      ed.deleteForward();
    } else {
      ed.insertText(pieces[rnd(sizeof(pieces) / sizeof(pieces[0]))]);
    }
    NoteEditor fresh;
    fresh.setWrapWidth(17, fakeAdvance, nullptr);
    fresh.openNote(ed.buffer(), ed.length());
    ASSERT_EQ(lineStarts(ed), lineStarts(fresh)) << "after step " << step;
  }
}

TEST(NoteEditorCount, EmptyAndSpacesOnly) {
  auto c = NoteEditor::countText("", 0);
  EXPECT_EQ(c.words, 0u);
  EXPECT_EQ(c.chars, 0u);
  c = NoteEditor::countText("   \t ", 5);
  EXPECT_EQ(c.words, 0u);
  EXPECT_EQ(c.chars, 5u);
}

TEST(NoteEditorCount, PunctuationNewlinesAndMultiByte) {
  const char* t =
      "Hello, world! - don't stop.\ne-mail \xE2\x80\x94 \xC3\xBC"
      "ber Stra\xC3\x9F"
      "e";
  // words: Hello, world! don't stop. e-mail über Straße (the lone "-" and the em dash are not words)
  const auto c = NoteEditor::countText(t, std::strlen(t));
  EXPECT_EQ(c.words, 7u);
  // characters: codepoints without the newline: 27 + 6 + 1 + 1 + 1 + 4 + 1 + 6 = 47
  EXPECT_EQ(c.chars, 47u);
  const char* cyr = "\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82 \xD0\xBC\xD0\xB8\xD1\x80";  // Привет мир
  const auto d = NoteEditor::countText(cyr, std::strlen(cyr));
  EXPECT_EQ(d.words, 2u);
  EXPECT_EQ(d.chars, 10u);
  NoteEditor ed;
  ed.insertText("one two\n\nthree");
  EXPECT_EQ(ed.counts().words, 3u);
  EXPECT_EQ(ed.counts().chars, 12u);
}

TEST(NoteEditorWrap, JoiningAndSplittingLongParagraphsMatchesAFullWrap) {
  // Joining two paragraphs re-flows more than 64 lines (the incremental limit): the full re-wrap fallback.
  std::string text = "short first paragraph\n";
  for (int i = 0; i < 300; ++i) text += (i % 7 == 0) ? "WWWW " : "word ";
  NoteEditor ed;
  ed.setWrapWidth(23, fakeAdvance, nullptr);
  ed.openNote(text.data(), text.size());
  const auto check = [&ed](const char* what) {
    NoteEditor fresh;
    fresh.setWrapWidth(23, fakeAdvance, nullptr);
    fresh.openNote(ed.buffer(), ed.length());
    ASSERT_EQ(lineStarts(ed), lineStarts(fresh)) << what;
  };
  ed.moveEnd();
  for (int i = 0; i < ed.lineCount(); ++i) ed.moveUp();
  ed.moveEnd();
  ed.moveRight();  // start of the long paragraph
  ed.backspace();  // join
  check("join");
  ed.newline();  // split again
  check("split");
  ed.insertText("x");  // a short edit at the head of a long paragraph
  check("insert");
}
