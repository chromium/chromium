// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/launchpad/launchpad_deadline_formatter.h"

#include <optional>
#include <string>
#include <vector>

#include "base/test/scoped_libc_timezone_override.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/launchpad/launchpad_task.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace launchpad {
namespace {

TEST(LaunchpadDeadlineFormatterTest, FormatTaskDeadline) {
  base::Time now;
  ASSERT_TRUE(base::Time::FromLocalExploded(
      {.year = 2026, .month = 6, .day_of_month = 15, .hour = 10}, &now));

  // Expired or invalid -> empty string.
  EXPECT_EQ("", FormatTaskDeadline(now, now));
  EXPECT_EQ("", FormatTaskDeadline(base::Time(), now));
  EXPECT_EQ("", FormatTaskDeadline(base::Time::Max(), now));
  EXPECT_EQ("", FormatTaskDeadline(
                    DeadlineDate{.year = 2026, .month = 6, .day = 14}, now));
  EXPECT_EQ("", FormatTaskDeadline(
                    DeadlineDate{.year = 2026, .month = 2, .day = 30}, now));

  // Date-only deadlines. (2026-06-15 is Monday.)
  EXPECT_EQ("Due today",
            FormatTaskDeadline(
                DeadlineDate{.year = 2026, .month = 6, .day = 15}, now));
  EXPECT_EQ("Due tomorrow",
            FormatTaskDeadline(
                DeadlineDate{.year = 2026, .month = 6, .day = 16}, now));
  EXPECT_EQ("Due Saturday",
            FormatTaskDeadline(
                DeadlineDate{.year = 2026, .month = 6, .day = 20}, now));
  EXPECT_EQ("Due Jun 25, 2026",
            FormatTaskDeadline(
                DeadlineDate{.year = 2026, .month = 6, .day = 25}, now));

  // Timed deadlines.
  EXPECT_EQ("Due in 15 min", FormatTaskDeadline(now + base::Minutes(15), now));
  EXPECT_EQ("Due in 1 min", FormatTaskDeadline(now + base::Seconds(1), now));
  EXPECT_EQ(
      "Due in 60 min",
      FormatTaskDeadline(now + base::Minutes(59) + base::Seconds(30), now));
  EXPECT_EQ("Due in 1 hour", FormatTaskDeadline(now + base::Hours(1), now));
  EXPECT_EQ("Due in 1 hour",
            FormatTaskDeadline(now + base::Hours(1) + base::Minutes(30), now));
  EXPECT_EQ("Due in 6 hours", FormatTaskDeadline(now + base::Hours(6), now));
  EXPECT_EQ("Due in 12 hours", FormatTaskDeadline(now + base::Hours(12), now));
  EXPECT_TRUE(FormatTaskDeadline(now + base::Hours(12) + base::Seconds(1), now)
                  .starts_with("Due at "));

  // Timed deadline tomorrow within 12 hours still formats as "Due in N hours".
  base::Time late_now;
  ASSERT_TRUE(base::Time::FromLocalExploded(
      {.year = 2026, .month = 6, .day_of_month = 15, .hour = 22}, &late_now));
  EXPECT_EQ("Due in 4 hours",
            FormatTaskDeadline(late_now + base::Hours(4), late_now));
  EXPECT_TRUE(FormatTaskDeadline(late_now + base::Hours(13), late_now)
                  .starts_with("Due tomorrow at "));
  EXPECT_TRUE(
      FormatTaskDeadline(now + base::Hours(13), now).starts_with("Due at "));
  EXPECT_TRUE(FormatTaskDeadline(now + base::Days(1), now)
                  .starts_with("Due tomorrow at "));
  EXPECT_EQ("Due Saturday", FormatTaskDeadline(now + base::Days(5), now));
  EXPECT_EQ("Due Jun 25, 2026", FormatTaskDeadline(now + base::Days(10), now));
}

TEST(LaunchpadDeadlineFormatterTest, GetNextDeadlineLabelUpdateTime) {
  base::Time now;
  ASSERT_TRUE(base::Time::FromLocalExploded(
      {.year = 2026, .month = 6, .day_of_month = 15, .hour = 10}, &now));
  const base::Time next_midnight = now.LocalMidnight() + base::Days(1);

  EXPECT_EQ(std::nullopt, GetNextDeadlineLabelUpdateTime(now, now));
  EXPECT_EQ(std::nullopt, GetNextDeadlineLabelUpdateTime(base::Time(), now));
  EXPECT_EQ(std::nullopt,
            GetNextDeadlineLabelUpdateTime(base::Time::Max(), now));
  EXPECT_EQ(std::nullopt,
            GetNextDeadlineLabelUpdateTime(
                DeadlineDate{.year = 2026, .month = 2, .day = 30}, now));
  // "Due today" and <= 1 min timed deadlines do not change labels before
  // expiration.
  EXPECT_EQ(
      std::nullopt,
      GetNextDeadlineLabelUpdateTime(
          launchpad::DeadlineDate{.year = 2026, .month = 6, .day = 15}, now));
  EXPECT_EQ(std::nullopt,
            GetNextDeadlineLabelUpdateTime(now + base::Seconds(30), now));
  EXPECT_EQ(std::nullopt,
            GetNextDeadlineLabelUpdateTime(now + base::Minutes(1), now));
  // "Due tomorrow" updates at local midnight.
  EXPECT_EQ(
      next_midnight,
      GetNextDeadlineLabelUpdateTime(
          launchpad::DeadlineDate{.year = 2026, .month = 6, .day = 16}, now));
  EXPECT_EQ(now + base::Seconds(30),
            GetNextDeadlineLabelUpdateTime(
                now + base::Minutes(5) + base::Seconds(30), now));
  EXPECT_EQ(now + base::Minutes(1),
            GetNextDeadlineLabelUpdateTime(now + base::Minutes(15), now));
  EXPECT_EQ(now + base::Microseconds(1),
            GetNextDeadlineLabelUpdateTime(now + base::Hours(1), now));
  EXPECT_EQ("Due in 60 min", FormatTaskDeadline(now + base::Hours(1),
                                                now + base::Microseconds(1)));
  EXPECT_EQ(now + base::Microseconds(1),
            GetNextDeadlineLabelUpdateTime(now + base::Hours(2), now));
  EXPECT_EQ("Due in 1 hour", FormatTaskDeadline(now + base::Hours(2),
                                                now + base::Microseconds(1)));
  EXPECT_EQ(now + base::Minutes(15) + base::Microseconds(1),
            GetNextDeadlineLabelUpdateTime(
                now + base::Hours(2) + base::Minutes(15), now));
  EXPECT_EQ(
      "Due in 1 hour",
      FormatTaskDeadline(now + base::Hours(2) + base::Minutes(15),
                         now + base::Minutes(15) + base::Microseconds(1)));
  EXPECT_EQ(now + base::Microseconds(1),
            GetNextDeadlineLabelUpdateTime(now + base::Hours(12), now));
  EXPECT_EQ("Due in 11 hours", FormatTaskDeadline(now + base::Hours(12),
                                                  now + base::Microseconds(1)));
  EXPECT_EQ(now + base::Seconds(1),
            GetNextDeadlineLabelUpdateTime(
                now + base::Hours(12) + base::Seconds(1), now));
  EXPECT_EQ(now + base::Hours(1),
            GetNextDeadlineLabelUpdateTime(now + base::Hours(13), now));
  EXPECT_EQ(next_midnight,
            GetNextDeadlineLabelUpdateTime(
                DeadlineDate{.year = 2026, .month = 6, .day = 25}, now));
  EXPECT_EQ(next_midnight,
            GetNextDeadlineLabelUpdateTime(now + base::Days(5), now));

  // Timed deadline tomorrow within 12 hours steps hour-by-hour rather than
  // waking at local midnight.
  base::Time late_now;
  ASSERT_TRUE(base::Time::FromLocalExploded(
      {.year = 2026, .month = 6, .day_of_month = 15, .hour = 22}, &late_now));
  EXPECT_EQ(
      late_now + base::Microseconds(1),
      GetNextDeadlineLabelUpdateTime(late_now + base::Hours(4), late_now));
  EXPECT_EQ("Due in 3 hours",
            FormatTaskDeadline(late_now + base::Hours(4),
                               late_now + base::Microseconds(1)));
  EXPECT_EQ(
      late_now + base::Hours(1),
      GetNextDeadlineLabelUpdateTime(late_now + base::Hours(13), late_now));
  EXPECT_EQ("Due in 12 hours", FormatTaskDeadline(late_now + base::Hours(13),
                                                  late_now + base::Hours(1)));
  EXPECT_EQ(
      late_now + base::Microseconds(1),
      GetNextDeadlineLabelUpdateTime(late_now + base::Hours(2), late_now));
  EXPECT_EQ(late_now + base::Hours(1) + base::Microseconds(1),
            GetNextDeadlineLabelUpdateTime(late_now + base::Hours(2),
                                           late_now + base::Hours(1)));
  EXPECT_EQ("Due in 60 min", FormatTaskDeadline(late_now + base::Hours(2),
                                                late_now + base::Hours(1) +
                                                    base::Microseconds(1)));
}

// Windows `Time::Explode` / `FromExploded` query the OS timezone directly and
// ignore `TZ`.
#if !BUILDFLAG(IS_WIN)
TEST(LaunchpadDeadlineFormatterTest,
     GetNextDeadlineLabelUpdateTimeAcrossDstTransitions) {
  base::test::ScopedLibcTimezoneOverride tz("America/New_York");

  // Anchor before the 02:00 DST transition so NextLocalMidnight() crosses the
  // 23-hour / 25-hour day, and pick a timed deadline > 12h after the next
  // midnight so `next_midnight < time - 12h`.
  base::Time spring_now;
  ASSERT_TRUE(base::Time::FromLocalExploded(
      {.year = 2026, .month = 3, .day_of_month = 8, .hour = 1}, &spring_now));
  base::Time spring_expected_midnight;
  ASSERT_TRUE(base::Time::FromLocalExploded(
      {.year = 2026, .month = 3, .day_of_month = 9, .hour = 0},
      &spring_expected_midnight));
  EXPECT_EQ(spring_expected_midnight,
            GetNextDeadlineLabelUpdateTime(
                launchpad::DeadlineDate{.year = 2026, .month = 3, .day = 9},
                spring_now));
  EXPECT_EQ(
      spring_expected_midnight,
      GetNextDeadlineLabelUpdateTime(spring_now + base::Hours(36), spring_now));

  base::Time fall_now;
  ASSERT_TRUE(base::Time::FromLocalExploded(
      {.year = 2026, .month = 11, .day_of_month = 1, .hour = 1}, &fall_now));
  base::Time fall_expected_midnight;
  ASSERT_TRUE(base::Time::FromLocalExploded(
      {.year = 2026, .month = 11, .day_of_month = 2, .hour = 0},
      &fall_expected_midnight));
  EXPECT_EQ(fall_expected_midnight,
            GetNextDeadlineLabelUpdateTime(
                launchpad::DeadlineDate{.year = 2026, .month = 11, .day = 2},
                fall_now));
  EXPECT_EQ(fall_expected_midnight, GetNextDeadlineLabelUpdateTime(
                                        fall_now + base::Hours(38), fall_now));
}
#endif  // !BUILDFLAG(IS_WIN)

TEST(LaunchpadDeadlineFormatterTest, PopulateDeadlineLabels) {
  base::Time now;
  ASSERT_TRUE(base::Time::FromLocalExploded(
      {.year = 2026, .month = 6, .day_of_month = 15, .hour = 10}, &now));

  launchpad::LaunchpadTask active_valid;
  active_valid.id = "active_valid";
  active_valid.deadline =
      launchpad::DeadlineDate{.year = 2026, .month = 6, .day = 15};

  launchpad::LaunchpadTask completed;
  completed.id = "completed";
  completed.status = launchpad::LaunchpadTask::Status::kCompleted;
  completed.deadline = now + base::Hours(2);
  completed.deadline_label = "stale";

  launchpad::LaunchpadTask dismissed;
  dismissed.id = "dismissed";
  dismissed.status = launchpad::LaunchpadTask::Status::kDismissed;
  dismissed.deadline = now + base::Hours(2);
  dismissed.deadline_label = "stale";

  launchpad::LaunchpadTask active_expired;
  active_expired.id = "active_expired";
  active_expired.deadline = now - base::Minutes(1);
  active_expired.deadline_label = "stale";

  launchpad::LaunchpadTask active_invalid;
  active_invalid.id = "active_invalid";
  active_invalid.deadline =
      launchpad::DeadlineDate{.year = 2026, .month = 2, .day = 30};
  active_invalid.deadline_label = "stale";

  launchpad::LaunchpadTask active_unset;
  active_unset.id = "active_unset";
  active_unset.deadline_label = "stale";

  std::vector<launchpad::LaunchpadTask> tasks = {active_valid,   completed,
                                                 dismissed,      active_expired,
                                                 active_invalid, active_unset};
  PopulateDeadlineLabels(tasks, now);

  EXPECT_EQ(tasks[0].deadline_label, "Due today");
  EXPECT_EQ(tasks[1].deadline_label, "");
  EXPECT_EQ(tasks[2].deadline_label, "");
  EXPECT_EQ(tasks[3].deadline_label, "");
  EXPECT_EQ(tasks[4].deadline_label, "");
  EXPECT_EQ(tasks[5].deadline_label, "");
}

}  // namespace
}  // namespace launchpad
