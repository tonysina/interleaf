#pragma once

#include <cstddef>
#include <cstdint>

// A keyboard layout for the notes editor, loaded from a small text file on the SD card
// (/notes/layouts/<name>.txt; format in docs/keyboard-layouts.md, a subset of MicroSlate's). US is built in and
// needs no KeyLayout at all. Pure code (no SD, no display), so host tests drive the parser.
//
// RAM: one object, about 1.1 KB (49 keys x 4 columns x 5 bytes, plus the name), allocated by the editor while it
// is open and only when a non-US layout is active.
class KeyLayout {
 public:
  static constexpr int kKeyCount = 49;   // letters, digits, the 11 US punctuation keys, HASH and ISO_BACKSLASH
  static constexpr int kColumns = 4;     // normal, Shift, AltGr, Shift+AltGr
  static constexpr int kValueBytes = 4;  // one UTF-8 codepoint (or up to four ASCII characters)
  static constexpr int kLineMax = 160;   // longer lines are skipped

  KeyLayout() { reset(); }

  // Feed the file in pieces of any size, then finish(). Bad lines are skipped and counted; the rest applies.
  void feed(const char* data, size_t len);
  void finish();

  // What a key types: the UTF-8 text to insert, "" for nothing. `ch` is the US character the keyboard reported
  // (after Caps Lock; 0 when it has none), `keycode` its HID usage (0 when unknown), `shift`/`altGr` the held
  // modifiers. Keys the layout does not cover type `ch` (written to `scratch`).
  const char* map(char ch, uint8_t keycode, bool shift, bool altGr, char (&scratch)[2]) const;

  const char* name() const { return name_; }
  const char* tag() const { return tag_; }  // e.g. "DE"; the file name's stem in upper case when the file has none
  int skippedLines() const { return skipped_; }
  int firstSkippedLine() const { return firstSkipped_; }
  // Fills the tag from the file name when the file had no "short =" line.
  void setFallbackTag(const char* fileName);

 private:
  void reset();
  void parseLine(char* line);
  void skip();

  char value_[kKeyCount][kColumns][kValueBytes + 1];
  char name_[32];
  char tag_[8];
  char line_[kLineMax + 1] = {};
  int lineLen_ = 0;
  bool lineTooLong_ = false;
  int lineNo_ = 0;
  int skipped_ = 0;
  int firstSkipped_ = 0;
  bool sawKey_ = false;
};
