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

namespace proto {
class ObservationConfig;
}  // namespace proto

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

  struct FailureDetails {
    FailureReason reason = ActuationTurnMetadata::UNKNOWN_FAILURE_REASON;
    std::optional<int32_t> action_result_code;
  };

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

  // Returns why `result` is unusable: a tab observation that
  // `observation_config` expects but that is missing or failed, or
  // `PERFORM_ACTIONS_FAILED` when `result` carries no tab observations and
  // `action_result` is not `kOk`. Window observations are not checked, because
  // transport responses do not carry them. When the level expects both APC and
  // a screenshot, a missing screenshot is not a failure if APC is present. When
  // tab observations are present, non-`kOk` action result codes do not fail
  // classification on their own and are carried in `action_result_code` when an
  // observation fails. Cancelled, paused, and `OBSERVATION_LEVEL_NONE` actions
  // return `std::nullopt`. Returns `std::nullopt` if `result` is usable.
  static std::optional<FailureDetails> ClassifyActionsResultFailure(
      const optimization_guide::proto::ActionsResult& result,
      const proto::ObservationConfig* observation_config = nullptr);

  static Platform GetCurrentPlatform();

  ActuationFlowLogger(const ActuationFlowLogger&) = delete;
  ActuationFlowLogger& operator=(const ActuationFlowLogger&) = delete;
  ~ActuationFlowLogger();

  // Logs task creation (`ACTUATION_TURN_FLOW_START`). Continues the open flow
  // when `turn_index` matches its turn; otherwise flushes any open flow and
  // opens a new one.
  void LogCreateTask(std::optional<int32_t> turn_index = std::nullopt);

  // Starts the flow of a new turn of `action_count` browser actions. If
  // `has_previous_turn` is true and the previous turn's flow is still open,
  // first closes it with `ACTUATION_TURN_ACTION_RESPONSE_RECEIVED`.
  void LogModelResponseWithBrowserActionsReceived(
      bool has_previous_turn,
      std::optional<int32_t> turn_index,
      std::optional<int32_t> action_count);

  // Logs a user pause and flushes the active flow.
  void LogActuationPaused();

  // Opens a new flow with `ACTUATION_TURN_FLOW_START` and logs a user resume
  // step. Does nothing while a flow is open. A later FLOW_START for the same
  // turn flushes the resume flow and opens a new one.
  void LogActuationResumed();

  // Closes the current flow because the model asked the user to confirm, and
  // starts a new flow that waits for the user.
  void LogUserConfirmationRequired();
  // Records that the user responded to a pending confirmation request and
  // clears the awaiting-confirmation state. No-op when not awaiting
  // confirmation or after the task has ended.
  void LogUserProvidedResponse();

  // Records action execution, page stabilization, APC capture, and screenshot
  // capture steps from `actions_result.latency_information()`. `actions` are
  // the actions of this `PerformActions` batch. Action indices count from the
  // start of the turn, so a turn split across batches keeps unique indices.
  // 0 ms wait actions do no work, so they get no action or stabilization steps.
  // Emitted steps are stable-sorted by timestamp so parallel captures keep
  // monotonic `time_offset` values. Steps that predate the latest step in the
  // open flow (such as pre-yield action starts after a mid-`Act()` yield) are
  // clamped to that step's time.
  void LogLatencyInfo(
      const optimization_guide::proto::ActionsResult& actions_result,
      base::TimeTicks perform_actions_start_time,
      const Actions& actions);

  // Log the start and end of the upload of a response to the model. Both do
  // nothing unless a flow is open, so calls after a pause or a task end do not
  // open an orphan flow. Callers skip both when the response sends no
  // observations (for example, a resume under `OBSERVATION_LEVEL_NONE`).
  // `action_count` defaults to the action count of the current turn.
  void LogApcScreenshotUploadStart(
      std::optional<int32_t> action_count = std::nullopt);
  void LogApcScreenshotUploadEnd(
      std::optional<int32_t> action_count = std::nullopt);

  // Task-end steps flush the current flow and ignore all later steps. Each
  // returns the final `task_step_index`, or `std::nullopt` if no flow started
  // or the task already ended.
  std::optional<int32_t> LogTaskCompleted();
  std::optional<int32_t> LogTaskStoppedByUser(TaskDisposition task_disposition);
  std::optional<int32_t> LogActuationFailed(
      FailureReason failure_reason,
      std::optional<int32_t> action_result_code = std::nullopt,
      std::optional<std::string_view> failure_code = std::nullopt,
      std::optional<int32_t> action_count = std::nullopt);

  // Stages the failure to log if the task later enters
  // `ActorTask::State::kFailed`. `std::nullopt` clears it.
  void SetPendingFailure(std::optional<FailureDetails> failure);
  const std::optional<FailureDetails>& pending_failure() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return pending_failure_;
  }

  // Returns true once the task has moved past its creation flow, for example
  // after its first actions, a pause, a resume, or a yield. Returns false
  // before `LogCreateTask()` runs.
  bool has_started_turn_beyond_creation() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return has_started_actions_ || task_step_index_ > 1 ||
           (task_step_index_ > 0 && !is_flow_open_);
  }

  // Returns true while the logger is waiting for the user to respond to a
  // pending confirmation or yield.
  bool is_awaiting_user_confirmation() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return awaiting_user_confirmation_;
  }
  // Drops a pending confirmation without logging a step, for example when a
  // yield is cancelled or the actor pauses the task. A later user response
  // then logs nothing.
  void CancelUserConfirmation();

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

  // Returns `action_count`, or the current turn's action count if unset.
  std::optional<int32_t> ActionCountOrCurrent(
      std::optional<int32_t> action_count) const;

  const std::string transport_session_id_;
  const std::optional<int32_t> task_id_;
  const browser_actuator::BrowserActuatorClient client_;
  const FlowSink sink_;

  bool task_ended_ GUARDED_BY_CONTEXT(sequence_checker_) = false;
  bool is_flow_open_ GUARDED_BY_CONTEXT(sequence_checker_) = false;
  bool has_started_actions_ GUARDED_BY_CONTEXT(sequence_checker_) = false;
  bool awaiting_user_confirmation_ GUARDED_BY_CONTEXT(sequence_checker_) =
      false;

  int32_t task_step_index_ GUARDED_BY_CONTEXT(sequence_checker_) = 0;
  std::optional<int32_t> open_flow_turn_index_
      GUARDED_BY_CONTEXT(sequence_checker_);
  std::optional<int32_t> current_turn_index_
      GUARDED_BY_CONTEXT(sequence_checker_);
  std::optional<int32_t> current_turn_action_count_
      GUARDED_BY_CONTEXT(sequence_checker_);
  // Actions logged by earlier `LogLatencyInfo()` calls in the current turn.
  int32_t number_of_actions_in_current_turn_
      GUARDED_BY_CONTEXT(sequence_checker_) = 0;
  std::optional<FailureDetails> pending_failure_
      GUARDED_BY_CONTEXT(sequence_checker_);

  base::TimeTicks flow_start_ticks_ GUARDED_BY_CONTEXT(sequence_checker_);
  // Time of the latest step recorded in the current flow.
  base::TimeTicks last_step_ticks_ GUARDED_BY_CONTEXT(sequence_checker_);
  std::optional<browser_actuator::BrowserActuatorFlow> pending_flow_
      GUARDED_BY_CONTEXT(sequence_checker_);
  SEQUENCE_CHECKER(sequence_checker_);
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_ACTUATION_FLOW_LOGGER_H_
