#include "ReleaseNotes.h"

#include <I18n.h>

#include <cstring>

namespace {
constexpr StrId TRANSFER_PATH[] = {StrId::STR_FILE_TRANSFER};
constexpr StrId SYNC_PATH[] = {StrId::STR_SETTINGS_TITLE, StrId::STR_CAT_SYSTEM, StrId::STR_SYNC_SERVER};
static_assert(sizeof(SYNC_PATH) / sizeof(StrId) <= RELEASE_NOTES_MAX_PATH);
}  // namespace

const ReleaseNoteItem RELEASE_NOTES[] = {
    {StrId::STR_NOTES_IL_NETWORK_TITLE, StrId::STR_NOTES_IL_NETWORK_BODY, TRANSFER_PATH,
     sizeof(TRANSFER_PATH) / sizeof(StrId), nullptr},
    {StrId::STR_NOTES_IL_SYNC_TITLE, StrId::STR_NOTES_IL_SYNC_BODY, SYNC_PATH, sizeof(SYNC_PATH) / sizeof(StrId),
     nullptr},
    {StrId::STR_NOTES_IL_BOOKMARKS_TITLE, StrId::STR_NOTES_IL_BOOKMARKS_BODY, nullptr, 0, nullptr},
    {StrId::STR_NOTES_IL_SAVING_TITLE, StrId::STR_NOTES_IL_SAVING_BODY, nullptr, 0, nullptr},
};
const size_t RELEASE_NOTES_COUNT = sizeof(RELEASE_NOTES) / sizeof(RELEASE_NOTES[0]);

bool releaseNotesNeedLanguageUpdate() {
  for (size_t i = 0; i < RELEASE_NOTES_COUNT; ++i) {
    const ReleaseNoteItem& item = RELEASE_NOTES[i];
    if (!I18N.hasTranslation(item.title)) return true;
    if (item.body != StrId::_COUNT && !I18N.hasTranslation(item.body)) return true;
  }
  return false;
}

bool releaseNotesOfferLanguageUpdate(const char* preferredCode, const char* activeCode, const uint16_t updateTried) {
  if (!preferredCode || !activeCode || updateTried >= RELEASE_NOTES_REVISION) return false;
  if (!std::strcmp(preferredCode, "EN") || !I18n::supportedDownload(preferredCode)) return false;
  return std::strcmp(preferredCode, activeCode) != 0 || releaseNotesNeedLanguageUpdate();
}
