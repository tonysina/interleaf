#include "notes/KeyLayout.h"

#include <cctype>
#include <cstdlib>
#include <cstring>

namespace {

struct Key {
  uint8_t usage;     // HID usage (keyboard page)
  const char* name;  // name in the file (letters and digits are their own name)
  char base;         // what it types on US, 0 = nothing
  char shift;
};

// Where each key sits on a US keyboard. static const: lives in flash.
static const Key kKeys[KeyLayout::kKeyCount] = {
    {0x04, "A", 'a', 'A'},          {0x05, "B", 'b', 'B'},
    {0x06, "C", 'c', 'C'},          {0x07, "D", 'd', 'D'},
    {0x08, "E", 'e', 'E'},          {0x09, "F", 'f', 'F'},
    {0x0A, "G", 'g', 'G'},          {0x0B, "H", 'h', 'H'},
    {0x0C, "I", 'i', 'I'},          {0x0D, "J", 'j', 'J'},
    {0x0E, "K", 'k', 'K'},          {0x0F, "L", 'l', 'L'},
    {0x10, "M", 'm', 'M'},          {0x11, "N", 'n', 'N'},
    {0x12, "O", 'o', 'O'},          {0x13, "P", 'p', 'P'},
    {0x14, "Q", 'q', 'Q'},          {0x15, "R", 'r', 'R'},
    {0x16, "S", 's', 'S'},          {0x17, "T", 't', 'T'},
    {0x18, "U", 'u', 'U'},          {0x19, "V", 'v', 'V'},
    {0x1A, "W", 'w', 'W'},          {0x1B, "X", 'x', 'X'},
    {0x1C, "Y", 'y', 'Y'},          {0x1D, "Z", 'z', 'Z'},
    {0x1E, "1", '1', '!'},          {0x1F, "2", '2', '@'},
    {0x20, "3", '3', '#'},          {0x21, "4", '4', '$'},
    {0x22, "5", '5', '%'},          {0x23, "6", '6', '^'},
    {0x24, "7", '7', '&'},          {0x25, "8", '8', '*'},
    {0x26, "9", '9', '('},          {0x27, "0", '0', ')'},
    {0x2D, "MINUS", '-', '_'},      {0x2E, "EQUAL", '=', '+'},
    {0x2F, "LBRACKET", '[', '{'},   {0x30, "RBRACKET", ']', '}'},
    {0x31, "BACKSLASH", '\\', '|'}, {0x32, "HASH", 0, 0},  // the extra key left of Enter on European keyboards
    {0x33, "SEMICOLON", ';', ':'},  {0x34, "APOSTROPHE", '\'', '"'},
    {0x35, "GRAVE", '`', '~'},      {0x36, "COMMA", ',', '<'},
    {0x37, "DOT", '.', '>'},        {0x38, "SLASH", '/', '?'},
    {0x64, "ISO_BACKSLASH", 0, 0},  // the extra key right of left Shift
};

char* trim(char* s) {
  while (*s == ' ' || *s == '\t') s++;
  char* end = s + std::strlen(s);
  while (end > s && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r')) *--end = '\0';
  return s;
}

int keyIndex(const char* name) {
  if (name[0] == '0' && (name[1] == 'x' || name[1] == 'X') && name[2] != '\0') {
    char* end = nullptr;
    const long usage = std::strtol(name + 2, &end, 16);
    if (*end != '\0') return -1;
    for (int i = 0; i < KeyLayout::kKeyCount; ++i)
      if (kKeys[i].usage == usage) return i;
    return -1;
  }
  for (int i = 0; i < KeyLayout::kKeyCount; ++i)
    if (strcasecmp(kKeys[i].name, name) == 0) return i;
  return -1;
}

int appendUtf8(char* out, int len, int cap, uint32_t cp) {
  char tmp[4];
  int n;
  if (cp < 0x80) {
    tmp[0] = static_cast<char>(cp);
    n = 1;
  } else if (cp < 0x800) {
    tmp[0] = static_cast<char>(0xC0 | (cp >> 6));
    tmp[1] = static_cast<char>(0x80 | (cp & 0x3F));
    n = 2;
  } else if (cp < 0x10000) {
    tmp[0] = static_cast<char>(0xE0 | (cp >> 12));
    tmp[1] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    tmp[2] = static_cast<char>(0x80 | (cp & 0x3F));
    n = 3;
  } else if (cp <= 0x10FFFF) {
    tmp[0] = static_cast<char>(0xF0 | (cp >> 18));
    tmp[1] = static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    tmp[2] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    tmp[3] = static_cast<char>(0x80 | (cp & 0x3F));
    n = 4;
  } else {
    return -1;
  }
  if (len + n > cap) return -1;
  std::memcpy(out + len, tmp, static_cast<size_t>(n));
  return len + n;
}

// One value token -> UTF-8 in out (NUL-terminated). False when it is malformed or too long.
bool decodeValue(const char* tok, char (&out)[KeyLayout::kValueBytes + 1]) {
  out[0] = '\0';
  if (std::strcmp(tok, "none") == 0) return true;
  // shortcut: an accent key ("dead:´") types the accent itself, it does not combine with the next letter;
  // upgrade when a layout user needs composed letters.
  if (std::strncmp(tok, "dead:", 5) == 0) tok += 5;
  int len = 0;
  for (const char* p = tok; *p;) {
    if (*p == '\\') {
      uint32_t cp;
      if (p[1] == 's') {
        cp = ' ';
        p += 2;
      } else if (p[1] == '\\') {
        cp = '\\';
        p += 2;
      } else if (p[1] == 'u' && p[2] == '{') {
        char* end = nullptr;
        cp = static_cast<uint32_t>(std::strtoul(p + 3, &end, 16));
        if (end == p + 3 || *end != '}') return false;
        p = end + 1;
      } else if (p[1] == 'u') {
        for (int i = 2; i < 6; ++i)
          if (!std::isxdigit(static_cast<unsigned char>(p[i]))) return false;
        char hex[5] = {p[2], p[3], p[4], p[5], '\0'};
        cp = static_cast<uint32_t>(std::strtoul(hex, nullptr, 16));
        p += 6;
      } else {
        return false;
      }
      if (cp == 0) return false;
      len = appendUtf8(out, len, KeyLayout::kValueBytes, cp);
      if (len < 0) return false;
    } else {
      if (len >= KeyLayout::kValueBytes) return false;
      out[len++] = *p++;  // UTF-8 bytes copy through
    }
  }
  out[len] = '\0';
  return len > 0;
}

}  // namespace

void KeyLayout::reset() {
  for (int i = 0; i < kKeyCount; ++i) {
    for (int c = 0; c < kColumns; ++c) value_[i][c][0] = '\0';
    value_[i][0][0] = kKeys[i].base;
    value_[i][0][1] = '\0';
    value_[i][1][0] = kKeys[i].shift;
    value_[i][1][1] = '\0';
  }
  name_[0] = '\0';
  tag_[0] = '\0';
  lineLen_ = 0;
  lineTooLong_ = false;
  lineNo_ = 0;
  skipped_ = 0;
  firstSkipped_ = 0;
  sawKey_ = false;
}

void KeyLayout::skip() {
  if (skipped_++ == 0) firstSkipped_ = lineNo_;
}

void KeyLayout::feed(const char* data, const size_t len) {
  for (size_t i = 0; i < len; ++i) {
    if (data[i] == '\n') {
      lineNo_++;
      line_[lineLen_] = '\0';
      if (lineTooLong_)
        skip();
      else
        parseLine(line_);
      lineLen_ = 0;
      lineTooLong_ = false;
    } else if (lineLen_ < kLineMax) {
      line_[lineLen_++] = data[i];
    } else {
      lineTooLong_ = true;
    }
  }
}

void KeyLayout::finish() {
  if (lineLen_ > 0 || lineTooLong_) feed("\n", 1);
}

void KeyLayout::parseLine(char* raw) {
  char* line = trim(raw);
  if (line[0] == '\0' || line[0] == '#') return;
  if (strncasecmp(line, "compose ", 8) == 0) return;  // extra accent pairs: accent keys do not combine here
  char* eq = std::strchr(line, '=');
  if (!eq) return skip();
  *eq = '\0';
  const char* key = trim(line);
  char* rest = trim(eq + 1);

  if (strcasecmp(key, "name") == 0) {
    std::strncpy(name_, rest, sizeof(name_) - 1);
    name_[sizeof(name_) - 1] = '\0';
    return;
  }
  if (strcasecmp(key, "short") == 0) {
    if (rest[0] == '\0' || std::strlen(rest) >= sizeof(tag_)) return skip();
    std::strcpy(tag_, rest);
    return;
  }
  if (strcasecmp(key, "base") == 0) {
    if (sawKey_) return skip();  // must come before the keys
    if (strcasecmp(rest, "us") == 0) return;
    if (strcasecmp(rest, "none") != 0) return skip();
    for (auto& k : value_)
      for (auto& v : k) v[0] = '\0';
    return;
  }
  if (strcasecmp(key, "altgr") == 0 || strcasecmp(key, "latin") == 0) return;  // MicroSlate options; not used here

  const int index = keyIndex(key);
  if (index < 0) return skip();
  char values[kColumns][kValueBytes + 1];
  int count = 0;
  for (char* p = rest; *p;) {
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '\0') break;
    char* tok = p;
    while (*p && *p != ' ' && *p != '\t') p++;
    if (*p) *p++ = '\0';
    if (std::strcmp(tok, "+caps") == 0 || std::strcmp(tok, "-caps") == 0) continue;
    if (count == kColumns || !decodeValue(tok, values[count])) return skip();
    count++;
  }
  if (count == 0) return skip();
  sawKey_ = true;
  for (int c = 0; c < count; ++c) std::memcpy(value_[index][c], values[c], sizeof(values[c]));
}

void KeyLayout::setFallbackTag(const char* fileName) {
  if (tag_[0] != '\0') return;
  size_t n = 0;
  for (; fileName[n] && fileName[n] != '.' && n + 1 < sizeof(tag_); ++n)
    tag_[n] = static_cast<char>(std::toupper(static_cast<unsigned char>(fileName[n])));
  tag_[n] = '\0';
}

const char* KeyLayout::map(const char ch, const uint8_t keycode, const bool shift, const bool altGr,
                           char (&scratch)[2]) const {
  int slot = -1;
  bool shifted = shift;
  for (int i = 0; i < kKeyCount && slot < 0; ++i) {
    if (ch != 0 && kKeys[i].base == ch) {
      slot = i;
      shifted = false;
    } else if (ch != 0 && kKeys[i].shift == ch) {
      slot = i;
      shifted = true;
    } else if (ch == 0 && keycode != 0 && kKeys[i].usage == keycode) {
      slot = i;
    }
  }
  if (slot < 0) {
    scratch[0] = ch;
    scratch[1] = '\0';
    return scratch;
  }
  const int col = (shifted ? 1 : 0) + (altGr ? 2 : 0);
  if (value_[slot][col][0] != '\0' || !altGr) return value_[slot][col];
  return value_[slot][col & 1];  // AltGr on a key without an AltGr character types the plain one
}
