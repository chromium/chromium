// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_TIMING_EVENT_TIMING_RESPONSIVENESS_METRICS_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_TIMING_EVENT_TIMING_RESPONSIVENESS_METRICS_H_

#include <cstdint>
#include <optional>

#include "base/containers/span.h"
#include "base/time/time.h"
#include "third_party/blink/public/common/responsiveness_metrics/user_interaction_latency.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/timing/performance_timeline_entry_id_generator.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {

class LocalDOMWindow;
class PerformanceEventTiming;

// ResponsivenessMetrics is responsible for reporting User Interaction Latencies
// (part of INP) to UKM, UMA, PageLoadMetrics, and tracing.
class CORE_EXPORT ResponsivenessMetrics {
  DISALLOW_NEW();

 public:
  ResponsivenessMetrics();
  ~ResponsivenessMetrics();

  ResponsivenessMetrics(const ResponsivenessMetrics&) = delete;
  ResponsivenessMetrics& operator=(const ResponsivenessMetrics&) = delete;

  // Reports the entry to UKM, UMA, PageLoadMetrics, and tracing if it
  // represents a valid interaction. Called as soon as the entry has a known
  // end time. `window` may be null (in which case reporting is skipped) and is
  // not retained.
  void ReportToMetrics(LocalDOMWindow* window,
                       PerformanceTimelineEntryIdInfo navigation_id,
                       const PerformanceEventTiming& entry);

  // Records Perfetto and DevTools trace events for an individual Event Timing
  // entry as it is reported to the Performance Timeline. `window` and
  // `primary_entry` must be non-null and are not retained.
  void ReportEventTimingTracing(
      LocalDOMWindow* window,
      base::TimeTicks time_origin,
      PerformanceEventTiming& entry,
      const PerformanceEventTiming* primary_entry) const;

  // Emits Perfetto trace markers bracketing a flushed animation frame group of
  // Event Timing entries.
  void BeginAnimationFrameTracing(
      uint64_t frame_index,
      const PerformanceEventTiming& first_entry) const;
  void EndAnimationFrameTracing(
      uint64_t frame_index,
      base::span<const Member<PerformanceEventTiming>> frame_entries) const;

  // Reports per-animation-frame (and non-presenting frame group) INP breakdown
  // histograms into UMA.
  void ReportAnimationFrameHistograms(
      base::span<const Member<PerformanceEventTiming>> frame_entries) const;

  // Lifecycle and Testing
  void Reset();
  void StopUkmSamplingForTesting() { sampling_ = false; }

 private:
  // Metrics Reporting
  void RecordUserInteractionUKM(LocalDOMWindow* window,
                                PerformanceTimelineEntryIdInfo navigation_id,
                                UserInteractionType interaction_type,
                                const PerformanceEventTiming& entry);

  void RecordUserInteractionHistograms(UserInteractionType interaction_type,
                                       const PerformanceEventTiming& entry,
                                       uint64_t event_id);

  void RecordUserInteractionTracing(LocalDOMWindow* window,
                                    UserInteractionType interaction_type,
                                    const PerformanceEventTiming& entry,
                                    uint64_t event_id);

  // This is used to store the set of unique histogram timings in a single
  // animation frame.  The first event for each interaction id should always
  // be the longest.  If they have the same end time, they perfectly overlap in
  // time and don't need to be repeated.
  // TODO(crbug.com/328902994): If it wasn't for "pending pointerdown"
  // reporting, we would know that ALL event timings in a single animation frame
  // always report together. In that case, we could change to pass a list of
  // event timings to |ReportMetrics()| instead of one by one, and we wouldn't
  // need to store this at all, instead just std::unique with a custom
  // comparator.
  struct ReportedInteractionKey {
    uint64_t interaction_id;
    base::TimeTicks end_time;

    bool operator==(const ReportedInteractionKey& other) const = default;
  };

  // Whether to perform UKM sampling.
  bool sampling_ = true;

  std::optional<uint64_t> last_recorded_frame_index_;
  Vector<ReportedInteractionKey> reported_interactions_in_frame_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_TIMING_EVENT_TIMING_RESPONSIVENESS_METRICS_H_
