// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_ACTUATION_FLOW_LOGGER_H_
#define CHROME_BROWSER_ACTOR_ACTUATION_FLOW_LOGGER_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/functional/callback.h"
#include "base/sequence_checker.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "components/actor/core/task_id.h"
#include "components/browser_actuator/public/proto/browser_actuator_flow.pb.h"
#include "components/browser_actuator/public/proto/logging_service.pb.h"
#include "components/optimization_guide/proto/features/actions_data.pb.h"

namespace actor {

struct TaskSourceInfo;

// Records `BrowserActuatorFlow` telemetry for a single browser actuator task.
//
// Only tasks started via the browser actuator transport layer receive a logger,
// so other actor tasks incur no logging cost. An `ACTUATION_TURN_FLOW_START`
// step opens each flow and gives it the next `task_step_index`. The flow
// collects timestamped steps and goes to the sink as soon as an end step
// arrives (or on destruction).
//
// A task-end step that arrives after an end step closed the last flow (for
// example, a stop or failure while paused) goes to the sink in a standalone
// flow without `ACTUATION_TURN_FLOW_START`. That step keeps the
// `task_step_index` of the flow that it follows.
//
// This class is sequence-affine. It must be used and destroyed on the sequence
// on which it was created.
class ActuationFlowLogger {
 public:
  // Convenience aliases for the underlying `browser_actuator` protobuf types.
  // Callers may treat them as interchangeable with those proto types.
  using Step = browser_actuator::BrowserActuatorFlow::Step;
  using StepType = Step::StepType;
  using ActuationTurnMetadata = Step::ActuationTurnMetadata;
  using TaskDisposition = ActuationTurnMetadata::TaskDisposition;
  using FailureReason = ActuationTurnMetadata::FailureReason;
  using Platform = browser_actuator::BrowserActuatorFlow::Platform;
  using Actions =
      google::protobuf::RepeatedPtrField<optimization_guide::proto::Action>;

  // Matches the signature of `BrowserActuatorLogService::RecordFlows`.
  // `session_id` refers to storage owned by the logger, so the sink must
  // consume it synchronously (copy it if needed later). The sink must not
  // synchronously destroy or re-enter the logger that runs it.
  using FlowSink = base::RepeatingCallback<void(
      std::string_view session_id,
      std::optional<int32_t> task_id,
      browser_actuator::BrowserActuatorClient client,
      std::vector<browser_actuator::BrowserActuatorFlow> flows)>;

  // Returns nullptr unless flow logging is enabled, `source_info` comes from
  // the browser actuator, `transport_session_id` is non-empty, and `sink` is
  // non-null.
  static std::unique_ptr<ActuationFlowLogger> MaybeCreate(
      const TaskSourceInfo& source_info,
      std::string_view transport_session_id,
      std::optional<TaskId> task_id,
      FlowSink sink,
      browser_actuator::BrowserActuatorClient client =
          browser_actuator::BROWSER_ACTUATOR_CLIENT_UNSPECIFIED);

  // Returns a bounded, machine-readable code for `failure_reason`:
  // "ACT_<FailureReason>", or "UNKNOWN".
  static std::string FormatFailureCode(FailureReason failure_reason);

  static Platform GetCurrentPlatform();

  ActuationFlowLogger(const ActuationFlowLogger&) = delete;
  ActuationFlowLogger& operator=(const ActuationFlowLogger&) = delete;
  ~ActuationFlowLogger();

  // Logs task creation (`ACTUATION_TURN_FLOW_START`). Continues the open flow
  // when `turn_index` matches its turn; otherwise flushes any open flow and
  // opens a new one.
  void LogCreateTask(std::optional<int32_t> turn_index = std::nullopt);

  // Logs a user pause and flushes the active flow.
  void LogActuationPaused();

  // Opens a new flow with `ACTUATION_TURN_FLOW_START` and logs a user resume
  // step. Does nothing while a flow is open. A later FLOW_START for the same
  // turn flushes the resume flow and opens a new one.
  void LogActuationResumed();

  // Records action execution, page stabilization, APC capture, and screenshot
  // capture steps from `actions_result.latency_information()`. `actions` are
  // the actions of this `PerformActions` batch. Action indices count from the
  // start of the turn, so a turn split across batches keeps unique indices.
  // 0 ms wait actions do no work, so they get no action or stabilization steps.
  // Emitted steps are stable-sorted by timestamp so parallel captures keep
  // monotonic `time_offset` values.
  void LogLatencyInfo(
      const optimization_guide::proto::ActionsResult& actions_result,
      base::TimeTicks perform_actions_start_time,
      const Actions& actions);

  // Task-end steps flush the current flow and ignore all later steps. Each
  // returns the final `task_step_index`, or `std::nullopt` if no flow started
  // or the task already ended.
  std::optional<int32_t> LogTaskCompleted();
  std::optional<int32_t> LogTaskStoppedByUser(TaskDisposition task_disposition);
  std::optional<int32_t> LogActuationFailed(
      FailureReason failure_reason,
      std::optional<std::string_view> failure_code = std::nullopt);

  // Sends the open flow, if any, to the sink.
  void Flush();

  std::optional<int32_t> current_turn_index() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return current_turn_index_;
  }
  bool has_ended() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return task_ended_;
  }

 private:
  struct StepParams;

  ActuationFlowLogger(std::string transport_session_id,
                      std::optional<int32_t> task_id,
                      browser_actuator::BrowserActuatorClient client,
                      FlowSink sink);

  // Appends a step to the open flow and returns its `task_step_index`.
  std::optional<int32_t> RecordStep(const StepParams& params);

  // Updates flow bookkeeping for `params` and returns the step's
  // `task_step_index`.
  std::optional<int32_t> AdvanceFlow(const StepParams& params);

  void StartNewFlow(base::TimeTicks step_time);

  const std::string transport_session_id_;
  const std::optional<int32_t> task_id_;
  const browser_actuator::BrowserActuatorClient client_;
  const FlowSink sink_;

  bool task_ended_ GUARDED_BY_CONTEXT(sequence_checker_) = false;
  bool is_flow_open_ GUARDED_BY_CONTEXT(sequence_checker_) = false;

  int32_t task_step_index_ GUARDED_BY_CONTEXT(sequence_checker_) = 0;
  std::optional<int32_t> open_flow_turn_index_
      GUARDED_BY_CONTEXT(sequence_checker_);
  std::optional<int32_t> current_turn_index_
      GUARDED_BY_CONTEXT(sequence_checker_);
  // Actions logged by earlier `LogLatencyInfo()` calls in the current turn.
  int32_t number_of_actions_in_current_turn_
      GUARDED_BY_CONTEXT(sequence_checker_) = 0;

  base::TimeTicks flow_start_ticks_ GUARDED_BY_CONTEXT(sequence_checker_);
  std::optional<browser_actuator::BrowserActuatorFlow> pending_flow_
      GUARDED_BY_CONTEXT(sequence_checker_);
  SEQUENCE_CHECKER(sequence_checker_);
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_ACTUATION_FLOW_LOGGER_H_
