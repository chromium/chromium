// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actuation_flow_logger.h"

#include <algorithm>
#include <utility>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/memory/ptr_util.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "build/build_config.h"
#include "components/actor/core/task_source_info.h"
#include "components/browser_actuator/public/features.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#endif

namespace actor {
namespace {

using Step = ActuationFlowLogger::Step;

void PopulateTimestamp(base::Time time, google::protobuf::Timestamp* out) {
  const base::TimeDelta since_epoch = time - base::Time::UnixEpoch();
  int64_t seconds = since_epoch.InSeconds();
  int64_t nanos = (since_epoch - base::Seconds(seconds)).InNanoseconds();
  if (nanos < 0) {
    --seconds;
    nanos += base::Time::kNanosecondsPerSecond;
  }
  out->set_seconds(seconds);
  out->set_nanos(static_cast<int32_t>(nanos));
}

void PopulateDuration(base::TimeDelta delta, google::protobuf::Duration* out) {
  delta = std::max(delta, base::TimeDelta());
  const int64_t seconds = delta.InSeconds();
  const int64_t nanos = (delta - base::Seconds(seconds)).InNanoseconds();
  out->set_seconds(seconds);
  out->set_nanos(static_cast<int32_t>(nanos));
}

// Task-end steps close the current flow and end the task.
bool IsTaskEndStep(ActuationFlowLogger::StepType type) {
  switch (type) {
    case Step::ACTUATION_TURN_TASK_COMPLETED_RESPONSE_RECEIVED:
    case Step::ACTUATION_TURN_FAILED:
    case Step::ACTUATION_TURN_TASK_STOPPED_BY_USER:
      return true;
    default:
      return false;
  }
}

// End steps close the current flow.
bool IsEndStep(ActuationFlowLogger::StepType type) {
  return type == Step::ACTUATION_TURN_TASK_PAUSED_BY_USER ||
         IsTaskEndStep(type);
}

}  // namespace

struct ActuationFlowLogger::StepParams {
  explicit StepParams(StepType type,
                      base::TimeTicks step_time = base::TimeTicks::Now());
  ~StepParams();

  StepType type;
  base::TimeTicks step_time;
  std::optional<TaskDisposition> task_disposition;
  std::optional<FailureReason> failure_reason;
  std::optional<std::string> failure_code;
};

ActuationFlowLogger::StepParams::StepParams(StepType type,
                                            base::TimeTicks step_time)
    : type(type), step_time(step_time) {}

ActuationFlowLogger::StepParams::~StepParams() = default;

// static
std::unique_ptr<ActuationFlowLogger> ActuationFlowLogger::MaybeCreate(
    const TaskSourceInfo& source_info,
    std::string_view transport_session_id,
    std::optional<TaskId> task_id,
    FlowSink sink,
    browser_actuator::BrowserActuatorClient client) {
  if (!base::FeatureList::IsEnabled(
          browser_actuator::kBrowserActuatorFlowLogging) ||
      source_info.type != TaskSourceInfo::Client::kBrowserActuator ||
      transport_session_id.empty() || !sink) {
    return nullptr;
  }
  std::optional<int32_t> raw_task_id;
  if (task_id && !task_id->is_null()) {
    raw_task_id = task_id->value();
  }
  return base::WrapUnique(new ActuationFlowLogger(
      std::string(transport_session_id), raw_task_id, client, std::move(sink)));
}

// static
std::string ActuationFlowLogger::FormatFailureCode(
    FailureReason failure_reason) {
  if (failure_reason == ActuationTurnMetadata::UNKNOWN_FAILURE_REASON) {
    return "UNKNOWN";
  }
  return base::StrCat(
      {"ACT_", base::NumberToString(static_cast<int>(failure_reason))});
}

// static
ActuationFlowLogger::Platform ActuationFlowLogger::GetCurrentPlatform() {
#if BUILDFLAG(IS_ANDROID)
  return base::android::device_info::is_desktop()
             ? browser_actuator::BrowserActuatorFlow::PLATFORM_ANDROID_DESKTOP
             : browser_actuator::BrowserActuatorFlow::PLATFORM_ANDROID;
#else
  return browser_actuator::BrowserActuatorFlow::PLATFORM_DESKTOP;
#endif
}

ActuationFlowLogger::ActuationFlowLogger(
    std::string transport_session_id,
    std::optional<int32_t> task_id,
    browser_actuator::BrowserActuatorClient client,
    FlowSink sink)
    : transport_session_id_(std::move(transport_session_id)),
      task_id_(task_id),
      client_(client),
      sink_(std::move(sink)) {
  CHECK(!transport_session_id_.empty());
  CHECK(sink_);
}

ActuationFlowLogger::~ActuationFlowLogger() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  Flush();
}

void ActuationFlowLogger::LogCreateTask(std::optional<int32_t> turn_index) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (task_ended_) {
    return;
  }
  current_turn_index_ = turn_index;
  RecordStep(StepParams(Step::ACTUATION_TURN_FLOW_START));
}

void ActuationFlowLogger::LogActuationPaused() {
  RecordStep(StepParams(Step::ACTUATION_TURN_TASK_PAUSED_BY_USER));
}

void ActuationFlowLogger::LogActuationResumed() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // A resume is only valid after a pause closed the previous flow.
  if (task_ended_ || is_flow_open_) {
    return;
  }
  // Pausing closed the previous flow, so the resume starts a new one.
  const base::TimeTicks now = base::TimeTicks::Now();
  RecordStep(StepParams(Step::ACTUATION_TURN_FLOW_START, now));
  // The resume flow does not belong to a turn. A later FLOW_START for the
  // current turn starts a new task step instead of continuing this flow.
  open_flow_turn_index_.reset();
  RecordStep(StepParams(Step::ACTUATION_TURN_TASK_RESUMED_BY_USER, now));
}

std::optional<int32_t> ActuationFlowLogger::LogTaskCompleted() {
  return RecordStep(
      StepParams(Step::ACTUATION_TURN_TASK_COMPLETED_RESPONSE_RECEIVED));
}

std::optional<int32_t> ActuationFlowLogger::LogTaskStoppedByUser(
    TaskDisposition task_disposition) {
  StepParams params(Step::ACTUATION_TURN_TASK_STOPPED_BY_USER);
  params.task_disposition = task_disposition;
  return RecordStep(params);
}

std::optional<int32_t> ActuationFlowLogger::LogActuationFailed(
    FailureReason failure_reason,
    std::optional<std::string_view> failure_code) {
  StepParams params(Step::ACTUATION_TURN_FAILED);
  params.failure_reason = failure_reason;
  params.failure_code = (failure_code && !failure_code->empty())
                            ? std::string(*failure_code)
                            : FormatFailureCode(failure_reason);
  return RecordStep(params);
}

void ActuationFlowLogger::Flush() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  is_flow_open_ = false;
  open_flow_turn_index_.reset();
  if (!pending_flow_) {
    return;
  }
  std::vector<browser_actuator::BrowserActuatorFlow> flows;
  flows.push_back(*std::exchange(pending_flow_, std::nullopt));
  sink_.Run(transport_session_id_, task_id_, client_, std::move(flows));
}

std::optional<int32_t> ActuationFlowLogger::RecordStep(
    const StepParams& params) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (task_ended_) {
    return std::nullopt;
  }

  const std::optional<int32_t> task_step_index = AdvanceFlow(params);
  if (!pending_flow_) {
    StartNewFlow(params.step_time);
  }

  Step* step = pending_flow_->add_steps();
  step->set_type(params.type);
  PopulateDuration(params.step_time - flow_start_ticks_,
                   step->mutable_time_offset());

  ActuationTurnMetadata* metadata = step->mutable_actuation_turn_metadata();
  if (params.task_disposition) {
    metadata->set_task_disposition(*params.task_disposition);
  }
  if (params.failure_reason) {
    metadata->set_failure_reason(*params.failure_reason);
  }
  if (current_turn_index_) {
    metadata->set_turn_index(*current_turn_index_);
  }
  if (params.failure_code) {
    metadata->set_failure_code(*params.failure_code);
  }
  if (task_step_index) {
    metadata->set_task_step_index(*task_step_index);
  }

  if (IsTaskEndStep(params.type)) {
    task_ended_ = true;
  }
  // Flush on every end step so that each finished flow reaches the sink right
  // away instead of waiting for teardown.
  if (IsEndStep(params.type)) {
    Flush();
  }
  return task_step_index;
}

std::optional<int32_t> ActuationFlowLogger::AdvanceFlow(
    const StepParams& params) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (params.type != Step::ACTUATION_TURN_FLOW_START) {
    // A step logged after an end step and before the next FLOW_START (for
    // example, a stop or failure while paused) keeps the `task_step_index` of
    // the flow that it follows. `RecordStep()` sends it in a standalone flow
    // without an `ACTUATION_TURN_FLOW_START` step.
    return task_step_index_ > 0 ? std::make_optional(task_step_index_)
                                : std::nullopt;
  }

  // A repeated FLOW_START for the turn whose flow is still open continues that
  // flow instead of starting a new task step. Unturned FLOW_START steps always
  // start a new task step.
  if (is_flow_open_ && open_flow_turn_index_.has_value() &&
      open_flow_turn_index_ == current_turn_index_) {
    return task_step_index_;
  }

  Flush();
  ++task_step_index_;
  is_flow_open_ = true;
  open_flow_turn_index_ = current_turn_index_;
  StartNewFlow(params.step_time);
  return task_step_index_;
}

void ActuationFlowLogger::StartNewFlow(base::TimeTicks step_time) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  flow_start_ticks_ = step_time;
  // Convert `step_time` to wall-clock time, since steps may be backdated.
  const base::Time wall_start =
      base::Time::Now() - (base::TimeTicks::Now() - step_time);
  pending_flow_.emplace();
  PopulateTimestamp(wall_start, pending_flow_->mutable_start_walltime());
  pending_flow_->set_platform(GetCurrentPlatform());
}

}  // namespace actor
