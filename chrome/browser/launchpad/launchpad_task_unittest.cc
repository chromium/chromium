// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/launchpad/launchpad_task.h"

#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/test/gtest_util.h"
#include "base/test/scoped_libc_timezone_override.h"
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

TEST(LaunchpadTaskTest, IsValidTaskIdBoundaries) {
  EXPECT_TRUE(IsValidTaskId("task-1"));
  EXPECT_TRUE(IsValidTaskId(std::string(kMaxTaskIdLength, 'x')));
  EXPECT_TRUE(IsValidTaskId("t\xC3\xA1sk"));

  EXPECT_FALSE(IsValidTaskId(""));
  EXPECT_FALSE(IsValidTaskId(std::string(kMaxTaskIdLength + 1, 'x')));
  EXPECT_FALSE(IsValidTaskId("\xff\xfe"));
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

TEST(LaunchpadTaskTest, GetTaskExpirationTime) {
  base::Time now;
  ASSERT_TRUE(base::Time::FromLocalExploded(
      {.year = 2026, .month = 6, .day_of_month = 15, .hour = 10}, &now));
  const base::Time next_midnight = now.LocalMidnight() + base::Days(1);

  EXPECT_EQ(std::nullopt, GetTaskExpirationTime(now, now));
  EXPECT_EQ(std::nullopt,
            GetTaskExpirationTime(
                DeadlineDate{.year = 2026, .month = 6, .day = 14}, now));
  EXPECT_EQ(std::nullopt,
            GetTaskExpirationTime(
                DeadlineDate{.year = 2026, .month = 2, .day = 30}, now));
  EXPECT_EQ(next_midnight,
            GetTaskExpirationTime(
                DeadlineDate{.year = 2026, .month = 6, .day = 15}, now));
  EXPECT_EQ(next_midnight + base::Days(1),
            GetTaskExpirationTime(
                DeadlineDate{.year = 2026, .month = 6, .day = 16}, now));
  EXPECT_EQ(now + base::Seconds(30),
            GetTaskExpirationTime(now + base::Seconds(30), now));
  EXPECT_EQ(now + base::Hours(8),
            GetTaskExpirationTime(now + base::Hours(8), now));
}

TEST(LaunchpadTaskTest, GetTaskExpirationTimeAcrossDstTransitions) {
  base::test::ScopedLibcTimezoneOverride tz("America/New_York");

  // Spring forward on 2026-03-08 (23-hour local day): expires at 2026-03-09
  // 00:00 EDT.
  base::Time spring_now;
  ASSERT_TRUE(base::Time::FromLocalExploded(
      {.year = 2026, .month = 3, .day_of_month = 8, .hour = 12}, &spring_now));
  base::Time spring_expected_midnight;
  ASSERT_TRUE(base::Time::FromLocalExploded(
      {.year = 2026, .month = 3, .day_of_month = 9, .hour = 0},
      &spring_expected_midnight));
  EXPECT_EQ(spring_expected_midnight,
            GetTaskExpirationTime(
                DeadlineDate{.year = 2026, .month = 3, .day = 8}, spring_now));

  // Fall back on 2026-11-01 (25-hour local day): expires at 2026-11-02
  // 00:00 EST, not 2026-11-01 23:00 EDT.
  base::Time fall_now;
  ASSERT_TRUE(base::Time::FromLocalExploded(
      {.year = 2026, .month = 11, .day_of_month = 1, .hour = 12}, &fall_now));
  base::Time fall_expected_midnight;
  ASSERT_TRUE(base::Time::FromLocalExploded(
      {.year = 2026, .month = 11, .day_of_month = 2, .hour = 0},
      &fall_expected_midnight));
  EXPECT_EQ(fall_expected_midnight,
            GetTaskExpirationTime(
                DeadlineDate{.year = 2026, .month = 11, .day = 1}, fall_now));
}

TEST(LaunchpadTaskTest, GetEarliestActiveDeadlineTime) {
  base::Time now;
  ASSERT_TRUE(base::Time::FromLocalExploded(
      {.year = 2026, .month = 6, .day_of_month = 15, .hour = 10}, &now));

  EXPECT_EQ(std::nullopt,
            GetEarliestActiveDeadlineTime({}, &GetTaskExpirationTime, now));

  LaunchpadTask completed;
  completed.id = "completed";
  completed.status = LaunchpadTask::Status::kCompleted;
  completed.deadline = now + base::Minutes(1);

  LaunchpadTask dismissed;
  dismissed.id = "dismissed";
  dismissed.status = LaunchpadTask::Status::kDismissed;
  dismissed.deadline = now + base::Minutes(2);

  LaunchpadTask no_deadline;
  no_deadline.id = "no_deadline";

  LaunchpadTask expired;
  expired.id = "expired";
  expired.deadline = now;

  LaunchpadTask later;
  later.id = "later";
  later.deadline = now + base::Minutes(10);

  LaunchpadTask earlier;
  earlier.id = "earlier";
  earlier.deadline = now + base::Minutes(5);

  const std::vector<LaunchpadTask> tasks = {completed, dismissed, no_deadline,
                                            expired,   later,     earlier};
  EXPECT_EQ(now + base::Minutes(5),
            GetEarliestActiveDeadlineTime(tasks, &GetTaskExpirationTime, now));

  // Verify nullopt / <= now `get_time` return values are ignored.
  EXPECT_EQ(std::nullopt, GetEarliestActiveDeadlineTime(
                              tasks,
                              [now](const TaskDeadline&, base::Time) {
                                return std::optional(now);
                              },
                              now));
  EXPECT_EQ(std::nullopt, GetEarliestActiveDeadlineTime(
                              tasks,
                              [](const TaskDeadline&,
                                 base::Time) -> std::optional<base::Time> {
                                return std::nullopt;
                              },
                              now));
}

TEST(LaunchpadTaskTest, FilterTasksForSurface) {
  auto make_task = [](std::string id,
                      std::vector<TaskSurface> target_surfaces) {
    LaunchpadTask task;
    task.id = std::move(id);
    task.target_surfaces = std::move(target_surfaces);
    return task;
  };

  const std::vector<LaunchpadTask> all_tasks = {
      make_task("unset", {}),
      make_task("ntp_only", {TaskSurface::kNtp}),
      make_task("context_hub_only", {TaskSurface::kContextHub}),
      make_task("both", {TaskSurface::kNtp, TaskSurface::kContextHub}),
      make_task("unknown_only", {TaskSurface::kUnknown}),
  };

  {
    std::vector<LaunchpadTask> tasks = all_tasks;
    FilterTasksForSurface(tasks, TaskSurface::kNtp);
    ASSERT_EQ(3u, tasks.size());
    EXPECT_EQ("unset", tasks[0].id);
    EXPECT_EQ("ntp_only", tasks[1].id);
    EXPECT_EQ("both", tasks[2].id);
  }
  {
    std::vector<LaunchpadTask> tasks = all_tasks;
    FilterTasksForSurface(tasks, TaskSurface::kContextHub);
    ASSERT_EQ(3u, tasks.size());
    EXPECT_EQ("unset", tasks[0].id);
    EXPECT_EQ("context_hub_only", tasks[1].id);
    EXPECT_EQ("both", tasks[2].id);
  }
}

TEST(LaunchpadTaskTest, FilterTasksForSurfaceUnknownSurfaceCheckDeath) {
  std::vector<LaunchpadTask> tasks;
  EXPECT_CHECK_DEATH(FilterTasksForSurface(tasks, TaskSurface::kUnknown));
}

}  // namespace
}  // namespace launchpad
