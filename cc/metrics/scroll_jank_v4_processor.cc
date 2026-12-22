// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "cc/metrics/scroll_jank_v4_processor.h"

#include <memory>
#include <utility>
#include <variant>

#include "base/feature_list.h"
#include "base/memory/weak_ptr.h"
#include "base/trace_event/trace_event.h"
#include "base/trace_event/trace_id_helper.h"
#include "base/tracing/protos/chrome_track_event.pbzero.h"
#include "cc/base/features.h"
#include "cc/metrics/event_metrics.h"
#include "cc/metrics/scroll_jank_os_reporter.h"
#include "cc/metrics/scroll_jank_v4_decision_queue.h"
#include "cc/metrics/scroll_jank_v4_frame.h"
#include "cc/metrics/scroll_jank_v4_frame_timeline_calculator.h"
#include "cc/metrics/scroll_jank_v4_histogram_emitter.h"
#include "cc/metrics/scroll_jank_v4_result.h"
#include "cc/metrics/scroll_jank_v4_tracing_recorder.h"
#include "cc/metrics/scroll_timing_emitter.h"
#include "cc/metrics/scroll_timing_info.h"
#include "components/viz/common/frame_sinks/begin_frame_args.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"

namespace cc {

namespace {

class ProcessorResultConsumer
    : public ScrollJankV4DecisionQueue::ResultConsumer {
 public:
  ProcessorResultConsumer() = default;

  void SetOsReporter(base::WeakPtr<ScrollJankOsReporter> os_reporter) {
    histogram_emitter_.SetOsReporter(std::move(os_reporter));
  }

  void OnFrameResult(const ScrollJankV4Frame::Stage::ScrollUpdates& updates,
                     const ScrollJankV4Frame::ScrollDamage& damage,
                     const ScrollJankV4Frame::BeginFrameArgsForScrollJank& args,
                     const ScrollJankV4Result& result) override {
    bool is_damaging =
        std::holds_alternative<ScrollJankV4Frame::DamagingFrame>(damage);
    histogram_emitter_.OnFrameWithScrollUpdates(result.missed_vsyncs_per_reason,
                                                is_damaging);
    ScrollJankV4TracingRecorder::RecordTraceEvents(updates, damage, args,
                                                   result);
  }

  void OnScrollStarted() override { histogram_emitter_.OnScrollStarted(); }

  void OnScrollEnded() override { histogram_emitter_.OnScrollEnded(); }

 private:
  ScrollJankV4HistogramEmitter histogram_emitter_;
};

}  // namespace

ScrollJankV4Processor::ScrollJankV4Processor(bool emit_scroll_timing)
    : emit_scroll_jank_v4_(
          base::FeatureList::IsEnabled(features::kScrollJankV4Metric)),
      decision_queue_(std::make_unique<ProcessorResultConsumer>()),
      scroll_timing_emitter_(emit_scroll_timing
                                 ? std::make_unique<ScrollTimingEmitter>()
                                 : nullptr) {}

ScrollJankV4Processor::~ScrollJankV4Processor() = default;

void ScrollJankV4Processor::SetOsReporter(
    base::WeakPtr<ScrollJankOsReporter> os_reporter) {
  static_cast<ProcessorResultConsumer&>(decision_queue_.result_consumer())
      .SetOsReporter(std::move(os_reporter));
}

void ScrollJankV4Processor::ProcessEventsMetricsForPresentedFrame(
    EventMetrics::List& events_metrics,
    base::TimeTicks presentation_ts,
    const viz::BeginFrameArgs& args) {
  if (!emit_scroll_jank_v4_ && !scroll_timing_emitter_) {
    return;
  }

  const ScrollJankV4Frame::Timeline timeline =
      timeline_calculator_.CalculateTimeline(events_metrics, args,
                                             presentation_ts);
  if (emit_scroll_jank_v4_) {
    for (const auto& frame : timeline) {
      HandleFrame(frame.stages, frame.damage, frame.args);
    }
  }
  if (scroll_timing_emitter_) {
    scroll_timing_emitter_->ProcessTimeline(timeline, events_metrics);
  }
}

void ScrollJankV4Processor::ProcessAnimatedScrollMovement(
    base::span<const ElementId> animated_scroll_element_ids,
    base::TimeTicks presentation_ts) {
  if (scroll_timing_emitter_) {
    scroll_timing_emitter_->ProcessAnimatedScrollMovement(
        animated_scroll_element_ids, presentation_ts);
  }
}

bool ScrollJankV4Processor::CanExtendActiveScrollTiming(
    const EventMetricsSet& events_metrics) const {
  return scroll_timing_emitter_ &&
         scroll_timing_emitter_->CanExtendActiveSegment(events_metrics);
}

bool ScrollJankV4Processor::CanAnimatedMovementExtendActiveScrollTiming(
    base::span<const ElementId> animated_scroll_element_ids) const {
  return scroll_timing_emitter_ &&
         scroll_timing_emitter_->CanAnimatedMovementExtendActiveSegment(
             animated_scroll_element_ids);
}

void ScrollJankV4Processor::OnCompositorIdle() {
  if (scroll_timing_emitter_) {
    scroll_timing_emitter_->FlushActiveSegment();
  }
}

std::vector<ScrollTimingInfo>
ScrollJankV4Processor::TakeCompletedScrollTimingInfos() {
  if (!scroll_timing_emitter_) {
    return {};
  }
  return scroll_timing_emitter_->TakeCompletedScrollTimingInfos();
}

void ScrollJankV4Processor::ResetScrollTiming(
    base::TimeTicks scroll_id_cutoff) {
  if (scroll_timing_emitter_) {
    scroll_timing_emitter_->Reset(scroll_id_cutoff);
  }
}

void ScrollJankV4Processor::HandleFrame(
    const ScrollJankV4Frame::StageList& stages,
    const ScrollJankV4Frame::ScrollDamage& damage,
    const ScrollJankV4Frame::BeginFrameArgsForScrollJank& args) {
  for (const ScrollJankV4Frame::Stage& stage : stages) {
    std::visit(absl::Overload{
                   [&](const ScrollJankV4Frame::Stage::ScrollStart& start) {
                     decision_queue_.OnScrollStarted();
                   },
                   [&](const ScrollJankV4Frame::Stage::ScrollUpdates& updates) {
                     if (!decision_queue_.ProcessFrameWithScrollUpdates(
                             updates, damage, args)) {
                       TRACE_EVENT(
                           "input.scrolling",
                           "ScrollJankV4Processor::HandleFrame: Invalid frame",
                           [&](perfetto::EventContext context) {
                             auto* scroll_jank_v4 =
                                 context
                                     .event<perfetto::protos::pbzero::
                                                ChromeTrackEvent>()
                                     ->set_scroll_jank_v4();
                             scroll_jank_v4->set_result_id(args.result_id);
                           });
                     }
                   },
                   [&](const ScrollJankV4Frame::Stage::ScrollEnd& end) {
                     decision_queue_.OnScrollEnded();
                   },
               },
               stage.stage);
  }
}

}  // namespace cc
