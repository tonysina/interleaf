#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>

// Cursor/viewport word-wrap editor core for the notes mode, ported from
// MicroSlate text_editor.cpp without selection, clipboard, find or rename.
// No display and no SD code, so host tests can drive it.
//
// The 16 KB buffer is heap memory for the lifetime of one editor session
// (allocated in the constructor, freed in the destructor). It must never be
// static: a static buffer would cost heap in every mode, reading included.
class NoteEditor {
 public:
  static constexpr size_t kBufferSize = 16384;  // 16 KiB
  static constexpr size_t kMaxFileSize = kBufferSize - 1;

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

  bool isDirty() const { return dirty_; }
  void clearDirty() { dirty_ = false; }
  // Set when a newline was inserted; consumed by the autosave (paragraph-break flush).
  bool hasParagraphBreakPending() const { return paragraphBreakPending_; }
  void clearParagraphBreak() { paragraphBreakPending_ = false; }

  // Wrap at this many (UTF-8) characters per display line.
  void setCharsPerLine(int n);
  int charsPerLine() const { return charsPerLine_; }
  // Visible display lines; keeps the cursor inside the viewport.
  void setVisibleLines(int n);
  int visibleLines() const { return visibleLines_; }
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

 private:
  // UTF-8 helpers (ported from MicroSlate).
  static bool isUtf8Continuation(unsigned char c) { return (c & 0xC0) == 0x80; }
  int utf8CharLenAt(size_t pos) const;
  int utf8NextPos(size_t pos) const;
  int utf8PrevPos(size_t pos) const;
  int utf8CountChars(size_t start, size_t end) const;

  void recalculateLines();  // wrap (when dirty) + cursor line/col
  void ensureCursorVisible();
  bool growLineTable();
  void deleteByteRange(int start, int end);
  int columnByteOffset(int line, int col) const;  // byte offset of `col` chars into the line
  void markChanged() {
    dirty_ = true;
    lineBreaksDirty_ = true;
  }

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
  int charsPerLine_ = 40;
  bool lineBreaksDirty_ = true;
  bool dirty_ = false;
  bool paragraphBreakPending_ = false;
};
