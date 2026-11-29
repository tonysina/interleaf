#pragma once

#include <cstddef>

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

// titleToFilename() plus collision suffixes _2, _3, ... while exists() reports
// the name taken (exists receives the bare filename, not a path).
void deriveUniqueFilename(const char* title, bool (*exists)(const char* filename), char* out, size_t maxLen);

}  // namespace note
