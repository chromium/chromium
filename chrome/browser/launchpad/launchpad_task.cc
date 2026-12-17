// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/launchpad/launchpad_task.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <string_view>
#include <tuple>
#include <variant>

#include "base/check.h"
#include "base/containers/span.h"
#include "base/functional/function_ref.h"
#include "base/strings/string_util.h"
#include "base/time/time.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"

namespace launchpad {

bool IsValidDeadlineDate(const DeadlineDate& date) {
  if (date.year < 1 || date.year > 9999 || date.month < 1 || date.month > 12 ||
      date.day < 1) {
    return false;
  }
  static constexpr std::array<int, 12> kDaysInMonth = {
      31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31,
  };
  int max_day = kDaysInMonth[static_cast<size_t>(date.month - 1)];
  if (date.month == 2 &&
      ((date.year % 4 == 0 && date.year % 100 != 0) || date.year % 400 == 0)) {
    max_day = 29;
  }
  return date.day <= max_day;
}

bool IsValidTimestamp(base::Time time) {
  return time > base::Time() && !time.is_max();
}

bool IsValidTaskId(std::string_view task_id) {
  return !task_id.empty() && task_id.size() <= kMaxTaskIdLength &&
         base::IsStringUTF8(task_id);
}

bool IsTaskDeadlineExpired(const TaskDeadline& deadline, base::Time now) {
  return std::visit(absl::Overload{
                        [now](const DeadlineDate& date) {
                          if (!IsValidDeadlineDate(date)) {
                            return false;
                          }
                          base::Time::Exploded local_today;
                          now.LocalExplode(&local_today);
                          if (!local_today.HasValidValues()) {
                            return false;
                          }
                          return std::tie(date.year, date.month, date.day) <
                                 std::tie(local_today.year, local_today.month,
                                          local_today.day_of_month);
                        },
                        [now](base::Time time) {
                          if (!IsValidTimestamp(time)) {
                            return false;
                          }
                          return time <= now;
                        },
                    },
                    deadline);
}

std::optional<base::Time> GetTaskExpirationTime(const TaskDeadline& deadline,
                                                base::Time now) {
  if (IsTaskDeadlineExpired(deadline, now)) {
    return std::nullopt;
  }
  return std::visit(
      absl::Overload{
          [](const DeadlineDate& date) -> std::optional<base::Time> {
            if (!IsValidDeadlineDate(date)) {
              return std::nullopt;
            }
            // Anchor at local noon before advancing 1 day and taking
            // `LocalMidnight()` so 23/25-hour DST transitions still land on the
            // next calendar day's midnight. Note: `base::WallClockTimer` only
            // recomputes its `TimeTicks` delta on `Start()` and
            // `PowerSuspendObserver::OnResume()`, so a `DeadlineDate` timer
            // armed before a manual timezone change without suspend/resume will
            // fire at the previously resolved UTC instant.
            base::Time target_noon;
            if (!base::Time::FromLocalExploded({.year = date.year,
                                                .month = date.month,
                                                .day_of_month = date.day,
                                                .hour = 12},
                                               &target_noon)) {
              return std::nullopt;
            }
            base::Time next_midnight =
                (target_noon + base::Days(1)).LocalMidnight();
            return IsValidTimestamp(next_midnight)
                       ? std::optional(next_midnight)
                       : std::nullopt;
          },
          [now](base::Time time) -> std::optional<base::Time> {
            if (!IsValidTimestamp(time) || time <= now) {
              return std::nullopt;
            }
            return time;
          },
      },
      deadline);
}

void FilterExpiredTasks(std::vector<LaunchpadTask>& tasks, base::Time now) {
  std::erase_if(tasks, [now](const LaunchpadTask& task) {
    return task.status == LaunchpadTask::Status::kActive &&
           task.deadline.has_value() &&
           IsTaskDeadlineExpired(*task.deadline, now);
  });
}

void FilterTasksForSurface(std::vector<LaunchpadTask>& tasks,
                           TaskSurface surface) {
  CHECK(surface != TaskSurface::kUnknown);
  std::erase_if(tasks, [surface](const LaunchpadTask& task) {
    return !task.target_surfaces.empty() &&
           !std::ranges::contains(task.target_surfaces, surface);
  });
}

std::optional<base::Time> GetEarliestActiveDeadlineTime(
    base::span<const LaunchpadTask> tasks,
    base::FunctionRef<std::optional<base::Time>(const TaskDeadline&,
                                                base::Time)> get_time,
    base::Time now) {
  std::optional<base::Time> earliest;
  for (const LaunchpadTask& task : tasks) {
    if (task.status != LaunchpadTask::Status::kActive ||
        !task.deadline.has_value()) {
      continue;
    }
    std::optional<base::Time> candidate = get_time(*task.deadline, now);
    if (!candidate.has_value() || *candidate <= now) {
      continue;
    }
    if (!earliest.has_value() || *candidate < *earliest) {
      earliest = candidate;
    }
  }
  return earliest;
}

}  // namespace launchpad
