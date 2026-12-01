#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>

#include "notes/EditHistory.h"

// Cursor/viewport word-wrap editor core for the notes mode, ported from
// MicroSlate text_editor.cpp without selection, clipboard or rename.
// No display and no SD code, so host tests can drive it.
//
// Wrap follows real glyph widths through an advance callback. An edit re-wraps
// only the hard paragraph(s) it touches; the line starts after them shift by the
// edit's length (no re-measure).
//
// The 16 KB buffer is heap memory for the lifetime of one editor session
// (allocated in the constructor, freed in the destructor). It must never be
// static: a static buffer would cost heap in every mode, reading included.
class NoteEditor {
 public:
  static constexpr size_t kBufferSize = 16384;  // 16 KiB
  static constexpr size_t kMaxFileSize = kBufferSize - 1;
  // Undo history (EditHistory): ~150 word steps of typing at ~6 B a word plus an 8 B header.
  static constexpr size_t kUndoBytes = 2048;

  // How the viewport follows the cursor.
  enum class ViewMode : uint8_t {
    Normal,      // scrolls a line at a time when the cursor leaves the screen
    Typewriter,  // the cursor line stays on the middle row; the viewport start may be negative (blank rows above)
    Pagination,  // whole pages of visibleLines(); the view turns a page when the cursor leaves it
  };

  NoteEditor();
  ~NoteEditor();
  NoteEditor(const NoteEditor&) = delete;
  NoteEditor& operator=(const NoteEditor&) = delete;

  // False when the buffers could not be allocated; every other call is a no-op.
  bool ready() const { return buffer_ != nullptr; }

  // New empty note.
  void clear();
  // Load an existing note (must already have been read into data; len < kBufferSize).
  // Cursor goes to the end, scroll follows it.
  void openNote(const char* data, size_t len);

  // Returns false when the insert would not fit (buffer is then untouched).
  bool insertText(const char* utf8);  // sets the paragraph-break flag when the text holds a \n
  bool insertChar(char c);
  bool newline() { return insertText("\n"); }
  void backspace();      // deletes the character before the cursor
  void deleteForward();  // deletes the character at the cursor

  void moveLeft();
  void moveRight();
  void moveUp();
  void moveDown();
  void moveHome();
  void moveEnd();
  void setCursor(int pos);  // byte offset, clamped and moved back to a character start

  // Undo/redo one step (see EditHistory). False when there is none or it no longer fits.
  bool undo();
  bool redo();
  bool undoAvailable() const { return history_.enabled(); }
  const EditHistory& history() const { return history_; }

  // Case-insensitive (ASCII) search for query in text[0, len), from `from` to the end, then from the start
  // (wrap-around). Returns the match's byte offset or -1. No copy of the text.
  static int find(const char* text, size_t len, const char* query, size_t from);

  bool isDirty() const { return dirty_; }
  void clearDirty() { dirty_ = false; }
  // Set when a newline was inserted; consumed by the autosave (paragraph-break flush).
  bool hasParagraphBreakPending() const { return paragraphBreakPending_; }
  void clearParagraphBreak() { paragraphBreakPending_ = false; }

  // Advance of one codepoint, in the caller's units (the editor screen: whole pixels, as drawText advances).
  using AdvanceFn = int32_t (*)(void* ctx, uint32_t codepoint);
  // A display line holds characters while their advances sum to at most maxWidth. A null `advance` counts
  // every character as 1 unit. Re-wraps the whole text (font change, screen setup).
  void setWrapWidth(int32_t maxWidth, AdvanceFn advance, void* ctx);
  // Fixed-width wrap at n characters per line (host tests).
  void setCharsPerLine(int n) { setWrapWidth(n < 1 ? 1 : n, nullptr, nullptr); }
  // Visible display lines; keeps the cursor inside the viewport.
  void setVisibleLines(int n);
  int visibleLines() const { return visibleLines_; }
  void setViewMode(ViewMode mode);
  ViewMode viewMode() const { return viewMode_; }
  // Pagination: the cursor's page (1-based) and the page count.
  int page() const { return visibleLines_ > 0 ? cursorLine_ / visibleLines_ + 1 : 1; }
  int pageCount() const { return visibleLines_ > 0 ? (lineCount_ - 1) / visibleLines_ + 1 : 1; }
  int viewportStartLine() const { return viewportStartLine_; }
  int lineCount() const { return lineCount_; }
  int lineStart(int line) const;  // byte offset of a display line
  int lineEnd(int line) const;    // byte offset just past the line content (no \n)
  int cursorLine() const { return cursorLine_; }
  int cursorPos() const { return cursorPos_; }  // byte offset
  int cursorCol() const { return cursorCol_; }  // UTF-8 chars from the line start
  size_t length() const { return textLength_; }
  const char* buffer() const { return buffer_.get(); }

  // First non-empty line, leading/trailing whitespace trimmed; empty string when
  // the note has none. Used to derive a new note's filename.
  void firstLine(char* out, size_t maxLen) const;

  // Words and characters of the whole note (see countText).
  struct Counts {
    uint32_t words = 0;
    uint32_t chars = 0;
  };
  Counts counts() const;
  // A word is a run of characters between whitespace that holds at least one letter or digit (any non-ASCII
  // codepoint outside the punctuation blocks counts as a letter), so "don't" and "e-mail" are one word and a lone
  // "-" is none. Characters are UTF-8 codepoints, newlines not counted. O(len).
  static Counts countText(const char* text, size_t len);

 private:
  // UTF-8 helpers (ported from MicroSlate).
  static bool isUtf8Continuation(unsigned char c) { return (c & 0xC0) == 0x80; }
  int utf8CharLenAt(size_t pos) const;
  int utf8NextPos(size_t pos) const;
  int utf8PrevPos(size_t pos) const;
  int utf8CountChars(size_t start, size_t end) const;

  void recalculateLines();  // full wrap + cursor line/col
  // Re-wrap after `inserted` bytes replaced `removed` bytes at `pos` (the text is already edited).
  void rewrapEdit(int pos, int inserted, int removed);
  // Calls emit(ctx, start) for each display line start after `from` (a line start), to the end of the text;
  // stops when emit returns false. The one place the wrap rules live.
  using EmitFn = bool (*)(void* ctx, int start);
  void wrapFrom(int from, EmitFn emit, void* ctx) const;
  int32_t advanceAt(int pos) const;
  void updateCursor();  // cursor line/col from cursorPos_
  void ensureCursorVisible();
  // Replace text[at, at + oldLen) by text (len bytes) without recording it; cursor to `cursor`.
  bool applyChange(const EditHistory::Change& change);
  bool ensureLineCapacity(int needed);
  void deleteByteRange(int start, int end);
  int columnByteOffset(int line, int col) const;  // byte offset of `col` chars into the line

  std::unique_ptr<char[]> buffer_;
  size_t textLength_ = 0;
  int cursorPos_ = 0;

  std::unique_ptr<uint16_t[]> lines_;  // display line starts; max lines == kBufferSize
  int lineCap_ = 0;
  int lineCount_ = 0;
  int cursorLine_ = 0;
  int cursorCol_ = 0;
  int viewportStartLine_ = 0;
  int visibleLines_ = 0;
  ViewMode viewMode_ = ViewMode::Normal;
  EditHistory history_;
  int32_t wrapWidth_ = 40;
  AdvanceFn advance_ = nullptr;
  void* advanceCtx_ = nullptr;
  bool dirty_ = false;
  bool paragraphBreakPending_ = false;
};
