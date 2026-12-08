// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/launchpad/launchpad_task.h"

#include <cstdint>
#include <limits>

#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace launchpad {
namespace {

TEST(LaunchpadTaskTest, IsValidDeadlineDateBoundaries) {
  EXPECT_TRUE(IsValidDeadlineDate({.year = 2024, .month = 2, .day = 29}));
  EXPECT_TRUE(IsValidDeadlineDate({.year = 2000, .month = 2, .day = 29}));
  EXPECT_TRUE(IsValidDeadlineDate({.year = 1, .month = 1, .day = 1}));
  EXPECT_TRUE(IsValidDeadlineDate({.year = 9999, .month = 12, .day = 31}));

  EXPECT_FALSE(IsValidDeadlineDate({.year = 1900, .month = 2, .day = 29}));
  EXPECT_FALSE(IsValidDeadlineDate({.year = 2025, .month = 2, .day = 29}));
  EXPECT_FALSE(IsValidDeadlineDate({.year = 2026, .month = 0, .day = 1}));
  EXPECT_FALSE(IsValidDeadlineDate({.year = 2026, .month = 13, .day = 1}));
  EXPECT_FALSE(IsValidDeadlineDate({.year = 2026, .month = 1, .day = 0}));
  EXPECT_FALSE(IsValidDeadlineDate({.year = 2026, .month = 4, .day = 31}));
  EXPECT_FALSE(IsValidDeadlineDate({.year = -1, .month = 1, .day = 1}));
  EXPECT_FALSE(IsValidDeadlineDate({.year = 0, .month = 1, .day = 1}));
  EXPECT_FALSE(IsValidDeadlineDate({.year = 10000, .month = 1, .day = 1}));
  EXPECT_FALSE(IsValidDeadlineDate(
      {.year = 2026, .month = 1, .day = std::numeric_limits<int32_t>::max()}));
}

TEST(LaunchpadTaskTest, IsValidTimestampBoundaries) {
  EXPECT_TRUE(IsValidTimestamp(base::Time() + base::Microseconds(1)));
  EXPECT_TRUE(
      IsValidTimestamp(base::Time::UnixEpoch() + base::Seconds(1800000000)));

  EXPECT_FALSE(IsValidTimestamp(base::Time()));
  EXPECT_FALSE(IsValidTimestamp(base::Time() - base::Microseconds(1)));
  EXPECT_FALSE(IsValidTimestamp(base::Time::Min()));
  EXPECT_FALSE(IsValidTimestamp(base::Time::Max()));
}

TEST(LaunchpadTaskTest, IsTaskDeadlineExpiredBoundaries) {
  const base::Time now = base::Time::UnixEpoch() + base::Seconds(1800000000);
  EXPECT_TRUE(IsTaskDeadlineExpired(now, now));
  EXPECT_TRUE(IsTaskDeadlineExpired(now - base::Microseconds(1), now));
  EXPECT_FALSE(IsTaskDeadlineExpired(now + base::Microseconds(1), now));

  // Invalid deadlines are never reported as expired.
  EXPECT_FALSE(IsTaskDeadlineExpired(base::Time(), now));
  EXPECT_FALSE(IsTaskDeadlineExpired(
      DeadlineDate{.year = 2025, .month = 2, .day = 29}, now));

  base::Time::Exploded local_now;
  now.LocalExplode(&local_now);
  ASSERT_TRUE(local_now.HasValidValues());
  EXPECT_FALSE(
      IsTaskDeadlineExpired(DeadlineDate{.year = local_now.year,
                                         .month = local_now.month,
                                         .day = local_now.day_of_month},
                            now));
  EXPECT_TRUE(IsTaskDeadlineExpired(
      DeadlineDate{.year = 2020, .month = 1, .day = 1}, now));
}

}  // namespace
}  // namespace launchpad
