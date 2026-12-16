// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/updater/policy/manager.h"

#include <array>
#include <limits>

#include "base/memory/scoped_refptr.h"
#include "chrome/updater/constants.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace updater {

TEST(PolicyManager, GetDefaultValuesPolicyManager) {
  scoped_refptr<PolicyManagerInterface> policy_manager(
      GetDefaultValuesPolicyManager());
  ASSERT_TRUE(policy_manager->HasActiveDevicePolicies());
}

TEST(PolicyManager, UpdateSuppressedTimes) {
  UpdatesSuppressedTimes suppression = {
      .start_hour_ = 13, .start_minute_ = 35, .duration_minute_ = 22};
  ASSERT_FALSE(suppression.contains(12, 45));
  ASSERT_TRUE(suppression.contains(13, 35));
  ASSERT_TRUE(suppression.contains(13, 45));
  ASSERT_TRUE(suppression.contains(13, 55));
  ASSERT_FALSE(suppression.contains(13, 59));
  ASSERT_FALSE(suppression.contains(14, 45));

  suppression = {
      .start_hour_ = 21, .start_minute_ = 0, .duration_minute_ = 360};
  ASSERT_FALSE(suppression.contains(20, 30));
  ASSERT_TRUE(suppression.contains(21, 30));
  ASSERT_TRUE(suppression.contains(22, 30));
  ASSERT_TRUE(suppression.contains(23, 30));
  ASSERT_TRUE(suppression.contains(0, 30));
  ASSERT_TRUE(suppression.contains(1, 30));
  ASSERT_TRUE(suppression.contains(2, 30));
  ASSERT_FALSE(suppression.contains(3, 30));
}

TEST(PolicyManager, UpdatesSuppressedTimesValid) {
  static constexpr int kIntMax = std::numeric_limits<int>::max();
  static constexpr int kIntMin = std::numeric_limits<int>::min();
  EXPECT_FALSE(UpdatesSuppressedTimes().valid());
  EXPECT_TRUE((UpdatesSuppressedTimes{
                   .start_hour_ = 23,
                   .start_minute_ = 59,
                   .duration_minute_ = kMaxUpdatesSuppressedDurationMinutes})
                  .valid());

  // A duration of 0 is valid, but suppresses nothing.
  static constexpr UpdatesSuppressedTimes kNoDuration = {
      .start_hour_ = 0, .start_minute_ = 0, .duration_minute_ = 0};
  EXPECT_TRUE(kNoDuration.valid());
  EXPECT_FALSE(kNoDuration.contains(0, 0));
  EXPECT_FALSE(kNoDuration.contains(23, 59));

  static constexpr auto kInvalidPeriods =
      std::to_array<UpdatesSuppressedTimes>({
          {.start_hour_ = -1, .start_minute_ = 0, .duration_minute_ = 60},
          {.start_hour_ = 24, .start_minute_ = 0, .duration_minute_ = 60},
          {.start_hour_ = 12, .start_minute_ = -1, .duration_minute_ = 60},
          {.start_hour_ = 12, .start_minute_ = 60, .duration_minute_ = 60},
          {.start_hour_ = 12, .start_minute_ = 0, .duration_minute_ = -1},
          {.start_hour_ = 12,
           .start_minute_ = 0,
           .duration_minute_ = kMaxUpdatesSuppressedDurationMinutes + 1},
          {.start_hour_ = kIntMin, .start_minute_ = 0, .duration_minute_ = 60},
          {.start_hour_ = kIntMax, .start_minute_ = 0, .duration_minute_ = 60},
          {.start_hour_ = 12, .start_minute_ = kIntMin, .duration_minute_ = 60},
          {.start_hour_ = 12, .start_minute_ = kIntMax, .duration_minute_ = 60},
      });
  for (const UpdatesSuppressedTimes& suppression : kInvalidPeriods) {
    SCOPED_TRACE(suppression.ToString());
    EXPECT_FALSE(suppression.valid());
    // An invalid suppression period contains no times. Without the validity
    // check, the extreme values above would overflow inside `contains()`.
    EXPECT_FALSE(suppression.contains(12, 0));
    EXPECT_FALSE(suppression.contains(0, 0));
    EXPECT_FALSE(suppression.contains(23, 59));
  }
}

}  // namespace updater
