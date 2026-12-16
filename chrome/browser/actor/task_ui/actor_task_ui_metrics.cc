// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/task_ui/actor_task_ui_metrics.h"

#include <string_view>

#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/time/time.h"
#include "chrome/browser/actor/task_ui/actor_task_client_ui_config.h"
#include "components/actor/core/task_source_info.h"

namespace actor {

namespace {

ActorTaskUiControl ToMetricControl(ActorTaskUiModel::Control control) {
  switch (control) {
    case ActorTaskUiModel::Control::kStop:
      return ActorTaskUiControl::kStop;
    case ActorTaskUiModel::Control::kPause:
      return ActorTaskUiControl::kPause;
    case ActorTaskUiModel::Control::kTakeOver:
      return ActorTaskUiControl::kTakeOver;
    case ActorTaskUiModel::Control::kResume:
      return ActorTaskUiControl::kResume;
  }
  NOTREACHED();
}

ActorTaskUiUserRequestKind ToMetricUserRequestKind(
    ActorTaskUiModel::UserRequest::Kind kind) {
  switch (kind) {
    case ActorTaskUiModel::UserRequest::Kind::kConfirmation:
      return ActorTaskUiUserRequestKind::kConfirmation;
    case ActorTaskUiModel::UserRequest::Kind::kReply:
      return ActorTaskUiUserRequestKind::kReply;
    case ActorTaskUiModel::UserRequest::Kind::kActOnPage:
      return ActorTaskUiUserRequestKind::kActOnPage;
    case ActorTaskUiModel::UserRequest::Kind::kSignIn:
      return ActorTaskUiUserRequestKind::kSignIn;
    case ActorTaskUiModel::UserRequest::Kind::kOther:
      return ActorTaskUiUserRequestKind::kOther;
  }
  NOTREACHED();
}

}  // namespace

ActorTaskClientUiConfig::MetricId GetActorTaskUiClientMetricId(
    std::string_view client_id,
    const TaskSourceInfo& source_info) {
  if (!client_id.empty()) {
    return ActorTaskClientUiConfig::ForClient(client_id).metric_id;
  }
  if (source_info.conversation) {
    switch (source_info.conversation->provider) {
      case TaskSourceInfo::Conversation::Provider::kGemini:
        return ActorTaskClientUiConfig::MetricId::kGemini;
    }
  }
  return ActorTaskClientUiConfig::MetricId::kUnknown;
}

void RecordActorTaskUiTaskStarted(ActorTaskClientUiConfig::MetricId client) {
  base::UmaHistogramEnumeration("Actor.TaskUi.TaskStarted", client);
}

void RecordActorTaskUiTimeToFirstStatus(base::TimeDelta duration) {
  base::UmaHistogramMediumTimes("Actor.TaskUi.TimeToFirstStatus", duration);
}

void RecordActorTaskUiUserRequestShown(
    ActorTaskUiModel::UserRequest::Kind kind) {
  base::UmaHistogramEnumeration("Actor.TaskUi.UserRequest.Shown",
                                ToMetricUserRequestKind(kind));
}

void RecordActorTaskUiUserRequestAnswered(
    ActorTaskUiModel::UserRequest::Kind kind) {
  base::UmaHistogramEnumeration("Actor.TaskUi.UserRequest.Answered",
                                ToMetricUserRequestKind(kind));
}

void RecordActorTaskUiControl(ActorTaskUiModel::Control control) {
  base::UmaHistogramEnumeration("Actor.TaskUi.Control",
                                ToMetricControl(control));
}

void RecordActorTaskUiTaskOutcome(ActorTaskUiOutcome outcome) {
  base::UmaHistogramEnumeration("Actor.TaskUi.TaskOutcome", outcome);
}

void RecordActorTaskUiTaskHadTakeOver(bool had_take_over) {
  base::UmaHistogramBoolean("Actor.TaskUi.TaskHadTakeOver", had_take_over);
}

void RecordActorTaskUiTaskWasStopped(bool was_stopped) {
  base::UmaHistogramBoolean("Actor.TaskUi.TaskWasStopped", was_stopped);
}

}  // namespace actor
