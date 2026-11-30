// Host test for the Bluetooth keyboard start decision (X3 numbers).
#include <gtest/gtest.h>

#include "KeyboardRadioPolicy.h"

using keyboardradio::canStart;
using keyboardradio::kMinimumFreeBytes;
using keyboardradio::kMinimumLargestBlockBytes;
using keyboardradio::kStackBytes;

namespace {

constexpr uint32_t kFree = kMinimumFreeBytes;             // 81,920
constexpr uint32_t kLargest = kMinimumLargestBlockBytes;  // 32,768

TEST(KeyboardRadioPolicy, X3Constants) {
  EXPECT_EQ(kStackBytes, 49152);
  EXPECT_EQ(kLargest, 32768);
  EXPECT_EQ(kFree, kStackBytes + kLargest);
  EXPECT_EQ(kFree, 81920u);
}

TEST(KeyboardRadioPolicy, AllowedAtTheBoundary) { EXPECT_TRUE(canStart(kFree, kLargest)); }

TEST(KeyboardRadioPolicy, RefusedBelowTheFreeBoundary) {
  EXPECT_FALSE(canStart(kFree - 1, kLargest));
  EXPECT_FALSE(canStart(0, 0));
  EXPECT_FALSE(canStart(80000, 65536));
}

TEST(KeyboardRadioPolicy, RefusedWhenTheHeapIsInPieces) {
  EXPECT_FALSE(canStart(kFree, kLargest - 1));
  EXPECT_FALSE(canStart(200000, 30000));
}

TEST(KeyboardRadioPolicy, AllowedWithRoomToSpare) {
  EXPECT_TRUE(canStart(120000, 90000));
  // Reading-mode heap (~89 KB free, 73,716 largest) would start, but the reading
  // flow never asks; the mode is the point.
  EXPECT_TRUE(canStart(89000, 73716));
}

}  // namespace

namespace {
TEST(KeyboardRadioPolicy, CapsLockInvertsLettersOnly) {
  using keyboardradio::applyCaps;
  EXPECT_EQ(applyCaps(false, 'a'), 'a');
  EXPECT_EQ(applyCaps(false, 'A'), 'A');
  EXPECT_EQ(applyCaps(true, 'a'), 'A');
  EXPECT_EQ(applyCaps(true, 'Z'), 'z');  // Shift+z with Caps Lock on gives lowercase
  EXPECT_EQ(applyCaps(true, '1'), '1');
  EXPECT_EQ(applyCaps(true, '!'), '!');
  EXPECT_EQ(applyCaps(true, ' '), ' ');
  EXPECT_EQ(keyboardradio::kHidCapsLock, 0x39);
}
}  // namespace
