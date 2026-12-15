#include <gtest/gtest.h>

#include <string>

#include "AttributeValueCap.h"

namespace {
// Feeds `input` in reads of `chunk` bytes, as the chapter parser does, and returns what expat would see.
std::string filtered(const std::string& input, const size_t chunk, uint32_t* dropped = nullptr) {
  AttributeValueCap cap;
  std::string out;
  for (size_t at = 0; at < input.size(); at += chunk) {
    std::string piece = input.substr(at, chunk);
    piece.resize(cap.filter(piece.data(), piece.size()));
    out += piece;
  }
  if (dropped) *dropped = cap.droppedBytes();
  return out;
}
}  // namespace

TEST(AttributeValueCap, LeavesOrdinaryMarkupUnchanged) {
  const std::string page =
      "<?xml version=\"1.0\"?><!-- don't touch --><p class='x' id=y>It's \"quoted\" & a > b</p>"
      "<img src=\"a.jpg\" alt='Fred&apos;s'/>";
  for (const size_t chunk : {1U, 7U, 1024U}) EXPECT_EQ(filtered(page, chunk), page) << chunk;
}

TEST(AttributeValueCap, CutsALongInlineImageToTheLimitAndKeepsTheTagWellFormed) {
  const std::string value = "data:image/jpeg;base64," + std::string(61304, 'A');  // 61,327-byte value
  const std::string page = "<svg><image width=\"933\" href=\"" + value + "\" height = '10'/></svg><p>after</p>";
  for (const size_t chunk : {1024U, 333U}) {
    uint32_t dropped = 0;
    const std::string out = filtered(page, chunk, &dropped);
    const std::string expected = "<svg><image width=\"933\" href=\"" +
                                 value.substr(0, AttributeValueCap::kMaxValueBytes) +
                                 "\" height = '10'/></svg><p>after</p>";
    EXPECT_EQ(out, expected) << chunk;
    EXPECT_EQ(dropped, value.size() - AttributeValueCap::kMaxValueBytes);
  }
}

TEST(AttributeValueCap, ValuesAtTheLimitAreKept) {
  const std::string page = "<a title='" + std::string(AttributeValueCap::kMaxValueBytes, 'x') + "'>t</a>";
  EXPECT_EQ(filtered(page, 100), page);
}

// A cut inside a UTF-8 character or an entity would leave invalid XML, and expat would stop the chapter there.
TEST(AttributeValueCap, CutFinishesTheCharacterOrEntityItFallsIn) {
  const std::string han = "\xe6\xbc\xa2";  // 3-byte character straddling the limit
  const std::string head(AttributeValueCap::kMaxValueBytes - 1, 'x');
  for (const std::string& token : {han, std::string("&quot;")}) {
    const std::string page = "<img alt=\"" + head + token + std::string(500, 'y') + "\"/><p>after</p>";
    for (const size_t chunk : {1U, 100U, 4096U}) {
      EXPECT_EQ(filtered(page, chunk), "<img alt=\"" + head + token + "\"/><p>after</p>") << chunk;
    }
  }
}
