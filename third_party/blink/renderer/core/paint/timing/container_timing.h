// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_PAINT_TIMING_CONTAINER_TIMING_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_PAINT_TIMING_CONTAINER_TIMING_H_

#include <utility>

#include "base/containers/span.h"
#include "base/time/time.h"
#include "cc/base/region.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/paint/timing/paint_timing_callbacks.h"
#include "third_party/blink/renderer/core/paint/timing/paint_timing_client.h"
#include "third_party/blink/renderer/core/timing/window_performance.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "ui/gfx/geometry/rect_f.h"

namespace blink {

class ContainerTimingPaintAttributionTracker;
class PerformanceContainerTiming;

// ContainerTiming aggregates the image and text paints of a document's
// container roots. It is owned by, and a client of, the document's PaintTiming.
class CORE_EXPORT ContainerTiming final
    : public GarbageCollected<ContainerTiming>,
      public PaintTimingClient {
 public:
  explicit ContainerTiming(LocalDOMWindow&);
  ContainerTiming(const ContainerTiming&) = delete;
  ContainerTiming& operator=(const ContainerTiming&) = delete;

  // Returns the ContainerTiming of the window's document, created on first use,
  // or null if container timing is disabled for the window.
  static ContainerTiming* From(LocalDOMWindow&);

  // PaintTimingClient overrides:
  Type GetType() const override;
  OptionalPaintTimingCallback OnPaintFinished(
      const HeapVector<Member<ImageRecord>>&,
      const HeapVector<Member<TextRecord>>&) override;
  // Stops recording for the container roots that painted before this. Paints
  // committed before this keep their presentation callbacks, so they are still
  // reported.
  void OnInputOrScroll() override { ++input_count_; }
  void Trace(Visitor* visitor) const override;

  void MaybeUpdateContainerRootIdentifier(HTMLElement* element,
                                          const AtomicString& new_value);
  // Drops the record of a disconnected container root.
  void OnContainerRootDisconnected(HTMLElement* element);

  ContainerTimingPaintAttributionTracker* PaintAttributionTracker() {
    return paint_attribution_tracker_.Get();
  }

  // Runs a paint of `paints`, each an element and its intersection rect, as
  // OnPaintFinished() does with the paint records.
  OptionalPaintTimingCallback PaintForTesting(
      base::span<const std::pair<Member<Element>, gfx::RectF>> paints);

  bool HasRecordForTesting(HTMLElement* container_root) const {
    return container_root_records_.Contains(container_root);
  }
  bool IsRecordingForTesting(HTMLElement* container_root) const {
    auto it = container_root_records_.find(container_root);
    return it != container_root_records_.end() &&
           it->value->IsRecording(input_count_);
  }

 private:
  class Record final : public GarbageCollected<Record> {
   public:
    Record(HTMLElement* container_root,
           const AtomicString& identifier,
           uint64_t first_paint_input_count);
    Record(const Record&) = delete;
    Record& operator=(const Record&) = delete;

    const AtomicString& identifier() const { return identifier_; }

    // A record takes the paints committed before the first input or scroll
    // after its first paint.
    bool IsRecording(uint64_t input_count) const {
      return input_count == first_paint_input_count_;
    }

    // Returns true if the container grew for the first time since the last
    // entry was created.
    bool MaybeUpdateLastNewPaintedArea(Element* element,
                                       const gfx::Rect& enclosing_rect);

    // Returns an entry for the growth since the last call. Its timing is set
    // once the frame is presented.
    PerformanceContainerTiming* CreatePerformanceEntry(DOMWindow* source);

    // Sets the presentation time of the first frame that reported this
    // container, unless already set.
    void SetFirstRenderTimeIfUnset(DOMHighResTimeStamp presentation_time);
    DOMHighResTimeStamp FirstRenderTime() const { return first_render_time_; }

    void Trace(Visitor*) const;

   private:
    // 0 until the first frame that reported this container is presented.
    DOMHighResTimeStamp first_render_time_ = 0.0;
    const WeakMember<HTMLElement> container_root_;
    const AtomicString identifier_;
    const uint64_t first_paint_input_count_;
    // The largest element, by its own clipped area, painted since the last
    // entry was created, and that area. Both reset when an entry is created.
    WeakMember<Element> largest_painted_area_element_;
    uint64_t largest_painted_area_ = 0;
    cc::Region painted_region_;
    bool has_pending_changes_ = false;
  };

  // An entry created at paint time, and the record it reports.
  using PendingEntry =
      std::pair<Member<Record>, Member<PerformanceContainerTiming>>;
  // The records that grew during a paint.
  using DirtyRecords = HeapVector<Member<Record>>;

  // Adds the paint of `element` to the container roots it is attributed to, if
  // any, and appends those that grew to `dirty_records`.
  void OnElementPainted(Element& element,
                        const gfx::RectF& intersection_rect,
                        DirtyRecords& dirty_records);

  // Creates an entry for each of `dirty_records`, and returns a callback that
  // reports them once the frame is presented, or nullopt if there are none.
  OptionalPaintTimingCallback CreatePaintTimingCallback(
      const DirtyRecords& dirty_records);

  // Paints propagate from a root to its ancestor roots. Both return null where
  // the propagation stops.
  static HTMLElement* LiveContainerRoot(HTMLElement* container_root);
  HTMLElement* NextPropagationRoot(HTMLElement* container_root) const;

  void FlushTimingsOnFramePresented(GCedHeapVector<PendingEntry>*,
                                    const base::TimeTicks&,
                                    const DOMPaintTimingInfo&,
                                    uint64_t navigation_id);
  Record* GetOrCreateRecord(HTMLElement* container_root);

  Member<LocalDOMWindow> window_;
  Member<WindowPerformance> performance_;
  HeapHashMap<WeakMember<HTMLElement>, Member<Record>> container_root_records_;
  // Never null: created in the constructor, which CHECKs that container timing
  // is enabled, and never reassigned.
  const Member<ContainerTimingPaintAttributionTracker>
      paint_attribution_tracker_;
  // Each container root stops recording after the first input or scroll
  // since its first paint, while element timing keeps reporting. See
  // https://w3c.github.io/container-timing/#handle-element-painted.
  uint64_t input_count_ = 0;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_PAINT_TIMING_CONTAINER_TIMING_H_
