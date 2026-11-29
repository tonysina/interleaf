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
            state_ = State::Value;
          } else if (c != ' ' && c != '\t' && c != '\n' && c != '\r') {
            state_ = c == '>' ? State::Text : State::Tag;  // unquoted value
          }
          break;
        case State::Value:
          if (c == quote_) {
            state_ = State::Tag;
          } else if (++valueBytes_ > kMaxValueBytes) {
            ++dropped_;
            continue;  // drop this byte
          }
          break;
      }
      data[out++] = c;
    }
    return out;
  }

  uint32_t droppedBytes() const { return dropped_; }

 private:
  enum class State : uint8_t { Text, Tag, AfterEquals, Value };
  State state_ = State::Text;
  char quote_ = '"';
  size_t valueBytes_ = 0;
  uint32_t dropped_ = 0;
};
