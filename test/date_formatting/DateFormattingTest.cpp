#include <DateFormatting.h>
#include <I18n.h>

#include <cassert>
#include <cstring>

int main() {
  char date[32];
  assert(formatDateParts(date, sizeof(date), 2026, 10, 3, 0));
  assert(std::strcmp(date, "Oct 03, 2026") == 0);
  assert(formatDateParts(date, sizeof(date), 2026, 2, 3, 4, '-'));
  assert(std::strcmp(date, "2026-02-03") == 0);
  assert(formatDateParts(date, sizeof(date), 2026, 2, 3, 3, '.'));
  assert(std::strcmp(date, "03.02.2026") == 0);
  assert(!formatDateParts(date, 4, 2026, 2, 3, 7));
  assert(!formatDateParts(date, sizeof(date), 2026, 0, 3, 0));
  assert(!formatDateParts(date, sizeof(date), 2026, 13, 3, 0));
  for (unsigned month = 1; month <= 12; ++month) {
    for (unsigned format = 0; format <= 8; ++format) {
      assert(formatDateParts(date, sizeof(date), 2026, month, 28, format));
      assert(std::strstr(date, "???") == nullptr);
    }
  }
}
