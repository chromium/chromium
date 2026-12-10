// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actuation_flow_logger.h"

#include <algorithm>
#include <utility>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/memory/ptr_util.h"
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

}  // namespace

struct ActuationFlowLogger::StepParams {
  explicit StepParams(StepType type,
                      base::TimeTicks step_time = base::TimeTicks::Now());
  ~StepParams();

  StepType type;
  base::TimeTicks step_time;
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

void ActuationFlowLogger::LogCreateTask() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  Flush();
  RecordStep(StepParams(Step::ACTUATION_TURN_FLOW_START));
}

void ActuationFlowLogger::Flush() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!pending_flow_) {
    return;
  }
  std::vector<browser_actuator::BrowserActuatorFlow> flows;
  flows.push_back(*std::exchange(pending_flow_, std::nullopt));
  sink_.Run(transport_session_id_, task_id_, client_, std::move(flows));
}

void ActuationFlowLogger::RecordStep(const StepParams& params) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!pending_flow_) {
    StartNewFlow(params.step_time);
  }

  Step* step = pending_flow_->add_steps();
  step->set_type(params.type);
  PopulateDuration(params.step_time - flow_start_ticks_,
                   step->mutable_time_offset());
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
