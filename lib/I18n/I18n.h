#pragma once

#include <I18nKeys.h>

// The interface is English only: tr() reads the built-in English table in flash.
// Language, LANGUAGE_CODES and LANGUAGE_NAMES stay for keyboard layouts and hyphenation pack names.
class I18n {
 public:
  static I18n& getInstance();
  I18n(const I18n&) = delete;
  I18n& operator=(const I18n&) = delete;

  const char* get(StrId id) const;
  const char* operator[](StrId id) const { return get(id); }
  // shortcut: constant English answers for existing callers; delete them together when those call sites change.
  Language getLanguage() const { return Language::EN; }
  const char* getCode() const { return "EN"; }
  bool isRightToLeft() const { return false; }
  const char* getLanguageName(Language lang) const;
  static Language languageFromCode(const char* code);

 private:
  I18n() = default;
};

#define tr(id) I18n::getInstance().get(StrId::id)
#define I18N I18n::getInstance()
