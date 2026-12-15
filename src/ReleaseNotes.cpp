#include "ReleaseNotes.h"

const ReleaseNoteItem RELEASE_NOTES[] = {
    {StrId::STR_NOTES_IL_UNDO_TITLE, StrId::STR_NOTES_IL_UNDO_BODY, nullptr, 0, nullptr},
    {StrId::STR_NOTES_IL_CLIPSYNC_TITLE, StrId::STR_NOTES_IL_CLIPSYNC_BODY, nullptr, 0, nullptr},
    {StrId::STR_NOTES_IL_BOOKS_TITLE, StrId::STR_NOTES_IL_BOOKS_BODY, nullptr, 0, nullptr},
    {StrId::STR_NOTES_IL_ACCOUNT_TITLE, StrId::STR_NOTES_IL_ACCOUNT_BODY, nullptr, 0, nullptr},
};
const size_t RELEASE_NOTES_COUNT = sizeof(RELEASE_NOTES) / sizeof(RELEASE_NOTES[0]);
