#include <gtest/gtest.h>

#include <limits>

#include "SleepProgressPolicy.h"

using SleepProgressPolicy::mayUpload;
using SleepProgressPolicy::Remote;

TEST(SleepProgressPolicy, FirstPositionRequiresNoRemoteRecord) {
  EXPECT_TRUE(mayUpload(0.0f, Remote::Absent, 0.0f));
  EXPECT_TRUE(mayUpload(0.5f, Remote::Absent, 0.0f));
  EXPECT_FALSE(mayUpload(0.5f, Remote::Unavailable, 0.0f));
}

TEST(SleepProgressPolicy, DoesNotOverwriteEqualOrFurtherRemote) {
  EXPECT_FALSE(mayUpload(0.2f, Remote::Present, 0.8f));
  EXPECT_FALSE(mayUpload(0.5f, Remote::Present, 0.5f));
  EXPECT_FALSE(mayUpload(0.5005f, Remote::Present, 0.5f));
  EXPECT_TRUE(mayUpload(0.502f, Remote::Present, 0.5f));
  EXPECT_TRUE(mayUpload(1.0f, Remote::Present, 0.75f));
}

TEST(SleepProgressPolicy, RejectsInvalidPercentages) {
  for (float bad : {-0.01f, 1.01f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()}) {
    EXPECT_FALSE(mayUpload(bad, Remote::Absent, 0.0f));
    EXPECT_FALSE(mayUpload(bad, Remote::Present, 0.5f));
    EXPECT_FALSE(mayUpload(0.5f, Remote::Present, bad));
  }
}

using SleepProgressPolicy::WakePull;

TEST(WakePullPolicy, JumpsOnlyForward) {
  EXPECT_TRUE(SleepProgressPolicy::mayJump(0.20f, 0.45f));     // remote ahead
  EXPECT_FALSE(SleepProgressPolicy::mayJump(0.45f, 0.45f));    // same
  EXPECT_FALSE(SleepProgressPolicy::mayJump(0.45f, 0.4505f));  // within 0.1 point
  EXPECT_FALSE(SleepProgressPolicy::mayJump(0.60f, 0.45f));    // behind: the next sleep pushes ours
  EXPECT_TRUE(SleepProgressPolicy::mayJump(-1.0f, 0.45f));     // local unknown: the reader compares
  EXPECT_FALSE(SleepProgressPolicy::mayJump(0.2f, std::numeric_limits<float>::quiet_NaN()));
  EXPECT_FALSE(SleepProgressPolicy::mayJump(0.2f, 1.5f));
}

TEST(WakePullPolicy, SkipsByRule) {
  using SleepProgressPolicy::wakePull;
  constexpr int64_t now = 1'800'000'000;
  EXPECT_EQ(wakePull(true, true, now, 0, true, 80, true), WakePull::Run);
  EXPECT_EQ(wakePull(false, true, now, 0, true, 80, true), WakePull::Off);
  EXPECT_EQ(wakePull(true, false, now, 0, true, 80, true), WakePull::NotEpub);
  // 10-minute limit after a successful pull
  EXPECT_EQ(wakePull(true, true, now, now - 599, true, 80, true), WakePull::Recent);
  EXPECT_EQ(wakePull(true, true, now, now - 600, true, 80, true), WakePull::Run);
  EXPECT_EQ(wakePull(true, true, now, now + 60, true, 80, true), WakePull::Run);  // clock stepped back
  // battery
  EXPECT_EQ(wakePull(true, true, now, 0, true, 19, true), WakePull::LowBattery);
  EXPECT_EQ(wakePull(true, true, now, 0, true, 20, true), WakePull::Run);
  EXPECT_EQ(wakePull(true, true, now, 0, false, 0, true), WakePull::Run);  // unreadable battery: try
  EXPECT_EQ(wakePull(true, true, now, 0, true, 80, false), WakePull::NoNetwork);
}

TEST(WakePullPolicy, ButtonPressOrBudgetStopsTheFetch) {
  EXPECT_FALSE(SleepProgressPolicy::wakePullStop(0, false));
  EXPECT_FALSE(SleepProgressPolicy::wakePullStop(4999, false));
  EXPECT_TRUE(SleepProgressPolicy::wakePullStop(5000, false));
  EXPECT_TRUE(SleepProgressPolicy::wakePullStop(10, true));  // cancel: the book opens at once
}

TEST(SleepSyncPolicy, StopsAtTheBudgetOrOnAWakePress) {
  EXPECT_FALSE(SleepProgressPolicy::sleepSyncStop(0, false));
  EXPECT_FALSE(SleepProgressPolicy::sleepSyncStop(SleepProgressPolicy::SLEEP_SYNC_BUDGET_MS - 1, false));
  EXPECT_TRUE(SleepProgressPolicy::sleepSyncStop(SleepProgressPolicy::SLEEP_SYNC_BUDGET_MS, false));
  EXPECT_TRUE(SleepProgressPolicy::sleepSyncStop(0, true));
}
