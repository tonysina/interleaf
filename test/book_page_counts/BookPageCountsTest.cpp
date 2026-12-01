#include <gtest/gtest.h>

#include <vector>

#include "Epub/BookPageCounts.h"

namespace {

BookPageCounts::Identity identityFor(uint16_t spines, uint32_t font = 7) {
  BookPageCounts::Identity id;
  id.layout = {33, font, 0x1234};
  id.suffixHash = BookPageCounts::hashText("_aa");
  id.bookBytes = 123456;
  id.spineCount = spines;
  return id;
}

// Cumulative inflated bytes for per-spine sizes.
struct Book {
  std::vector<uint32_t> cumulative;
  explicit Book(std::initializer_list<uint32_t> sizes) {
    uint32_t sum = 0;
    for (const auto size : sizes) cumulative.push_back(sum += size);
  }
  auto bytes() const {
    return [this](int spine) { return cumulative[spine]; };
  }
};

TEST(BookPageCounts, EstimatesWithTheDefaultBeforeAnyChapterIsExact) {
  BookPageCounts counts;
  ASSERT_TRUE(counts.reset(identityFor(3)));
  const Book book{0, 1, 8001};
  counts.recompute(0, book.bytes());
  EXPECT_EQ(counts.bytesPerPage(), BookPageCounts::DEFAULT_BYTES_PER_PAGE);
  // 0 bytes: no page; 1 byte: one page; 8,001 bytes at 800 B/page: 11 pages (ceil).
  const auto shown = counts.display(0);
  EXPECT_EQ(shown.total, 12u);
  EXPECT_FALSE(shown.exact);
}

TEST(BookPageCounts, CalibratesFromThisBooksChaptersOfFivePagesOrMore) {
  BookPageCounts counts;
  ASSERT_TRUE(counts.reset(identityFor(4)));
  const Book book{1000, 10000, 5000, 2600};
  counts.setExact(0, 1);   // A cover: 1,000 B on one page would say 1,000 B/page.
  counts.setExact(1, 20);  // 500 B/page.
  counts.recompute(1, book.bytes());
  EXPECT_EQ(counts.bytesPerPage(), 500u);
  EXPECT_EQ(counts.display(0).total, 1u + 20u + 10u + 6u);
  counts.setExact(3, 4);  // Under five pages: counted, not used for the ratio.
  counts.recompute(1, book.bytes());
  EXPECT_EQ(counts.bytesPerPage(), 500u);
  EXPECT_EQ(counts.display(0).total, 1u + 20u + 10u + 4u);
}

TEST(BookPageCounts, ExactOnlyWhenEveryChapterIsExact) {
  BookPageCounts counts;
  ASSERT_TRUE(counts.reset(identityFor(2)));
  const Book book{4000, 4000};
  counts.setExact(0, 10);
  counts.recompute(0, book.bytes());
  EXPECT_FALSE(counts.display(0).exact);
  counts.markSkipped(1);  // A skipped chapter keeps its estimate and the ~.
  EXPECT_FALSE(counts.allExact());
  counts.recompute(0, book.bytes());
  EXPECT_FALSE(counts.display(0).exact);
  counts.setExact(1, 9);
  counts.recompute(0, book.bytes());
  const auto shown = counts.display(3);
  EXPECT_TRUE(shown.exact);
  EXPECT_EQ(shown.page, 4u);
  EXPECT_EQ(shown.total, 19u);
}

TEST(BookPageCounts, EstimatedTotalIsNeverBelowThePage) {
  BookPageCounts counts;
  ASSERT_TRUE(counts.reset(identityFor(1)));
  const Book book{800};  // Estimated one page; the chapter really has more.
  counts.recompute(0, book.bytes());
  const auto shown = counts.display(4);
  EXPECT_EQ(shown.page, 5u);
  EXPECT_EQ(shown.total, 5u);
  EXPECT_FALSE(shown.exact);
}

TEST(BookPageCounts, PageAdvancesByOnePerScreenAcrossChapterBoundaries) {
  BookPageCounts counts;
  ASSERT_TRUE(counts.reset(identityFor(4)));
  const Book book{3000, 100, 9000, 4000};
  const uint16_t pages[] = {6, 1, 17, 8};
  for (int spine = 0; spine < 4; ++spine) counts.setExact(spine, pages[spine]);
  uint32_t expected = 1;
  uint32_t total = 0;
  for (int spine = 0; spine < 4; ++spine) {
    counts.recompute(spine, book.bytes());  // The reader enters the chapter.
    for (int page = 0; page < pages[spine]; ++page, ++expected) {
      const auto shown = counts.display(page);
      EXPECT_EQ(shown.page, expected);
      EXPECT_TRUE(shown.exact);
      if (total == 0) total = shown.total;
      EXPECT_EQ(shown.total, total);  // Y never moves on a page turn.
    }
  }
  EXPECT_EQ(expected - 1, total);
  EXPECT_EQ(total, 32u);
}

TEST(BookPageCounts, EarlierExactChaptersGiveAnExactPageWhileLaterOnesAreEstimated) {
  BookPageCounts counts;
  ASSERT_TRUE(counts.reset(identityFor(3)));
  const Book book{5000, 5000, 5000};
  counts.setExact(0, 10);
  counts.recompute(1, book.bytes());
  const uint32_t totalBefore = counts.display(0).total;
  EXPECT_EQ(counts.display(0).page, 11u);
  EXPECT_EQ(counts.display(1).page, 12u);
  EXPECT_EQ(counts.display(1).total, totalBefore);
  // The total changes only when a chapter becomes exact.
  counts.setExact(2, 12);
  EXPECT_FALSE(counts.totalsFresh(1));
  counts.recompute(1, book.bytes());
  // Two exact chapters now set the ratio: 10,000 B / 22 pages = 454 B/page, so 5,000 B is 12 pages.
  EXPECT_EQ(counts.bytesPerPage(), 454u);
  EXPECT_EQ(counts.display(1).total, 10u + 12u + 12u);
}

TEST(BookPageCounts, CountsEarlierChaptersFirstThenTheReadersThenLater) {
  BookPageCounts counts;
  ASSERT_TRUE(counts.reset(identityFor(6)));
  counts.setExact(0, 3);
  EXPECT_EQ(counts.nextToCount(4), 1);
  counts.setExact(1, 3);
  counts.markSkipped(2);
  counts.setExact(3, 3);
  EXPECT_EQ(counts.nextToCount(4), 4);
  counts.setExact(4, 3);
  EXPECT_EQ(counts.nextToCount(4), 5);
  counts.setExact(5, 3);
  EXPECT_EQ(counts.nextToCount(4), -1);
  EXPECT_FALSE(counts.allExact());  // The skipped chapter stays estimated.
}

TEST(BookPageCounts, FileRoundTripKeepsExactCountsAndDropsSkips) {
  BookPageCounts counts;
  const auto id = identityFor(3);
  ASSERT_TRUE(counts.reset(id));
  counts.setExact(0, 300);
  counts.markSkipped(1);
  counts.setExact(2, 7);
  counts.setStamp(42);
  std::vector<uint8_t> image(counts.encodedSize());
  EXPECT_EQ(image.size(), BookPageCounts::HEADER_BYTES + 3 * 3 + 4);
  ASSERT_TRUE(counts.encode(image.data(), image.size()));

  BookPageCounts loaded;
  ASSERT_TRUE(loaded.decode(image.data(), image.size(), id));
  EXPECT_EQ(loaded.stamp(), 42u);
  EXPECT_EQ(loaded.state(0), BookPageCounts::State::Exact);
  EXPECT_EQ(loaded.pages(0), 300);
  EXPECT_EQ(loaded.state(1), BookPageCounts::State::Unknown);
  EXPECT_EQ(loaded.pages(2), 7);
  uint32_t stamp = 0;
  EXPECT_TRUE(BookPageCounts::readStamp(image.data(), BookPageCounts::HEADER_BYTES, stamp));
  EXPECT_EQ(stamp, 42u);
}

TEST(BookPageCounts, FileIsRejectedOnBadCrcTornWriteOrAnotherIdentity) {
  BookPageCounts counts;
  const auto id = identityFor(2);
  ASSERT_TRUE(counts.reset(id));
  counts.setExact(0, 5);
  std::vector<uint8_t> image(counts.encodedSize());
  ASSERT_TRUE(counts.encode(image.data(), image.size()));

  BookPageCounts loaded;
  auto flipped = image;
  flipped[BookPageCounts::HEADER_BYTES] ^= 1;
  EXPECT_FALSE(loaded.decode(flipped.data(), flipped.size(), id));
  EXPECT_FALSE(loaded.decode(image.data(), image.size() - 1, id));  // Torn.
  auto other = id;
  other.layout[1] = 8;  // Another font.
  EXPECT_FALSE(loaded.decode(image.data(), image.size(), other));
  other = id;
  other.suffixHash = BookPageCounts::hashText("");  // Another render mode.
  EXPECT_FALSE(loaded.decode(image.data(), image.size(), other));
  other = id;
  other.bookBytes += 1;  // The book was replaced.
  EXPECT_FALSE(loaded.decode(image.data(), image.size(), other));
  other = id;
  other.layout[0] += 1;  // Section format version bump.
  EXPECT_FALSE(loaded.decode(image.data(), image.size(), other));
  EXPECT_FALSE(loaded.loaded());
  EXPECT_TRUE(loaded.decode(image.data(), image.size(), id));
}

TEST(BookPageCounts, IdentityKeyFollowsLayoutAndRenderMode) {
  const auto id = identityFor(2);
  auto font = id;
  font.layout[1] = 9;
  auto mode = id;
  mode.suffixHash = BookPageCounts::hashText("");
  EXPECT_NE(id.key(), font.key());
  EXPECT_NE(id.key(), mode.key());
  EXPECT_EQ(BookPageCounts::fileName(0xABCDEF01u), "pages_abcdef01.bin");
}

TEST(BookPageCounts, KeepsTheNewestIdentities) {
  const uint32_t stamps[] = {5, 1, 9, 3, 7};
  bool evict[5];
  // Saving a new identity keeps three old files plus itself: four in all.
  BookPageCounts::selectEvictions(stamps, 5, BookPageCounts::KEPT_IDENTITIES - 1, evict);
  EXPECT_FALSE(evict[0]);
  EXPECT_TRUE(evict[1]);
  EXPECT_FALSE(evict[2]);
  EXPECT_TRUE(evict[3]);
  EXPECT_FALSE(evict[4]);
  const uint32_t few[] = {2, 1};
  BookPageCounts::selectEvictions(few, 2, 3, evict);
  EXPECT_FALSE(evict[0]);
  EXPECT_FALSE(evict[1]);
}

}  // namespace
