#include "ReleaseNotes.h"

const ReleaseNoteItem RELEASE_NOTES[] = {
    {StrId::STR_NOTES_IL_WAKE_TITLE, StrId::STR_NOTES_IL_WAKE_BODY, nullptr, 0, nullptr},
    {StrId::STR_NOTES_IL_CARD_TITLE, StrId::STR_NOTES_IL_CARD_BODY, nullptr, 0, nullptr},
    {StrId::STR_NOTES_IL_PLACE_TITLE, StrId::STR_NOTES_IL_PLACE_BODY, nullptr, 0, nullptr},
    {StrId::STR_NOTES_IL_TEXT_TITLE, StrId::STR_NOTES_IL_TEXT_BODY, nullptr, 0, nullptr},
};
const size_t RELEASE_NOTES_COUNT = sizeof(RELEASE_NOTES) / sizeof(RELEASE_NOTES[0]);
