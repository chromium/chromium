// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/timing/animation_frame_timing_info.h"

#include "base/trace_event/trace_id_helper.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/timing/coarsened_interval_helpers.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"

namespace blink {

namespace {

base::TimeDelta SumIntervals(const Vector<TimingInterval>& intervals) {
  base::TimeDelta total;
  for (const auto& [start, end] : intervals) {
    total += end - start;
  }
  return total;
}

}  // namespace

ScriptTimingInfo::ScriptTimingInfo(
    ExecutionContext* context,
    InvokerType type,
    base::TimeTicks start_time,
    base::TimeTicks execution_start_time,
    base::TimeTicks end_time,
    Vector<TimingInterval> style_intervals,
    Vector<TimingInterval> layout_intervals,
    Vector<TimingInterval> style_during_layout_intervals,
    Vector<TimingInterval> pause_intervals)
    : invoker_type_(type),
      start_time_(start_time),
      execution_start_time_(execution_start_time),
      end_time_(end_time),
      style_intervals_(std::move(style_intervals)),
      layout_intervals_(std::move(layout_intervals)),
      style_during_layout_intervals_(std::move(style_during_layout_intervals)),
      pause_intervals_(std::move(pause_intervals)),
      window_(DynamicTo<LocalDOMWindow>(context)),
      security_origin_(context->GetSecurityOrigin()) {
  CHECK(security_origin_);
}

base::TimeDelta ScriptTimingInfo::UnsafeStyleDuration() const {
  return SumIntervals(style_intervals_);
}

base::TimeDelta ScriptTimingInfo::UnsafeLayoutDuration() const {
  return SumIntervals(layout_intervals_) -
         SumIntervals(style_during_layout_intervals_);
}

base::TimeDelta ScriptTimingInfo::UnsafePauseDuration() const {
  return SumIntervals(pause_intervals_);
}

void ScriptTimingInfo::SetSourceLocation(const ScriptSourceLocation& location) {
  source_location_ = location;
  if (ProtocolIs(location.url, "data")) {
    source_location_.url = "data:";
  }
}

void ScriptTimingInfo::Trace(Visitor* visitor) const {
  visitor->Trace(window_);
}

ConditionalUserTimingInfo::ConditionalUserTimingInfo(LocalDOMWindow* window,
                                                     const AtomicString& name,
                                                     base::TimeTicks start_time)
    : name_(name),
      start_time_(start_time),
      window_(window),
      security_origin_(window->GetSecurityOrigin()) {
  CHECK(security_origin_);
}

void ConditionalUserTimingInfo::Trace(Visitor* visitor) const {
  visitor->Trace(window_);
}

void AnimationFrameTimingInfo::Trace(Visitor* visitor) const {
  visitor->Trace(scripts_);
  visitor->Trace(conditional_marks_);
  visitor->Trace(conditional_measures_);
}

base::TimeDelta AnimationFrameTimingInfo::UnsafeTotalBlockingDuration() const {
  return base::Milliseconds(
      UnsafeBlockingDuration(task_intervals_, render_start_time,
                             render_end_time, blocking_duration_threshold_));
}

base::TimeDelta AnimationFrameTimingInfo::UnsafeStyleDuration() const {
  return SumIntervals(style_intervals_);
}

base::TimeDelta AnimationFrameTimingInfo::UnsafeLayoutDuration() const {
  return SumIntervals(layout_intervals_) -
         SumIntervals(style_during_layout_intervals_);
}

uint64_t AnimationFrameTimingInfo::GetTraceId() const {
  // Lazily initialize trace id since it's only used if tracing is enabled.
  if (trace_id_ != 0) {
    return trace_id_;
  }
  trace_id_ = base::trace_event::GetNextGlobalTraceId();
  return trace_id_;
}
}  // namespace blink
