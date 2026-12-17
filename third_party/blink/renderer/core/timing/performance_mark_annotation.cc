// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
#include "third_party/blink/renderer/core/timing/performance_mark_annotation.h"

#include <optional>

#include "third_party/blink/renderer/bindings/core/v8/script_value.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/performance_entry_names.h"
#include "third_party/blink/renderer/core/timing/dom_window_performance.h"
#include "third_party/blink/renderer/core/timing/performance.h"

namespace blink {

PerformanceMarkAnnotation::PerformanceMarkAnnotation(const AtomicString& name,
                                                     base::TimeTicks start_time,
                                                     LocalDOMWindow* window,
                                                     DOMWindow* source,
                                                     uint64_t navigation_id)
    : PerformanceEntry(
          /*duration=*/0.0,
          name,
          DOMWindowPerformance::performance(*source->ToLocalDOMWindow())
              ->MonotonicTimeToDOMHighResTimeStamp(start_time),
          source,
          navigation_id),
      window_(window) {}

DOMWindow* PerformanceMarkAnnotation::window() const {
  return window_ && window_->GetFrame() ? window_ : nullptr;
}

void PerformanceMarkAnnotation::Trace(Visitor* visitor) const {
  visitor->Trace(window_);
  PerformanceEntry::Trace(visitor);
}

const AtomicString& PerformanceMarkAnnotation::entryType() const {
  return performance_entry_names::kMarkAnnotation;
}

PerformanceEntryType PerformanceMarkAnnotation::EntryTypeEnum() const {
  return PerformanceEntry::EntryType::kMarkAnnotation;
}

}  // namespace blink
