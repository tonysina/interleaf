#include "notes/NoteEditor.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <new>

#include "Logging.h"

NoteEditor::NoteEditor() {
  buffer_.reset(new (std::nothrow) char[kBufferSize]);
  if (!buffer_) {
    LOG_ERR("NOTES", "Cannot allocate the %u byte note buffer", static_cast<unsigned>(kBufferSize));
    return;
  }
  buffer_.get()[0] = '\0';
  lineCap_ = 64;
  lines_.reset(new (std::nothrow) uint16_t[lineCap_]);
  if (!lines_) {
    LOG_ERR("NOTES", "Cannot allocate the note line table");
    buffer_.reset();
    return;
  }
}

NoteEditor::~NoteEditor() = default;

void NoteEditor::clear() {
  textLength_ = 0;
  cursorPos_ = 0;
  buffer_.get()[0] = '\0';
  dirty_ = false;
  paragraphBreakPending_ = false;
  viewportStartLine_ = 0;
  lineBreaksDirty_ = true;
  recalculateLines();
}

void NoteEditor::openNote(const char* data, size_t len) {
  if (len >= kBufferSize) len = kBufferSize - 1;  // defensive; callers refuse 16 KB files
  std::memcpy(buffer_.get(), data, len);
  textLength_ = len;
  buffer_.get()[len] = '\0';
  cursorPos_ = static_cast<int>(len);  // start at the end
  dirty_ = false;
  paragraphBreakPending_ = false;
  viewportStartLine_ = 0;
  lineBreaksDirty_ = true;
  recalculateLines();
  ensureCursorVisible();
}

int NoteEditor::utf8CharLenAt(size_t pos) const {
  if (pos >= textLength_) return 0;
  const unsigned char c = static_cast<unsigned char>(buffer_.get()[pos]);
  int len = 1;
  if (c < 0x80)
    len = 1;
  else if ((c >> 5) == 0x6)
    len = 2;
  else if ((c >> 4) == 0xE)
    len = 3;
  else if ((c >> 3) == 0x1E)
    len = 4;
  return static_cast<int>(std::min<size_t>(static_cast<size_t>(len), textLength_ - pos));
}

int NoteEditor::utf8NextPos(size_t pos) const {
  if (pos >= textLength_) return static_cast<int>(textLength_);
  return static_cast<int>(std::min<size_t>(pos + static_cast<size_t>(utf8CharLenAt(pos)), textLength_));
}

int NoteEditor::utf8PrevPos(size_t pos) const {
  if (pos <= 0) return 0;
  pos--;
  while (pos > 0 && isUtf8Continuation(static_cast<unsigned char>(buffer_.get()[pos]))) pos--;
  return static_cast<int>(pos);
}

int NoteEditor::utf8CountChars(size_t start, size_t end) const {
  start = std::min(start, textLength_);
  end = std::min(end, textLength_);
  int count = 0;
  for (size_t i = start; i < end; i = utf8NextPos(i)) count++;
  return count;
}

// Byte offset of `col` UTF-8 characters into line `line`, clamped to the line.
int NoteEditor::columnByteOffset(int line, int col) const {
  const int ls = lineStart(line);
  const int le = lineEnd(line);
  int pos = ls;
  for (int i = 0; i < col && pos < le; i++) {
    pos = utf8NextPos(static_cast<size_t>(pos));
  }
  return std::min(pos, le);
}

bool NoteEditor::growLineTable() {
  // The buffer can hold kBufferSize - 1 newlines at most, so that is the ceiling.
  if (lineCount_ >= static_cast<int>(kBufferSize) || lineCount_ < lineCap_) return true;
  const int newCap = std::min<int>(lineCap_ * 2, static_cast<int>(kBufferSize));
  auto grown = std::unique_ptr<uint16_t[]>(new (std::nothrow) uint16_t[newCap]);
  if (!grown) {
    LOG_ERR("NOTES", "Note line table out of memory");
    return false;
  }
  std::memcpy(grown.get(), lines_.get(), static_cast<size_t>(lineCount_) * sizeof(uint16_t));
  lines_ = std::move(grown);
  lineCap_ = newCap;
  return true;
}

void NoteEditor::recalculateLines() {
  if (!ready()) return;
  if (lineBreaksDirty_) {
    if (!growLineTable()) {
      // Out of memory for the table: keep what we have; editing still works on
      // the buffer, the display lags until memory frees.
      lineCount_ = 1;
      lines_[0] = 0;
    } else {
      lineCount_ = 1;
      lines_[0] = 0;
      int col = 0;
      int lastSpace = -1;
      for (size_t i = 0; i < textLength_ && lineCount_ < static_cast<int>(kBufferSize);) {
        if (buffer_.get()[i] == '\n') {
          if (growLineTable()) lines_[lineCount_++] = static_cast<uint16_t>(i + 1);
          col = 0;
          lastSpace = -1;
          i++;
          continue;
        }
        const int charEnd = utf8NextPos(i);
        if (buffer_.get()[i] == ' ') lastSpace = static_cast<int>(i);
        col++;
        if (col >= charsPerLine_) {
          int breakPos;
          if (lastSpace > static_cast<int>(lines_[lineCount_ - 1]))
            breakPos = lastSpace + 1;  // word wrap: break after the space
          else
            breakPos = charEnd;  // hard break mid-word, never inside UTF-8
          // A break right before a hard line break, or at the very end of the
          // text, would open an empty line; don't.
          const bool atHardBreak =
              breakPos == charEnd && charEnd < static_cast<int>(textLength_) && buffer_.get()[charEnd] == '\n';
          const bool atEnd = breakPos == charEnd && charEnd >= static_cast<int>(textLength_);
          if ((!atHardBreak && !atEnd) && growLineTable()) lines_[lineCount_++] = static_cast<uint16_t>(breakPos);
          col = utf8CountChars(static_cast<size_t>(breakPos), static_cast<size_t>(charEnd));
          lastSpace = -1;
        }
        i = static_cast<size_t>(charEnd);
      }
    }
    lineBreaksDirty_ = false;
  }

  // Cursor line/col: always recomputed; cheap with the early exit.
  cursorLine_ = 0;
  for (int i = 1; i < lineCount_; i++) {
    if (cursorPos_ >= static_cast<int>(lines_[i]))
      cursorLine_ = i;
    else
      break;
  }
  cursorCol_ = utf8CountChars(static_cast<size_t>(lines_[cursorLine_]), static_cast<size_t>(cursorPos_));
}

void NoteEditor::ensureCursorVisible() {
  if (visibleLines_ <= 0) return;
  if (cursorLine_ < viewportStartLine_) {
    viewportStartLine_ = cursorLine_;
  } else if (cursorLine_ >= viewportStartLine_ + visibleLines_) {
    viewportStartLine_ = cursorLine_ - visibleLines_ + 1;
  }
  viewportStartLine_ = std::clamp(viewportStartLine_, 0, std::max(0, lineCount_ - 1));
}

bool NoteEditor::insertText(const char* utf8) {
  if (!ready() || !utf8 || utf8[0] == '\0') return false;
  const size_t insertLen = std::strlen(utf8);
  if (textLength_ + insertLen >= kBufferSize) return false;  // no room; buffer untouched
  std::memmove(buffer_.get() + cursorPos_ + insertLen, buffer_.get() + cursorPos_, textLength_ - cursorPos_);
  std::memcpy(buffer_.get() + cursorPos_, utf8, insertLen);
  cursorPos_ += static_cast<int>(insertLen);
  textLength_ += insertLen;
  buffer_.get()[textLength_] = '\0';
  if (std::strpbrk(utf8, "\n")) paragraphBreakPending_ = true;
  markChanged();
  recalculateLines();
  ensureCursorVisible();
  return true;
}

bool NoteEditor::insertChar(char c) {
  const char two[2] = {c, '\0'};
  return insertText(two);
}

void NoteEditor::backspace() {
  if (cursorPos_ <= 0 || textLength_ == 0) return;
  const int start = utf8PrevPos(static_cast<size_t>(cursorPos_));
  deleteByteRange(start, cursorPos_);
}

void NoteEditor::deleteForward() {
  if (cursorPos_ >= static_cast<int>(textLength_)) return;
  deleteByteRange(cursorPos_, utf8NextPos(static_cast<size_t>(cursorPos_)));
}

void NoteEditor::deleteByteRange(int start, int end) {
  if (start < 0 || end <= start || start >= static_cast<int>(textLength_)) return;
  end = std::min(end, static_cast<int>(textLength_));
  std::memmove(buffer_.get() + start, buffer_.get() + end, textLength_ - end);
  textLength_ -= static_cast<size_t>(end - start);
  buffer_.get()[textLength_] = '\0';
  cursorPos_ = start;
  markChanged();
  recalculateLines();
  ensureCursorVisible();
}

void NoteEditor::moveLeft() {
  if (cursorPos_ <= 0) return;
  cursorPos_ = utf8PrevPos(static_cast<size_t>(cursorPos_));
  recalculateLines();
  ensureCursorVisible();
}

void NoteEditor::moveRight() {
  if (cursorPos_ >= static_cast<int>(textLength_)) return;
  cursorPos_ = utf8NextPos(static_cast<size_t>(cursorPos_));
  recalculateLines();
  ensureCursorVisible();
}

void NoteEditor::moveUp() {
  if (cursorLine_ <= 0) return;
  cursorPos_ = columnByteOffset(cursorLine_ - 1, cursorCol_);
  recalculateLines();
  ensureCursorVisible();
}

void NoteEditor::moveDown() {
  if (cursorLine_ >= lineCount_ - 1) return;
  cursorPos_ = columnByteOffset(cursorLine_ + 1, cursorCol_);
  recalculateLines();
  ensureCursorVisible();
}

void NoteEditor::moveHome() {
  cursorPos_ = lineStart(cursorLine_);
  recalculateLines();
  ensureCursorVisible();
}

void NoteEditor::moveEnd() {
  cursorPos_ = lineEnd(cursorLine_);
  recalculateLines();
  ensureCursorVisible();
}

int NoteEditor::lineStart(int line) const {
  if (line < 0 || line >= lineCount_) return 0;
  return lines_[line];
}

int NoteEditor::lineEnd(int line) const {
  if (line < 0) return 0;
  if (line >= lineCount_) line = lineCount_ - 1;
  const int start = static_cast<int>(lines_[line]);
  int end = (line + 1 < lineCount_) ? static_cast<int>(lines_[line + 1]) : static_cast<int>(textLength_);
  if (end > start && buffer_.get()[end - 1] == '\n') end--;
  return end;
}

void NoteEditor::setCharsPerLine(int n) {
  n = std::clamp(n, 1, 200);
  if (n == charsPerLine_) return;
  charsPerLine_ = n;
  lineBreaksDirty_ = true;
  recalculateLines();
  ensureCursorVisible();
}

void NoteEditor::setVisibleLines(int n) {
  if (n <= 0) return;
  visibleLines_ = n;
  ensureCursorVisible();
}

void NoteEditor::firstLine(char* out, size_t maxLen) const {
  if (maxLen == 0) return;
  out[0] = '\0';
  if (!ready()) return;
  for (int line = 0; line < lineCount_ && line < 8; line++) {
    int a = lineStart(line);
    int b = lineEnd(line);
    while (a < b && std::isspace(static_cast<unsigned char>(buffer_.get()[a]))) a++;
    while (b > a && std::isspace(static_cast<unsigned char>(buffer_.get()[b - 1]))) b--;
    if (a < b) {
      const int n = std::min(b - a, static_cast<int>(maxLen - 1));
      std::memcpy(out, buffer_.get() + a, static_cast<size_t>(n));
      out[n] = '\0';
      return;
    }
  }
}
