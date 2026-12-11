#include <gtest/gtest.h>

#include <string>

#include "Epub/BookMetadataCache.h"
#include "TocNavParser.h"
#include "TocNcxParser.h"

namespace {
const std::string kBase = "OPS/";
// The book-index reader rejects TOC strings above 16 KB (BookMetadataCache.cpp MAX_BUILD_ENTRY_STRING_BYTES).
constexpr size_t kReaderStringLimit = 16 * 1024;

template <typename Parser>
void parse(Parser& parser, const std::string& xml) {
  ASSERT_TRUE(parser.setup());
  EXPECT_EQ(parser.write(reinterpret_cast<const uint8_t*>(xml.data()), xml.size()), xml.size());
}

// 20 KB of two-byte characters, so the cap lands inside a codepoint.
std::string hugeLabel() {
  std::string label;
  for (int i = 0; i < 10 * 1024; ++i) label += "\xC3\xA9";
  return "A" + label;
}
}  // namespace

TEST(TocNcxParser, CapsHugeLabelSoTheBookIndexStillBuilds) {
  const std::string xml = "<ncx><navMap><navPoint><navLabel><text>" + hugeLabel() +
                          "</text></navLabel><content src=\"a.xhtml\"/></navPoint>"
                          "<navPoint><navLabel><text>Two</text></navLabel><content src=\"b.xhtml\"/></navPoint>"
                          "</navMap></ncx>";
  BookMetadataCache cache;
  TocNcxParser parser(kBase, xml.size(), &cache);
  parse(parser, xml);
  ASSERT_EQ(cache.titles.size(), 2u);
  EXPECT_LE(cache.titles[0].size(), 512u);
  EXPECT_LT(cache.titles[0].size(), kReaderStringLimit);
  EXPECT_EQ(cache.titles[0].size(), 511u);  // the cut half codepoint is dropped
  EXPECT_EQ(cache.titles[0].substr(0, 3), "A\xC3\xA9");
  EXPECT_EQ(cache.titles[1], "Two");
}

TEST(TocNavParser, CapsHugeLabel) {
  const std::string xml = "<html><body><nav epub:type=\"toc\"><ol><li><a href=\"a.xhtml\">" + hugeLabel() +
                          "</a></li><li><a href=\"b.xhtml\">Two</a></li></ol></nav></body></html>";
  BookMetadataCache cache;
  TocNavParser parser(kBase, xml.size(), &cache);
  parse(parser, xml);
  ASSERT_EQ(cache.titles.size(), 2u);
  EXPECT_EQ(cache.titles[0].size(), 511u);
  EXPECT_EQ(cache.titles[1], "Two");
}
