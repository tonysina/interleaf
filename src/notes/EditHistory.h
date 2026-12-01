#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>

// Undo/redo for the notes editor (idea from MicroSlate's edit_history, own code). No display or SD code, so host
// tests drive it.
//
// Each step is one replacement: at byte `at`, `removed` became `inserted`, with the cursor where it was before.
// Steps sit back to back in one fixed byte buffer: [8 B header][removed bytes][inserted bytes]. Typing is grouped
// into word steps (a word and the spaces after it); Backspace and Delete runs are grouped the same way; a newline,
// a Tab and anything longer than one character are steps of their own. When a step does not fit, the oldest steps
// are dropped. Undone steps stay after `top_` for redo until the next edit.
class EditHistory {
 public:
  static constexpr size_t kHeaderBytes = 8;

  // False (history off: every call is a no-op) when the buffer cannot be allocated.
  bool allocate(size_t capacity);
  bool enabled() const { return buf_ != nullptr; }

  void clear();
  // The next edit starts a new step (cursor moved, undo, find).
  void breakGroup() { grouping_ = false; }

  // Before the editor replaces text[at, at + removedLen) (the bytes `removed`) by `inserted`; cursorBefore is the
  // cursor at that moment.
  void record(int at, const char* removed, int removedLen, const char* inserted, int insertedLen, int cursorBefore);

  // What undo or redo asks the editor to do: replace text[at, at + oldLen) by text (len bytes), then put the
  // cursor at `cursor`. `text` points into the history and stays valid until the next call.
  struct Change {
    int at;
    int oldLen;
    const char* text;
    int len;
    int cursor;
  };
  bool undo(Change& out);
  bool redo(Change& out);
  bool canUndo() const { return top_ > 0; }
  bool canRedo() const { return top_ < end_; }

  size_t usedBytes() const { return end_; }
  size_t capacity() const { return cap_; }
  int stepCount() const;  // done + undone steps

 private:
  struct Header {
    uint16_t at;
    uint16_t removedLen;
    uint16_t insertedLen;
    uint16_t cursorBefore;
  };
  Header headerAt(size_t off) const;
  void writeHeader(size_t off, const Header& h);
  size_t stepSize(size_t off) const;
  size_t lastStep() const;  // start of the step that ends at top_ (top_ > 0)
  bool dropOldest();        // false when nothing is left to drop
  bool tryExtend(int at, const char* removed, int removedLen, const char* inserted, int insertedLen);

  std::unique_ptr<char[]> buf_;
  size_t cap_ = 0;
  size_t top_ = 0;  // end of the done steps
  size_t end_ = 0;  // end of the done and undone steps
  bool grouping_ = false;
};
