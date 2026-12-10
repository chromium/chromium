// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actuation_flow_test_util.h"

#include <string_view>
#include <utility>

#include "base/check_op.h"
#include "base/functional/bind.h"

namespace actor {

FlowRecorder::Batch::Batch() = default;
FlowRecorder::Batch::Batch(Batch&&) noexcept = default;
FlowRecorder::Batch& FlowRecorder::Batch::operator=(Batch&&) = default;
FlowRecorder::Batch::~Batch() = default;

FlowRecorder::FlowRecorder() = default;
FlowRecorder::~FlowRecorder() = default;

ActuationFlowLogger::FlowSink FlowRecorder::GetSink() {
  return base::BindRepeating(&FlowRecorder::Record,
                             weak_ptr_factory_.GetWeakPtr());
}

const browser_actuator::BrowserActuatorFlow& FlowRecorder::flow(
    size_t index) const {
  CHECK_LT(index, batches_.size());
  CHECK_EQ(batches_[index].flows.size(), 1u);
  return batches_[index].flows[0];
}

void FlowRecorder::Record(
    std::string_view session_id,
    std::optional<int32_t> task_id,
    browser_actuator::BrowserActuatorClient client,
    std::vector<browser_actuator::BrowserActuatorFlow> flows) {
  Batch& batch = batches_.emplace_back();
  batch.session_id = std::string(session_id);
  batch.task_id = task_id;
  batch.client = client;
  batch.flows = std::move(flows);
}

std::vector<ActuationFlowLogger::StepType> StepTypes(
    const browser_actuator::BrowserActuatorFlow& flow) {
  std::vector<ActuationFlowLogger::StepType> types;
  for (const ActuationFlowLogger::Step& step : flow.steps()) {
    types.push_back(step.type());
  }
  return types;
}

int64_t TimeOffsetMs(const ActuationFlowLogger::Step& step) {
  return step.time_offset().seconds() * 1000 +
         step.time_offset().nanos() / 1'000'000;
}

}  // namespace actor
