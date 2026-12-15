#include "ReleaseNotes.h"

namespace {
constexpr StrId HOME_PATH[] = {StrId::STR_SETTINGS_TITLE, StrId::STR_CAT_DISPLAY, StrId::STR_HOME_SCREEN};
constexpr StrId DARKNESS_PATH[] = {StrId::STR_SETTINGS_TITLE, StrId::STR_CAT_DISPLAY, StrId::STR_UI_TEXT_DARKNESS};
static_assert(sizeof(HOME_PATH) / sizeof(StrId) <= RELEASE_NOTES_MAX_PATH);
}  // namespace

const ReleaseNoteItem RELEASE_NOTES[] = {
    {StrId::STR_NOTES_IL_HOME_TITLE, StrId::STR_NOTES_IL_HOME_BODY, HOME_PATH, sizeof(HOME_PATH) / sizeof(StrId),
     nullptr},
    {StrId::STR_NOTES_IL_DARKNESS_TITLE, StrId::STR_NOTES_IL_DARKNESS_BODY, DARKNESS_PATH,
     sizeof(DARKNESS_PATH) / sizeof(StrId), nullptr},
    {StrId::STR_NOTES_IL_DICTIONARY_TITLE, StrId::STR_NOTES_IL_DICTIONARY_BODY, nullptr, 0, nullptr},
    {StrId::STR_NOTES_IL_SETTINGS_TITLE, StrId::STR_NOTES_IL_SETTINGS_BODY, nullptr, 0, nullptr},
};
const size_t RELEASE_NOTES_COUNT = sizeof(RELEASE_NOTES) / sizeof(RELEASE_NOTES[0]);
