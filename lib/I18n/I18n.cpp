#include "I18n.h"

#include <I18nStrings.h>

#include <cstring>

I18n& I18n::getInstance() {
  static I18n instance;
  return instance;
}
const char* I18n::get(StrId id) const {
  const size_t index = static_cast<size_t>(id);
  if (index >= static_cast<size_t>(StrId::_COUNT)) return "???";
  return i18n_strings::STRINGS_EN_DATA + i18n_strings::OFFSETS_EN[index];
}
const char* I18n::getLanguageName(Language lang) const {
  const size_t index = static_cast<size_t>(lang);
  return index < getLanguageCount() ? LANGUAGE_NAMES[index] : "???";
}
Language I18n::languageFromCode(const char* code) {
  if (code)
    for (uint8_t i = 0; i < getLanguageCount(); ++i)
      if (std::strcmp(code, LANGUAGE_CODES[i]) == 0) return static_cast<Language>(i);
  return Language::EN;
}
