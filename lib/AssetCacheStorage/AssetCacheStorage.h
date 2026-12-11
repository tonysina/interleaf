#pragma once

#include <HalFlashPartition.h>

// App-owned language/hyphenation cache storage, backed by the compatible flash
// partition via mmap. It never touches the partition table, bootloader, or
// application slots.
class AssetCacheStorage {
 public:
  using Mapping = HalFlashPartition::Mapping;
  bool begin(bool create = false) { return flash_.begin(create); }
  size_t size() const { return flash_.size(); }
  bool read(size_t offset, void* bytes, size_t length) const { return flash_.read(offset, bytes, length); }
  bool write(size_t offset, const void* bytes, size_t length) { return flash_.write(offset, bytes, length); }
  bool erase(size_t offset, size_t length) { return flash_.erase(offset, length); }
  bool map(size_t offset, size_t length, Mapping& mapping) const { return flash_.map(offset, length, mapping); }
  static void unmap(Mapping& mapping) { HalFlashPartition::unmap(mapping); }

 private:
  HalFlashPartition flash_;
};
