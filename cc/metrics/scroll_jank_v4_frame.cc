// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "cc/metrics/scroll_jank_v4_frame.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>
#include <variant>

#include "base/check_op.h"
#include "base/not_fatal_until.h"
#include "components/viz/common/frame_sinks/begin_frame_args.h"
#include "third_party/abseil-cpp/absl/container/inlined_vector.h"

namespace cc {

// static
ScrollJankV4Frame::BeginFrameArgsForScrollJank
ScrollJankV4Frame::BeginFrameArgsForScrollJank::From(
    const viz::BeginFrameArgs& args,
    uint64_t result_id) {
  return {.frame_time = args.frame_time,
          .interval = args.interval,
          .deadline_derived_interval = args.deadline_derived_interval,
          .result_id = result_id};
}

// static
ScrollJankV4Frame::BeginFrameArgsForScrollJank
ScrollJankV4Frame::BeginFrameArgsForScrollJank::From(
    const ScrollEventMetrics::DispatchBeginFrameArgs& args,
    uint64_t result_id) {
  return {.frame_time = args.frame_time,
          .interval = args.interval,
          .deadline_derived_interval = args.deadline_derived_interval,
          .result_id = result_id};
}

ScrollJankV4Frame::ScrollJankV4Frame(BeginFrameArgsForScrollJank args,
                                     ScrollDamage damage,
                                     StageList stages)
    : args(args), damage(damage), stages(stages) {}

ScrollJankV4Frame::ScrollJankV4Frame(const ScrollJankV4Frame& frame) = default;

ScrollJankV4Frame::~ScrollJankV4Frame() = default;

ScrollJankV4Frame::Stage::ScrollUpdates::Real::Real(
    base::TimeTicks first_input_generation_ts,
    base::TimeTicks last_input_generation_ts,
    float total_raw_delta_pixels,
    std::optional<float> max_abs_inertial_raw_delta_pixels,
    std::optional<EventMetrics::TraceId> first_input_trace_id)
    : first_input_generation_ts_(first_input_generation_ts),
      last_input_generation_ts_(last_input_generation_ts),
      total_raw_delta_pixels_(total_raw_delta_pixels),
      max_abs_inertial_raw_delta_pixels_(max_abs_inertial_raw_delta_pixels),
      first_input_trace_id_(first_input_trace_id) {
  CHECK_LE(first_input_generation_ts_, last_input_generation_ts_,
           base::NotFatalUntil::M163);
  if (max_abs_inertial_raw_delta_pixels_.has_value()) {
    CHECK_GE(*max_abs_inertial_raw_delta_pixels_, 0.0f);
  }
}

ScrollJankV4Frame::Stage::ScrollUpdates::ScrollUpdates(
    std::optional<Real> real,
    std::optional<Synthetic> synthetic,
    base::TimeTicks scroll_begin_arrival_timestamp)
    : real_(std::move(real)),
      synthetic_(std::move(synthetic)),
      scroll_begin_arrival_timestamp_(scroll_begin_arrival_timestamp) {
  CHECK(real_.has_value() || synthetic_.has_value());
}

ScrollJankV4Frame::Stage::Stage(
    std::variant<ScrollStart, ScrollUpdates, ScrollEnd> stage)
    : stage(std::move(stage)) {}

ScrollJankV4Frame::Stage::Stage(const Stage& stage) = default;

ScrollJankV4Frame::Stage::~Stage() = default;

}  // namespace cc
