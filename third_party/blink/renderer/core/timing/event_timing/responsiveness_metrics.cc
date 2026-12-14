// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/timing/event_timing/responsiveness_metrics.h"

#include <memory>
#include <optional>

#include "base/metrics/histogram_functions.h"
#include "base/rand_util.h"
#include "base/strings/strcat.h"
#include "base/time/time.h"
#include "base/trace_event/histogram_scope.h"
#include "base/trace_event/trace_event.h"
#include "base/trace_event/trace_id_helper.h"
#include "base/tracing/protos/chrome_track_event.pbzero.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_recorder.h"
#include "third_party/blink/public/common/responsiveness_metrics/user_interaction_latency.h"
#include "third_party/blink/renderer/core/frame/frame.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_client.h"
#include "third_party/blink/renderer/core/timing/performance_event_timing.h"
#include "third_party/blink/renderer/core/timing/performance_timeline_entry_id_generator.h"
#include "third_party/blink/renderer/platform/instrumentation/tracing/traced_value.h"
#include "third_party/perfetto/include/perfetto/tracing/event_context.h"
#include "third_party/perfetto/include/perfetto/tracing/track.h"
#include "third_party/perfetto/include/perfetto/tracing/track_event.h"

namespace blink {

namespace {
// UKM sampling rate.
constexpr double kUkmSamplingRate = 0.1;
// The name for the histogram which records interaction timings, and the names
// of the variants for keyboard or click/tap interactions.
const char kHistogramMaxEventDuration[] =
    "Blink.Responsiveness.UserInteraction.MaxEventDuration";
const char kHistogramAllTypes[] = ".AllTypes";
const char kHistogramKeyboard[] = ".Keyboard";
const char kHistogramTapOrClick[] = ".TapOrClick";
const char kHistogramMainFrame[] = ".MainFrame";
const char kHistogramCrossFrameTarget[] = ".CrossFrameTarget";
const char kHistogramMainFrameIncludingCrossFrameTarget[] =
    ".MainFrameIncludingCrossFrameTarget";

constexpr char kUserInteractionTraceEventCategory[] = "latency";

std::unique_ptr<TracedValue> UserInteractionTraceData(base::TimeDelta duration,
                                                      bool is_pointer) {
  auto traced_value = std::make_unique<TracedValue>();
  traced_value->SetInteger("maxDuration",
                           static_cast<int>(duration.InMilliseconds()));
  traced_value->SetString("interactionType",
                          is_pointer ? "tapOrClick" : "keyboard");
  return traced_value;
}

void LogResponsivenessHistogram(base::TimeDelta duration, const char* suffix) {
  base::UmaHistogramCustomTimes(
      base::StrCat({kHistogramMaxEventDuration, suffix}), duration,
      base::Milliseconds(1), base::Seconds(60), 50);
}

}  // namespace

ResponsivenessMetrics::ResponsivenessMetrics() = default;

ResponsivenessMetrics::~ResponsivenessMetrics() = default;

void ResponsivenessMetrics::ReportToMetrics(
    LocalDOMWindow* window,
    PerformanceTimelineEntryIdInfo navigation_id,
    const PerformanceEventTiming& entry) {
  CHECK(entry.IsReadyForReporting());

  if (!window) {
    return;
  }

  // Skip reporting EventTiming entries that are not interactions or are
  // explicitly ignored for reporting purposes.
  if (entry.GetInteractionIdInfo() == PerformanceTimelineEntryIdInfo::kNone ||
      entry.GetEventTimingReportingInfo()->prevent_counting_as_interaction) {
    return;
  }

  UserInteractionType interaction_type = entry.InteractionType();
  RecordUserInteractionUKM(window, navigation_id, interaction_type, entry);

  // For Histogram and Tracing convenience, we only report "unique" interaction
  // durations. I.e. when keydown and keypress, or pointerup and click, report
  // in the same animation frame, we don't duplicate reports. The first event
  // for each interaction id should always be the longest. If they have the
  // same end time, they perfectly overlap in time and don't need to be
  // repeated.
  uint64_t frame_index = entry.GetEventTimingReportingInfo()->frame_index;
  if (!last_recorded_frame_index_.has_value() ||
      frame_index != *last_recorded_frame_index_) {
    last_recorded_frame_index_ = frame_index;
    reported_interactions_in_frame_.clear();
  }

  ReportedInteractionKey key{entry.GetInteractionIdInfo()->web_exposed_id,
                             entry.GetEndTime()};

  if (!reported_interactions_in_frame_.Contains(key)) {
    reported_interactions_in_frame_.emplace_back(key);
    uint64_t event_id = base::trace_event::GetNextGlobalTraceId();
    RecordUserInteractionTracing(window, interaction_type, entry, event_id);
    RecordUserInteractionHistograms(interaction_type, entry, event_id);
  }
}

void ResponsivenessMetrics::RecordUserInteractionUKM(
    LocalDOMWindow* window,
    PerformanceTimelineEntryIdInfo navigation_id,
    UserInteractionType interaction_type,
    const PerformanceEventTiming& entry) {
  auto interaction_id = entry.GetInteractionIdInfo();
  CHECK(interaction_id.has_value());
  CHECK_NE(*interaction_id, PerformanceTimelineEntryIdInfo::kNone);

  const auto* reporting_info = entry.GetEventTimingReportingInfo();
  base::TimeTicks event_start = reporting_info->creation_time;
  base::TimeTicks event_processing_start =
      reporting_info->processing_start_time;
  base::TimeTicks event_end = entry.GetEndTime();
  base::TimeTicks event_queued_main_thread =
      reporting_info->enqueued_to_main_thread_time;
  base::TimeTicks event_commit_finish = reporting_info->commit_finish_time;
  base::TimeDelta duration = event_end - event_start;

  if (!event_start.is_null() && duration.InMilliseconds() >= 0) {
    if (window->GetFrame()) {
      window->GetFrame()->Client()->DidObserveUserInteraction(
          event_start, event_queued_main_thread, event_processing_start,
          event_commit_finish, event_end, *interaction_id, navigation_id);
    }
  }

  ukm::UkmRecorder* ukm_recorder = window->UkmRecorder();
  ukm::SourceId source_id = window->UkmSourceID();
  if (source_id != ukm::kInvalidSourceId &&
      (!sampling_ || base::ShouldRecordSubsampledMetric(kUkmSamplingRate))) {
    ukm::builders::Responsiveness_UserInteraction(source_id)
        .SetInteractionType(static_cast<int64_t>(interaction_type))
        .SetMaxEventDuration(duration.InMilliseconds())
        .Record(ukm_recorder);
  }
}

void ResponsivenessMetrics::RecordUserInteractionHistograms(
    UserInteractionType interaction_type,
    const PerformanceEventTiming& entry,
    uint64_t event_id) {
  base::TimeDelta duration = entry.GetExactDuration();
  base::trace_event::HistogramScope scoped_event(event_id);
  LogResponsivenessHistogram(duration, kHistogramAllTypes);
  if (interaction_type == UserInteractionType::kTapOrClick) {
    LogResponsivenessHistogram(duration, kHistogramTapOrClick);
  } else {
    LogResponsivenessHistogram(duration, kHistogramKeyboard);
  }

  const auto* reporting_info = entry.GetEventTimingReportingInfo();
  if (reporting_info->is_main_frame && !reporting_info->is_cross_frame_target) {
    LogResponsivenessHistogram(duration, kHistogramMainFrame);
  }
  if (reporting_info->is_cross_frame_target) {
    LogResponsivenessHistogram(duration, kHistogramCrossFrameTarget);
  }
  if (reporting_info->is_main_frame || reporting_info->is_cross_frame_target) {
    LogResponsivenessHistogram(duration,
                               kHistogramMainFrameIncludingCrossFrameTarget);
  }
}

void ResponsivenessMetrics::RecordUserInteractionTracing(
    LocalDOMWindow* window,
    UserInteractionType interaction_type,
    const PerformanceEventTiming& entry,
    uint64_t event_id) {
  base::TimeDelta duration = entry.GetExactDuration();

  bool is_pointer_event = interaction_type == UserInteractionType::kTapOrClick;

  TRACE_EVENT("devtools.timeline", "Responsiveness.Renderer.UserInteraction",
              "data", UserInteractionTraceData(duration, is_pointer_event),
              "frame", GetFrameIdForTracing(window->GetFrame()));

  const auto track = perfetto::NamedTrack::Global("Metrics: INP", event_id);
  TRACE_EVENT_BEGIN(
      kUserInteractionTraceEventCategory, kHistogramMaxEventDuration, track,
      entry.GetEventTimingReportingInfo()->creation_time,
      [&](perfetto::EventContext& ctx) {
        using Interaction = perfetto::protos::pbzero::WebContentInteraction;

        auto* web_content_interaction =
            ctx.event<perfetto::protos::pbzero::ChromeTrackEvent>()
                ->set_web_content_interaction();
        web_content_interaction->set_type(
            is_pointer_event ? Interaction::INTERACTION_CLICK_TAP
                             : Interaction::INTERACTION_KEYBOARD);
      });

  TRACE_EVENT_END(kUserInteractionTraceEventCategory, track, entry.GetEndTime(),
                  perfetto::Flow::Global(event_id));
}

void ResponsivenessMetrics::Reset() {
  reported_interactions_in_frame_.clear();
  last_recorded_frame_index_ = std::nullopt;
}

}  // namespace blink
