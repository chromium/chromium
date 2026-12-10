// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/launchpad/launchpad_deadline_formatter.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "base/i18n/icubridge/date_time_formatter.h"
#include "base/i18n/icubridge/icu_bridge.h"
#include "base/i18n/time_formatting.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "chrome/browser/launchpad/launchpad_task.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"

namespace launchpad {

namespace {

// Returns the whole-day difference between `(year, month, day)` and
// `local_today` in the local calendar, or `std::nullopt` if out of range for
// `base::Time::FromUTCExploded`.
std::optional<int> GetLocalCalendarDaysDiff(int year,
                                            int month,
                                            int day,
                                            base::Time now) {
  base::Time::Exploded local_today;
  now.LocalExplode(&local_today);
  if (!local_today.HasValidValues()) {
    return std::nullopt;
  }
  base::Time target_utc;
  base::Time today_utc;
  if (!base::Time::FromUTCExploded(
          {.year = year, .month = month, .day_of_month = day}, &target_utc) ||
      !base::Time::FromUTCExploded({.year = local_today.year,
                                    .month = local_today.month,
                                    .day_of_month = local_today.day_of_month},
                                   &today_utc)) {
    return std::nullopt;
  }
  return (target_utc - today_utc).InDays();
}

std::optional<int> GetLocalCalendarDaysDiff(base::Time time, base::Time now) {
  base::Time::Exploded exploded;
  time.LocalExplode(&exploded);
  if (!exploded.HasValidValues()) {
    return std::nullopt;
  }
  return GetLocalCalendarDaysDiff(exploded.year, exploded.month,
                                  exploded.day_of_month, now);
}

// Formats a deadline `days_diff >= 2` local calendar days in the future:
// weekday name within the next week (`days_diff < 7`), otherwise short date.
std::string FormatFutureDayDeadline(base::Time local_time, int days_diff) {
  if (days_diff < 7) {
    return "Due " + base::UTF16ToUTF8(
                        base::i18n::IcuBridge::GetInstance()
                            .date_time_formatter()
                            .Format(local_time,
                                    base::i18n::datetime_options::E::Long()));
  }
  return "Due " + base::UTF16ToUTF8(base::TimeFormatShortDate(local_time));
}

std::string FormatDateDeadline(const DeadlineDate& date, base::Time now) {
  if (!IsValidDeadlineDate(date)) {
    return std::string();
  }
  std::optional<int> days_diff =
      GetLocalCalendarDaysDiff(date.year, date.month, date.day, now);
  if (!days_diff.has_value() || *days_diff < 0) {
    return std::string();
  }
  if (*days_diff == 0) {
    return "Due today";
  }
  if (*days_diff == 1) {
    return "Due tomorrow";
  }
  base::Time local_date;
  if (!base::Time::FromLocalExploded({.year = date.year,
                                      .month = date.month,
                                      .day_of_month = date.day,
                                      .hour = 12},
                                     &local_date)) {
    return std::string();
  }
  return FormatFutureDayDeadline(local_date, *days_diff);
}

std::string FormatTimedDeadline(base::Time time, base::Time now) {
  if (!IsValidTimestamp(time) || time <= now) {
    return std::string();
  }
  const base::TimeDelta diff = time - now;
  if (diff < base::Hours(1)) {
    const int64_t mins = diff.CeilToMultiple(base::Minutes(1)).InMinutes();
    return "Due in " + base::NumberToString(mins) + " min";
  }
  if (diff <= base::Hours(12)) {
    const int64_t hours = diff.InHours();
    return hours == 1 ? "Due in 1 hour"
                      : "Due in " + base::NumberToString(hours) + " hours";
  }
  std::optional<int> days_diff = GetLocalCalendarDaysDiff(time, now);
  if (!days_diff.has_value()) {
    return std::string();
  }
  if (*days_diff == 0) {
    return "Due at " + base::UTF16ToUTF8(base::TimeFormatTimeOfDay(time));
  }
  if (*days_diff == 1) {
    return "Due tomorrow at " +
           base::UTF16ToUTF8(base::TimeFormatTimeOfDay(time));
  }
  return FormatFutureDayDeadline(time, *days_diff);
}

std::optional<base::Time> GetNextDateDeadlineUpdateTime(
    const DeadlineDate& date,
    base::Time now) {
  if (!IsValidDeadlineDate(date)) {
    return std::nullopt;
  }
  std::optional<int> days_diff =
      GetLocalCalendarDaysDiff(date.year, date.month, date.day, now);
  if (!days_diff.has_value() || *days_diff <= 0) {
    // "Due today" stays unchanged until midnight expiration, which
    // `LaunchpadService` handles.
    return std::nullopt;
  }
  return now.NextLocalMidnight();
}

std::optional<base::Time> GetNextTimedDeadlineUpdateTime(base::Time time,
                                                         base::Time now) {
  if (!IsValidTimestamp(time) || time <= now) {
    return std::nullopt;
  }
  const base::TimeDelta diff = time - now;
  if (diff <= base::Minutes(1)) {
    // "Due in 1 min" stays unchanged until expiration, which
    // `LaunchpadService` handles.
    return std::nullopt;
  }
  if (diff < base::Hours(1)) {
    const base::TimeDelta rem = diff % base::Minutes(1);
    const base::TimeDelta step = rem.is_zero() ? base::Minutes(1) : rem;
    base::Time next = now + step;
    return next < time ? std::optional(next) : std::nullopt;
  }
  if (diff <= base::Hours(12)) {
    // `FormatTaskDeadline()` floors hours via `diff.InHours()`, so step just
    // past the next whole-hour boundary to decrement the displayed hour.
    const base::TimeDelta step =
        (diff % base::Hours(1)) + base::Microseconds(1);
    base::Time next = now + step;
    return next < time ? std::optional(next) : std::nullopt;
  }
  const base::Time next_midnight = now.NextLocalMidnight();
  std::optional<int> days_diff = GetLocalCalendarDaysDiff(time, now);
  if (!days_diff.has_value()) {
    return std::nullopt;
  }
  base::Time next = next_midnight;
  if (*days_diff <= 1) {
    next = std::min(next, time - base::Hours(12));
  }
  return next < time ? std::optional(next) : std::nullopt;
}

}  // namespace

std::string FormatTaskDeadline(const TaskDeadline& deadline, base::Time now) {
  if (IsTaskDeadlineExpired(deadline, now)) {
    return std::string();
  }
  // TODO(crbug.com/585642638): Localize deadline label strings via
  // `l10n_util` / `IDS_*` resources once UX copy is finalized.
  return std::visit(
      absl::Overload{
          [now](const DeadlineDate& date) {
            return FormatDateDeadline(date, now);
          },
          [now](base::Time time) { return FormatTimedDeadline(time, now); },
      },
      deadline);
}

std::optional<base::Time> GetNextDeadlineLabelUpdateTime(
    const TaskDeadline& deadline,
    base::Time now) {
  if (IsTaskDeadlineExpired(deadline, now)) {
    return std::nullopt;
  }
  return std::visit(absl::Overload{
                        [now](const DeadlineDate& date) {
                          return GetNextDateDeadlineUpdateTime(date, now);
                        },
                        [now](base::Time time) {
                          return GetNextTimedDeadlineUpdateTime(time, now);
                        },
                    },
                    deadline);
}

void PopulateDeadlineLabels(std::vector<LaunchpadTask>& tasks, base::Time now) {
  for (LaunchpadTask& task : tasks) {
    if (task.status == LaunchpadTask::Status::kActive &&
        task.deadline.has_value()) {
      task.deadline_label = FormatTaskDeadline(*task.deadline, now);
    } else {
      task.deadline_label.clear();
    }
  }
}

}  // namespace launchpad
