// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/viz/service/display/frame_interval_decider.h"

#include <inttypes.h>

#include <array>
#include <string_view>
#include <utility>
#include <variant>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/memory/ptr_util.h"
#include "base/metrics/histogram_functions.h"
#include "base/rand_util.h"
#include "base/trace_event/trace_event.h"
#include "base/trace_event/typed_macros.h"
#include "base/tracing/protos/chrome_track_event.pbzero.h"
#include "components/viz/common/features.h"
#include "components/viz/common/quads/frame_interval_inputs.h"
#include "components/viz/service/surfaces/surface.h"
#include "components/viz/service/surfaces/surface_manager.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"

namespace viz {

namespace {

void WriteDeciderResultToProto(
    perfetto::protos::pbzero::FrameIntervalDecider::Result* proto,
    const FrameIntervalMatcher::Result& result) {
  std::visit(
      absl::Overload(
          [&](FrameIntervalMatcher::FrameIntervalClass frame_interval_class) {
            // Increment by 1 to convert from C++ to proto enum. The perfetto
            // FrameIntervalClass proto enum values are incremented by 1 to
            // leave 0 value for unknown/unset field.
            proto->set_frame_interval_class(
                static_cast<perfetto::protos::pbzero::FrameIntervalDecider::
                                FrameIntervalClass>(
                    static_cast<int>(frame_interval_class) + 1));
          },
          [&](FrameIntervalMatcher::ResultInterval interval) {
            auto* result_interval = proto->set_result_interval();
            result_interval->set_interval_us(
                interval.interval.InMicroseconds());
            // Increment by 1 to convert from C++ to proto enum. The perfetto
            // ResultIntervalType proto enum values are incremented by 1 to
            // leave 0 value for unknown/unset field.
            result_interval->set_type(
                static_cast<perfetto::protos::pbzero::FrameIntervalDecider::
                                ResultIntervalType>(
                    static_cast<int>(interval.type) + 1));
          }),
      result);
}

perfetto::protos::pbzero::FrameIntervalDecider::FrameIntervalMatcherType
ToProtoMatcherType(FrameIntervalMatcherType type) {
  // Increment by 1 to convert from C++ to proto enum. The perfetto
  // FrameIntervalMatcherType proto enum values are incremented by 1 to leave 0
  // value for unknown/unset field.
  return static_cast<
      perfetto::protos::pbzero::FrameIntervalDecider::FrameIntervalMatcherType>(
      static_cast<int>(type) + 1);
}

// Only a single video is expected to be playing during fullscreen playback.
constexpr uint64_t kMaxPassiveVideoCount = 1;

// Extracts the positive, finite video content frame interval when the frame
// contains only updates from at most `kMaxPassiveVideoCount` videos and no
// input.
std::optional<base::TimeDelta> ExtractPassiveVideoInterval(
    const FrameIntervalMatcher::Inputs& matcher_inputs) {
  std::optional<base::TimeDelta> video_interval;
  // 64-bit so that a client-supplied `duplicate_count` cannot overflow it.
  uint64_t video_count = 0;
  for (const auto& [frame_sink_id, inputs] : matcher_inputs.inputs_map) {
    // Ignore frame sinks that have not submitted a frame within
    // `ignore_frame_sink_timeout`; they are assumed static.
    if ((matcher_inputs.aggregated_frame_time - inputs.frame_time) >
        matcher_inputs.settings->ignore_frame_sink_timeout) {
      continue;
    }
    // Reject frames with recent input (`has_input` persists with a delay and
    // covers flings; `has_user_input` flags direct user input on this frame) or
    // non-fixed-interval updates such as DOM/UI animations
    // (`!has_only_content_frame_interval_updates`).
    if (inputs.has_input || inputs.has_user_input ||
        !inputs.has_only_content_frame_interval_updates) {
      return std::nullopt;
    }
    for (const ContentFrameIntervalInfo& info : inputs.content_interval_info) {
      // Negative intervals (including Min()) are already rejected during Mojo
      // deserialization and CHECKed on serialization (see
      // frame_interval_inputs_mojom_traits). Only zero (unknown video frame
      // rate) and Max() (permitted by the Mojo traits) can arrive here.
      DCHECK(!info.frame_interval.is_negative());
      if (info.type != ContentFrameIntervalType::kVideo ||
          info.frame_interval.is_zero() || info.frame_interval.is_max()) {
        return std::nullopt;
      }
      video_count += uint64_t{1} + info.duplicate_count;
      if (video_count > kMaxPassiveVideoCount) {
        return std::nullopt;
      }
      static_assert(kMaxPassiveVideoCount == 1,
                    "Take std::min across videos if increasing above 1.");
      video_interval = info.frame_interval;
    }
  }
  return video_interval;
}

}  // namespace

FrameIntervalDecider::ScopedAggregate::ScopedAggregate(
    FrameIntervalDecider& decider,
    SurfaceManager& surface_manager,
    base::TimeTicks frame_time)
    : decider_(decider),
      surface_manager_(surface_manager),
      frame_time_(frame_time) {
  surface_manager_->AddObserver(this);
}

FrameIntervalDecider::ScopedAggregate::~ScopedAggregate() {
  surface_manager_->RemoveObserver(this);
  decider_->Decide(frame_time_, std::move(drawn_frame_sinks_));
}

void FrameIntervalDecider::ScopedAggregate::OnSurfaceWillBeDrawn(
    Surface* surface) {
  drawn_frame_sinks_.emplace(surface->surface_id().frame_sink_id(),
                             surface->GetFrameIntervalInputs());
}

FrameIntervalDecider::FrameIntervalDecider() = default;
FrameIntervalDecider::~FrameIntervalDecider() = default;

void FrameIntervalDecider::UpdateSettings(
    Settings settings,
    std::vector<std::unique_ptr<FrameIntervalMatcher>> matchers) {
  std::visit(absl::Overload(
                 [](const std::monostate& monostate) {},
                 [](const FixedIntervalSettings& fixed_interval_settings) {
                   CHECK(!fixed_interval_settings.supported_intervals.empty());
                 },
                 [](const ContinuousRangeSettings& continuous_range_settings) {
                   CHECK_LE(continuous_range_settings.min_interval,
                            continuous_range_settings.max_interval);
                 }),
             settings.interval_settings);

  settings_ = std::move(settings);
  matchers_ = std::move(matchers);
}

FrameIntervalDecider::ScopedAggregate FrameIntervalDecider::WrapAggregate(
    SurfaceManager& surface_manager,
    base::TimeTicks frame_time) {
  return FrameIntervalDecider::ScopedAggregate(*this, surface_manager,
                                               frame_time);
}

// static
void FrameIntervalDecider::RecordActualFrameInterval(
    base::TimeDelta decided_interval,
    base::TimeDelta actual_interval) {
  struct DecidedRate {
    int hz;
    std::string_view histogram_name;
  };
  // LINT.IfChange(ActualIntervalDecidedHz)
  static constexpr auto kDecidedRates = std::to_array<DecidedRate>({
      {10, "Viz.FrameIntervalDecider.ActualIntervalFor10hz"},
      {12, "Viz.FrameIntervalDecider.ActualIntervalFor12hz"},
      {15, "Viz.FrameIntervalDecider.ActualIntervalFor15hz"},
      {20, "Viz.FrameIntervalDecider.ActualIntervalFor20hz"},
      {24, "Viz.FrameIntervalDecider.ActualIntervalFor24hz"},
      {25, "Viz.FrameIntervalDecider.ActualIntervalFor25hz"},
      {30, "Viz.FrameIntervalDecider.ActualIntervalFor30hz"},
      {60, "Viz.FrameIntervalDecider.ActualIntervalFor60hz"},
  });
  // LINT.ThenChange(//tools/metrics/histograms/metadata/gpu/histograms.xml:ActualIntervalDecidedHz)
  constexpr base::TimeDelta kEpsilon = base::Milliseconds(0.5);

  std::string_view histogram_name;
  if (decided_interval.is_zero()) {
    histogram_name = "Viz.FrameIntervalDecider.ActualIntervalDefault";
  } else {
    for (const DecidedRate& rate : kDecidedRates) {
      if ((decided_interval - base::Hertz(rate.hz)).magnitude() < kEpsilon) {
        histogram_name = rate.histogram_name;
        break;
      }
    }
  }
  if (!histogram_name.empty()) {
    base::UmaHistogramCustomTimes(histogram_name, actual_interval,
                                  base::Milliseconds(0),
                                  base::Milliseconds(500), 50);
  }
}

void FrameIntervalDecider::Decide(
    base::TimeTicks frame_time,
    base::flat_map<FrameSinkId, FrameIntervalInputs> inputs_map) {
  FrameIntervalMatcher::Inputs matcher_inputs(settings_, frame_id_++);
  matcher_inputs.aggregated_frame_time = frame_time;
  matcher_inputs.inputs_map = std::move(inputs_map);

  TRACE_EVENT_INSTANT(TRACE_DISABLED_BY_DEFAULT("cc.debug"),
                      "FrameIntervalMatcherInputs", "inputs", matcher_inputs);

  // Run through matchers in order and use the first non-null result.
  std::optional<Result> match_result;
  FrameIntervalMatcherType matcher_type = FrameIntervalMatcherType::kNone;
  for (const auto& matcher : matchers_) {
    match_result = matcher->Match(matcher_inputs);
    if (match_result) {
      matcher_type = matcher->type();
      break;
    }
  }

  // Extract the raw video content interval here to reuse `matcher_inputs`
  // before `Decide()` falls back to the default display interval or applies
  // refresh-rate hysteresis. Unlike the outer decided interval (which snaps to
  // the panel's supported refresh rates), this preserves the pre-snapped video
  // cadence (e.g. 24 fps on a 60 Hz panel) so ADPF can relax its target work
  // duration during passive video playback.
  if (base::FeatureList::IsEnabled(
          features::kAdpfRelaxFrameDeadlineOnFullscreenVideo)) {
    passive_video_interval_ = ExtractPassiveVideoInterval(matcher_inputs);
  }

  if (base::ShouldRecordSubsampledMetric(0.001)) {
    base::UmaHistogramEnumeration("Viz.FrameIntervalDecider.ResultMatcherType",
                                  matcher_type);
    if (match_result &&
        std::holds_alternative<ResultInterval>(match_result.value())) {
      base::UmaHistogramCustomTimes(
          "Viz.FrameIntervalDecider.ResultTimeDelta",
          std::get<ResultInterval>(match_result.value()).interval,
          base::Milliseconds(0), base::Milliseconds(500), 50);
    }
  }

  // If nothing matched, use the default.
  if (!match_result) {
    match_result = std::visit(
        absl::Overload(
            [](const std::monostate& monostate) -> Result {
              return FrameIntervalClass::kDefault;
            },
            [](const FixedIntervalSettings& fixed_interval_settings) -> Result {
              return ResultInterval{fixed_interval_settings.default_interval};
            },
            [](const ContinuousRangeSettings& continuous_range_settings)
                -> Result {
              return ResultInterval{continuous_range_settings.default_interval};
            }),
        settings_.interval_settings);
  }

  // No need to notify client if result did not change.
  if (current_result_ == match_result) {
    current_result_frame_time_ = frame_time;
    return;
  }

  // Same as above but using epsilon comparison for frame interval.
  if (current_result_ && match_result &&
      std::holds_alternative<ResultInterval>(current_result_.value()) &&
      std::holds_alternative<ResultInterval>(match_result.value()) &&
      FrameIntervalMatcher::AreAlmostEqual(
          std::get<ResultInterval>(current_result_.value()).interval,
          std::get<ResultInterval>(match_result.value()).interval,
          settings_.epsilon)) {
    current_result_frame_time_ = frame_time;
    return;
  }

  // If result is increasing frame interval, then ensure the it's not a blip by
  // delaying updating client. Allow reducing frame interval immediately
  // however.
  if (frame_time - current_result_frame_time_ >
          settings_.increase_frame_interval_timeout ||
      MayDecreaseFrameInterval(current_result_, match_result)) {
    TRACE_EVENT_INSTANT(
        "viz", "FrameIntervalDeciderResult", [&](perfetto::EventContext ctx) {
          auto* event = ctx.event<perfetto::protos::pbzero::ChromeTrackEvent>();
          auto* decider = event->set_frame_interval_decider();
          WriteDeciderResultToProto(decider->set_result(),
                                    match_result.value());
          decider->set_matcher_type(ToProtoMatcherType(matcher_type));
        });
    current_result_frame_time_ = frame_time;
    current_result_ = match_result;
    if (settings_.result_callback) {
      settings_.result_callback.Run(match_result.value(), matcher_type);
    }
  }
}

// static
bool FrameIntervalDecider::MayDecreaseFrameInterval(
    const std::optional<Result>& from,
    const std::optional<Result>& to) {
  if (!from || !to) {
    return true;
  }
  return std::visit(
      absl::Overload(
          [&](FrameIntervalClass from_frame_interval_class) {
            if (!std::holds_alternative<FrameIntervalClass>(to.value())) {
              return true;
            }
            FrameIntervalClass to_frame_interval_class =
                std::get<FrameIntervalClass>(to.value());
            return static_cast<int>(from_frame_interval_class) >
                   static_cast<int>(to_frame_interval_class);
          },
          [&](ResultInterval from_interval) {
            if (!std::holds_alternative<ResultInterval>(to.value())) {
              return true;
            }
            ResultInterval to_interval = std::get<ResultInterval>(to.value());
            return from_interval.interval > to_interval.interval;
          }),
      from.value());
}

}  // namespace viz
