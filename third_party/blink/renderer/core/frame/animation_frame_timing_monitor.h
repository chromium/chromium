// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_FRAME_ANIMATION_FRAME_TIMING_MONITOR_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_FRAME_ANIMATION_FRAME_TIMING_MONITOR_H_

#include <optional>
#include <variant>

#include "base/memory/raw_ref.h"
#include "base/task/sequence_manager/task_time_observer.h"
#include "services/metrics/public/cpp/ukm_recorder.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/probe/core_probes.h"
#include "third_party/blink/renderer/core/timing/animation_frame_timing_info.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_map.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/wtf/hash_map.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace base {
class TimeTicks;
}

namespace blink {

// When enabled, long-animation-frame events will always include the sourceURL,
// regardless of protocol. This is useful during development when using `file:`
// URLs or custom protocols defined by embedders.
CORE_EXPORT BASE_DECLARE_FEATURE(kAlwaysLogLOAFURL);

class LocalFrame;

// Monitors long-animation-frame timing (LoAF).
// On the main thread, this object is owned by a WebFrameWidgetImpl (which also
// acts as its Client). It handles the state machine related to capturing the
// timing for long animation frames, and reporting them back to the frames that
// observe it.
// In worker mode (owned by WorkerGlobalScope, which also acts as its Client,
// for a dedicated worker) it has no rendering lifecycle; instead it observes
// the worker's task loop and reports a long task blocking the event loop as a
// congested moment via Client::ReportCongestedMoment().
class CORE_EXPORT AnimationFrameTimingMonitor final
    : public GarbageCollected<AnimationFrameTimingMonitor>,
      public base::sequence_manager::TaskTimeObserver {
 public:
  class Client : public GarbageCollectedMixin {
   public:
    virtual void ReportLongTaskTiming(base::TimeTicks start,
                                      base::TimeTicks end,
                                      ExecutionContext* context) = 0;
    virtual void ReportCongestedMoment(AnimationFrameTimingInfo*) {}
    virtual bool ShouldReportLongAnimationFrameTiming() const = 0;
    virtual bool RequestedMainFramePending() = 0;
    virtual ukm::UkmRecorder* MainFrameUkmRecorder() = 0;
    virtual ukm::SourceId MainFrameUkmSourceId() = 0;
  };
  AnimationFrameTimingMonitor(Client&, CoreProbeSink*);
  AnimationFrameTimingMonitor(const AnimationFrameTimingMonitor&) = delete;
  AnimationFrameTimingMonitor& operator=(const AnimationFrameTimingMonitor&) =
      delete;

  ~AnimationFrameTimingMonitor() override = default;

  void Trace(Visitor*) const;

  void Shutdown();

  void BeginMainFrame(LocalDOMWindow& local_root_window,
                      viz::BeginFrameId frame_id,
                      base::TimeTicks render_start_time);
  void DidBeginMainFrame();
  void WillPerformStyleAndLayoutCalculation(
      base::TimeTicks style_and_layout_start_time);
  AnimationFrameTimingInfo* RecordRenderingUpdateEndTime(
      LocalDOMWindow& local_root_window,
      base::TimeTicks);
  void OnMainThreadTaskCompleted(base::TimeTicks start_time,
                                 base::TimeTicks end_time,
                                 LocalFrame* frame);

  // TaskTimeObserver
  void WillProcessTask(base::TimeTicks start_time) override;

  // `desired_execution_time` is when the task was meant to run (see
  // TaskMetadata::GetDesiredExecutionTime()); congested-moment detection uses
  // it to measure queuing delay. It is null when the sequence manager does not
  // stamp these times.
  void DidProcessTask(base::TimeTicks start_time,
                      base::TimeTicks end_time,
                      base::TimeTicks desired_execution_time) override;

  // probes
  void WillHandlePromise(ScriptState*,
                         bool resolving,
                         const char* class_like,
                         std::variant<const char*, String> property_like,
                         LazySourceLocation* location);
  void Will(const probe::EvaluateScriptBlock&);
  void Did(const probe::EvaluateScriptBlock& probe_data) {
    PopScriptEntryPoint(&probe_data);
  }
  void Will(const probe::ExecuteScript&);
  void Did(const probe::ExecuteScript& probe_data) {
    PopScriptEntryPoint(&probe_data);
  }
  void Will(const probe::RecalculateStyle&);
  void Did(const probe::RecalculateStyle&);
  void Will(const probe::UpdateLayout&);
  void Did(const probe::UpdateLayout&);
  void Will(const probe::InvokeCallback&);
  void Did(const probe::InvokeCallback& probe_data) {
    PopScriptEntryPoint(&probe_data);
  }
  void Will(const probe::FrameRelatedTask& probe) { probe.CaptureStartTime(); }
  void Did(const probe::FrameRelatedTask& probe);
  void Will(const probe::UserEntryPoint&);
  void Did(const probe::UserEntryPoint&);
  void Will(const probe::InvokeEventHandler&);
  void Did(const probe::InvokeEventHandler&);
  void WillRunJavaScriptDialog();
  void DidRunJavaScriptDialog();
  void DidFinishSyncXHR(base::TimeTicks start_time, base::TimeTicks end_time);
  void WillHandleInput(LocalFrame*);

  void MarkAnnotation(const AtomicString& name,
                      base::TimeTicks start_time,
                      LocalDOMWindow* window);
  void MeasureAnnotation(const AtomicString& name,
                         const AtomicString& start_mark,
                         const AtomicString& end_mark,
                         base::TimeTicks end_time,
                         LocalDOMWindow* window);

 private:
  Member<AnimationFrameTimingInfo> current_frame_timing_info_;
  HeapVector<Member<ScriptTimingInfo>> current_scripts_;
  HeapVector<Member<AnnotationMarkInfo>> annotation_marks_;
  HeapVector<Member<AnnotationMeasureInfo>> annotation_measures_;
  using AnnotationMarkNameToTimestampMap =
      HashMap<AtomicString, base::TimeTicks>;
  // Mark timestamps, partitioned by the window that created them, so that a
  // annotation measure can only resolve its own window's marks. The weak key
  // drops entries automatically once a window goes away.
  HeapHashMap<WeakMember<LocalDOMWindow>, AnnotationMarkNameToTimestampMap>
      window_to_annotation_mark_timestamps_;
  viz::BeginFrameId current_begin_frame_id_;
  struct PendingScriptInfo {
    ScriptTimingInfo::InvokerType invoker_type;
    base::TimeTicks start_time;
    base::TimeTicks queue_time;
    base::TimeTicks execution_start_time;
    Vector<TimingInterval> style_intervals;
    Vector<TimingInterval> layout_intervals;
    // Tracks style intervals that occur during layout (e.g. container
    // query style recalc). Stored separately so they can be subtracted
    // from layout duration at reporting time to avoid double-counting.
    Vector<TimingInterval> style_during_layout_intervals;
    Vector<TimingInterval> pause_intervals;
    int layout_depth = 0;
    const char* class_like_name = nullptr;
    std::variant<const char*, String> property_like_name;
    ScriptTimingInfo::ScriptSourceLocation source_location;
  };

  ScriptTimingInfo* PopScriptEntryPoint(
      const probe::ProbeBase* probe,
      base::TimeTicks end_time = base::TimeTicks());
  ScriptTimingInfo* PopScriptEntryPointInternal(
      ExecutionContext* context,
      base::TimeTicks end_time,
      PendingScriptInfo&& script_info);

  bool PushScriptEntryPoint(ScriptState*);

  void OnWorkerTaskCompleted(base::TimeTicks start_time,
                             base::TimeTicks end_time,
                             base::TimeTicks desired_execution_time);
  // Accumulates the just-completed task's script attribution (scriptCount and
  // long scripts) into the open congested moment.
  void AccumulateCurrentTaskScripts();
  // Closes the open congested moment, reporting it as an entry only if it
  // stayed saturated for at least the congestion threshold and folded at least
  // one script entry point; then resets the run state. Also called when the
  // queue drains and at Shutdown, so shorter or attribution-less moments are
  // simply discarded.
  // TODO(crbug.com/534893134): also track internal browser tasks (e.g. GC, IPC)
  // that carry no JS attribution, so congestion dominated by native work is not
  // dropped by the scriptCount > 0 guard.
  void FinalizeCongestedMoment();

  void RecordLongAnimationFrameUKMAndTrace(const AnimationFrameTimingInfo&,
                                           LocalDOMWindow& window);
  void RecordLongAnimationFrameTrace(const AnimationFrameTimingInfo& info,
                                     LocalDOMWindow& window);
  void RequestPresentationTimeForTracing(LocalFrame& frame);
  void ReportPresentationTimeToTrace(
      uint64_t trace_id,
      const viz::FrameTimingDetails& presentation_details);
  void AddTaskInterval(base::TimeTicks start, base::TimeTicks end);

  std::optional<PendingScriptInfo> pending_script_info_;
  WeakMember<ExecutionContext> pending_script_context_;
  HashMap<size_t, PendingScriptInfo> user_entry_points_;
  const Member<Client> client_;
  Member<CoreProbeSink> probe_sink_;

  enum class State {
    // No task running, no pending frames.
    kIdle,

    // Task is currently running, might request a frame.
    kProcessingTask,

    // A task has already requested a frame.
    kPendingFrame,

    // Currently rendering, until DidBeginMainFrame.
    kRenderingFrame
  };
  State state_ = State::kIdle;

  base::TimeTicks first_ui_event_timestamp_;
  scoped_refptr<const SecurityOrigin> first_ui_event_origin_;
  base::TimeTicks javascript_dialog_start_;
  base::TimeTicks current_task_start_;
  Vector<TimingInterval> task_intervals_;
  Vector<TimingInterval> render_style_intervals_;
  Vector<TimingInterval> render_layout_intervals_;
  // Tracks style intervals accumulated during render-phase layout (e.g. from
  // container query style recalc). Stored separately so they can be
  // subtracted from layout duration at reporting time.
  Vector<TimingInterval> render_style_during_layout_intervals_;
  int render_layout_depth_ = 0;
  bool did_pause_ = false;
  bool did_see_ui_events_ = false;
  WeakMember<LocalFrame> frame_handling_input_;
  bool multiple_focused_frames_in_same_task_ = false;

  WeakMember<LocalDOMWindow> task_attributed_window_;
  bool task_has_multiple_attributed_windows_ = false;
  bool task_longtask_reported_ = false;

  unsigned entry_point_depth_ = 0;

  // Top-level script entry points per origin in the current reporting interval,
  // counted regardless of duration (so totals can exceed
  // current_scripts_.size()). Populated only when LongAnimationFrameWorker is
  // enabled.
  AnimationFrameTimingInfo::OriginScriptCounts script_counts_;

  // Actual start and scheduled start of the previous task, used to decide
  // whether this task was already queued before the previous one began
  // (backlog depth >= 2 => congestion).
  base::TimeTicks prev_task_start_;
  base::TimeTicks prev_scheduled_start_;

  // Open congested moment: the interval during which the task queue stayed
  // congested — a task was scheduled but not yet handled (queued while an
  // earlier task was still running). Such moments bind the tasks together into
  // one potential long animation frame.
  base::TimeTicks congestion_run_start_;
  // End of the most recent task folded into the congested moment. Null when no
  // moment is open.
  base::TimeTicks congestion_run_end_;
  // Top-level script entry points per origin accumulated across the congested
  // moment.
  AnimationFrameTimingInfo::OriginScriptCounts congestion_script_counts_;
  // Long scripts accumulated across the congested moment.
  HeapVector<Member<ScriptTimingInfo>> congestion_scripts_;

  bool enabled_ = false;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_FRAME_ANIMATION_FRAME_TIMING_MONITOR_H_
