#pragma once

#include <I18nKeys.h>

#include <cstddef>
#include <cstdint>

// Cadence: a release with changes the reader notices gets new notes (3-5 short items, InterLeaf only), a new
// RELEASE_NOTES_VERSION and a revision bump; a release with only internal fixes leaves this file alone.
// Everyone whose saved revision is lower (including fresh installs) sees What's New once after updating.
// Revision 1 was CrossInk 2.0.0's notes; 2 is InterLeaf's first; 3 is 2026.12.13; 4 is 2026.12.14; 5 is 2026.12.15.
constexpr uint16_t RELEASE_NOTES_REVISION = 5;
// Label shown in the header: the release that introduced these notes (CHANGELOG heading), not the build version,
// so a later release without new notes keeps the label of the notes it shows.
constexpr char RELEASE_NOTES_VERSION[] = "2026.12.15";

constexpr size_t RELEASE_NOTES_MAX_PATH = 5;

struct ReleaseNoteItem {
  StrId title;
  StrId body;           // StrId::_COUNT when the item has no body text
  const StrId* path;    // Menu path shown as a boxed label; nullptr when absent
  uint8_t pathLength;   // Number of StrIds in path
  const char* literal;  // Optional untranslated line (for example a URL)
};

extern const ReleaseNoteItem RELEASE_NOTES[];
extern const size_t RELEASE_NOTES_COUNT;
