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
  // Room for "_99.md" + null, so a collision suffix never cuts the extension.
  const size_t maxBase = maxLen > 12 ? maxLen - 8 : 4;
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
  out[0] = '\0';  // all taken: the caller refuses to save rather than overwrite _99
}

RenameCheck renameTarget(const char* oldName, const char* title, char* out, size_t maxLen) {
  bool hasAlnum = false;
  for (const char* c = title; *c != '\0'; ++c) hasAlnum = hasAlnum || std::isalnum(static_cast<unsigned char>(*c));
  if (!hasAlnum) return RenameCheck::Empty;
  // Big enough that baseToFilename never cuts the base: a long title must be refused, not shortened.
  char name[256];
  if (std::strlen(title) + 8 >= sizeof(name)) return RenameCheck::TooLong;
  baseToFilename(title, name, sizeof(name));
  *std::strrchr(name, '.') = '\0';  // drop the ".md" baseToFilename adds
  const char* dot = std::strrchr(oldName, '.');
  const char* ext = dot ? dot : ".md";
  const size_t len = std::strlen(name) + std::strlen(ext);
  if (len >= static_cast<size_t>(kMaxFileNameLen) || len >= maxLen) return RenameCheck::TooLong;
  std::snprintf(out, maxLen, "%s%s", name, ext);
  return RenameCheck::Ok;
}

bool backupTarget(const char* name, char* out, size_t maxLen) {
  if (!name || !hasSuffix(name, ".bak")) return false;
  const size_t len = std::strlen(name) - 4;
  if (len >= maxLen) return false;
  std::memcpy(out, name, len);
  out[len] = '\0';
  return filenameVisible(out);
}

bool addNewest(ListEntry* list, int& count, int cap, const char* name, uint32_t modTime) {
  if (std::strlen(name) >= sizeof(list[0].filename)) return false;
  if (count == cap && (cap == 0 || modTime <= list[cap - 1].modTime)) return true;  // older than all kept
  int i = count < cap ? count++ : cap - 1;
  for (; i > 0 && list[i - 1].modTime < modTime; --i) list[i] = list[i - 1];
  std::strcpy(list[i].filename, name);
  list[i].modTime = modTime;
  return true;
}

bool readWhole(ReadFn read, void* ctx, size_t fileSize, char* buf, size_t cap) {
  if (fileSize >= cap) return false;
  size_t total = 0;
  while (total < fileSize) {
    const int n = read(ctx, buf + total, fileSize - total);
    if (n <= 0) return false;
    total += static_cast<size_t>(n);
  }
  buf[total] = '\0';
  return true;
}

}  // namespace note
