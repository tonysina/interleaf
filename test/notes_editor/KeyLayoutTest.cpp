// Host tests for the notes editor's keyboard layout files (src/notes/KeyLayout).
#include <gtest/gtest.h>

#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

#include "notes/KeyLayout.h"

namespace {

std::unique_ptr<KeyLayout> parse(const std::string& text, size_t piece = 7) {
  auto layout = std::make_unique<KeyLayout>();
  for (size_t i = 0; i < text.size(); i += piece) layout->feed(text.data() + i, std::min(piece, text.size() - i));
  layout->finish();
  return layout;
}

std::string type(const KeyLayout& l, char ch, bool altGr = false, uint8_t keycode = 0, bool shift = false) {
  char scratch[2];
  return l.map(ch, keycode, shift, altGr, scratch);
}

}  // namespace

TEST(KeyLayout, ValidFileRemapsKeysAndKeepsUsForTheRest) {
  const auto l = parse(
      "# German, a few keys\n"
      "name = Deutsch (QWERTZ)\n"
      "short = DE\n"
      "base = us\n"
      "\n"
      "Y = z Z\n"
      "Z = y Y\n"
      "Q = q Q @\n"
      "SEMICOLON = \xC3\xB6 \xC3\x96\n"  // ö Ö
      "MINUS = \xC3\x9F ? \\\\\n"        // ß ? backslash
      "E = e E \xE2\x82\xAC\n"           // € on AltGr (3 bytes)
      "ISO_BACKSLASH = < > |\n");
  EXPECT_STREQ(l->name(), "Deutsch (QWERTZ)");
  EXPECT_STREQ(l->tag(), "DE");
  EXPECT_EQ(l->skippedLines(), 0);
  EXPECT_EQ(type(*l, 'y'), "z");
  EXPECT_EQ(type(*l, 'Y'), "Z");  // Shift (or Caps Lock) arrives as the US capital
  EXPECT_EQ(type(*l, 'z'), "y");
  EXPECT_EQ(type(*l, ';'), "\xC3\xB6");
  EXPECT_EQ(type(*l, ':'), "\xC3\x96");
  EXPECT_EQ(type(*l, '-'), "\xC3\x9F");
  EXPECT_EQ(type(*l, '-', true), "\\");
  EXPECT_EQ(type(*l, 'e', true), "\xE2\x82\xAC");
  EXPECT_EQ(type(*l, 'q', true), "@");
  EXPECT_EQ(type(*l, 'a'), "a");             // not in the file: US
  EXPECT_EQ(type(*l, 'a', true), "a");       // no AltGr character: the plain one
  EXPECT_EQ(type(*l, ' '), " ");             // not a layout key
  EXPECT_EQ(type(*l, 0, false, 0x64), "<");  // ISO key: no US character, found by its HID usage
  EXPECT_EQ(type(*l, 0, false, 0x64, true), ">");
}

TEST(KeyLayout, BadLinesAreSkippedAndTheRestApplies) {
  const auto l = parse(
      "short = UK\n"
      "this line has no equals sign\n"  // 2
      "NOPE = x\n"                      // 3: unknown key
      "A = a A b c d\n"                 // 4: five values
      "B = \\q\n"                       // 5: unknown escape
      "C = abcdefgh\n"                  // 6: too long for one value
      "3 = 3 \xC2\xA3\n"                // £ on Shift+3
      "D =\n"                           // 8: no value
      "base = none\n"                   // 9: base after a key
      "2 = 2 \"\n");
  EXPECT_EQ(l->skippedLines(), 7);
  EXPECT_EQ(l->firstSkippedLine(), 2);
  EXPECT_EQ(type(*l, '#'), "\xC2\xA3");
  EXPECT_EQ(type(*l, '@'), "\"");
  EXPECT_EQ(type(*l, 'a'), "a");  // the bad line left A as US
}

TEST(KeyLayout, EscapesDeadKeysAndBaseNone) {
  const auto l = parse(
      "base = none\n"
      "A = \\u00E9 \\u{1F600} \\s none\n"
      "GRAVE = dead:^ dead:\\u00B4 +caps\n"
      "0x05 = x\r\n"
      "compose ^ = e \xC3\xAA\n");
  EXPECT_EQ(l->skippedLines(), 0);
  EXPECT_EQ(type(*l, 'a'), "\xC3\xA9");          // é
  EXPECT_EQ(type(*l, 'A'), "\xF0\x9F\x98\x80");  // 4-byte codepoint
  EXPECT_EQ(type(*l, 'a', true), " ");
  EXPECT_EQ(type(*l, '`'), "^");  // an accent key types the accent itself
  EXPECT_EQ(type(*l, '~'), "\xC2\xB4");
  EXPECT_EQ(type(*l, 'b'), "x");  // HID code as the key name
  EXPECT_EQ(type(*l, 'c'), "");   // base none: keys not listed type nothing
}

TEST(KeyLayout, TagFallsBackToTheFileName) {
  auto l = parse("name = Mine\nQ = q Q\n");
  l->setFallbackTag("dvorak-ext.txt");
  EXPECT_STREQ(l->tag(), "DVORAK-");  // 7 bytes at most
  auto m = parse("short = FR\n");
  m->setFallbackTag("fr.txt");
  EXPECT_STREQ(m->tag(), "FR");
}

TEST(KeyLayout, OverlongLineIsSkippedWithoutBreakingTheNext) {
  std::string text = "A = " + std::string(300, 'x') + "\nB = q\n";
  const auto l = parse(text, 64);
  EXPECT_EQ(l->skippedLines(), 1);
  EXPECT_EQ(type(*l, 'b'), "q");
}

// The example files shipped in docs/keyboard-layouts parse without a bad line.
TEST(KeyLayout, ShippedExampleFilesParseCleanly) {
  for (const char* file : {"uk.txt", "de.txt"}) {
    const std::string path = std::string(INTERLEAF_REPO_ROOT) + "/docs/keyboard-layouts/" + file;
    FILE* f = std::fopen(path.c_str(), "rb");
    ASSERT_NE(f, nullptr) << path;
    KeyLayout l;
    char buf[100];
    for (size_t n = std::fread(buf, 1, sizeof(buf), f); n > 0; n = std::fread(buf, 1, sizeof(buf), f)) l.feed(buf, n);
    std::fclose(f);
    l.finish();
    EXPECT_EQ(l.skippedLines(), 0) << file << " line " << l.firstSkippedLine();
  }
  KeyLayout de;
  const char* text = "base = us\nY = z Z\nSEMICOLON = \xC3\xB6 \xC3\x96\n";
  de.feed(text, std::strlen(text));
  de.finish();
  char scratch[2];
  EXPECT_STREQ(de.map(';', 0, false, false, scratch), "\xC3\xB6");
}
