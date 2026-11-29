#include "notes/NoteFiles.h"

#include <strings.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>

namespace note {
namespace {

bool hasSuffix(const char* name, const char* suffix) {
  const size_t nameLen = std::strlen(name);
  const size_t suffixLen = std::strlen(suffix);
  return nameLen > suffixLen && ::strncasecmp(name + nameLen - suffixLen, suffix, suffixLen) == 0;
}

// MicroSlate's titleToFilename, with .md instead of .txt.
void baseToFilename(const char* title, char* out, size_t maxLen) {
  const size_t maxBase = std::max<size_t>(1, maxLen - 4);  // room for ".md" + null
  size_t j = 0;
  for (size_t i = 0; title[i] != '\0' && j < maxBase; i++) {
    char c = title[i];
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
      out[j++] = c;
    } else if (c == ' ' || c == '_' || c == '-') {
      if (j > 0 && out[j - 1] != '_') out[j++] = '_';
    }
  }
  while (j > 0 && out[j - 1] == '_') j--;
  if (j == 0) {
    std::strncpy(out, "note", maxBase);
    j = 4;
  }
  std::snprintf(out + j, maxLen - j, ".md");
}

}  // namespace

bool filenameVisible(const char* name) {
  if (!name || name[0] == '\0' || name[0] == '.') return false;
  return hasSuffix(name, ".md") || hasSuffix(name, ".txt");
}

void titleToFilename(const char* title, char* out, size_t maxLen) {
  if (maxLen < 6) return;
  baseToFilename(title, out, maxLen);
}

void filenameToTitle(const char* filename, char* out, size_t maxLen) {
  if (maxLen == 0) return;
  out[0] = '\0';
  if (!filename) return;
  size_t j = 0;
  bool capitalizeNext = true;
  for (size_t i = 0; filename[i] != '\0' && filename[i] != '.' && j < maxLen - 1; i++) {
    char c = filename[i];
    if (c == '_') {
      if (j > 0) out[j++] = ' ';
      capitalizeNext = true;
    } else {
      if (capitalizeNext && c >= 'a' && c <= 'z') c = static_cast<char>(c - 32);
      capitalizeNext = false;
      out[j++] = c;
    }
  }
  out[j] = '\0';
  if (j == 0) {
    std::strncpy(out, "Untitled", maxLen - 1);
    out[maxLen - 1] = '\0';
  }
}

void deriveUniqueFilename(const char* title, bool (*exists)(const char* filename), char* out, size_t maxLen) {
  if (maxLen < 6) return;
  baseToFilename(title, out, maxLen);
  if (!exists || !exists(out)) return;

  // Collision: strip ".md" and try <base>_2.md, <base>_3.md, ...
  char* dot = static_cast<char*>(std::strrchr(out, '.'));
  if (dot) *dot = '\0';
  const std::string base(out);  // snprintf must not read the buffer it writes
  int suffix = 2;
  while (suffix <= 99) {
    std::snprintf(out, maxLen, "%s_%d.md", base.c_str(), suffix);
    if (!exists(out)) return;
    suffix++;
  }
}

}  // namespace note
