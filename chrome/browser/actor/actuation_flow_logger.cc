// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actuation_flow_logger.h"

#include <algorithm>
#include <utility>
#include <vector>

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
using optimization_guide::proto::Action;
using LatencyStep =
    optimization_guide::proto::ActionsResult::LatencyInformation::LatencyStep;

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

const Action* FindAction(const ActuationFlowLogger::Actions& actions,
                         int32_t index) {
  return index >= 0 && index < actions.size() ? &actions.Get(index) : nullptr;
}

bool IsZeroMsWait(const Action* action) {
  return action && action->action_case() == Action::kWait &&
         action->wait().has_wait_time_ms() &&
         action->wait().wait_time_ms() == 0;
}

std::optional<int32_t> GetActionCase(const Action* action) {
  if (!action || action->action_case() == Action::ACTION_NOT_SET) {
    return std::nullopt;
  }
  return static_cast<int32_t>(action->action_case());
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
  StepParams(StepParams&&) noexcept;
  StepParams& operator=(StepParams&&) noexcept;
  ~StepParams();

  StepType type;
  base::TimeTicks step_time;
  std::optional<int32_t> action_case;
  std::optional<int32_t> action_index;
  std::optional<TaskDisposition> task_disposition;
  std::vector<int32_t> tab_ids;
  std::optional<FailureReason> failure_reason;
  std::optional<int32_t> action_result_code;
  std::optional<std::string> failure_code;
};

ActuationFlowLogger::StepParams::StepParams(StepType type,
                                            base::TimeTicks step_time)
    : type(type), step_time(step_time) {}

ActuationFlowLogger::StepParams::StepParams(StepParams&&) noexcept = default;
ActuationFlowLogger::StepParams& ActuationFlowLogger::StepParams::operator=(
    StepParams&&) noexcept = default;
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

void ActuationFlowLogger::LogLatencyInfo(
    const optimization_guide::proto::ActionsResult& actions_result,
    base::TimeTicks perform_actions_start_time,
    const Actions& actions) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (task_ended_ || !is_flow_open_ ||
      !actions_result.has_latency_information()) {
    return;
  }

  const auto& latency_steps =
      actions_result.latency_information().latency_steps();
  std::vector<StepParams> pending_steps;
  pending_steps.reserve(static_cast<size_t>(latency_steps.size()) * 2);

  auto append_action_step = [&pending_steps](StepType type,
                                             int32_t action_index,
                                             base::TimeTicks step_time) {
    StepParams params(type, step_time);
    params.action_index = action_index;
    pending_steps.push_back(std::move(params));
  };
  auto append_tab_step = [&pending_steps](StepType type,
                                          std::optional<int32_t> tab_id,
                                          base::TimeTicks step_time) {
    StepParams params(type, step_time);
    if (tab_id.has_value()) {
      params.tab_ids.push_back(*tab_id);
    }
    pending_steps.push_back(std::move(params));
  };

  for (const LatencyStep& step : latency_steps) {
    const base::TimeTicks start_time =
        perform_actions_start_time +
        base::Milliseconds(step.latency_start_ms());
    const base::TimeTicks end_time =
        perform_actions_start_time + base::Milliseconds(step.latency_stop_ms());

    switch (step.step_case()) {
      case LatencyStep::kAction: {
        const int32_t batch_index = step.action().action_index();
        const Action* action = FindAction(actions, batch_index);
        if (IsZeroMsWait(action)) {
          break;
        }
        const int32_t turn_action_index =
            batch_index + number_of_actions_in_current_turn_;
        StepParams start_params(Step::ACTUATION_TURN_ACTION_EXECUTION_START,
                                start_time);
        start_params.action_index = turn_action_index;
        start_params.action_case = GetActionCase(action);
        pending_steps.push_back(std::move(start_params));

        if (actions_result.has_index_of_failed_action() &&
            actions_result.index_of_failed_action() >= 0 &&
            batch_index == actions_result.index_of_failed_action()) {
          StepParams failed_params(Step::ACTUATION_TURN_ACTION_EXECUTION_FAILED,
                                   end_time);
          failed_params.action_index = turn_action_index;
          if (actions_result.has_action_result()) {
            failed_params.action_result_code = actions_result.action_result();
          }
          pending_steps.push_back(std::move(failed_params));
        } else {
          append_action_step(Step::ACTUATION_TURN_ACTION_EXECUTION_END,
                             turn_action_index, end_time);
        }
        break;
      }
      case LatencyStep::kPageStabilization: {
        const int32_t batch_index = step.page_stabilization().action_index();
        if (IsZeroMsWait(FindAction(actions, batch_index))) {
          break;
        }
        const int32_t turn_action_index =
            batch_index + number_of_actions_in_current_turn_;
        append_action_step(Step::ACTUATION_TURN_PAGE_STABILIZATION_START,
                           turn_action_index, start_time);
        append_action_step(Step::ACTUATION_TURN_PAGE_STABILIZATION_END,
                           turn_action_index, end_time);
        break;
      }
      case LatencyStep::kAnnotatedPageContent: {
        std::optional<int32_t> tab_id;
        if (step.annotated_page_content().has_id()) {
          tab_id = step.annotated_page_content().id();
        }
        append_tab_step(Step::ACTUATION_TURN_APC_CAPTURE_START, tab_id,
                        start_time);
        append_tab_step(Step::ACTUATION_TURN_APC_CAPTURE_END, tab_id, end_time);
        break;
      }
      case LatencyStep::kScreenshot: {
        std::optional<int32_t> tab_id;
        if (step.screenshot().has_id()) {
          tab_id = step.screenshot().id();
        }
        append_tab_step(Step::ACTUATION_TURN_SCREENSHOT_CAPTURE_START, tab_id,
                        start_time);
        append_tab_step(Step::ACTUATION_TURN_SCREENSHOT_CAPTURE_END, tab_id,
                        end_time);
        break;
      }
      case LatencyStep::STEP_NOT_SET:
        break;
    }
  }

  // Parallel steps such as APC and screenshot captures can overlap in time.
  // Stable-sort by timestamp so `BrowserActuatorFlow.steps` stays monotonic
  // while preserving input order for ties (such as 0 ms start/end pairs).
  std::ranges::stable_sort(pending_steps, {}, &StepParams::step_time);
  for (const StepParams& params : pending_steps) {
    RecordStep(params);
  }

  number_of_actions_in_current_turn_ += actions.size();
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
  if (params.action_case) {
    metadata->set_action_case(*params.action_case);
  }
  if (params.action_index) {
    metadata->set_action_index(*params.action_index);
  }
  if (params.task_disposition) {
    metadata->set_task_disposition(*params.task_disposition);
  }
  for (int32_t tab_id : params.tab_ids) {
    metadata->add_tab_ids(tab_id);
  }
  if (params.failure_reason) {
    metadata->set_failure_reason(*params.failure_reason);
  }
  if (current_turn_index_) {
    metadata->set_turn_index(*current_turn_index_);
  }
  if (params.action_result_code) {
    metadata->set_action_result_code(*params.action_result_code);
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
  number_of_actions_in_current_turn_ = 0;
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
