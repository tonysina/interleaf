#pragma once

#include <cstddef>
#include <cstdint>

namespace library {

// Map a visible row to reading history, stored as pinned books in pin order, then newest-opened order.
// The first pinnedCount rows stay first in both directions; only the rest is reversed.
inline uint16_t recentHistoryRow(const uint16_t row, const uint16_t total, const uint16_t* recentRows,
                                 const size_t recentCount, const bool descending, const size_t pinnedCount = 0) {
  if (row >= recentCount || recentCount > total || !recentRows || pinnedCount > recentCount) return UINT16_MAX;
  const uint16_t indexRow = recentRows[row < pinnedCount || descending ? row : pinnedCount + recentCount - 1 - row];
  return indexRow < total ? indexRow : UINT16_MAX;
}

}  // namespace library
