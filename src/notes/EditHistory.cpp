#include "notes/EditHistory.h"

#include <cstring>
#include <new>

#include "Logging.h"

namespace {
// One UTF-8 character that is not a newline or a Tab: the only edits that group.
bool oneChar(const char* text, const int len) {
  if (!text || len < 1 || text[0] == '\n' || text[0] == '\t') return false;
  const auto c = static_cast<unsigned char>(text[0]);
  const int charLen = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : 4;
  return charLen == len;
}
}  // namespace

bool EditHistory::allocate(const size_t capacity) {
  buf_.reset(new (std::nothrow) char[capacity]);
  if (!buf_) {
    LOG_ERR("NOTES", "Cannot allocate the %u byte undo history; undo is off", static_cast<unsigned>(capacity));
    cap_ = 0;
    return false;
  }
  cap_ = capacity;
  clear();
  return true;
}

void EditHistory::clear() {
  top_ = 0;
  end_ = 0;
  grouping_ = false;
}

EditHistory::Header EditHistory::headerAt(const size_t off) const {
  Header h;
  std::memcpy(&h, &buf_[off], sizeof(h));  // steps are byte-packed: no aligned access
  return h;
}

void EditHistory::writeHeader(const size_t off, const Header& h) { std::memcpy(&buf_[off], &h, sizeof(h)); }

size_t EditHistory::stepSize(const size_t off) const {
  const Header h = headerAt(off);
  return kHeaderBytes + h.removedLen + h.insertedLen;
}

size_t EditHistory::lastStep() const {
  size_t off = 0;
  while (off + stepSize(off) < top_) off += stepSize(off);
  return off;
}

int EditHistory::stepCount() const {
  int n = 0;
  for (size_t off = 0; off < end_; off += stepSize(off)) n++;
  return n;
}

bool EditHistory::dropOldest() {
  if (end_ == 0) return false;
  const size_t size = stepSize(0);
  std::memmove(buf_.get(), &buf_[size], end_ - size);
  end_ -= size;
  top_ = top_ >= size ? top_ - size : 0;
  return true;
}

bool EditHistory::tryExtend(const int at, const char* removed, const int removedLen, const char* inserted,
                            const int insertedLen) {
  const int added = removedLen + insertedLen;
  // Room first: older steps go, never the one being extended.
  while (cap_ - end_ < static_cast<size_t>(added) && lastStep() > 0) dropOldest();
  if (cap_ - end_ < static_cast<size_t>(added)) return false;
  const size_t off = lastStep();
  Header h = headerAt(off);
  char* removedBytes = &buf_[off + kHeaderBytes];
  char* insertedBytes = removedBytes + h.removedLen;
  if (insertedLen > 0) {
    // Typing right after the step's text; a letter after a space starts the next word.
    if (h.removedLen != 0 || h.insertedLen == 0 || h.at + h.insertedLen != at) return false;
    if (insertedBytes[h.insertedLen - 1] == ' ' && inserted[0] != ' ') return false;
    std::memcpy(insertedBytes + h.insertedLen, inserted, static_cast<size_t>(insertedLen));
    h.insertedLen = static_cast<uint16_t>(h.insertedLen + insertedLen);
  } else if (h.insertedLen == 0 && h.cursorBefore == h.at + h.removedLen && at + removedLen == h.at) {
    // Backspace run: the step's text grows at its front; a space before a word ends the step.
    if (removed[0] == ' ' && removedBytes[0] != ' ') return false;
    std::memmove(removedBytes + removedLen, removedBytes, h.removedLen);
    std::memcpy(removedBytes, removed, static_cast<size_t>(removedLen));
    h.at = static_cast<uint16_t>(at);
    h.removedLen = static_cast<uint16_t>(h.removedLen + removedLen);
  } else if (h.insertedLen == 0 && h.cursorBefore == h.at && at == h.at) {
    // Delete run: the step's text grows at its end; a letter after a space ends the step.
    if (removedBytes[h.removedLen - 1] == ' ' && removed[0] != ' ') return false;
    std::memcpy(removedBytes + h.removedLen, removed, static_cast<size_t>(removedLen));
    h.removedLen = static_cast<uint16_t>(h.removedLen + removedLen);
  } else {
    return false;
  }
  writeHeader(off, h);
  end_ += static_cast<size_t>(added);
  top_ = end_;
  return true;
}

void EditHistory::record(const int at, const char* removed, const int removedLen, const char* inserted,
                         const int insertedLen, const int cursorBefore) {
  if (!buf_) return;
  end_ = top_;  // a new edit ends the redo chain
  const bool groupable =
      (removedLen == 0 && oneChar(inserted, insertedLen)) || (insertedLen == 0 && oneChar(removed, removedLen));
  if (grouping_ && top_ > 0 && groupable && tryExtend(at, removed, removedLen, inserted, insertedLen)) return;
  const size_t need = kHeaderBytes + static_cast<size_t>(removedLen) + static_cast<size_t>(insertedLen);
  if (need > cap_) {
    // Cannot be kept, and older steps no longer match the text without it.
    clear();
    return;
  }
  while (cap_ - end_ < need) dropOldest();
  const Header h{static_cast<uint16_t>(at), static_cast<uint16_t>(removedLen), static_cast<uint16_t>(insertedLen),
                 static_cast<uint16_t>(cursorBefore)};
  writeHeader(end_, h);
  if (removedLen > 0) std::memcpy(&buf_[end_ + kHeaderBytes], removed, static_cast<size_t>(removedLen));
  if (insertedLen > 0) {
    std::memcpy(&buf_[end_ + kHeaderBytes + static_cast<size_t>(removedLen)], inserted,
                static_cast<size_t>(insertedLen));
  }
  end_ += need;
  top_ = end_;
  grouping_ = groupable;
}

bool EditHistory::undo(Change& out) {
  if (!buf_ || top_ == 0) return false;
  const size_t off = lastStep();
  const Header h = headerAt(off);
  out = {h.at, h.insertedLen, &buf_[off + kHeaderBytes], h.removedLen, h.cursorBefore};
  top_ = off;
  grouping_ = false;
  return true;
}

bool EditHistory::redo(Change& out) {
  if (!buf_ || top_ >= end_) return false;
  const Header h = headerAt(top_);
  out = {h.at, h.removedLen, &buf_[top_ + kHeaderBytes + h.removedLen], h.insertedLen, h.at + h.insertedLen};
  top_ += stepSize(top_);
  grouping_ = false;
  return true;
}
