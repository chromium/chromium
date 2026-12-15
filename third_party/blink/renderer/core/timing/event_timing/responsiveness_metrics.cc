// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/timing/event_timing/responsiveness_metrics.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string_view>

#include "base/containers/span.h"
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

const char kHistogramEventCreationTimeToProcessingStartPerAnimationFrame[] =
    "Blink.Responsiveness.PerAnimationFrame.EventCreationTimeToProcessingStart";
const char kHistogramEventQueueTimeToProcessingStartPerAnimationFrame[] =
    "Blink.Responsiveness.PerAnimationFrame.EventQueueTimeToProcessingStart";
const char kHistogramEventCreationTimeToEventQueueTimePerAnimationFrame[] =
    "Blink.Responsiveness.PerAnimationFrame.EventCreationTimeToEventQueueTime";

const char
    kHistogramFirstProcessingStartToLastProcessingEndPerAnimationFrame[] =
        "Blink.Responsiveness.PerAnimationFrame."
        "FirstProcessingStartToLastProcessingEnd";
const char kHistogramTotalUnaccountedEventProcessingTimePerAnimationFrame[] =
    "Blink.Responsiveness.PerAnimationFrame."
    "TotalUnaccountedEventProcessingTime";

const char kHistogramProcessingEndToRenderStartTimePerAnimationFrame[] =
    "Blink.Responsiveness.PerAnimationFrame.ProcessingEndToRenderStartTime";
const char kHistogramRenderStartTimeToCommitTimePerAnimationFrame[] =
    "Blink.Responsiveness.PerAnimationFrame.RenderStartTimeToCommitTime";
const char kHistogramCommitToPresentationTimePerAnimationFrame[] =
    "Blink.Responsiveness.PerAnimationFrame.CommitToPresentationTime";
const char kHistogramProcessingEndToPresentationTimePerAnimationFrame[] =
    "Blink.Responsiveness.PerAnimationFrame.ProcessingEndToPresentationTime";

const char kHistogramEventQueueTimeToCommitPerAnimationFrame[] =
    "Blink.Responsiveness.PerAnimationFrame.EventQueueTimeToCommit";
const char kHistogramEventCreationToPresentationTimePerAnimationFrame[] =
    "Blink.Responsiveness.PerAnimationFrame.EventCreationToPresentationTime";
const char kHistogramEventCreationToLastProcessingEndPerAnimationFrame[] =
    "Blink.Responsiveness.PerAnimationFrame.EventCreationToLastProcessingEnd."
    "NoFramePresented";

const char kHistogramBothInteractionTypes[] = ".Both";
const char kHistogramKeyboardInteractionTypes[] = ".Keyboard";
const char kHistogramTapOrClickInteractionTypes[] = ".TapOrClick";
const char kHistogramAllInteractionTypes[] = ".All";

constexpr char kUserInteractionTraceEventCategory[] = "latency";

base::TimeDelta TotalNonOverlappingProcessingDuration(
    base::span<const Member<PerformanceEventTiming>> range) {
  base::TimeDelta processing_duration;
  for (const auto& entry : range) {
    const auto& reporting_info = *entry->GetEventTimingReportingInfo();
    if (!reporting_info.is_processing_fully_nested_in_another_event) {
      processing_duration += reporting_info.processing_end_time -
                             reporting_info.processing_start_time;
    }
  }
  return processing_duration;
}

void ReportPerAnimationFrameHistograms(std::string_view histogram_name,
                                       std::string_view histogram_suffix,
                                       base::TimeDelta sample) {
  base::UmaHistogramCustomTimes(
      base::StrCat({histogram_name, histogram_suffix}), sample,
      base::Milliseconds(1), base::Seconds(60), 50);
  base::UmaHistogramCustomTimes(
      base::StrCat({histogram_name, kHistogramAllInteractionTypes}), sample,
      base::Milliseconds(1), base::Seconds(60), 50);
}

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

void ResponsivenessMetrics::ReportEventTimingTracing(
    LocalDOMWindow* window,
    base::TimeTicks time_origin,
    PerformanceEventTiming& entry,
    const PerformanceEventTiming* primary_entry) const {
  bool latency_tracing_enabled = TRACE_EVENT_CATEGORY_ENABLED("latency");
  bool devtools_tracing_enabled =
      TRACE_EVENT_CATEGORY_ENABLED("devtools.timeline");

  if (!latency_tracing_enabled && !devtools_tracing_enabled) {
    return;
  }

  auto* entryInfo = entry.GetEventTimingReportingInfo();
  perfetto::NamedTrack parent_track("EventTimingsByAnimationFrame",
                                    entryInfo->frame_index);
  auto flow_id = perfetto::Flow::FromPointer(primary_entry);

  if (&entry == primary_entry) {
    TRACE_EVENT_INSTANT("latency", "EventCreation", parent_track,
                        entryInfo->creation_time, flow_id);
    auto enqueued_to_main_thread_time = entryInfo->enqueued_to_main_thread_time;
    if (!enqueued_to_main_thread_time.is_null()) {
      TRACE_EVENT_INSTANT("latency", "EventEnqueuedToMainThread", parent_track,
                          enqueued_to_main_thread_time, flow_id);
    } else {
      // TODO(crbug.com/422215352): Add a Histogram to report the event name
      // when `enqueued_to_main_thread_time` is null.  All events should have
      // this timestamp set-- but we're not observing some forms of event
      // dispatch for which we support EventTiming.  This might be due to IME.
    }
  }

  TRACE_EVENT_BEGIN(
      "latency", "EventProcessing", parent_track,
      entryInfo->processing_start_time, flow_id, "fallback_reason",
      PerformanceEventTiming::FallbackReasonToString(
          entryInfo->fallback_reason),
      "fallback_time", entryInfo->fallback_time,
      [&](perfetto::EventContext ctx) {
        auto* event = ctx.event<perfetto::protos::pbzero::ChromeTrackEvent>();
        auto* data = event->set_event_timing();
        entry.SetPerfettoData(window->GetFrame(), data, time_origin);
      });
  TRACE_EVENT_END("latency", parent_track, entryInfo->processing_end_time);

  if (&entry == primary_entry) {
    TRACE_EVENT_INSTANT("latency", "EventEndTime", parent_track,
                        entry.GetEndTime(), flow_id);

    // Add EventTimingMeasurementComplete trace event to report when Event
    // Timing was measured and reported to the Performance Timeline. This
    // helps track the delay between frame presentation and timeline
    // reporting.
    TRACE_EVENT_INSTANT("latency", "EventTimingMeasurementComplete",
                        parent_track, base::TimeTicks::Now(),
                        perfetto::TerminatingFlow::FromPointer(primary_entry));
  }

  // TODO(sullivan): Remove these events when DevTools migrates to the above
  // perfetto events.
  unsigned hash = GetHash(entry.name());
  AddFloatToHash(hash, entry.startTime());
  TRACE_EVENT_BEGIN("devtools.timeline", "EventTiming",
                    perfetto::Track::Global(hash), entryInfo->creation_time,
                    "data", entry.ToTracedValue(window->GetFrame()));

  TRACE_EVENT_END("devtools.timeline", perfetto::Track::Global(hash),
                  entry.GetEndTime());
}

void ResponsivenessMetrics::BeginAnimationFrameTracing(
    uint64_t frame_index,
    const PerformanceEventTiming& first_entry) const {
  if (!TRACE_EVENT_CATEGORY_ENABLED("latency")) {
    return;
  }

  perfetto::NamedTrack parent_track("EventTimingsByAnimationFrame",
                                    frame_index);
  auto flowid = perfetto::Flow::ProcessScoped(frame_index);
  const auto* first_event_reporting_info =
      first_entry.GetEventTimingReportingInfo();

  TRACE_EVENT_BEGIN("latency", "EventsInAnimationFrame", parent_track,
                    first_event_reporting_info->processing_start_time, flowid);

  TRACE_EVENT_INSTANT("latency", "FirstEventCreation", parent_track,
                      first_event_reporting_info->creation_time, flowid);
}

void ResponsivenessMetrics::EndAnimationFrameTracing(
    uint64_t frame_index,
    base::span<const Member<PerformanceEventTiming>> frame_entries) const {
  if (!TRACE_EVENT_CATEGORY_ENABLED("latency")) {
    return;
  }

  perfetto::NamedTrack parent_track("EventTimingsByAnimationFrame",
                                    frame_index);
  auto flowid = perfetto::Flow::ProcessScoped(frame_index);
  const auto* last_event_reporting_info =
      frame_entries.back()->GetEventTimingReportingInfo();
  const auto& last_event_commit_finish_time =
      last_event_reporting_info->commit_finish_time;
  const auto& last_event_presentation_time =
      last_event_reporting_info->presentation_time;
  const auto& frame_end_time = !last_event_commit_finish_time.is_null()
                                   ? last_event_commit_finish_time
                                   : last_event_reporting_info->fallback_time;

  TRACE_EVENT_END("latency", parent_track, frame_end_time);

  if (!last_event_presentation_time.is_null()) {
    TRACE_EVENT_INSTANT("latency", "EventPresentation", parent_track,
                        last_event_presentation_time, flowid);
  }

  auto it = std::ranges::find_if(frame_entries, [](const auto& entry) {
    return !entry->GetEventTimingReportingInfo()->fallback_time.is_null();
  });
  if (it != frame_entries.end()) {
    TRACE_EVENT_INSTANT("latency", "EventFallbackTime", parent_track,
                        (*it)->GetEventTimingReportingInfo()->fallback_time,
                        flowid);
  }
}

void ResponsivenessMetrics::ReportAnimationFrameHistograms(
    base::span<const Member<PerformanceEventTiming>> frame_entries) const {
  bool had_interaction_in_animation_frame = false;
  bool had_key_interaction = false;
  bool had_click_tap_interaction = false;
  for (const auto& entry : frame_entries) {
    if (entry->GetInteractionIdInfo() !=
        PerformanceTimelineEntryIdInfo::kNone) {
      had_interaction_in_animation_frame = true;
      if (entry->GetEventTimingReportingInfo()->key_code.has_value()) {
        had_key_interaction = true;
      }
      if (entry->GetEventTimingReportingInfo()->pointer_id.has_value()) {
        had_click_tap_interaction = true;
      }
    }
  }

  // Report INP breakdown metrics into UMA per animation frame.
  // Input delay breakdown.
  if (!had_interaction_in_animation_frame) {
    return;
  }

  const auto* first_event_reporting_info =
      frame_entries.front()->GetEventTimingReportingInfo();
  const auto* last_event_reporting_info =
      frame_entries.back()->GetEventTimingReportingInfo();
  const auto& first_event_creation_time =
      first_event_reporting_info->creation_time;
  const auto& first_event_enqueued_to_main_thread_time =
      first_event_reporting_info->enqueued_to_main_thread_time;
  const auto& first_event_processing_start =
      first_event_reporting_info->processing_start_time;
  const auto& last_event_processing_end_time =
      last_event_reporting_info->processing_end_time;
  const auto& last_event_render_start_time =
      last_event_reporting_info->render_start_time;
  const auto& last_event_commit_finish_time =
      last_event_reporting_info->commit_finish_time;
  const auto& last_event_presentation_time =
      last_event_reporting_info->presentation_time;

  std::string_view histogram_suffix;
  if (had_click_tap_interaction && had_key_interaction) {
    histogram_suffix = kHistogramBothInteractionTypes;
  } else if (had_key_interaction) {
    histogram_suffix = kHistogramKeyboardInteractionTypes;
  } else {
    histogram_suffix = kHistogramTapOrClickInteractionTypes;
  }
  ReportPerAnimationFrameHistograms(
      kHistogramEventCreationTimeToProcessingStartPerAnimationFrame,
      histogram_suffix,
      first_event_processing_start - first_event_creation_time);
  ReportPerAnimationFrameHistograms(
      kHistogramEventCreationTimeToEventQueueTimePerAnimationFrame,
      histogram_suffix,
      first_event_enqueued_to_main_thread_time - first_event_creation_time);
  ReportPerAnimationFrameHistograms(
      kHistogramEventQueueTimeToProcessingStartPerAnimationFrame,
      histogram_suffix,
      first_event_processing_start - first_event_enqueued_to_main_thread_time);

  // Event Processing duration breakdown.
  base::TimeDelta total_processing_duration =
      last_event_processing_end_time - first_event_processing_start;
  ReportPerAnimationFrameHistograms(
      kHistogramFirstProcessingStartToLastProcessingEndPerAnimationFrame,
      histogram_suffix, total_processing_duration);

  base::TimeDelta total_accountable_processing_duration =
      TotalNonOverlappingProcessingDuration(frame_entries);
  base::TimeDelta total_unaccountable_processing_duration =
      total_processing_duration - total_accountable_processing_duration;
  ReportPerAnimationFrameHistograms(
      kHistogramTotalUnaccountedEventProcessingTimePerAnimationFrame,
      histogram_suffix, total_unaccountable_processing_duration);

  // Presentation delay breakdown.
  if (!last_event_presentation_time.is_null() &&
      !last_event_commit_finish_time.is_null() &&
      !last_event_render_start_time.is_null()) {
    ReportPerAnimationFrameHistograms(
        kHistogramProcessingEndToRenderStartTimePerAnimationFrame,
        histogram_suffix,
        last_event_render_start_time - last_event_processing_end_time);
    ReportPerAnimationFrameHistograms(
        kHistogramRenderStartTimeToCommitTimePerAnimationFrame,
        histogram_suffix,
        last_event_commit_finish_time - last_event_render_start_time);
    ReportPerAnimationFrameHistograms(
        kHistogramCommitToPresentationTimePerAnimationFrame, histogram_suffix,
        last_event_presentation_time - last_event_commit_finish_time);
    ReportPerAnimationFrameHistograms(
        kHistogramProcessingEndToPresentationTimePerAnimationFrame,
        histogram_suffix,
        last_event_presentation_time - last_event_processing_end_time);

    // Overall durations
    ReportPerAnimationFrameHistograms(
        kHistogramEventQueueTimeToCommitPerAnimationFrame, histogram_suffix,
        last_event_commit_finish_time -
            first_event_enqueued_to_main_thread_time);
    ReportPerAnimationFrameHistograms(
        kHistogramEventCreationToPresentationTimePerAnimationFrame,
        histogram_suffix,
        last_event_presentation_time - first_event_creation_time);
  } else {
    ReportPerAnimationFrameHistograms(
        kHistogramEventCreationToLastProcessingEndPerAnimationFrame,
        histogram_suffix,
        last_event_processing_end_time - first_event_creation_time);
  }
}

void ResponsivenessMetrics::Reset() {
  reported_interactions_in_frame_.clear();
  last_recorded_frame_index_ = std::nullopt;
}

}  // namespace blink
