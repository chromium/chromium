// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/timing/event_timing/responsiveness_metrics.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string_view>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/metrics/histogram_functions.h"
#include "base/not_fatal_until.h"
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
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/frame/frame.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_client.h"
#include "third_party/blink/renderer/core/timing/performance_event_timing.h"
#include "third_party/blink/renderer/core/timing/performance_timeline_entry_id_generator.h"
#include "third_party/blink/renderer/platform/instrumentation/tracing/traced_value.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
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

constexpr char kUserInteractionTraceEventCategory[] = "latency";

bool IsNavigationEvent(const AtomicString& event_type) {
  return event_type == event_type_names::kNavigate ||
         event_type == event_type_names::kPopstate ||
         event_type == event_type_names::kHashchange;
}

// Returns the interaction-type histogram suffix for `frame_entries`, or empty
// if the frame contains no interactions. Navigation events only produce
// ".Navigation" when no pointer or keyboard interaction occurred in the same
// frame (so a click or Enter with a nested navigate stays ".TapOrClick" or
// ".Keyboard").
std::string_view GetInteractionTypeSuffix(
    base::span<const Member<PerformanceEventTiming>> frame_entries) {
  std::string_view suffix;
  for (const Member<PerformanceEventTiming>& entry : frame_entries) {
    if (!entry->IsInteraction()) {
      continue;
    }
    if (IsNavigationEvent(entry->name())) {
      if (suffix.empty()) {
        suffix = ".Navigation";
      }
      continue;
    }
    const std::string_view entry_suffix =
        entry->InteractionType() == UserInteractionType::kTapOrClick
            ? kHistogramTapOrClick
            : kHistogramKeyboard;
    if (suffix.empty() || suffix == ".Navigation") {
      suffix = entry_suffix;
    } else if (suffix != entry_suffix) {
      return ".Both";
    }
  }
  return suffix;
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
  if (!entry.IsInteraction()) {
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
  base::TimeTicks event_paint_time = reporting_info->paint_time;
  base::TimeDelta duration = event_end - event_start;

  if (!event_start.is_null() && duration.InMilliseconds() >= 0) {
    if (window->GetFrame()) {
      window->GetFrame()->Client()->DidObserveUserInteraction(
          event_start, event_queued_main_thread, event_processing_start,
          event_paint_time, event_end, *interaction_id, navigation_id);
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

  if (entry.GetEventTimingReportingInfo()->is_main_frame) {
    LogResponsivenessHistogram(duration, kHistogramMainFrame);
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
  CHECK(window);
  CHECK(primary_entry);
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
  const auto& last_event_paint_time = last_event_reporting_info->paint_time;
  const auto& last_event_presentation_time =
      last_event_reporting_info->presentation_time;
  const auto& frame_end_time = !last_event_paint_time.is_null()
                                   ? last_event_paint_time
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

// Breakdown of an animation frame's interaction timing into 3 phases and their
// non-overlapping subparts:
//
// +---------------------+-----------------------------------+---------------+
// |     InputDelay      |          MainThreadWork           | Presentation  |
// |(Creation->ProcStart)|        (ProcStart->Paint)         |    Delay      |
// +---------+-----------+-----------+-----------+-----------+---------------+
// |Creation | QueueTo   | Event     | Unaccoun- | StyleAnd  |   (Paint ->   |
// |ToQueue  | Processing| Processing| ted       | Layout    | Presentation) |
// |Time     | StartTime | Duration  | Duration  | Duration  |               |
// +---------+-----------+-----------+-----------+-----------+---------------+
void ResponsivenessMetrics::ReportAnimationFrameHistograms(
    base::span<const Member<PerformanceEventTiming>> frame_entries) const {
  const std::string_view suffix = GetInteractionTypeSuffix(frame_entries);
  if (suffix.empty()) {
    return;
  }

  const PerformanceEventTiming::EventTimingReportingInfo* painted = nullptr;
  base::TimeTicks last_processing_end;
  for (const Member<PerformanceEventTiming>& entry : frame_entries) {
    const auto& info = *entry->GetEventTimingReportingInfo();
    // All painted entries in a frame share the same frame timestamps. Early
    // fallbacks (e.g. contextmenu or macOS artificial events) leave them null,
    // while late fallbacks stamped during presentation resolution (e.g.
    // kUnexpectedFrameSource or kVisibilityChange) populate presentation_time
    // before setting fallback_time, so ignore any entry with a fallback.
    if (!painted && info.fallback_time.is_null() &&
        !info.presentation_time.is_null() && !info.paint_time.is_null() &&
        !info.style_and_layout_start_time.is_null()) {
      painted = &info;
    }
    last_processing_end =
        std::max(last_processing_end, info.processing_end_time);
  }

  if (painted) {
    CHECK_LE(last_processing_end, painted->paint_time,
             base::NotFatalUntil::M165);
    // TODO(crbug.com/503309003): Remove this early return once the CHECK_LE
    // above becomes fatal in M165.
    if (last_processing_end > painted->paint_time) {
      return;
    }
  }

  const auto& first = *frame_entries.front()->GetEventTimingReportingInfo();
  const base::TimeTicks main_thread_end =
      painted ? painted->paint_time : last_processing_end;

  // Without a presented paint, fall back to `main_thread_end` so
  // `style_and_layout` is 0. Otherwise clamp up to
  // `first.processing_start_time` to handle frames where all events were
  // dispatched after style and layout started (e.g. events fired from
  // post-layout observer callbacks such as ResizeObserver before paint timing
  // is marked).
  const base::TimeTicks style_and_layout_start =
      painted ? std::max(painted->style_and_layout_start_time,
                         first.processing_start_time)
              : main_thread_end;

  base::TimeDelta event_processing;
  base::TimeDelta event_processing_in_style_and_layout;
  for (const Member<PerformanceEventTiming>& entry : frame_entries) {
    const auto& info = *entry->GetEventTimingReportingInfo();
    if (info.is_processing_fully_nested_in_another_event) {
      continue;
    }
    event_processing += info.processing_end_time - info.processing_start_time;
    if (info.processing_end_time > style_and_layout_start) {
      CHECK_GE(info.processing_start_time, style_and_layout_start,
               base::NotFatalUntil::M165);
      event_processing_in_style_and_layout +=
          info.processing_end_time -
          std::max(info.processing_start_time, style_and_layout_start);
    }
  }

  const base::TimeDelta main_thread_work =
      main_thread_end - first.processing_start_time;
  const base::TimeDelta style_and_layout =
      (main_thread_end - style_and_layout_start) -
      event_processing_in_style_and_layout;
  const base::TimeDelta unaccounted =
      main_thread_work - event_processing - style_and_layout;

  const std::string_view prefix =
      painted ? "Blink.Responsiveness.PerAnimationFrame."
              : "Blink.Responsiveness.WithoutAnimationFrame.";
  auto record = [&](std::string_view subpart, base::TimeDelta sample) {
    for (std::string_view type_suffix : {suffix, std::string_view(".All")}) {
      base::UmaHistogramCustomTimes(
          base::StrCat({prefix, subpart, type_suffix}), sample,
          base::Milliseconds(1), base::Seconds(60), 50);
    }
  };

  // TODO(crbug.com/387431332): creation_time is not yet guaranteed monotonic
  // relative to enqueued_to_main_thread_time across platforms.
  // enqueued_to_main_thread_time is already clamped to processing_start_time in
  // EventTiming::OnProcessingStart, and style_and_layout_start_time is captured
  // at the start of UpdateLifecycle(kAll) before paint_time.
  record("InputDelay", first.processing_start_time - first.creation_time);
  record("InputDelay.CreationToQueueTime",
         first.enqueued_to_main_thread_time - first.creation_time);
  record("InputDelay.QueueToProcessingStartTime",
         first.processing_start_time - first.enqueued_to_main_thread_time);

  record("MainThreadWork", main_thread_work);
  record("MainThreadWork.EventProcessingDuration", event_processing);
  record("MainThreadWork.UnaccountedDuration", unaccounted);
  if (painted) {
    record("MainThreadWork.StyleAndLayoutDuration", style_and_layout);
    record("PresentationDelay",
           painted->presentation_time - painted->paint_time);
  }
}

void ResponsivenessMetrics::Reset() {
  reported_interactions_in_frame_.clear();
  last_recorded_frame_index_ = std::nullopt;
}

}  // namespace blink
