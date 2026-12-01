#pragma once

#include <cstddef>
#include <cstdint>

// Filename and list rules for the notes mode (/notes on the SD card).
// Pure functions, so host tests can drive them.
//
// Rules (decided): new notes are .md; existing MicroSlate .txt notes open and
// save in place under their own name; .bak and .tmp sidecars are hidden.
namespace note {

constexpr int kMaxFileNameLen = 48;  // room for "<base>_<n>.md"

// A file belongs in the notes list when it is a visible .md or .txt file.
// Hides .bak/.tmp sidecars and dot files; anything else (README, .bin, ...)
// stays out as well.
bool filenameVisible(const char* name);

// "My First Idea" -> "my_first_idea.md". Lowercase, spaces/underscores/hyphens
// collapse to one '_', every other byte is stripped, trailing '_' removed,
// empty title becomes "note". The caller needs maxLen >= 6.
void titleToFilename(const char* title, char* out, size_t maxLen);

// "my_first_idea.md" -> "My first idea". The extension is dropped, '_' becomes
// a space and words are capitalized; an empty base becomes "Untitled".
void filenameToTitle(const char* filename, char* out, size_t maxLen);

// titleToFilename() plus collision suffixes _2 ... _99 while exists() reports
// the name taken (exists receives the bare filename, not a path). The base is
// capped so "<base>_99.md" still fits. Empty when all 99 names are taken.
void deriveUniqueFilename(const char* title, bool (*exists)(const char* filename), char* out, size_t maxLen);

// The filename a rename to `title` gives the note `oldName`: titleToFilename's rules, but the note keeps its
// extension (.txt stays .txt). Nothing is cut: Empty when the title has no ASCII letter or digit, TooLong when
// the name does not fit kMaxFileNameLen (or maxLen).
enum class RenameCheck : uint8_t { Ok, Empty, TooLong };
RenameCheck renameTarget(const char* oldName, const char* title, char* out, size_t maxLen);

// "name.md.bak" -> "name.md": true when `name` is the .bak sidecar of a visible note.
bool backupTarget(const char* name, char* out, size_t maxLen);

// One row of the notes list (the title is derived from the filename when drawn).
struct ListEntry {
  char filename[kMaxFileNameLen] = {0};
  uint32_t modTime = 0;
};

// Adds a directory entry to `list`, kept newest first and at most `cap` long:
// when full, an entry older than the oldest one kept is dropped. False when the
// name does not fit ListEntry::filename (the caller logs and skips it).
bool addNewest(ListEntry* list, int& count, int cap, const char* name, uint32_t modTime);

// Reads exactly fileSize bytes (fileSize < cap) through `read`, which returns the
// bytes read or -1. NUL-terminates. False on a read error or an early end, so a
// note never opens cut.
using ReadFn = int (*)(void* ctx, char* buf, size_t len);
bool readWhole(ReadFn read, void* ctx, size_t fileSize, char* buf, size_t cap);

}  // namespace note
