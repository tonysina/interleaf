// Host test for the Bluetooth keyboard start decision (X3 numbers).
#include <gtest/gtest.h>

#include "KeyboardRadio.h"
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

TEST(KeyboardRadioPolicy, HidModifiersMapToKeyEventMods) {
  using keyboardradio::modsFromHid;
  EXPECT_EQ(modsFromHid(0x00), 0);
  EXPECT_EQ(modsFromHid(0x01), keyboardradio::ModCtrl);  // left Ctrl
  EXPECT_EQ(modsFromHid(0x10), keyboardradio::ModCtrl);  // right Ctrl
  EXPECT_EQ(modsFromHid(0x22), keyboardradio::ModShift);
  EXPECT_EQ(modsFromHid(0x04), keyboardradio::ModAlt);
  EXPECT_EQ(modsFromHid(0x40), keyboardradio::ModAltGr);  // right Alt is AltGr
  EXPECT_EQ(modsFromHid(0x80), keyboardradio::ModGui);
  EXPECT_EQ(modsFromHid(0x03), keyboardradio::ModCtrl | keyboardradio::ModShift);
}
}  // namespace

namespace {
// Stands in for HalPowerManager::Lock: counts the locks alive.
struct FakeLock {
  static inline int alive = 0;
  FakeLock() { ++alive; }
  ~FakeLock() { --alive; }
};

// Phase 6: the BLE controller hangs when the CPU idles at 10 MHz, so the lock must be held from the start
// of the radio until it has stopped (interleaf_device5_bufdefaults.log 11:37:09).
TEST(KeyboardRadioPolicy, CapsLedFollowsCapsLockAndResetsOnANewLink) {
  keyboardradio::CapsLedSync led;
  uint8_t report = 0xFF;
  EXPECT_FALSE(led.update(false, false, report));  // no link: nothing to write
  EXPECT_TRUE(led.update(true, false, report));    // a new link: turn the light off once
  EXPECT_EQ(report, 0);
  EXPECT_FALSE(led.update(true, false, report));  // no change, no write
  EXPECT_TRUE(led.update(true, true, report));
  EXPECT_EQ(report, keyboardradio::kLedCapsLock);
  EXPECT_FALSE(led.update(true, true, report));
  EXPECT_FALSE(led.update(false, true, report));  // link down
  EXPECT_TRUE(led.update(true, false, report));   // reconnect: off again
  EXPECT_EQ(report, 0);
}

TEST(KeyboardRadioPolicy, HoldsTheCpuLockWhileTheRadioRuns) {
  keyboardradio::CpuLockHold<FakeLock> hold;
  ASSERT_EQ(FakeLock::alive, 0);
  bool heldInsideStart = false;
  EXPECT_TRUE(keyboardradio::startHoldingCpuLock(hold, [&] {
    heldInsideStart = FakeLock::alive == 1;  // taken before the controller comes up
    return true;
  }));
  EXPECT_TRUE(heldInsideStart);
  EXPECT_EQ(FakeLock::alive, 1);  // still held while running

  bool heldInsideStop = false;
  keyboardradio::stopHoldingCpuLock(hold, [&] { heldInsideStop = FakeLock::alive == 1; });
  EXPECT_TRUE(heldInsideStop);  // held until the controller is down
  EXPECT_EQ(FakeLock::alive, 0);
}

TEST(KeyboardRadioPolicy, DropsTheCpuLockWhenStartFails) {
  keyboardradio::CpuLockHold<FakeLock> hold;
  EXPECT_FALSE(keyboardradio::startHoldingCpuLock(hold, [] { return false; }));
  EXPECT_EQ(FakeLock::alive, 0);
  EXPECT_FALSE(hold.held());
}
}  // namespace
