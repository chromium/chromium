// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TASK_UI_ACTOR_TASK_UI_METRICS_H_
#define CHROME_BROWSER_ACTOR_TASK_UI_ACTOR_TASK_UI_METRICS_H_

#include <string_view>

#include "base/time/time.h"
#include "chrome/browser/actor/task_ui/actor_task_client_ui_config.h"
#include "chrome/browser/actor/task_ui/actor_task_ui_model.h"

namespace actor {

struct TaskSourceInfo;

// Controls invoked on `ActorTaskUiModel`.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(ActorTaskUiControl)
enum class ActorTaskUiControl {
  kStop = 0,
  kPause = 1,
  kTakeOver = 2,
  kResume = 3,
  kMaxValue = kResume,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/actor/enums.xml:ActorTaskUiControl)

// Terminal outcomes of a task tracked by `ActorTaskUiModel`.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(ActorTaskUiOutcome)
enum class ActorTaskUiOutcome {
  kSucceeded = 0,
  kFailed = 1,
  kCancelled = 2,
  kMaxValue = kCancelled,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/actor/enums.xml:ActorTaskUiOutcome)

// Kinds of user requests surfaced by `ActorTaskUiModel`.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(ActorTaskUiUserRequestKind)
enum class ActorTaskUiUserRequestKind {
  kConfirmation = 0,
  kReply = 1,
  kActOnPage = 2,
  kSignIn = 3,
  kOther = 4,
  kMaxValue = kOther,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/actor/enums.xml:ActorTaskUiUserRequestKind)

// Resolves `client_id` via `ActorTaskClientUiConfig::ForClient()`, falling back
// to `source_info` when `client_id` is empty.
ActorTaskClientUiConfig::MetricId GetActorTaskUiClientMetricId(
    std::string_view client_id,
    const TaskSourceInfo& source_info);

// Records that a new task started in `ActorTaskUiModel` for `client`.
void RecordActorTaskUiTaskStarted(ActorTaskClientUiConfig::MetricId client);

// Records the elapsed time between task creation and its first worklog status.
void RecordActorTaskUiTimeToFirstStatus(base::TimeDelta duration);

// Records that a user request of `kind` was surfaced by `ActorTaskUiModel`.
void RecordActorTaskUiUserRequestShown(
    ActorTaskUiModel::UserRequest::Kind kind);

// Records that a pending user request of `kind` was answered and the task left
// `kNeedsUser` without failing, pausing, or being cancelled.
void RecordActorTaskUiUserRequestAnswered(
    ActorTaskUiModel::UserRequest::Kind kind);

// Records that `control` was executed by `ActorTaskUiModel`.
void RecordActorTaskUiControl(ActorTaskUiModel::Control control);

// Records the terminal `outcome` of a task in `ActorTaskUiModel`.
void RecordActorTaskUiTaskOutcome(ActorTaskUiOutcome outcome);

// Records once at task completion whether the user took over the task at least
// once (through `ActorTaskUiModel` or directly on `ActorTask`).
void RecordActorTaskUiTaskHadTakeOver(bool had_take_over);

// Records once at task completion whether the user stopped the task through
// `ActorTaskUiModel`.
void RecordActorTaskUiTaskWasStopped(bool was_stopped);

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TASK_UI_ACTOR_TASK_UI_METRICS_H_
