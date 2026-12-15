#pragma once

#include <cstddef>
#include <cstdint>

// Cuts attribute values longer than kMaxValueBytes out of chapter XHTML before expat sees it.
// Expat must hold a whole start tag in one buffer and doubles that buffer to fit: a 61 KB inline image
// (`<image href="data:image/jpeg;base64,...">`, Brad Frost's Atomic Design) asks for 64 KB, more than the X3
// ever has free while reading. The reader cannot show data: URIs or inline SVG anyway, so only the tail of
// such values is lost; the tag stays well formed (its closing quote is kept).
// Values are recognised as a quote right after `=` inside a tag, so apostrophes in text and comments do not count.
class AttributeValueCap {
 public:
  static constexpr size_t kMaxValueBytes = 4096;

  // Removes the over-limit bytes from data[0, length) in place; returns the new length. State carries across
  // calls, so a value split over several reads is handled.
  size_t filter(char* data, const size_t length) {
    size_t out = 0;
    for (size_t in = 0; in < length; ++in) {
      const char c = data[in];
      switch (state_) {
        case State::Text:
          if (c == '<') state_ = State::Tag;
          break;
        case State::Tag:
          if (c == '>')
            state_ = State::Text;
          else if (c == '=')
            state_ = State::AfterEquals;
          break;
        case State::AfterEquals:
          if (c == '"' || c == '\'') {
            quote_ = c;
            valueBytes_ = 0;
            pendingContinuation_ = 0;
            inEntity_ = false;
            state_ = State::Value;
          } else if (c != ' ' && c != '\t' && c != '\n' && c != '\r') {
            state_ = c == '>' ? State::Text : State::Tag;  // unquoted value
          }
          break;
        case State::Value:
          if (c == quote_) {
            state_ = State::Tag;
          } else if (++valueBytes_ > kMaxValueBytes && !finishesOpenToken(c)) {
            ++dropped_;
            continue;  // drop this byte
          } else {
            track(c);
          }
          break;
      }
      data[out++] = c;
    }
    return out;
  }

  uint32_t droppedBytes() const { return dropped_; }

 private:
  static constexpr uint8_t kMaxEntityBytes = 32;

  // Past the limit, a byte is kept only to finish the UTF-8 character or entity the cut fell inside: a lone
  // lead byte or a partial `&quot;` before the closing quote makes expat stop the chapter there.
  bool finishesOpenToken(const char c) const {
    const auto u = static_cast<uint8_t>(c);
    return (pendingContinuation_ > 0 && (u & 0xC0) == 0x80) || (inEntity_ && entityBytes_ < kMaxEntityBytes);
  }

  void track(const char c) {
    const auto u = static_cast<uint8_t>(c);
    if ((u & 0xC0) == 0x80) {
      if (pendingContinuation_ > 0) --pendingContinuation_;
    } else {
      pendingContinuation_ = u >= 0xF0 ? 3 : u >= 0xE0 ? 2 : u >= 0xC0 ? 1 : 0;
    }
    if (inEntity_) {
      if (c == ';')
        inEntity_ = false;
      else
        ++entityBytes_;
    } else if (c == '&') {
      inEntity_ = true;
      entityBytes_ = 0;
    }
  }

  enum class State : uint8_t { Text, Tag, AfterEquals, Value };
  State state_ = State::Text;
  char quote_ = '"';
  size_t valueBytes_ = 0;
  uint32_t dropped_ = 0;
  uint8_t pendingContinuation_ = 0;
  uint8_t entityBytes_ = 0;
  bool inEntity_ = false;
};
