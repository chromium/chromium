// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_TIMING_ANIMATION_FRAME_TIMING_INFO_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_TIMING_ANIMATION_FRAME_TIMING_INFO_H_

#include <utility>

#include "base/check.h"
#include "base/time/time.h"
#include "components/viz/common/frame_sinks/begin_frame_args.h"
#include "third_party/blink/renderer/platform/bindings/source_location.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {

// A pair of absolute timestamps representing a timed interval (e.g. a single
// style recalc or layout operation). Storing these rather than pre-computed
// durations allows coarsening to be applied to the individual absolute
// timestamps at reporting time.
using TimingInterval = std::pair<base::TimeTicks, base::TimeTicks>;

class AnimationFrameTimingMonitor;
class ExecutionContext;
class SourceLocation;
class LocalDOMWindow;

class ScriptTimingInfo : public GarbageCollected<ScriptTimingInfo> {
 public:
  enum class InvokerType {
    kClassicScript,
    kModuleScript,
    kUserCallback,
    kEventHandler,
    kPromiseResolve,
    kPromiseReject,
    kUserEntryPoint,
  };

  // Not using blink::SourceLocation directly as using it relies on stack traces
  // even in simple cases. We often only need the URL (e.g script blocks) so
  // this is a lighter-weight version.
  struct ScriptSourceLocation {
    String url;
    String function_name;
    int char_position = -1;
    int line_number = -1;
    int column_number = -1;
  };

  ScriptTimingInfo(ExecutionContext* context,
                   InvokerType invoker_type,
                   base::TimeTicks start_time,
                   base::TimeTicks execution_start_time,
                   base::TimeTicks end_time,
                   Vector<TimingInterval> style_intervals,
                   Vector<TimingInterval> layout_intervals,
                   Vector<TimingInterval> style_during_layout_intervals,
                   Vector<TimingInterval> pause_intervals);

  void Trace(Visitor* visitor) const;
  InvokerType GetInvokerType() const { return invoker_type_; }
  base::TimeTicks StartTime() const { return start_time_; }
  base::TimeTicks ExecutionStartTime() const { return execution_start_time_; }
  base::TimeTicks EndTime() const { return end_time_; }
  // Raw (uncoarsened) pause duration for internal metrics only.
  base::TimeDelta UnsafePauseDuration() const;
  const Vector<TimingInterval>& PauseIntervals() const {
    return pause_intervals_;
  }
  // Raw (uncoarsened) durations for internal metrics (UKM/tracing) only.
  // Web-exposed durations must use the interval vectors with
  // Performance::CoarsenedIntervalsDuration() instead.
  base::TimeDelta UnsafeStyleDuration() const;
  base::TimeDelta UnsafeLayoutDuration() const;
  const Vector<TimingInterval>& StyleIntervals() const {
    return style_intervals_;
  }
  const Vector<TimingInterval>& LayoutIntervals() const {
    return layout_intervals_;
  }
  const Vector<TimingInterval>& StyleDuringLayoutIntervals() const {
    return style_during_layout_intervals_;
  }
  const ScriptSourceLocation& GetSourceLocation() const {
    return source_location_;
  }
  void SetSourceLocation(const ScriptSourceLocation& location);
  const AtomicString& ClassLikeName() const { return class_like_name_; }
  void SetClassLikeName(const AtomicString& name) { class_like_name_ = name; }
  const AtomicString& PropertyLikeName() const { return property_like_name_; }
  void SetPropertyLikeName(const AtomicString& name) {
    property_like_name_ = name;
  }
  LocalDOMWindow* Window() const { return window_.Get(); }
  const SecurityOrigin* GetSecurityOrigin() const {
    return security_origin_.get();
  }

 private:
  InvokerType invoker_type_;
  AtomicString class_like_name_ = g_empty_atom;
  AtomicString property_like_name_ = g_empty_atom;
  base::TimeTicks start_time_;
  base::TimeTicks execution_start_time_;
  base::TimeTicks end_time_;
  base::TimeTicks desired_execution_start_time_;
  Vector<TimingInterval> style_intervals_;
  Vector<TimingInterval> layout_intervals_;
  // Style intervals that occurred during layout, tracked separately to
  // subtract from layout duration (avoiding double-counting).
  Vector<TimingInterval> style_during_layout_intervals_;
  Vector<TimingInterval> pause_intervals_;
  ScriptSourceLocation source_location_;
  WeakMember<LocalDOMWindow> window_;
  scoped_refptr<const SecurityOrigin> security_origin_;
};

// Base class for the conditional user timing entries recorded during an
// animation frame.
class ConditionalUserTimingInfo
    : public GarbageCollected<ConditionalUserTimingInfo> {
 public:
  ConditionalUserTimingInfo(LocalDOMWindow* window,
                            const AtomicString& name,
                            base::TimeTicks start_time);
  virtual ~ConditionalUserTimingInfo() = default;

  virtual void Trace(Visitor*) const;

  const AtomicString& Name() const { return name_; }
  base::TimeTicks StartTime() const { return start_time_; }
  // The window that created this entry. Weak, so a buffered entry that outlives
  // its window reports null rather than keeping a detached window alive.
  LocalDOMWindow* Window() const { return window_.Get(); }
  // Origin of the window that created this entry. An observer must be from the
  // same origin to read it.
  const SecurityOrigin* GetSecurityOrigin() const {
    return security_origin_.get();
  }

 private:
  AtomicString name_;
  base::TimeTicks start_time_;
  WeakMember<LocalDOMWindow> window_;
  scoped_refptr<const SecurityOrigin> security_origin_;
};

class ConditionalMarkInfo final : public ConditionalUserTimingInfo {
 public:
  using ConditionalUserTimingInfo::ConditionalUserTimingInfo;
};

class ConditionalMeasureInfo final : public ConditionalUserTimingInfo {
 public:
  ConditionalMeasureInfo(LocalDOMWindow* window,
                         const AtomicString& name,
                         base::TimeTicks start_time,
                         base::TimeTicks end_time)
      : ConditionalUserTimingInfo(window, name, start_time),
        end_time_(end_time) {}

  base::TimeTicks EndTime() const { return end_time_; }

 private:
  base::TimeTicks end_time_;
};

class AnimationFrameTimingInfo final
    : public GarbageCollected<AnimationFrameTimingInfo> {
 public:
  struct OriginScriptCount {
    scoped_refptr<const SecurityOrigin> security_origin;
    uint32_t count = 0;
  };
  using OriginScriptCounts = Vector<OriginScriptCount, 1>;

  explicit AnimationFrameTimingInfo(base::TimeTicks start_time)
      : frame_start_time(start_time) {}

  void SetRenderStartTime(base::TimeTicks time) { render_start_time = time; }

  void SetStyleAndLayoutStartTime(base::TimeTicks time) {
    style_and_layout_start_time = time;
  }

  void SetRenderEndTime(base::TimeTicks time) { render_end_time = time; }
  void SetFirstUIEventTime(base::TimeTicks time,
                           scoped_refptr<const SecurityOrigin> origin) {
    first_ui_event_time_ = time;
    first_ui_event_origin_ = std::move(origin);
  }

  // Frame/task and render-phase timings (render-phase LoAF entries are only
  // delivered to the local root).
  base::TimeTicks FrameStartTime() const { return frame_start_time; }
  base::TimeTicks RenderStartTime() const { return render_start_time; }
  base::TimeTicks StyleAndLayoutStartTime() const {
    return style_and_layout_start_time;
  }
  base::TimeTicks RenderEndTime() const { return render_end_time; }
  base::TimeDelta StyleDuration() const { return render_style_duration_; }
  base::TimeDelta LayoutDuration() const { return render_layout_duration_; }
  base::TimeDelta Duration() const {
    return RenderEndTime() - FrameStartTime();
  }

  // Per-entry origin-protected attribution (fails closed when `observer` or
  // the entry origin is null or inaccessible via CanAccess()).
  base::TimeTicks FirstUIEventTime(const SecurityOrigin* observer) const {
    return !first_ui_event_time_.is_null() &&
                   CanAccessOrigin(observer, first_ui_event_origin_.get())
               ? first_ui_event_time_
               : base::TimeTicks();
  }

  uint32_t ScriptCount(const SecurityOrigin* observer) const {
    uint32_t total = 0;
    for (const auto& entry : script_counts_) {
      if (CanAccessOrigin(observer, entry.security_origin.get())) {
        total += entry.count;
      }
    }
    return total;
  }

  HeapVector<Member<ScriptTimingInfo>> Scripts(
      const SecurityOrigin* observer) const {
    return FilterByOrigin(scripts_, observer);
  }
  HeapVector<Member<ConditionalMarkInfo>> ConditionalMarks(
      const SecurityOrigin* observer) const {
    return FilterByOrigin(conditional_marks_, observer);
  }
  HeapVector<Member<ConditionalMeasureInfo>> ConditionalMeasures(
      const SecurityOrigin* observer) const {
    return FilterByOrigin(conditional_measures_, observer);
  }

  void CheckNoConditionalUserTiming() const {
    CHECK(conditional_marks_.empty());
    CHECK(conditional_measures_.empty());
  }

  void SetScripts(HeapVector<Member<ScriptTimingInfo>> scripts) {
    scripts_ = std::move(scripts);
  }

  void SetConditionalMarks(
      HeapVector<Member<ConditionalMarkInfo>> conditional_marks) {
    conditional_marks_ = std::move(conditional_marks);
  }

  void SetConditionalMeasures(
      HeapVector<Member<ConditionalMeasureInfo>> conditional_measures) {
    conditional_measures_ = std::move(conditional_measures);
  }

  base::TimeDelta BlockingDurationThreshold() const {
    return blocking_duration_threshold_;
  }
  void SetBlockingDurationThreshold(base::TimeDelta threshold) {
    blocking_duration_threshold_ = threshold;
  }

  void SetTaskIntervals(Vector<TimingInterval> intervals) {
    task_intervals_ = std::move(intervals);
  }
  const Vector<TimingInterval>& TaskIntervals() const {
    return task_intervals_;
  }

  // Stores render-phase style and layout durations pre-coarsened using the
  // local root's CrossOriginIsolatedCapability() (each interval's absolute
  // timestamps clamped before summing). Render-phase entries are only
  // delivered to the local root, so this resolution always matches the
  // observer's capability.
  void SetRenderStyleAndLayoutDurations(base::TimeDelta style_duration,
                                        base::TimeDelta layout_duration) {
    render_style_duration_ = style_duration;
    render_layout_duration_ = layout_duration;
  }

  void SetBeginFrameId(viz::BeginFrameId begin_frame_id) {
    begin_frame_id_ = begin_frame_id;
  }
  viz::BeginFrameId BeginFrameId() const { return begin_frame_id_; }

  void SetDidPause() { did_pause_ = true; }
  bool DidPause() const { return did_pause_; }

  void SetScriptCounts(OriginScriptCounts counts) {
    script_counts_ = std::move(counts);
  }

  uint64_t GetTraceId() const;

  void Trace(Visitor*) const;

 private:
  friend class AnimationFrameTimingMonitor;

  // Unfiltered accessors for trusted tracing/UKM in
  // AnimationFrameTimingMonitor only. Web-exposed consumers must use the
  // SecurityOrigin-gated getters above.
  base::TimeTicks UnsafeFirstUIEventTime() const {
    return first_ui_event_time_;
  }
  const HeapVector<Member<ScriptTimingInfo>>& UnsafeScripts() const {
    return scripts_;
  }
  // Raw (uncoarsened) blocking duration for internal metrics (UKM/tracing)
  // only. Web-exposed blocking duration must be computed from task/render
  // intervals using CoarsenedBlockingDuration().
  base::TimeDelta UnsafeTotalBlockingDuration() const;

  template <typename T>
  static HeapVector<Member<T>> FilterByOrigin(
      const HeapVector<Member<T>>& items,
      const SecurityOrigin* observer) {
    HeapVector<Member<T>> result;
    if (!observer) {
      return result;
    }
    for (T* item : items) {
      if (CanAccessOrigin(observer, item->GetSecurityOrigin())) {
        result.push_back(item);
      }
    }
    return result;
  }

  static bool CanAccessOrigin(const SecurityOrigin* observer,
                              const SecurityOrigin* target) {
    return observer && target && observer->CanAccess(target);
  }

  // Measured at the beginning of the first task that caused a frame update,
  // or at the beginning of rendering.
  base::TimeTicks frame_start_time;

  // Measured right before BeginMainFrame ("update the rendering").
  base::TimeTicks render_start_time;

  // Measured when we start the main frame lifecycle of styling and layouting.
  base::TimeTicks style_and_layout_start_time;

  // Measured after BeginMainFrame, or at the end of a task that did not trigger
  // a main frame update
  base::TimeTicks render_end_time;

  // The event timestamp and origin of the first UI event that coincided with
  // the frame.
  base::TimeTicks first_ui_event_time_;
  scoped_refptr<const SecurityOrigin> first_ui_event_origin_;

  // Task intervals contributing to blocking duration.
  Vector<TimingInterval> task_intervals_;
  // Window LoAFs use 50 ms; worker congested moments use 200 ms.
  base::TimeDelta blocking_duration_threshold_ = base::Milliseconds(50);

  // Coarsened render-phase style and layout durations for the local root's
  // rendering update.
  base::TimeDelta render_style_duration_;
  base::TimeDelta render_layout_duration_;

  HeapVector<Member<ScriptTimingInfo>> scripts_;
  HeapVector<Member<ConditionalMarkInfo>> conditional_marks_;
  HeapVector<Member<ConditionalMeasureInfo>> conditional_measures_;

  // Id for the BeginFrame, which triggered this animation frame.
  viz::BeginFrameId begin_frame_id_;

  // Whether the LoAF included sync XHR or alerts (pause).
  bool did_pause_ = false;

  // Number of JS entry points observed per origin within this entry's interval.
  OriginScriptCounts script_counts_;

  // Unique ID used to tie together trace events for this animation frame.
  mutable uint64_t trace_id_ = 0;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_TIMING_ANIMATION_FRAME_TIMING_INFO_H_
