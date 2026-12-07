// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_PAINT_TIMING_CONTAINER_TIMING_TEST_UTILS_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_PAINT_TIMING_CONTAINER_TIMING_TEST_UTILS_H_

#include <utility>

#include "base/time/time.h"
#include "third_party/blink/renderer/core/paint/timing/container_timing.h"
#include "third_party/blink/renderer/core/timing/performance_entry.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "ui/gfx/geometry/rect_f.h"

namespace blink {

// Collects the element paints of one frame, then runs them as a paint would.
// Shared by unit tests and perf tests.
class SimulatedContainerTimingPaint {
 public:
  using Paints = GCedHeapVector<std::pair<Member<Element>, gfx::RectF>>;

  void Add(Element* element, const gfx::RectF& rect) {
    paints_->emplace_back(element, rect);
  }

  // Runs the paints collected since the last call, and returns the callback
  // that reports the entries they created.
  OptionalPaintTimingCallback Finish(ContainerTiming& container_timing) {
    Paints* paints = paints_.Get();
    paints_ = MakeGarbageCollected<Paints>();
    return container_timing.PaintForTesting(*paints);
  }

 private:
  Persistent<Paints> paints_ = MakeGarbageCollected<Paints>();
};

// Presents the frame of `callback`, if any, with the current time.
inline void SimulateContainerTimingPresentation(
    OptionalPaintTimingCallback callback,
    uint64_t navigation_id) {
  if (!callback) {
    return;
  }
  const base::TimeTicks now = base::TimeTicks::Now();
  const DOMHighResTimeStamp now_ms = now.since_origin().InMillisecondsF();
  std::move(*callback).Run(
      now,
      DOMPaintTimingInfo{.paint_time = now_ms, .presentation_time = now_ms},
      navigation_id);
}

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_PAINT_TIMING_CONTAINER_TIMING_TEST_UTILS_H_
