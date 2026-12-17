// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/timing/performance_measure_annotation.h"

#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/performance_entry_names.h"
#include "third_party/blink/renderer/core/timing/dom_window_performance.h"
#include "third_party/blink/renderer/core/timing/performance.h"

namespace blink {

PerformanceMeasureAnnotation* PerformanceMeasureAnnotation::Create(
    const AtomicString& name,
    base::TimeTicks start_time,
    base::TimeTicks end_time,
    LocalDOMWindow* window,
    DOMWindow* source,
    uint64_t navigation_id) {
  Performance* performance =
      DOMWindowPerformance::performance(*source->ToLocalDOMWindow());
  DOMHighResTimeStamp start =
      performance->MonotonicTimeToDOMHighResTimeStamp(start_time);
  DOMHighResTimeStamp end =
      performance->MonotonicTimeToDOMHighResTimeStamp(end_time);
  return MakeGarbageCollected<PerformanceMeasureAnnotation>(
      name, start, end - start, window, source, navigation_id);
}

PerformanceMeasureAnnotation::PerformanceMeasureAnnotation(
    const AtomicString& name,
    double start_time,
    double duration,
    LocalDOMWindow* window,
    DOMWindow* source,
    uint64_t navigation_id)
    : PerformanceEntry(duration, name, start_time, source, navigation_id),
      window_(window) {}

DOMWindow* PerformanceMeasureAnnotation::window() const {
  return window_ && window_->GetFrame() ? window_ : nullptr;
}

void PerformanceMeasureAnnotation::Trace(Visitor* visitor) const {
  visitor->Trace(window_);
  PerformanceEntry::Trace(visitor);
}

const AtomicString& PerformanceMeasureAnnotation::entryType() const {
  return performance_entry_names::kMeasureAnnotation;
}

PerformanceEntryType PerformanceMeasureAnnotation::EntryTypeEnum() const {
  return PerformanceEntry::EntryType::kMeasureAnnotation;
}

}  // namespace blink
