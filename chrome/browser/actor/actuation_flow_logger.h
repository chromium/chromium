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

namespace actor {

struct TaskSourceInfo;

// Records `BrowserActuatorFlow` telemetry for a single browser actuator task.
//
// Only tasks started via the browser actuator transport layer receive a logger,
// so other actor tasks incur no logging cost. An `ACTUATION_TURN_FLOW_START`
// step opens each flow. The flow records its platform and `start_walltime`,
// collects steps with a `time_offset` from the flow start, and goes to the sink
// on `Flush()` (or on destruction).
//
// This class is sequence-affine. It must be used and destroyed on the sequence
// on which it was created.
class ActuationFlowLogger {
 public:
  // Convenience aliases for the underlying `browser_actuator` protobuf types.
  // Callers may treat them as interchangeable with those proto types.
  using Step = browser_actuator::BrowserActuatorFlow::Step;
  using StepType = Step::StepType;
  using Platform = browser_actuator::BrowserActuatorFlow::Platform;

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

  static Platform GetCurrentPlatform();

  ActuationFlowLogger(const ActuationFlowLogger&) = delete;
  ActuationFlowLogger& operator=(const ActuationFlowLogger&) = delete;
  ~ActuationFlowLogger();

  // Sends the open flow, if any, to the sink and opens a new flow with an
  // `ACTUATION_TURN_FLOW_START` step.
  void LogCreateTask();

  // Sends the open flow, if any, to the sink.
  void Flush();

 private:
  struct StepParams;

  ActuationFlowLogger(std::string transport_session_id,
                      std::optional<int32_t> task_id,
                      browser_actuator::BrowserActuatorClient client,
                      FlowSink sink);

  // Appends a step to the open flow, and opens a flow if none is open.
  void RecordStep(const StepParams& params);

  void StartNewFlow(base::TimeTicks step_time);

  const std::string transport_session_id_;
  const std::optional<int32_t> task_id_;
  const browser_actuator::BrowserActuatorClient client_;
  const FlowSink sink_;

  base::TimeTicks flow_start_ticks_ GUARDED_BY_CONTEXT(sequence_checker_);
  std::optional<browser_actuator::BrowserActuatorFlow> pending_flow_
      GUARDED_BY_CONTEXT(sequence_checker_);
  SEQUENCE_CHECKER(sequence_checker_);
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_ACTUATION_FLOW_LOGGER_H_
