// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/profile_metrics/profile_counts_timer.h"

#include <memory>

#include "base/functional/bind.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "components/prefs/testing_pref_service.h"
#include "components/signin/public/base/persistent_repeating_timer.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace profile_metrics {

class ProfileCountsTimerTest : public testing::Test {
 public:
  ProfileCountsTimerTest() {
    RegisterProfileCountsTimerPrefs(local_state_.registry());
  }

 protected:
  // Creates and starts the timer, counting its runs in `run_count_`.
  void CreateAndStartTimer() {
    timer_ = CreateProfileCountsTimer(
        &local_state_,
        base::BindRepeating([](int* run_count) { ++*run_count; }, &run_count_));
    timer_->Start();
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TestingPrefServiceSimple local_state_;
  int run_count_ = 0;
  std::unique_ptr<signin::PersistentRepeatingTimer> timer_;
};

// Tests that the pref is registered, with a null default value.
TEST_F(ProfileCountsTimerTest, RegistersPref) {
  ASSERT_TRUE(local_state_.FindPreference(kProfileCountLastUpdatePref));
  EXPECT_EQ(base::Time(), local_state_.GetTime(kProfileCountLastUpdatePref));
}

// Tests that the timer runs immediately when it never ran, saves the time of
// the run, and runs again every 24 hours.
TEST_F(ProfileCountsTimerTest, RunsImmediatelyThenEvery24Hours) {
  CreateAndStartTimer();
  EXPECT_EQ(1, run_count_);
  EXPECT_EQ(base::Time::Now(),
            local_state_.GetTime(kProfileCountLastUpdatePref));

  task_environment_.FastForwardBy(base::Hours(24) - base::Seconds(1));
  EXPECT_EQ(1, run_count_);

  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_EQ(2, run_count_);
}

// Tests that the timer waits until 24 hours after the last run saved in the
// pref.
TEST_F(ProfileCountsTimerTest, WaitsUntil24HoursAfterLastRun) {
  local_state_.SetTime(kProfileCountLastUpdatePref,
                       base::Time::Now() - base::Hours(23));
  CreateAndStartTimer();
  EXPECT_EQ(0, run_count_);

  task_environment_.FastForwardBy(base::Hours(1));
  EXPECT_EQ(1, run_count_);
}

}  // namespace profile_metrics
