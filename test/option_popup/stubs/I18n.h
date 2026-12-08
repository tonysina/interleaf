#pragma once

using StrId = int;

constexpr StrId STR_BACK = 1;
constexpr StrId STR_CANCEL = 2;
constexpr StrId STR_SAVE = 3;
constexpr StrId STR_SELECT = 4;
constexpr StrId STR_DIR_UP = 5;
constexpr StrId STR_DIR_DOWN = 6;
constexpr StrId STR_PREVIOUS_VALUE = 7;
constexpr StrId STR_NEXT_VALUE = 8;

class I18nStub {
 public:
  const char* get(StrId) const { return "translated"; }
};

inline I18nStub I18N;

inline const char* tr(const StrId id) {
  if (id == STR_PREVIOUS_VALUE) return "<";
  if (id == STR_NEXT_VALUE) return ">";
  return "translated";
}
