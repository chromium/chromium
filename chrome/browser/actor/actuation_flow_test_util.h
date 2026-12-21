// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_ACTUATION_FLOW_TEST_UTIL_H_
#define CHROME_BROWSER_ACTOR_ACTUATION_FLOW_TEST_UTIL_H_

// Test utilities for code that records `BrowserActuatorFlow` telemetry through
// `ActuationFlowLogger`:
// - `FlowRecorder`, a sink that captures each batch of flows the logger sends.
// - Step extractors (`StepTypes()`, `TimeOffsetMs()`) that read recorded flows.
// - gMock matchers (`HasType`, `HasTimeOffsetMs`) for single flow steps.
//
// Only helpers that inspect or capture actuation flow telemetry belong here.
// Keep fixtures that are specific to one test file in that test file.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/memory/weak_ptr.h"
#include "chrome/browser/actor/actuation_flow_logger.h"
#include "components/browser_actuator/public/proto/browser_actuator_flow.pb.h"
#include "components/browser_actuator/public/proto/logging_service.pb.h"
#include "testing/gmock/include/gmock/gmock.h"

namespace actor {

// Records every batch that an `ActuationFlowLogger` sends to its sink.
class FlowRecorder {
 public:
  struct Batch {
    Batch();
    Batch(Batch&&) noexcept;
    Batch& operator=(Batch&&);
    ~Batch();

    std::string session_id;
    std::optional<int32_t> task_id;
    browser_actuator::BrowserActuatorClient client =
        browser_actuator::BROWSER_ACTUATOR_CLIENT_UNSPECIFIED;
    std::vector<browser_actuator::BrowserActuatorFlow> flows;
  };

  FlowRecorder();
  FlowRecorder(const FlowRecorder&) = delete;
  FlowRecorder& operator=(const FlowRecorder&) = delete;
  ~FlowRecorder();

  // The returned sink drops batches that arrive after `this` is destroyed.
  ActuationFlowLogger::FlowSink GetSink();

  const std::vector<Batch>& batches() const { return batches_; }

  // Returns the flow in batch `index`. The logger flushes exactly one flow
  // per batch.
  const browser_actuator::BrowserActuatorFlow& flow(size_t index) const;

 private:
  void Record(std::string_view session_id,
              std::optional<int32_t> task_id,
              browser_actuator::BrowserActuatorClient client,
              std::vector<browser_actuator::BrowserActuatorFlow> flows);

  std::vector<Batch> batches_;
  base::WeakPtrFactory<FlowRecorder> weak_ptr_factory_{this};
};

// Returns the step types of `flow` in order.
std::vector<ActuationFlowLogger::StepType> StepTypes(
    const browser_actuator::BrowserActuatorFlow& flow);

// Returns the step's `time_offset` in whole milliseconds.
int64_t TimeOffsetMs(const ActuationFlowLogger::Step& step);

// Matchers for a single `BrowserActuatorFlow::Step`.
MATCHER_P(HasType, type, "") {
  return arg.has_type() && arg.type() == type;
}

MATCHER_P(HasTimeOffsetMs, ms, "") {
  return arg.has_time_offset() && TimeOffsetMs(arg) == ms;
}

MATCHER_P(HasTaskStepIndex, index, "") {
  return arg.has_actuation_turn_metadata() &&
         arg.actuation_turn_metadata().has_task_step_index() &&
         arg.actuation_turn_metadata().task_step_index() == index;
}

MATCHER(HasNoTaskStepIndex, "") {
  return !arg.actuation_turn_metadata().has_task_step_index();
}

MATCHER_P(HasTurnIndex, index, "") {
  return arg.has_actuation_turn_metadata() &&
         arg.actuation_turn_metadata().has_turn_index() &&
         arg.actuation_turn_metadata().turn_index() == index;
}

MATCHER_P(HasActionIndex, index, "") {
  return arg.has_actuation_turn_metadata() &&
         arg.actuation_turn_metadata().has_action_index() &&
         arg.actuation_turn_metadata().action_index() == index;
}

MATCHER_P(HasActionCase, action_case, "") {
  return arg.has_actuation_turn_metadata() &&
         arg.actuation_turn_metadata().has_action_case() &&
         arg.actuation_turn_metadata().action_case() ==
             static_cast<int32_t>(action_case);
}

MATCHER(HasNoActionCase, "") {
  return !arg.actuation_turn_metadata().has_action_case();
}

MATCHER_P(HasActionResultCode, code, "") {
  return arg.has_actuation_turn_metadata() &&
         arg.actuation_turn_metadata().has_action_result_code() &&
         arg.actuation_turn_metadata().action_result_code() ==
             static_cast<int32_t>(code);
}

MATCHER(HasNoActionResultCode, "") {
  return !arg.actuation_turn_metadata().has_action_result_code();
}

MATCHER_P(HasTabIds, matcher, "") {
  return testing::ExplainMatchResult(
      matcher, arg.actuation_turn_metadata().tab_ids(), result_listener);
}

MATCHER_P(HasActionCount, count, "") {
  return arg.has_actuation_turn_metadata() &&
         arg.actuation_turn_metadata().has_action_count() &&
         arg.actuation_turn_metadata().action_count() == count;
}

MATCHER(HasNoActionCount, "") {
  return !arg.actuation_turn_metadata().has_action_count();
}

MATCHER_P(HasTaskDisposition, disposition, "") {
  return arg.has_actuation_turn_metadata() &&
         arg.actuation_turn_metadata().has_task_disposition() &&
         arg.actuation_turn_metadata().task_disposition() == disposition;
}

MATCHER_P(HasFailureReason, reason, "") {
  return arg.has_actuation_turn_metadata() &&
         arg.actuation_turn_metadata().has_failure_reason() &&
         arg.actuation_turn_metadata().failure_reason() == reason;
}

MATCHER_P(HasFailureCode, code, "") {
  return arg.has_actuation_turn_metadata() &&
         arg.actuation_turn_metadata().has_failure_code() &&
         arg.actuation_turn_metadata().failure_code() == code;
}

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_ACTUATION_FLOW_TEST_UTIL_H_
