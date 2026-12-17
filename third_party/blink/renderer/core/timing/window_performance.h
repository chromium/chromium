/*
 * Copyright (C) 2010 Google Inc. All rights reserved.
 * Copyright (C) 2012 Intel Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */
#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_TIMING_WINDOW_PERFORMANCE_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_TIMING_WINDOW_PERFORMANCE_H_

#include <optional>

#include "base/time/time.h"
#include "third_party/blink/public/mojom/timing/resource_timing.mojom-blink-forward.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_navigation_type.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/execution_context/execution_context_lifecycle_observer.h"
#include "third_party/blink/renderer/core/frame/performance_monitor.h"
#include "third_party/blink/renderer/core/page/page_visibility_observer.h"
#include "third_party/blink/renderer/core/timing/memory_info.h"
#include "third_party/blink/renderer/core/timing/performance.h"
#include "third_party/blink/renderer/core/timing/performance_entry.h"
#include "third_party/blink/renderer/core/timing/performance_navigation.h"
#include "third_party/blink/renderer/core/timing/performance_timeline_entry_id_generator.h"
#include "third_party/blink/renderer/core/timing/performance_timing.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "ui/events/types/scroll_input_type.h"

namespace blink {

class AnimationFrameTimingInfo;
class EventTiming;
class InteractionContentfulPaint;
class LocalDOMWindow;
class Node;
class PerformanceContainerTiming;
class PerformanceElementTiming;
class PerformanceEventTiming;
class PerformanceSoftNavigation;
class PerformanceTimingForReporting;
class SoftNavigationContext;

class CORE_EXPORT WindowPerformance final : public Performance,
                                            public PerformanceMonitor::Client,
                                            public ExecutionContextClient,
                                            public PageVisibilityObserver {
  friend class WindowPerformanceTest;

 public:
  explicit WindowPerformance(LocalDOMWindow*);
  ~WindowPerformance() override;

  static base::TimeTicks GetTimeOrigin(LocalDOMWindow* window);

  // Clears any metrics state that should not persist when the initially empty
  // document is cleared.
  // TODO(crbug.com/580495627): Evaluate encapsulating per-Document state on
  // Performance / WindowPerformance so it cannot leak across LocalDOMWindow
  // reuse.
  void ClearForWindowReuse() override;

  ExecutionContext* GetExecutionContext() const override;

  PerformanceTiming* timing() const override;
  PerformanceTimingForReporting* timingForReporting() const;
  PerformanceNavigation* navigation() const override;

  MemoryInfo* memory(ScriptState*) const override;

  EventCounts* eventCounts() override;
  SpeculationData* getSpeculations() override;
  // Stash a pending destination URL for an outgoing non-same-document,
  // same-origin navigation. Held as "pending" so that a later cancellation
  // (e.g. beforeunload, network error) does not leave a stale URL exposed.
  void SetPendingNavigationDestinationURL(const KURL& url) {
    pending_navigation_destination_url_ = url;
  }
  // Promote the pending URL to the publicly observable
  // navigationDestinationURL. Should be invoked once the navigation is past
  // any cancellation point (i.e. just before pagehide is dispatched).
  void PromoteNavigationDestinationURL() {
    navigation_destination_url_ = pending_navigation_destination_url_;
  }
  uint64_t interactionCount() const override;

  // Caches the runtime feature flag (and origin trial) to see if
  // ContainerTiming support is enabled
  bool IsContainerTimingEnabled();

  EventTiming& GetEventTiming() { return *event_timing_; }

  // Notify observers that an event timing entry is ready and add it to the
  // event timing buffer if needed.
  void AddEventTiming(PerformanceEventTiming*);

  bool HasFirstInputTiming() const { return !!first_input_timing_; }
  void AddFirstInputTiming(PerformanceEventTiming*);

  void AddElementTiming(PerformanceElementTiming*);

  void AddContainerTiming(PerformanceContainerTiming*);

  // Records a completed scroll timing entry. `start_time` is the input
  // timestamp, while `first_frame_time` and `end_time` are the first and last
  // movement-frame presentation timestamps; all three must be non-null with
  // `start_time < first_frame_time <= end_time`. `target` may be null.
  void AddScrollTiming(base::TimeTicks start_time,
                       base::TimeTicks first_frame_time,
                       base::TimeTicks end_time,
                       ui::ScrollInputType input_type,
                       Node* target);

  void OnBodyLoadFinished(int64_t encoded_body_size, int64_t decoded_body_size);
  void QueueLongAnimationFrameTiming(
      AnimationFrameTimingInfo*,
      std::optional<DOMPaintTimingInfo> paint_timing_info = std::nullopt);
  void AddFirstPaintTiming(const DOMPaintTimingInfo& paint_timing_info);

  void AddFirstContentfulPaintTiming(
      const DOMPaintTimingInfo& paint_timing_info);

  // PerformanceMonitor::Client implementation.
  void ReportLongTask(base::TimeTicks start_time,
                      base::TimeTicks end_time,
                      ExecutionContext* task_context,
                      bool has_multiple_contexts) override;

  void markConditional(ScriptState*, const AtomicString& mark_name) override;
  void measureConditional(ScriptState*,
                          const AtomicString& measure_name,
                          const AtomicString& start_mark,
                          const AtomicString& end_mark) override;

  void AddLayoutShiftEntry(LayoutShift*);
  void AddVisibilityStateEntry(bool is_visible, base::TimeTicks start_time);
  PerformanceSoftNavigation* AddSoftNavigation(
      base::TimeTicks start_time,
      const DOMPaintTimingInfo& paint_timing_info,
      SoftNavigationContext* context);

  // For soft navigations and back-forward cache restoration. This increments
  // the navigation ID, as specified in
  // https://w3c.github.io/performance-timeline/.
  void IncrementNavigationId() { navigation_id_generator_.IncrementId(); }

  // Returns the navigation ID info, containing the web-exposed navigationId
  // (https://w3c.github.io/performance-timeline/) and the monotonic ordinal
  // offset.
  PerformanceTimelineEntryIdInfo NavigationId() const override {
    return navigation_id_generator_.GetValue();
  }

  // PageVisibilityObserver
  void PageVisibilityChanged() override;
  void PageVisibilityChangedWithTimestamp(
      base::TimeTicks visibility_change_timestamp);

  void OnLargestContentfulPaintUpdated(LargestContentfulPaint*);

  void OnInteractionContentfulPaintUpdated(InteractionContentfulPaint*);

  void Trace(Visitor*) const override;

  void CreateNavigationTimingInstance(
      mojom::blink::ResourceTimingInfoPtr navigation_resource_timing);

 private:
  static std::pair<AtomicString, DOMWindow*> SanitizedAttribution(
      ExecutionContext*,
      bool has_multiple_contexts,
      LocalFrame* observer_frame);

  void BuildJSONValue(V8ObjectBuilder&) const override;

  void AddLongAnimationFrameEntry(PerformanceEntry*);

  Member<EventTiming> event_timing_;
  mutable Member<PerformanceNavigation> navigation_;
  mutable Member<PerformanceTiming> timing_;
  mutable Member<PerformanceTimingForReporting> timing_for_reporting_;

  std::optional<bool> container_timing_enabled_;

  // Implements the "assign a new navigation id" algorithm described in
  // https://w3c.github.io/performance-timeline/
  PerformanceTimelineEntryIdGenerator navigation_id_generator_;

  // Stashed destination URL of an in-flight outgoing non-same-document,
  // same-origin navigation. Promoted to `navigation_destination_url_` once
  // the navigation is past the point of being canceled.
  KURL pending_navigation_destination_url_;
  // The publicly observable navigationDestinationURL exposed via
  // SpeculationData. Only set once the navigation is past the point of being
  // canceled (e.g. by beforeunload).
  KURL navigation_destination_url_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_TIMING_WINDOW_PERFORMANCE_H_
