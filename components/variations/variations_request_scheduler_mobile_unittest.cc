// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/variations/variations_request_scheduler_mobile.h"

#include "base/functional/bind.h"
#include "base/test/task_environment.h"
#include "base/time/time_override.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/variations/pref_names.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace variations {

namespace {

// Simple method used to verify a Callback has been triggered.
void Increment(int* n) {
  (*n)++;
}

base::Time g_mock_now;
base::Time GetMockNow() {
  return g_mock_now;
}

}  // namespace

TEST(VariationsRequestSchedulerMobileTest, StartNoRun) {
  TestingPrefServiceSimple prefs;
  // Initialize to as if it was just fetched. This means it should not run.
  prefs.registry()->RegisterTimePref(prefs::kVariationsLastFetchTime,
                                     base::Time::Now());
  int executed = 0;
  const base::RepeatingClosure task =
      base::BindRepeating(&Increment, &executed);
  VariationsRequestSchedulerMobile scheduler(task, &prefs);
  scheduler.Start();
  // We expect it the task to not have triggered.
  EXPECT_EQ(0, executed);
}

TEST(VariationsRequestSchedulerMobileTest, StartRun) {
  TestingPrefServiceSimple prefs;
  // Verify it doesn't take more than a day.
  base::Time old = base::Time::Now() - base::Hours(24);
  prefs.registry()->RegisterTimePref(prefs::kVariationsLastFetchTime, old);
  int executed = 0;
  const base::RepeatingClosure task =
      base::BindRepeating(&Increment, &executed);
  VariationsRequestSchedulerMobile scheduler(task, &prefs);
  scheduler.Start();
  // We expect the task to have triggered.
  EXPECT_EQ(1, executed);
}

TEST(VariationsRequestSchedulerMobileTest, OnAppEnterForegroundNoRun) {
  base::test::SingleThreadTaskEnvironment task_environment;

  TestingPrefServiceSimple prefs;

  // Initialize to as if it was just fetched. This means it should not run.
  prefs.registry()->RegisterTimePref(prefs::kVariationsLastFetchTime,
                                     base::Time::Now());
  int executed = 0;
  const base::RepeatingClosure task =
      base::BindRepeating(&Increment, &executed);
  VariationsRequestSchedulerMobile scheduler(task, &prefs);

  // Verify timer not running.
  EXPECT_FALSE(scheduler.schedule_fetch_timer_.IsRunning());
  scheduler.OnAppEnterForeground();

  // Timer now running.
  EXPECT_TRUE(scheduler.schedule_fetch_timer_.IsRunning());

  // Force execution of the task on this timer to verify that the correct task
  // was added to the timer.
  scheduler.schedule_fetch_timer_.FireNow();

  // The task should not execute because the seed was fetched too recently.
  EXPECT_EQ(0, executed);
}

TEST(VariationsRequestSchedulerMobileTest, OnAppEnterForegroundRun) {
  base::test::SingleThreadTaskEnvironment task_environment;

  TestingPrefServiceSimple prefs;

  base::Time old = base::Time::Now() - base::Hours(24);
  prefs.registry()->RegisterTimePref(prefs::kVariationsLastFetchTime, old);
  int executed = 0;
  const base::RepeatingClosure task =
      base::BindRepeating(&Increment, &executed);
  VariationsRequestSchedulerMobile scheduler(task, &prefs);

  // Verify timer not running.
  EXPECT_FALSE(scheduler.schedule_fetch_timer_.IsRunning());
  scheduler.OnAppEnterForeground();

  // Timer now running.
  EXPECT_TRUE(scheduler.schedule_fetch_timer_.IsRunning());

  // Force execution of the task on this timer to verify that the correct task
  // was added to the timer - this will verify that the right task is running.
  scheduler.schedule_fetch_timer_.FireNow();

  // We expect the input task to have triggered.
  EXPECT_EQ(1, executed);
}

TEST(VariationsRequestSchedulerMobileTest, OnAppEnterForegroundOnStartup) {
  base::test::SingleThreadTaskEnvironment task_environment;

  TestingPrefServiceSimple prefs;

  base::Time old = base::Time::Now() - base::Hours(24);
  prefs.registry()->RegisterTimePref(prefs::kVariationsLastFetchTime, old);
  int executed = 0;
  const base::RepeatingClosure task =
      base::BindRepeating(&Increment, &executed);
  VariationsRequestSchedulerMobile scheduler(task, &prefs);

  scheduler.Start();

  // We expect the task to have triggered.
  EXPECT_EQ(1, executed);

  scheduler.OnAppEnterForeground();

  EXPECT_FALSE(scheduler.schedule_fetch_timer_.IsRunning());
  // We expect the input task to not have triggered again, so executed stays
  // at 1.
  EXPECT_EQ(1, executed);

  // Simulate letting time pass.
  const base::Time last_fetch_time =
      prefs.GetTime(prefs::kVariationsLastFetchTime);
  const base::Time one_day_earlier = last_fetch_time - base::Hours(24);
  prefs.SetTime(prefs::kVariationsLastFetchTime, one_day_earlier);
  scheduler.last_request_time_ -= base::Hours(24);

  scheduler.OnAppEnterForeground();
  EXPECT_TRUE(scheduler.schedule_fetch_timer_.IsRunning());
  scheduler.schedule_fetch_timer_.FireNow();
  // This time it should execute the task.
  EXPECT_EQ(2, executed);
}

TEST(VariationsRequestSchedulerMobileTest, StartRunWhenLastFetchTimeInFuture) {
  TestingPrefServiceSimple prefs;
  // Simulate a backward clock jump leaving the stored fetch time in the future.
  base::Time future = base::Time::Now() + base::Days(30);
  prefs.registry()->RegisterTimePref(prefs::kVariationsLastFetchTime, future);
  int executed = 0;
  const base::RepeatingClosure task =
      base::BindRepeating(&Increment, &executed);
  VariationsRequestSchedulerMobile scheduler(task, &prefs);
  scheduler.Start();
  EXPECT_EQ(1, executed);
}

TEST(VariationsRequestSchedulerMobileTest,
     OnAppEnterForegroundAfterBackwardClockJump) {
  base::test::SingleThreadTaskEnvironment task_environment;

  g_mock_now = base::Time::Now();
  base::subtle::ScopedTimeClockOverrides time_override(
      &GetMockNow, /*time_ticks_override=*/nullptr,
      /*thread_ticks_override=*/nullptr);

  TestingPrefServiceSimple prefs;
  prefs.registry()->RegisterTimePref(prefs::kVariationsLastFetchTime,
                                     g_mock_now - base::Hours(24));
  int executed = 0;
  const base::RepeatingClosure task =
      base::BindRepeating(&Increment, &executed);
  VariationsRequestSchedulerMobile scheduler(task, &prefs);

  // Initial Start() runs and records `last_request_time_` at `g_mock_now`.
  scheduler.Start();
  EXPECT_EQ(1, executed);
  // Simulate the fetch completing and saving the timestamp.
  prefs.SetTime(prefs::kVariationsLastFetchTime, g_mock_now);

  // Immediate foregrounding with no clock jump is throttled.
  scheduler.OnAppEnterForeground();
  EXPECT_FALSE(scheduler.schedule_fetch_timer_.IsRunning());
  EXPECT_EQ(1, executed);

  // Simulate an in-process backward wall-clock jump (e.g., NTP correction
  // after a future clock). Both `last_request_time_` and
  // `kVariationsLastFetchTime` are now in the future relative to `now`, so
  // foregrounding should schedule and run a new fetch instead of starving.
  g_mock_now -= base::Hours(2);
  scheduler.OnAppEnterForeground();
  EXPECT_TRUE(scheduler.schedule_fetch_timer_.IsRunning());
  scheduler.schedule_fetch_timer_.FireNow();
  EXPECT_EQ(2, executed);
}

}  // namespace variations
