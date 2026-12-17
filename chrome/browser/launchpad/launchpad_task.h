// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_LAUNCHPAD_LAUNCHPAD_TASK_H_
#define CHROME_BROWSER_LAUNCHPAD_LAUNCHPAD_TASK_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/function_ref.h"
#include "base/time/time.h"
#include "url/gurl.h"

namespace launchpad {

// Gmail reference from which a `LaunchpadTask` was generated.
struct GmailReference {
  GURL url;
  std::string subject;
};

// Chrome history entry reference from which a `LaunchpadTask` was generated.
struct ChromeHistoryEntry {
  GURL url;
  std::string title;
  base::Time visit_timestamp;
};

// Source reference from which a `LaunchpadTask` was generated.
using SourceReference = std::variant<GmailReference, ChromeHistoryEntry>;

// Next-step browser action opened directly by the user.
struct HumanAction {
  GURL target_url;
};

// Next-step browser action that opens cited source references together (e.g.,
// in a tab group).
struct ViewReferencesAction {
  std::vector<SourceReference> references;
};

// Next-step agentic browser action.
struct BrowserTaskAction {
  GURL target_url;
  std::string action_prompt;
};

// Actionable next step associated with a `LaunchpadTask`.
struct LaunchpadAction {
  using Payload =
      std::variant<HumanAction, ViewReferencesAction, BrowserTaskAction>;

  // Concise user-facing CTA button label; may be empty (UI falls back to a
  // default label).
  std::string label;
  Payload payload;
};

// Timezone-independent calendar date (YYYY-MM-DD) for a task deadline.
struct DeadlineDate {
  int32_t year = 0;
  int32_t month = 0;
  int32_t day = 0;

  bool operator==(const DeadlineDate&) const = default;
};

// Returns true if `date` is a valid proleptic Gregorian calendar date in
// 0001-01-01..9999-12-31.
bool IsValidDeadlineDate(const DeadlineDate& date);

// Returns true if `time` is a valid non-null, non-max timestamp after the
// Windows epoch.
bool IsValidTimestamp(base::Time time);

// Deadline after which a `LaunchpadTask` is past due or no longer relevant.
using TaskDeadline = std::variant<DeadlineDate, base::Time>;

// Returns true if `deadline` has expired as of `now` (in the local timezone for
// `DeadlineDate`, or UTC comparison for `base::Time`). Returns false for
// invalid deadlines.
bool IsTaskDeadlineExpired(const TaskDeadline& deadline,
                           base::Time now = base::Time::Now());

// Returns the next `base::Time` at which `deadline` expires after `now`, or
// `std::nullopt` if already expired or invalid.
std::optional<base::Time> GetTaskExpirationTime(
    const TaskDeadline& deadline,
    base::Time now = base::Time::Now());

// UI surface where a Launchpad task can be displayed.
enum class TaskSurface {
  // Unrecognized surface restriction from the server; excluded when filtering
  // for any known surface.
  kUnknown = 0,
  kNtp = 1,
  kContextHub = 2,
  kMaxValue = kContextHub,
};

// Structure representing a Launchpad task stored in `TasksStore`.
struct LaunchpadTask {
  enum class Status {
    kActive,
    kCompleted,
    kDismissed,
    kMaxValue = kDismissed,
  };

  // Unique identifier for the task, formatted as a UUID string assigned
  // server-side.
  std::string id;
  std::string title;
  std::string description;

  // Status of the task.
  Status status = Status::kActive;

  // Importance score from 0.0 to 1.0.
  float importance_score = 0.0f;

  // Source references from which the task was generated.
  std::vector<SourceReference> source_references;

  // Structured next-step actions for completing or continuing this task.
  std::vector<LaunchpadAction> actions;

  // Optional deadline after which this task is past due or no longer relevant.
  std::optional<TaskDeadline> deadline;

  // UI surfaces where this task should be displayed. Empty when unset, which
  // makes the task visible on all surfaces.
  std::vector<TaskSurface> target_surfaces;

  // Localized deadline label populated by the UI layer (`LaunchpadPageHandler`)
  // before serving to WebUI (e.g., "Due today", "Due in 2 hours"), or empty
  // when unset or expired.
  std::string deadline_label;
};

// Generation state and status metadata tracked by `LaunchpadService`.
struct TasksGenerationMetadata {
  bool is_generating = false;
  // Server-reported timestamp of when the returned tasks were last freshly
  // generated, or `std::nullopt` if unavailable.
  std::optional<base::Time> last_generation_time;
  bool has_error = false;
};

// Removes active tasks whose deadline has expired as of `now` from `tasks`.
void FilterExpiredTasks(std::vector<LaunchpadTask>& tasks,
                        base::Time now = base::Time::Now());

// Removes tasks that do not target `surface` from `tasks`. Tasks with an empty
// `target_surfaces` list are retained on all surfaces. `surface` must not be
// `TaskSurface::kUnknown`.
void FilterTasksForSurface(std::vector<LaunchpadTask>& tasks,
                           TaskSurface surface);

// Returns the earliest timestamp strictly after `now` computed by `get_time`
// across active `tasks` that have a deadline, or `std::nullopt` if none.
std::optional<base::Time> GetEarliestActiveDeadlineTime(
    base::span<const LaunchpadTask> tasks,
    base::FunctionRef<std::optional<base::Time>(const TaskDeadline&,
                                                base::Time)> get_time,
    base::Time now = base::Time::Now());

// Maximum UTF-8 byte length accepted for a Launchpad task ID over IPC.
inline constexpr size_t kMaxTaskIdLength = 256;

// Returns true if `task_id` is non-empty, valid UTF-8, and within
// `kMaxTaskIdLength`.
bool IsValidTaskId(std::string_view task_id);

// User feedback on a `LaunchpadTask`.
struct TaskFeedback {
  std::string task_id;
  bool liked = false;
};

}  // namespace launchpad

#endif  // CHROME_BROWSER_LAUNCHPAD_LAUNCHPAD_TASK_H_
