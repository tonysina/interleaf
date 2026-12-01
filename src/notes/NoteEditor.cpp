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
  lines_[0] = 0;
  lineCount_ = 1;
  history_.allocate(kUndoBytes);  // optional: the editor works without undo (logged)
}

NoteEditor::~NoteEditor() = default;

void NoteEditor::clear() {
  textLength_ = 0;
  cursorPos_ = 0;
  buffer_.get()[0] = '\0';
  dirty_ = false;
  paragraphBreakPending_ = false;
  viewportStartLine_ = 0;
  history_.clear();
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
  history_.clear();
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
  if (pos == 0) return 0;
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

bool NoteEditor::ensureLineCapacity(const int needed) {
  // The buffer holds at most kBufferSize - 1 characters, so kBufferSize line starts is the ceiling.
  if (needed <= lineCap_) return true;
  if (needed > static_cast<int>(kBufferSize)) return false;
  int newCap = lineCap_;
  while (newCap < needed) newCap = std::min<int>(newCap * 2, static_cast<int>(kBufferSize));
  auto grown = std::unique_ptr<uint16_t[]>(new (std::nothrow) uint16_t[newCap]);
  if (!grown) {
    LOG_ERR("NOTES", "Note line table out of memory (%d lines)", newCap);
    return false;
  }
  std::memcpy(grown.get(), lines_.get(), static_cast<size_t>(lineCount_) * sizeof(uint16_t));
  lines_ = std::move(grown);
  lineCap_ = newCap;
  return true;
}

int32_t NoteEditor::advanceAt(const int pos) const {
  if (!advance_) return 1;
  const auto* p = reinterpret_cast<const unsigned char*>(buffer_.get()) + pos;
  const int len = utf8CharLenAt(static_cast<size_t>(pos));
  uint32_t cp = p[0];
  if (len == 2)
    cp = ((p[0] & 0x1Fu) << 6) | (p[1] & 0x3Fu);
  else if (len == 3)
    cp = ((p[0] & 0x0Fu) << 12) | ((p[1] & 0x3Fu) << 6) | (p[2] & 0x3Fu);
  else if (len == 4)
    cp = ((p[0] & 0x07u) << 18) | ((p[1] & 0x3Fu) << 12) | ((p[2] & 0x3Fu) << 6) | (p[3] & 0x3Fu);
  return advance_(advanceCtx_, cp);
}

void NoteEditor::wrapFrom(const int from, const EmitFn emit, void* ctx) const {
  const char* buf = buffer_.get();
  const int end = static_cast<int>(textLength_);
  int lineStartPos = from;
  int lastSpace = -1;
  int32_t width = 0;
  for (int i = from; i < end;) {
    if (buf[i] == '\n') {
      if (!emit(ctx, i + 1)) return;
      lineStartPos = i + 1;
      lastSpace = -1;
      width = 0;
      i++;
      continue;
    }
    const int32_t adv = advanceAt(i);
    // The character does not fit: break before it. A line always takes at least one character.
    if (width + adv > wrapWidth_ && i > lineStartPos) {
      // Word wrap after the last space of the line (not a leading one); else a hard break mid-word.
      const int breakPos = lastSpace > lineStartPos ? lastSpace + 1 : i;
      if (!emit(ctx, breakPos)) return;
      lineStartPos = breakPos;
      lastSpace = -1;
      width = 0;
      for (int k = breakPos; k < i; k = utf8NextPos(static_cast<size_t>(k))) width += advanceAt(k);  // carried word
    }
    width += adv;
    if (buf[i] == ' ') lastSpace = i;
    i = utf8NextPos(static_cast<size_t>(i));
  }
}

void NoteEditor::recalculateLines() {
  if (!ready()) return;
  struct Fill {
    uint16_t* out;
    int n;
  };
  Fill count{nullptr, 0};
  const auto emit = [](void* c, const int start) {
    auto* f = static_cast<Fill*>(c);
    if (f->out) f->out[f->n] = static_cast<uint16_t>(start);
    f->n++;
    return true;
  };
  wrapFrom(0, emit, &count);
  if (!ensureLineCapacity(count.n + 1)) {
    // Out of memory for the table: editing still works on the buffer, the display lags until memory frees.
    lineCount_ = 1;
    lines_[0] = 0;
  } else {
    Fill fill{&lines_[1], 0};
    wrapFrom(0, emit, &fill);
    lines_[0] = 0;
    lineCount_ = 1 + fill.n;
  }
  updateCursor();
}

void NoteEditor::rewrapEdit(const int pos, const int inserted, const int removed) {
  // Re-wrap from the line before the edited one (a shorter first word may now fit there) until a new line
  // start meets an old one moved by the edit: from that start on, the old wrap holds. Typing re-measures a
  // line or two, not the paragraph. A change of more than kNewStarts line starts (joining two long paragraphs)
  // re-wraps everything.
  constexpr int kNewStarts = 64;
  struct Splice {
    const uint16_t* old;
    int oldCount;
    int j;           // old line scanned for a match
    int editEndNew;  // new starts from here on may meet an old one
    int delta;
    int matched;  // old index of the meeting start, -1 = none yet
    bool overflow;
    int n;
    uint16_t starts[kNewStarts];  // 128 B on the stack
  };
  const uint16_t* lines = lines_.get();
  const int edited =
      static_cast<int>(std::upper_bound(lines, lines + lineCount_, static_cast<uint16_t>(pos)) - lines) - 1;
  const int first = std::max(0, edited - 1);
  Splice sp{lines, lineCount_, first + 1, pos + inserted, inserted - removed, -1, false, 0, {}};
  wrapFrom(
      lines[first],
      [](void* c, const int start) {
        auto* s = static_cast<Splice*>(c);
        if (start >= s->editEndNew) {
          const int oldStart = start - s->delta;
          while (s->j < s->oldCount && s->old[s->j] < oldStart) s->j++;
          if (s->j < s->oldCount && s->old[s->j] == oldStart) {
            s->matched = s->j;
            return false;
          }
        }
        if (s->n == kNewStarts) {
          s->overflow = true;
          return false;
        }
        s->starts[s->n++] = static_cast<uint16_t>(start);
        return true;
      },
      &sp);
  if (sp.overflow) {
    recalculateLines();
    return;
  }
  const int keepFrom = sp.matched >= 0 ? sp.matched : lineCount_;  // old lines kept (moved by delta)
  const int tail = lineCount_ - keepFrom;
  const int total = first + 1 + sp.n + tail;
  if (!ensureLineCapacity(total)) {
    lineCount_ = 1;
    lines_[0] = 0;
    updateCursor();
    return;
  }
  uint16_t* table = lines_.get();
  std::memmove(table + first + 1 + sp.n, table + keepFrom, static_cast<size_t>(tail) * sizeof(uint16_t));
  std::memcpy(table + first + 1, sp.starts, static_cast<size_t>(sp.n) * sizeof(uint16_t));
  for (int k = first + 1 + sp.n; k < total; ++k) table[k] = static_cast<uint16_t>(table[k] + sp.delta);
  lineCount_ = total;
  updateCursor();
}

void NoteEditor::updateCursor() {
  const uint16_t* lines = lines_.get();
  cursorLine_ =
      static_cast<int>(std::upper_bound(lines, lines + lineCount_, static_cast<uint16_t>(cursorPos_)) - lines) - 1;
  if (cursorLine_ < 0) cursorLine_ = 0;
  cursorCol_ = utf8CountChars(static_cast<size_t>(lines_[cursorLine_]), static_cast<size_t>(cursorPos_));
}

void NoteEditor::ensureCursorVisible() {
  if (visibleLines_ <= 0) return;
  if (viewMode_ == ViewMode::Typewriter) {
    viewportStartLine_ = cursorLine_ - visibleLines_ / 2;
    return;
  }
  if (viewMode_ == ViewMode::Pagination) {
    viewportStartLine_ = cursorLine_ / visibleLines_ * visibleLines_;
    return;
  }
  if (cursorLine_ < viewportStartLine_) {
    viewportStartLine_ = cursorLine_;
  } else if (cursorLine_ >= viewportStartLine_ + visibleLines_) {
    viewportStartLine_ = cursorLine_ - visibleLines_ + 1;
  }
  // No empty screen below the last line when there is text above it (after a font size change, a delete).
  viewportStartLine_ = std::clamp(viewportStartLine_, 0, std::max(0, lineCount_ - visibleLines_));
}

bool NoteEditor::insertText(const char* utf8) {
  if (!ready() || !utf8 || utf8[0] == '\0') return false;
  const size_t insertLen = std::strlen(utf8);
  if (textLength_ + insertLen >= kBufferSize) return false;  // no room; buffer untouched
  history_.record(cursorPos_, nullptr, 0, utf8, static_cast<int>(insertLen), cursorPos_);
  std::memmove(&buffer_[cursorPos_] + insertLen, &buffer_[cursorPos_], textLength_ - cursorPos_);
  std::memcpy(&buffer_[cursorPos_], utf8, insertLen);
  cursorPos_ += static_cast<int>(insertLen);
  textLength_ += insertLen;
  buffer_.get()[textLength_] = '\0';
  if (std::strpbrk(utf8, "\n")) paragraphBreakPending_ = true;
  dirty_ = true;
  rewrapEdit(cursorPos_ - static_cast<int>(insertLen), static_cast<int>(insertLen), 0);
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
  history_.record(start, &buffer_[start], end - start, nullptr, 0, cursorPos_);
  std::memmove(&buffer_[start], &buffer_[end], textLength_ - end);
  textLength_ -= static_cast<size_t>(end - start);
  buffer_.get()[textLength_] = '\0';
  cursorPos_ = start;
  dirty_ = true;
  rewrapEdit(start, 0, end - start);
  ensureCursorVisible();
}

void NoteEditor::moveLeft() {
  if (cursorPos_ <= 0) return;
  cursorPos_ = utf8PrevPos(static_cast<size_t>(cursorPos_));
  history_.breakGroup();
  updateCursor();
  ensureCursorVisible();
}

void NoteEditor::moveRight() {
  if (cursorPos_ >= static_cast<int>(textLength_)) return;
  cursorPos_ = utf8NextPos(static_cast<size_t>(cursorPos_));
  history_.breakGroup();
  updateCursor();
  ensureCursorVisible();
}

void NoteEditor::moveUp() {
  if (cursorLine_ <= 0) return;
  cursorPos_ = columnByteOffset(cursorLine_ - 1, cursorCol_);
  history_.breakGroup();
  updateCursor();
  ensureCursorVisible();
}

void NoteEditor::moveDown() {
  if (cursorLine_ >= lineCount_ - 1) return;
  cursorPos_ = columnByteOffset(cursorLine_ + 1, cursorCol_);
  history_.breakGroup();
  updateCursor();
  ensureCursorVisible();
}

void NoteEditor::moveHome() {
  cursorPos_ = lineStart(cursorLine_);
  history_.breakGroup();
  updateCursor();
  ensureCursorVisible();
}

void NoteEditor::moveEnd() {
  cursorPos_ = lineEnd(cursorLine_);
  history_.breakGroup();
  updateCursor();
  ensureCursorVisible();
}

void NoteEditor::setCursor(int pos) {
  pos = std::clamp(pos, 0, static_cast<int>(textLength_));
  while (pos > 0 && pos < static_cast<int>(textLength_) &&
         isUtf8Continuation(static_cast<unsigned char>(buffer_.get()[pos]))) {
    pos--;
  }
  cursorPos_ = pos;
  history_.breakGroup();
  updateCursor();
  ensureCursorVisible();
}

bool NoteEditor::applyChange(const EditHistory::Change& change) {
  const int at = change.at;
  const int oldLen = change.oldLen;
  if (at < 0 || oldLen < 0 || at + oldLen > static_cast<int>(textLength_) ||
      textLength_ - static_cast<size_t>(oldLen) + static_cast<size_t>(change.len) >= kBufferSize) {
    LOG_ERR("NOTES", "Undo step does not match the text (at %d, %d -> %d bytes); history cleared", at, oldLen,
            change.len);
    history_.clear();
    return false;
  }
  char* buf = buffer_.get();
  std::memmove(buf + at + change.len, buf + at + oldLen, textLength_ - static_cast<size_t>(at + oldLen));
  std::memcpy(buf + at, change.text, static_cast<size_t>(change.len));
  textLength_ = textLength_ - static_cast<size_t>(oldLen) + static_cast<size_t>(change.len);
  buf[textLength_] = '\0';
  cursorPos_ = std::clamp(change.cursor, 0, static_cast<int>(textLength_));
  dirty_ = true;
  rewrapEdit(at, change.len, oldLen);
  ensureCursorVisible();
  return true;
}

bool NoteEditor::undo() {
  EditHistory::Change change{};
  return ready() && history_.undo(change) && applyChange(change);
}

bool NoteEditor::redo() {
  EditHistory::Change change{};
  return ready() && history_.redo(change) && applyChange(change);
}

int NoteEditor::find(const char* text, const size_t len, const char* query, size_t from) {
  const size_t qlen = query ? std::strlen(query) : 0;
  if (qlen == 0 || qlen > len) return -1;
  const size_t last = len - qlen;  // last possible match start
  if (from > last) from = 0;
  const auto matchesAt = [&](const size_t pos) {
    for (size_t k = 0; k < qlen; ++k) {
      if (std::tolower(static_cast<unsigned char>(text[pos + k])) != std::tolower(static_cast<unsigned char>(query[k])))
        return false;
    }
    return true;
  };
  for (size_t pos = from; pos <= last; ++pos)
    if (matchesAt(pos)) return static_cast<int>(pos);
  for (size_t pos = 0; pos < from; ++pos)
    if (matchesAt(pos)) return static_cast<int>(pos);
  return -1;
}

void NoteEditor::setViewMode(const ViewMode mode) {
  viewMode_ = mode;
  // Back to Normal: start from a valid, non-negative viewport around the cursor.
  viewportStartLine_ = std::clamp(viewportStartLine_, 0, std::max(0, lineCount_ - 1));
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

void NoteEditor::setWrapWidth(const int32_t maxWidth, const AdvanceFn advance, void* ctx) {
  wrapWidth_ = std::max<int32_t>(1, maxWidth);
  advance_ = advance;
  advanceCtx_ = ctx;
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
      std::memcpy(out, &buffer_[a], static_cast<size_t>(n));
      out[n] = '\0';
      return;
    }
  }
}

NoteEditor::Counts NoteEditor::counts() const { return ready() ? countText(buffer_.get(), textLength_) : Counts{}; }

NoteEditor::Counts NoteEditor::countText(const char* text, const size_t len) {
  Counts c;
  bool inWord = false;  // inside a run of non-space characters
  bool wordHasAlnum = false;
  const auto* p = reinterpret_cast<const unsigned char*>(text);
  for (size_t i = 0; i < len;) {
    const unsigned char b = p[i];
    uint32_t cp = b;
    size_t n = 1;
    if (b >= 0xF0 && i + 3 < len) {
      cp = ((b & 0x07u) << 18) | ((p[i + 1] & 0x3Fu) << 12) | ((p[i + 2] & 0x3Fu) << 6) | (p[i + 3] & 0x3Fu);
      n = 4;
    } else if (b >= 0xE0 && i + 2 < len) {
      cp = ((b & 0x0Fu) << 12) | ((p[i + 1] & 0x3Fu) << 6) | (p[i + 2] & 0x3Fu);
      n = 3;
    } else if (b >= 0xC0 && i + 1 < len) {
      cp = ((b & 0x1Fu) << 6) | (p[i + 1] & 0x3Fu);
      n = 2;
    }
    i += n;
    const bool space = cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' || cp == 0xA0 ||
                       (cp >= 0x2000 && cp <= 0x200B) || cp == 0x3000;
    if (cp != '\n') c.chars++;
    if (space) {
      if (inWord && wordHasAlnum) c.words++;
      inWord = false;
      wordHasAlnum = false;
      continue;
    }
    inWord = true;
    const bool asciiAlnum = cp < 0x80 && std::isalnum(static_cast<int>(cp));
    // Non-ASCII outside Latin-1 punctuation/symbols (U+0080-U+00BF, U+00D7, U+00F7) and General Punctuation.
    const bool otherLetter = cp > 0xBF && cp != 0xD7 && cp != 0xF7 && !(cp >= 0x2000 && cp <= 0x206F);
    if (asciiAlnum || otherLetter) wordHasAlnum = true;
  }
  if (inWord && wordHasAlnum) c.words++;
  return c;
}
