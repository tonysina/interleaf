#pragma once

#include <Memory.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

// Whole-book screen page counts for one layout identity (font, viewport, spacing, render mode).
// Exact counts come from complete section caches; every other chapter is estimated from its
// inflated XHTML bytes and this book's bytes per page. The file format is in docs/file-formats.md.
class BookPageCounts {
 public:
  enum class State : uint8_t { Unknown = 0, Exact = 1, Skipped = 2 };  // Skipped is RAM only.

  static constexpr uint8_t FILE_VERSION = 1;
  static constexpr size_t HEADER_BYTES = 32;
  static constexpr size_t ENTRY_BYTES = 3;
  static constexpr size_t CRC_BYTES = 4;
  static constexpr uint16_t MIN_CALIBRATION_PAGES = 5;  // Covers and title pages distort the ratio.
  static constexpr uint32_t DEFAULT_BYTES_PER_PAGE = 800;
  static constexpr size_t KEPT_IDENTITIES = 4;

  struct Identity {
    std::array<uint32_t, 3> layout{};  // Section::completedLayoutIdentity
    uint32_t suffixHash = 0;           // Render-mode cache suffix.
    uint32_t bookBytes = 0;            // Inflated spine bytes: changes when the book is replaced.
    uint16_t spineCount = 0;
    bool operator==(const Identity&) const = default;
    uint32_t key() const {
      uint32_t hash = 2166136261U;
      const auto mix = [&hash](uint32_t value) {
        for (int i = 0; i < 4; ++i, value >>= 8) hash = (hash ^ (value & 0xFF)) * 16777619U;
      };
      for (const uint32_t part : layout) mix(part);
      mix(suffixHash);
      return hash;
    }
  };

  static uint32_t hashText(const char* text) {
    uint32_t hash = 2166136261U;
    for (; text && *text; ++text) hash = (hash ^ static_cast<uint8_t>(*text)) * 16777619U;
    return hash;
  }

  static uint32_t crc32(const uint8_t* bytes, size_t length, uint32_t crc = 0) {
    crc = ~crc;
    for (size_t i = 0; i < length; ++i) {
      crc ^= bytes[i];
      for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xEDB88320U & (0U - (crc & 1U)));
    }
    return ~crc;
  }

  // 3 bytes per spine, owned for the reader's lifetime (300 spines: 900 B). Runtime-sized, so
  // not static storage; allocated once per identity, never on a page turn.
  bool reset(const Identity& id) {
    identity_ = id;
    stamp_ = 0;
    entries_ = id.spineCount ? makeUniqueNoThrow<Entry[]>(id.spineCount) : nullptr;
    exactCount_ = 0;
    totalsSpine_ = -1;
    return entries_ != nullptr;
  }
  void release() {
    entries_.reset();
    identity_ = {};
    totalsSpine_ = -1;
  }
  bool loaded() const { return entries_ != nullptr; }
  const Identity& identity() const { return identity_; }
  uint16_t spineCount() const { return entries_ ? identity_.spineCount : 0; }
  uint32_t stamp() const { return stamp_; }
  void setStamp(uint32_t stamp) { stamp_ = stamp; }

  State state(int spine) const { return valid(spine) ? static_cast<State>(entries_[spine].state) : State::Unknown; }
  uint16_t pages(int spine) const { return valid(spine) ? entries_[spine].pages() : 0; }
  bool allExact() const { return entries_ && exactCount_ == identity_.spineCount; }

  // True when the count changed. The cached totals are then stale until recompute().
  bool setExact(int spine, uint16_t pages) {
    if (!valid(spine) || (state(spine) == State::Exact && entries_[spine].pages() == pages)) return false;
    if (state(spine) != State::Exact) ++exactCount_;
    entries_[spine].set(pages, State::Exact);
    totalsSpine_ = -1;
    return true;
  }
  void markSkipped(int spine) {
    if (valid(spine) && state(spine) == State::Unknown) entries_[spine].set(0, State::Skipped);
  }

  // Earliest uncounted chapter before the reader, then the reader's own chapter, then the rest.
  // Counting earlier chapters first makes X exact soonest, so it advances by one per screen.
  int nextToCount(int current) const {
    const int count = spineCount();
    for (int spine = 0; spine < count; ++spine) {
      if (spine >= current) break;
      if (state(spine) == State::Unknown) return spine;
    }
    for (int spine = std::max(current, 0); spine < count; ++spine) {
      if (state(spine) == State::Unknown) return spine;
    }
    return -1;
  }

  // cumulativeBytes(i) = inflated bytes of spines 0..i (Epub::getCumulativeSpineItemSize). Runs only
  // when a count changes or the reader enters another chapter, never on a page turn.
  template <typename CumulativeBytes>
  void recompute(int current, CumulativeBytes cumulativeBytes) {
    if (!entries_) return;
    uint64_t sampleBytes = 0;
    uint32_t samplePages = 0;
    uint32_t previous = 0;
    for (int spine = 0; spine < identity_.spineCount; ++spine) {
      const uint32_t cumulative = static_cast<uint32_t>(cumulativeBytes(spine));
      const uint32_t bytes = cumulative > previous ? cumulative - previous : 0;
      previous = std::max(previous, cumulative);
      if (state(spine) == State::Exact && pages(spine) >= MIN_CALIBRATION_PAGES) {
        sampleBytes += bytes;
        samplePages += pages(spine);
      }
    }
    bytesPerPage_ =
        samplePages ? std::max<uint32_t>(1, static_cast<uint32_t>(sampleBytes / samplePages)) : DEFAULT_BYTES_PER_PAGE;
    total_ = before_ = 0;
    previous = 0;
    for (int spine = 0; spine < identity_.spineCount; ++spine) {
      const uint32_t cumulative = static_cast<uint32_t>(cumulativeBytes(spine));
      const uint32_t bytes = cumulative > previous ? cumulative - previous : 0;
      previous = std::max(previous, cumulative);
      const bool exact = state(spine) == State::Exact;
      const uint32_t spinePages = exact ? pages(spine) : estimatePages(bytes, bytesPerPage_);
      if (spine < current) before_ += spinePages;
      total_ += spinePages;
    }
    totalsSpine_ = current;
  }
  bool totalsFresh(int current) const { return entries_ && totalsSpine_ == current; }
  uint32_t bytesPerPage() const { return bytesPerPage_; }

  struct Display {
    uint32_t page = 0;
    uint32_t total = 0;
    bool exact = false;
  };
  // X = pages of all earlier chapters + page + 1, Y = all chapters. Only recompute() moves Y; while
  // estimated it is raised to X so the bar never reads past its own end.
  Display display(int pageInChapter) const {
    Display shown;
    shown.page = before_ + static_cast<uint32_t>(std::max(pageInChapter, 0)) + 1;
    shown.exact = allExact();
    shown.total = shown.exact ? total_ : std::max(total_, shown.page);
    return shown;
  }

  static uint32_t estimatePages(uint32_t bytes, uint32_t bytesPerPage) {
    if (bytes == 0) return 0;
    return std::max<uint32_t>(1, (bytes + bytesPerPage - 1) / std::max<uint32_t>(1, bytesPerPage));
  }

  // --- File image (little endian). Header, spineCount entries of u16 pages + u8 state, CRC32. ---
  size_t encodedSize() const { return encodedSize(identity_.spineCount); }
  static size_t encodedSize(uint16_t spineCount) { return HEADER_BYTES + ENTRY_BYTES * spineCount + CRC_BYTES; }

  bool encode(uint8_t* out, size_t length) const {
    if (!entries_ || length != encodedSize()) return false;
    std::memcpy(out, "ILPC", 4);
    out[4] = FILE_VERSION;
    out[5] = 0;
    put16(out + 6, identity_.spineCount);
    put32(out + 8, identity_.bookBytes);
    for (size_t i = 0; i < 3; ++i) put32(out + 12 + 4 * i, identity_.layout[i]);
    put32(out + 24, identity_.suffixHash);
    put32(out + 28, stamp_);
    uint8_t* entry = out + HEADER_BYTES;
    for (int spine = 0; spine < identity_.spineCount; ++spine, entry += ENTRY_BYTES) {
      // Skipped is a session state: on disk it is Unknown, so the next session tries again.
      const bool exact = state(spine) == State::Exact;
      put16(entry, exact ? pages(spine) : 0);
      entry[2] = static_cast<uint8_t>(exact ? State::Exact : State::Unknown);
    }
    put32(entry, crc32(out, length - CRC_BYTES));
    return true;
  }

  // Reads the stamp only; the caller compares stamps to keep the newest identities.
  static bool readStamp(const uint8_t* header, size_t length, uint32_t& stamp) {
    if (length < HEADER_BYTES || std::memcmp(header, "ILPC", 4) != 0 || header[4] != FILE_VERSION) return false;
    stamp = get32(header + 28);
    return true;
  }

  // Replaces the table with the file's counts. The file must match the expected identity
  // (layout, suffix, book bytes, spine count) and its CRC, or nothing changes.
  bool decode(const uint8_t* in, size_t length, const Identity& expected) {
    if (expected.spineCount == 0 || length != encodedSize(expected.spineCount) || std::memcmp(in, "ILPC", 4) != 0 ||
        in[4] != FILE_VERSION || get32(in + length - CRC_BYTES) != crc32(in, length - CRC_BYTES)) {
      return false;
    }
    Identity found;
    found.spineCount = get16(in + 6);
    found.bookBytes = get32(in + 8);
    for (size_t i = 0; i < 3; ++i) found.layout[i] = get32(in + 12 + 4 * i);
    found.suffixHash = get32(in + 24);
    if (!(found == expected) || !reset(expected)) return false;
    stamp_ = get32(in + 28);
    const uint8_t* entry = in + HEADER_BYTES;
    for (int spine = 0; spine < expected.spineCount; ++spine, entry += ENTRY_BYTES) {
      if (entry[2] == static_cast<uint8_t>(State::Exact)) setExact(spine, get16(entry));
    }
    return true;
  }

  // Marks evict[i] for every file beyond the `keep` highest stamps (ties keep the lower index).
  static void selectEvictions(const uint32_t* stamps, size_t count, size_t keep, bool* evict) {
    for (size_t i = 0; i < count; ++i) {
      size_t newer = 0;
      for (size_t j = 0; j < count; ++j) {
        if (stamps[j] > stamps[i] || (j < i && stamps[j] == stamps[i])) ++newer;
      }
      evict[i] = newer >= keep;
    }
  }

  static std::string fileName(uint32_t key) {
    char name[24];
    snprintf(name, sizeof(name), "pages_%08x.bin", static_cast<unsigned>(key));
    return name;
  }

 private:
  struct Entry {
    uint8_t lo = 0;
    uint8_t hi = 0;
    uint8_t state = 0;
    uint16_t pages() const { return static_cast<uint16_t>(lo | (hi << 8)); }
    void set(uint16_t value, State next) {
      lo = static_cast<uint8_t>(value);
      hi = static_cast<uint8_t>(value >> 8);
      state = static_cast<uint8_t>(next);
    }
  };
  static_assert(sizeof(Entry) == 3);

  bool valid(int spine) const { return entries_ && spine >= 0 && spine < identity_.spineCount; }
  static void put16(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v);
    p[1] = static_cast<uint8_t>(v >> 8);
  }
  static void put32(uint8_t* p, uint32_t v) {
    for (int i = 0; i < 4; ++i) p[i] = static_cast<uint8_t>(v >> (8 * i));
  }
  static uint16_t get16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
  static uint32_t get32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
  }

  Identity identity_;
  std::unique_ptr<Entry[]> entries_;
  uint16_t exactCount_ = 0;
  uint32_t stamp_ = 0;
  uint32_t bytesPerPage_ = DEFAULT_BYTES_PER_PAGE;
  uint32_t total_ = 0;
  uint32_t before_ = 0;
  int totalsSpine_ = -1;
};

// SD side (lib/Epub/Epub/BookPageCounts.cpp): <book cache>/layout/pages_<key>.bin.
class Epub;
struct ReaderRenderSpec;
namespace book_page_counts_file {
BookPageCounts::Identity identify(const Epub& epub, const ReaderRenderSpec& spec, const char* cacheSuffix);
// Loads the identity's file into counts, or starts an all-Unknown table. False only on allocation failure.
bool load(const Epub& epub, const BookPageCounts::Identity& identity, BookPageCounts& counts, bool& fromFile);
// Writes counts (tmp + rename). A new identity gets the next stamp and the oldest files beyond 4 are removed.
bool save(const Epub& epub, BookPageCounts& counts, bool newIdentity);
}  // namespace book_page_counts_file
