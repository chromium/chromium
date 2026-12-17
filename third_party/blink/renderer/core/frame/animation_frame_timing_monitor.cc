// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/frame/animation_frame_timing_monitor.h"

#include <algorithm>

#include "base/time/time.h"
#include "base/trace_event/trace_event.h"
#include "base/tracing/protos/chrome_track_event.pbzero.h"
#include "components/viz/common/frame_timing_details.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_recorder.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "third_party/blink/public/mojom/script/script_type.mojom-blink-forward.h"
#include "third_party/blink/renderer/bindings/core/v8/js_based_event_listener.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/core/core_probe_sink.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/execution_context/agent.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/script/script.h"
#include "third_party/blink/renderer/core/timing/animation_frame_timing_info.h"
#include "third_party/blink/renderer/core/timing/coarsened_interval_helpers.h"
#include "third_party/blink/renderer/core/timing/dom_window_performance.h"
#include "third_party/blink/renderer/core/timing/third_party_script_detector.h"
#include "third_party/blink/renderer/core/timing/timing_utils.h"
#include "third_party/blink/renderer/core/workers/worker_global_scope.h"
#include "third_party/blink/renderer/platform/bindings/source_location.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/scheduler/public/event_loop.h"
#include "third_party/blink/renderer/platform/scheduler/public/thread_scheduler.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "third_party/blink/renderer/platform/wtf/text/format.h"
#include "third_party/blink/renderer/platform/wtf/wtf.h"
#include "v8-local-handle.h"
#include "v8-message.h"

namespace blink {

namespace {
constexpr base::TimeDelta kLongAnimationFrameDuration = base::Milliseconds(50);
constexpr base::TimeDelta kLongTaskDuration = base::Milliseconds(50);
constexpr base::TimeDelta kLongScriptDuration = base::Milliseconds(5);
// TODO(crbug.com/383157188): Define this at
// https://w3c.github.io/timing-entrytypes-registry/.
constexpr size_t kConditionalUserTimingBufferSize = 200;

// A congested moment is a span during which the thread stays backlogged
// (tasks pending but not yet handled). kCongestionThreshold is the minimum
// span such a moment must last to be reported; shorter moments are discarded.
constexpr base::TimeDelta kCongestionThreshold = base::Milliseconds(200);

// Once a congested moment is open, it stays open while tasks run
// consecutively. A congested moment ends only when the thread stays idle longer
// than this threshold between one task ending and the next starting.
//
// The threshold intentionally matches kLongScriptDuration: an idle gap shorter
// than our script-attribution threshold is treated as continuous, while
// staying well below the 50 ms long-task boundary so distinct congestion is
// still reported separately.
//
// Continuation is decided by the actual idle gap between one task ending and
// the next starting (rather than by scheduled start times), because that
// directly measures whether the thread stayed busy without idle gaps.
constexpr base::TimeDelta kCongestionIdleGap = base::Milliseconds(5);
}  // namespace

AnimationFrameTimingMonitor::AnimationFrameTimingMonitor(Client& client,
                                                         CoreProbeSink* sink)
    : client_(&client), probe_sink_(sink) {
  Thread::Current()->AddTaskTimeObserver(this);
  if (!IsMainThread()) {
    CHECK(RuntimeEnabledFeatures::LongAnimationFrameWorkerEnabled());
  }
  if (probe_sink_) {
    probe_sink_->AddAnimationFrameTimingMonitor(this);
  }
  enabled_ = true;
}

void AnimationFrameTimingMonitor::Shutdown() {
  enabled_ = false;
  current_frame_timing_info_.Clear();
  current_scripts_.clear();
  congestion_scripts_.clear();
  pending_script_info_ = std::nullopt;
  pending_script_context_ = nullptr;
  frame_handling_input_ = nullptr;
  task_attributed_window_ = nullptr;
  render_style_intervals_.clear();
  render_layout_intervals_.clear();
  render_style_during_layout_intervals_.clear();
  render_layout_depth_ = 0;
  if (probe_sink_) {
    probe_sink_->RemoveAnimationFrameTimingMonitor(this);
    probe_sink_ = nullptr;
  }
  Thread::Current()->RemoveTaskTimeObserver(this);
}

void AnimationFrameTimingMonitor::WillHandleInput(LocalFrame* frame) {
  CHECK(frame);
  if (frame == frame_handling_input_) {
    return;
  }

  if (frame_handling_input_) {
    multiple_focused_frames_in_same_task_ = true;
  }

  frame_handling_input_ = frame;
}

void AnimationFrameTimingMonitor::MarkConditional(const AtomicString& name,
                                                  base::TimeTicks start_time,
                                                  LocalDOMWindow* window) {
  CHECK(window);
  if (conditional_marks_.size() + conditional_measures_.size() >=
      kConditionalUserTimingBufferSize) {
    return;
  }
  conditional_marks_.push_back(
      MakeGarbageCollected<ConditionalMarkInfo>(window, name, start_time));
  window_to_conditional_mark_timestamps_
      .insert(window, ConditionalMarkNameToTimestampMap())
      .stored_value->value.Set(name, start_time);
}

void AnimationFrameTimingMonitor::MeasureConditional(
    const AtomicString& name,
    const AtomicString& start_mark,
    const AtomicString& end_mark,
    base::TimeTicks end_time,
    LocalDOMWindow* window) {
  CHECK(window);
  if (conditional_marks_.size() + conditional_measures_.size() >=
      kConditionalUserTimingBufferSize) {
    return;
  }

  // Only resolve conditional marks within the caller's own window.
  auto own_marks_it = window_to_conditional_mark_timestamps_.find(window);
  const ConditionalMarkNameToTimestampMap* own_marks =
      own_marks_it == window_to_conditional_mark_timestamps_.end()
          ? nullptr
          : &own_marks_it->value;

  // Eagerly resolve mark names to timestamps using the map.
  // A start mark that is not provided or not resolvable defaults to the time
  // origin of the caller's window.
  base::TimeTicks resolved_start_time =
      DOMWindowPerformance::performance(*window)->GetTimeOriginInternal();
  if (own_marks && !start_mark.IsNull()) {
    auto it = own_marks->find(start_mark);
    if (it != own_marks->end()) {
      resolved_start_time = it->value;
    }
  }

  base::TimeTicks resolved_end_time = end_time;
  if (own_marks && !end_mark.IsNull()) {
    auto it = own_marks->find(end_mark);
    if (it != own_marks->end()) {
      resolved_end_time = it->value;
    }
  }

  conditional_measures_.push_back(MakeGarbageCollected<ConditionalMeasureInfo>(
      window, name, resolved_start_time, resolved_end_time));
}

void AnimationFrameTimingMonitor::BeginMainFrame(
    LocalDOMWindow& local_root_window,
    viz::BeginFrameId frame_id,
    base::TimeTicks render_start_time) {
  current_begin_frame_id_ = frame_id;

  if (!current_frame_timing_info_) {
    current_frame_timing_info_ =
        MakeGarbageCollected<AnimationFrameTimingInfo>(render_start_time);
  }

  current_frame_timing_info_->SetRenderStartTime(render_start_time);
  current_frame_timing_info_->SetBeginFrameId(frame_id);
  render_style_intervals_.clear();
  render_layout_intervals_.clear();
  render_style_during_layout_intervals_.clear();
  render_layout_depth_ = 0;
  state_ = State::kRenderingFrame;
  task_intervals_.push_back(
      TimingInterval(current_task_start_, render_start_time));

  RequestPresentationTimeForTracing(*local_root_window.GetFrame());
}

void AnimationFrameTimingMonitor::DidBeginMainFrame() {
  // If BeginMainFrame completed without reaching paint (e.g., throttled,
  // printing, or aborted), transition out of kRenderingFrame into kPendingFrame
  // (or kIdle if no frame timing info is active) so that subsequent synchronous
  // non-BeginMainFrame paints are ignored.
  if (state_ == State::kRenderingFrame) {
    state_ = current_frame_timing_info_ ? State::kPendingFrame : State::kIdle;
  }
}

void AnimationFrameTimingMonitor::WillPerformStyleAndLayoutCalculation() {
  if (state_ != State::kRenderingFrame) {
    return;
  }
  DCHECK(current_frame_timing_info_);
  current_frame_timing_info_->SetStyleAndLayoutStartTime(
      base::TimeTicks::Now());
}

AnimationFrameTimingInfo*
AnimationFrameTimingMonitor::RecordRenderingUpdateEndTime(
    LocalDOMWindow& local_root_window,
    base::TimeTicks rendering_update_end_time) {
  // This can happen if the AnimationFrameTimingMonitor instance is created
  // in the middle of a frame, or if some testing scenarios paint synchronously.
  if (!current_frame_timing_info_ || state_ != State::kRenderingFrame) {
    return nullptr;
  }

  current_frame_timing_info_->SetRenderEndTime(rendering_update_end_time);

  if (did_pause_) {
    current_frame_timing_info_->SetDidPause();
  }
  did_pause_ = false;

  current_frame_timing_info_->SetScripts(std::move(current_scripts_));
  if (!script_counts_.empty()) {
    CHECK(RuntimeEnabledFeatures::LongAnimationFrameWorkerEnabled());
    current_frame_timing_info_->SetScriptCounts(std::move(script_counts_));
    script_counts_.clear();
  }

  if (!conditional_marks_.empty()) {
    CHECK(RuntimeEnabledFeatures::ConditionalTracingLoAFEnabled());
    current_frame_timing_info_->SetConditionalMarks(
        std::move(conditional_marks_));
    conditional_marks_.clear();
    window_to_conditional_mark_timestamps_.clear();
  }

  if (!conditional_measures_.empty()) {
    CHECK(RuntimeEnabledFeatures::ConditionalTracingLoAFEnabled());
    current_frame_timing_info_->SetConditionalMeasures(
        std::move(conditional_measures_));
    conditional_measures_.clear();
  }

  current_frame_timing_info_->SetTaskIntervals(std::move(task_intervals_));

  AnimationFrameTimingInfo* long_animation_frame = nullptr;
  if (current_frame_timing_info_->Duration() >= kLongAnimationFrameDuration) {
    long_animation_frame = current_frame_timing_info_;
    if (!first_ui_event_timestamp_.is_null()) {
      current_frame_timing_info_->SetFirstUIEventTime(
          first_ui_event_timestamp_, std::move(first_ui_event_origin_));
    }
    bool cross_origin_isolated =
        local_root_window.CrossOriginIsolatedCapability();
    base::TimeDelta style_duration = CoarsenedIntervalsDuration(
        render_style_intervals_, cross_origin_isolated);
    base::TimeDelta layout_duration =
        CoarsenedIntervalsDuration(render_layout_intervals_,
                                   cross_origin_isolated) -
        CoarsenedIntervalsDuration(render_style_during_layout_intervals_,
                                   cross_origin_isolated);
    current_frame_timing_info_->SetRenderStyleAndLayoutDurations(
        style_duration, std::max(base::TimeDelta(), layout_duration));
  }
  RecordLongAnimationFrameUKMAndTrace(*current_frame_timing_info_,
                                      local_root_window);

  first_ui_event_timestamp_ = base::TimeTicks();
  first_ui_event_origin_ = nullptr;
  current_frame_timing_info_.Clear();
  current_scripts_.clear();
  script_counts_.clear();
  task_intervals_.clear();
  render_style_intervals_.clear();
  render_layout_intervals_.clear();
  render_style_during_layout_intervals_.clear();
  render_layout_depth_ = 0;
  state_ = State::kIdle;
  return long_animation_frame;
}

void AnimationFrameTimingMonitor::WillProcessTask(base::TimeTicks start_time) {
  if (state_ == State::kIdle) {
    state_ = State::kProcessingTask;
  }
  current_task_start_ = start_time;
  task_attributed_window_ = nullptr;
  task_has_multiple_attributed_windows_ = false;
  task_longtask_reported_ = false;
}

void AnimationFrameTimingMonitor::AddTaskInterval(base::TimeTicks start,
                                                  base::TimeTicks end) {
  task_intervals_.push_back(TimingInterval(start, end));
}

void AnimationFrameTimingMonitor::DidProcessTask(
    base::TimeTicks start_time,
    base::TimeTicks end_time,
    base::TimeTicks desired_execution_time) {
  if (IsMainThread()) {
    OnMainThreadTaskCompleted(start_time, end_time, /*frame=*/nullptr);
    return;
  }

  CHECK(RuntimeEnabledFeatures::LongAnimationFrameWorkerEnabled());
  OnWorkerTaskCompleted(start_time, end_time, desired_execution_time);
}

namespace {

bool IsSameOriginAccessClass(const SecurityOrigin* a, const SecurityOrigin* b) {
  return a == b || (a->IsSameOriginWith(b) && a->CanAccess(b));
}

void AddOriginScriptCount(AnimationFrameTimingInfo::OriginScriptCounts& counts,
                          const SecurityOrigin* origin,
                          uint32_t delta = 1) {
  if (!origin || delta == 0) {
    return;
  }
  for (auto& entry : counts) {
    if (IsSameOriginAccessClass(entry.security_origin.get(), origin)) {
      entry.count += delta;
      return;
    }
  }
  counts.push_back(AnimationFrameTimingInfo::OriginScriptCount{
      scoped_refptr<const SecurityOrigin>(origin), delta});
}

}  // namespace

void AnimationFrameTimingMonitor::AccumulateCurrentTaskScripts() {
  for (const auto& entry : script_counts_) {
    AddOriginScriptCount(congestion_script_counts_, entry.security_origin.get(),
                         entry.count);
  }
  congestion_scripts_.Append(current_scripts_.begin(), current_scripts_.end());
}

void AnimationFrameTimingMonitor::OnWorkerTaskCompleted(
    base::TimeTicks start_time,
    base::TimeTicks end_time,
    base::TimeTicks desired_execution_time) {
  if (!enabled_) {
    return;
  }
  entry_point_depth_ = 0;
  pending_script_info_ = std::nullopt;
  pending_script_context_ = nullptr;
  current_task_start_ = base::TimeTicks();
  // The worker has no rendering lifecycle, so the task simply returns to idle.
  state_ = State::kIdle;

  // A congested moment is an interval during which the thread stays saturated
  // with pending work: it runs tasks consecutively without going idle.
  // Saturation is detected by queuing delay: a task whose desired execution
  // time is earlier than when the previous task started running means at least
  // two tasks were already pending at once (backlog depth >= 2).
  //
  // `desired_execution_time` is the time the task was meant to run. For an
  // immediate task that is when it was enqueued; for a delayed task (e.g. a
  // setTimeout timer) that is its scheduled run time (enqueue time + delay). It
  // can be null if the scheduler does not record these times; treat that as
  // "no queuing delay" and fall back to the actual start time.
  const base::TimeTicks scheduled =
      desired_execution_time.is_null() ? start_time : desired_execution_time;
  const bool has_queuing_delay =
      !prev_task_start_.is_null() && (scheduled < prev_task_start_);

  if (!congestion_run_start_.is_null()) {
    // A congested moment is already open.
    if (start_time - congestion_run_end_ <= kCongestionIdleGap) {
      // Still busy: this task started within kCongestionIdleGap of the previous
      // one ending, so the worker never went idle. Extend the interval to this
      // task's end and fold in its scripts.
      congestion_run_end_ = end_time;
      AccumulateCurrentTaskScripts();
    } else {
      // Worker went idle: a real idle gap preceded this task, so the interval
      // ended at the previous task; this task is not part of it. Close and
      // report it.
      FinalizeCongestedMoment();
    }
  } else if (has_queuing_delay) {
    // A congested moment begins: start it at the earlier of the two scheduled
    // times and fold in this task's scripts.
    congestion_run_start_ = std::min(scheduled, prev_scheduled_start_);
    congestion_run_end_ = end_time;
    AccumulateCurrentTaskScripts();
  }

  // This task's script state has been consumed (folded above, or the task is
  // not part of a congested moment); clear it so it does not leak into the
  // next task.
  script_counts_.clear();
  current_scripts_.clear();
  prev_scheduled_start_ = scheduled;
  prev_task_start_ = start_time;
}

void AnimationFrameTimingMonitor::FinalizeCongestedMoment() {
  if (congestion_run_start_.is_null()) {
    return;
  }

  // FinalizeCongestedMoment() also runs when the backlog clears without the
  // moment having crossed the threshold (in OnWorkerTaskCompleted), so re-check
  // the span here and only report a moment that stayed backlogged past the
  // threshold. Shorter moments are discarded.
  // A moment with no script entry points (scriptCount == 0) is backlog from
  // worker-internal/native tasks that carry no JS attribution, so it is not
  // actionable and is not reported.
  base::TimeDelta span = congestion_run_end_ - congestion_run_start_;
  if (span >= kCongestionThreshold && !congestion_script_counts_.empty()) {
    AnimationFrameTimingInfo* info =
        MakeGarbageCollected<AnimationFrameTimingInfo>(congestion_run_start_);
    info->SetRenderEndTime(congestion_run_end_);
    info->SetScripts(std::move(congestion_scripts_));
    info->SetScriptCounts(std::move(congestion_script_counts_));
    info->SetTaskIntervals(
        {TimingInterval(congestion_run_start_, congestion_run_end_)});
    info->SetBlockingDurationThreshold(kCongestionThreshold);
    client_->ReportCongestedMoment(info);
  }

  congestion_run_start_ = base::TimeTicks();
  congestion_run_end_ = base::TimeTicks();
  congestion_script_counts_.clear();
  congestion_scripts_.clear();
}

void AnimationFrameTimingMonitor::OnMainThreadTaskCompleted(
    base::TimeTicks start_time,
    base::TimeTicks end_time,
    LocalFrame* frame) {
  if (!enabled_) {
    return;
  }
  HeapVector<Member<ScriptTimingInfo>> scripts;

  bool did_pause = false;
  bool did_see_ui_events = false;
  bool multiple_focused_frames_in_same_task = false;
  std::swap(did_pause, did_pause_);
  std::swap(did_see_ui_events, did_see_ui_events_);
  std::swap(multiple_focused_frames_in_same_task,
            multiple_focused_frames_in_same_task_);

  // Input tasks are not attributed to a frame, so we manually attribute it to
  // the focused frame as received from WebFrameWidgetImpl.
  LocalFrame* frame_handling_input = frame_handling_input_.Release();
  if (!frame) {
    frame = frame_handling_input;
  }

  current_task_start_ = base::TimeTicks();

  base::TimeDelta task_duration = end_time - start_time;
  if (pending_script_info_ &&
      ((pending_script_info_->invoker_type ==
        ScriptTimingInfo::InvokerType::kPromiseResolve) ||
       (pending_script_info_->invoker_type ==
        ScriptTimingInfo::InvokerType::kPromiseReject))) {
    if (pending_script_context_ &&
        !pending_script_context_->IsContextDestroyed()) {
      PopScriptEntryPoint(/*probe=*/nullptr, end_time);
    }
  }
  entry_point_depth_ = 0;
  pending_script_info_ = std::nullopt;
  pending_script_context_ = nullptr;

  if (RuntimeEnabledFeatures::LongTaskFromLongAnimationFrameEnabled() &&
      !task_longtask_reported_ && task_duration >= kLongTaskDuration) {
    LocalDOMWindow* attributed_window = nullptr;
    if (frame && frame->DomWindow()) {
      attributed_window = frame->DomWindow();
    } else if (task_attributed_window_ &&
               !task_has_multiple_attributed_windows_) {
      attributed_window = task_attributed_window_.Get();
    }
    if (attributed_window) {
      client_->ReportLongTaskTiming(start_time, end_time, attributed_window);
      task_longtask_reported_ = true;
    }
  }

  // If we already need an update and a new task is processed, count its
  // duration towards blockingTime.
  if ((frame || did_see_ui_events) && (state_ == State::kPendingFrame)) {
    AddTaskInterval(start_time, end_time);
  }

  if (state_ != State::kProcessingTask) {
    return;
  }

  bool should_report = client_->ShouldReportLongAnimationFrameTiming();

  // Changing the focused frame mid-task should also schedule rendering.
  // Marking as DUMP_WILL_BE_CHECK because failing this assumption is not
  // critical.
  // TODO(crbug/352077677): Verify this assumption if no dumps are created and
  // turn into a CHECK.
  DUMP_WILL_BE_CHECK(!multiple_focused_frames_in_same_task_ ||
                     client_->RequestedMainFramePending());

  if (client_->RequestedMainFramePending() && should_report) {
    current_frame_timing_info_ =
        MakeGarbageCollected<AnimationFrameTimingInfo>(start_time);
    state_ = State::kPendingFrame;
    if (frame || did_see_ui_events) {
      AddTaskInterval(start_time, end_time);
    }
    return;
  }

  std::swap(scripts, current_scripts_);
  current_scripts_.clear();
  AnimationFrameTimingInfo::OriginScriptCounts script_counts;
  if (!script_counts_.empty()) {
    CHECK(RuntimeEnabledFeatures::LongAnimationFrameWorkerEnabled());
    std::swap(script_counts, script_counts_);
  }

  HeapVector<Member<ConditionalMarkInfo>> conditional_marks;
  if (!conditional_marks_.empty()) {
    CHECK(RuntimeEnabledFeatures::ConditionalTracingLoAFEnabled());
    std::swap(conditional_marks, conditional_marks_);
    window_to_conditional_mark_timestamps_.clear();
  }

  HeapVector<Member<ConditionalMeasureInfo>> conditional_measures;
  if (!conditional_measures_.empty()) {
    CHECK(RuntimeEnabledFeatures::ConditionalTracingLoAFEnabled());
    std::swap(conditional_measures, conditional_measures_);
  }

  task_intervals_.clear();

  state_ = State::kIdle;

  if (!should_report) {
    return;
  }

  if (!frame || (task_duration < kLongAnimationFrameDuration)) {
    return;
  }

  AnimationFrameTimingInfo* timing_info =
      MakeGarbageCollected<AnimationFrameTimingInfo>(start_time);
  timing_info->SetRenderEndTime(end_time);
  timing_info->SetScripts(std::move(scripts));
  if (!script_counts.empty()) {
    CHECK(RuntimeEnabledFeatures::LongAnimationFrameWorkerEnabled());
    timing_info->SetScriptCounts(std::move(script_counts));
  }
  timing_info->SetTaskIntervals({TimingInterval(start_time, end_time)});
  timing_info->SetBeginFrameId(current_begin_frame_id_);

  // No render-phase style/layout since there was no rendering; durations are
  // zero by default.

  if (did_pause) {
    timing_info->SetDidPause();
  }

  if (!conditional_marks.empty()) {
    CHECK(RuntimeEnabledFeatures::ConditionalTracingLoAFEnabled());
    timing_info->SetConditionalMarks(std::move(conditional_marks));
  }

  if (!conditional_measures.empty()) {
    CHECK(RuntimeEnabledFeatures::ConditionalTracingLoAFEnabled());
    timing_info->SetConditionalMeasures(std::move(conditional_measures));
  }

  DOMWindowPerformance::performance(*frame->DomWindow())
      ->QueueLongAnimationFrameTiming(timing_info);
  RecordLongAnimationFrameUKMAndTrace(*timing_info, *frame->DomWindow());
}

namespace {

perfetto::protos::pbzero::AnimationFrameScriptTimingInfo::InvokerType
ToProtoEnum(ScriptTimingInfo::InvokerType type) {
  using ProtoType =
      perfetto::protos::pbzero::AnimationFrameScriptTimingInfo::InvokerType;
  switch (type) {
    case ScriptTimingInfo::InvokerType::kClassicScript:
      return ProtoType::CLASSIC_SCRIPT;
    case ScriptTimingInfo::InvokerType::kModuleScript:
      return ProtoType::MODULE_SCRIPT;
    case ScriptTimingInfo::InvokerType::kUserCallback:
      return ProtoType::USER_CALLBACK;
    case ScriptTimingInfo::InvokerType::kEventHandler:
      return ProtoType::EVENT_HANDLER;
    case ScriptTimingInfo::InvokerType::kPromiseResolve:
      return ProtoType::PROMISE_RESOLVE;
    case ScriptTimingInfo::InvokerType::kPromiseReject:
      return ProtoType::PROMISE_REJECT;
    case ScriptTimingInfo::InvokerType::kUserEntryPoint:
      // Need to add perfetto support separately.
      return ProtoType::UNDEFINED;
  }
  return ProtoType::UNDEFINED;
}

perfetto::protos::pbzero::AnimationFrameScriptTimingInfo::ThirdPartyTechnology
ToProtoEnum(ThirdPartyScriptDetector::Technology technology) {
  return static_cast<perfetto::protos::pbzero::AnimationFrameScriptTimingInfo::
                         ThirdPartyTechnology>(
      std::bit_width(static_cast<uint64_t>(technology)) + 1);
}

}  // namespace

void AnimationFrameTimingMonitor::RequestPresentationTimeForTracing(
    LocalFrame& frame) {
  if (TRACE_EVENT_CATEGORY_ENABLED("devtools.timeline")) {
    frame.GetChromeClient().NotifyPresentationTime(
        frame, blink::BindOnce(
                   &AnimationFrameTimingMonitor::ReportPresentationTimeToTrace,
                   WrapWeakPersistent(this),
                   current_frame_timing_info_->GetTraceId()));
  }
}

void AnimationFrameTimingMonitor::ReportPresentationTimeToTrace(
    uint64_t trace_id,
    const viz::FrameTimingDetails& presentation_details) {
  auto track_id = perfetto::Track::ThreadScoped(this);
  auto flow_id = perfetto::Flow::ProcessScoped(trace_id);
  TRACE_EVENT_INSTANT(
      "devtools.timeline", "AnimationFrame::Presentation", track_id,
      presentation_details.presentation_feedback.timestamp, flow_id, "id",
      Format("{:016x}", trace_id), [&](perfetto::EventContext ctx) {
        auto* event = ctx.event<perfetto::protos::pbzero::ChromeTrackEvent>();
        auto* begin_frame_id = event->set_begin_frame_id();
        begin_frame_id->set_source_id(presentation_details.frame_id.source_id);
        begin_frame_id->set_sequence_number(
            presentation_details.frame_id.sequence_number);
      });
}

void AnimationFrameTimingMonitor::RecordLongAnimationFrameTrace(
    const AnimationFrameTimingInfo& info,
    LocalDOMWindow& window) {
  if (!TRACE_EVENT_CATEGORY_ENABLED("devtools.timeline")) {
    return;
  }

  uint64_t trace_id = info.GetTraceId();
  auto track_id = perfetto::Track::ThreadScoped(this);
  auto flow_id = perfetto::Flow::ProcessScoped(trace_id);
  if (base::TimeTicks first_ui_event_time = info.UnsafeFirstUIEventTime();
      !first_ui_event_time.is_null()) {
    TRACE_EVENT_INSTANT("devtools.timeline", "AnimationFrame::FirstUIEvent",
                        track_id, first_ui_event_time, flow_id);
  }
  const auto& scripts = info.UnsafeScripts();
  TRACE_EVENT_BEGIN(
      "devtools.timeline", "AnimationFrame", track_id, info.FrameStartTime(),
      flow_id, "id", Format("{:016x}", trace_id),
      [&](perfetto::EventContext ctx) {
        auto* event = ctx.event<perfetto::protos::pbzero::ChromeTrackEvent>();
        auto* data = event->set_animation_frame_timing_info();
        data->set_blocking_duration_ms(
            info.UnsafeTotalBlockingDuration().InMilliseconds());
        data->set_duration_ms(info.Duration().InMilliseconds());
        data->set_num_scripts(scripts.size());

        auto* begin_frame_id = data->set_begin_frame_id();
        begin_frame_id->set_source_id(info.BeginFrameId().source_id);
        begin_frame_id->set_sequence_number(
            info.BeginFrameId().sequence_number);
      });
  for (ScriptTimingInfo* script : scripts) {
    if (script->StartTime() < script->ExecutionStartTime()) {
      TRACE_EVENT_BEGIN("devtools.timeline", "AnimationFrame::Script::Compile",
                        track_id, script->StartTime());
      TRACE_EVENT_END("devtools.timeline", track_id,
                      script->ExecutionStartTime());
    }
    ThirdPartyScriptDetector::Technology third_party_technology =
        ThirdPartyScriptDetector::From(window).Detect(
            script->GetSourceLocation().url);
    TRACE_EVENT_BEGIN(
        "devtools.timeline", "AnimationFrame::Script::Execute", track_id,
        script->ExecutionStartTime(), [&](perfetto::EventContext ctx) {
          auto* event = ctx.event<perfetto::protos::pbzero::ChromeTrackEvent>();
          auto* data = event->set_animation_frame_script_timing_info();
          data->set_style_duration_ms(
              script->UnsafeStyleDuration().InMilliseconds());
          data->set_layout_duration_ms(
              script->UnsafeLayoutDuration().InMilliseconds());
          data->set_pause_duration_ms(
              script->UnsafePauseDuration().InMilliseconds());
          data->set_class_like_name(script->ClassLikeName().Utf8());
          data->set_property_like_name(script->PropertyLikeName().Utf8());
          data->set_source_location_url(script->GetSourceLocation().url.Utf8());
          data->set_source_location_function_name(
              script->GetSourceLocation().function_name.Utf8());
          data->set_source_location_char_position(
              script->GetSourceLocation().char_position);
          data->set_invoker_type(ToProtoEnum(script->GetInvokerType()));
          data->set_third_party_technology(ToProtoEnum(third_party_technology));
        });
    TRACE_EVENT_END("devtools.timeline", track_id, script->EndTime());
  }
  if (!info.RenderStartTime().is_null()) {
    TRACE_EVENT_BEGIN("devtools.timeline", "AnimationFrame::Render", track_id,
                      info.RenderStartTime());
    TRACE_EVENT_END("devtools.timeline", track_id, info.RenderEndTime());
  }
  if (!info.StyleAndLayoutStartTime().is_null()) {
    TRACE_EVENT_BEGIN("devtools.timeline", "AnimationFrame::StyleAndLayout",
                      track_id, info.StyleAndLayoutStartTime());
    TRACE_EVENT_END("devtools.timeline", track_id, info.RenderEndTime());
  }

  TRACE_EVENT_END("devtools.timeline", track_id, info.RenderEndTime());
}

void AnimationFrameTimingMonitor::RecordLongAnimationFrameUKMAndTrace(
    const AnimationFrameTimingInfo& info,
    LocalDOMWindow& window) {
  // Record all animation frames to traces, but only long ones to UKM.
  RecordLongAnimationFrameTrace(info, window);
  if (info.Duration() < kLongAnimationFrameDuration) {
    return;
  }

  ukm::UkmRecorder* recorder = client_->MainFrameUkmRecorder();
  ukm::SourceId source_id = client_->MainFrameUkmSourceId();
  if (!recorder || source_id == ukm::kInvalidSourceId) {
    return;
  }

  ukm::builders::PerformanceAPI_LongAnimationFrame builder(source_id);
  builder.SetDuration_Total(info.Duration().InMilliseconds());
  builder.SetDuration_EffectiveBlocking(
      info.UnsafeTotalBlockingDuration().InMilliseconds());
  builder.SetDuration_StyleAndLayout_RenderPhase(
      (info.RenderEndTime() - info.StyleAndLayoutStartTime()).InMilliseconds());
  base::TimeDelta total_compilation_duration;
  base::TimeDelta total_execution_duration;
  base::TimeDelta total_forced_style_and_layout_duration;
  base::TimeDelta script_type_duration_user_callback;
  base::TimeDelta script_type_duration_event_listener;
  base::TimeDelta script_type_duration_promise_handler;
  base::TimeDelta script_type_duration_script_block;
  uint64_t third_party_script_callback_contributors = 0;
  uint64_t third_party_script_execution_contributors = 0;
  for (const Member<ScriptTimingInfo>& script : info.UnsafeScripts()) {
    total_compilation_duration +=
        (script->ExecutionStartTime() - script->StartTime());
    base::TimeDelta execution_duration =
        (script->EndTime() - script->ExecutionStartTime());
    total_execution_duration += execution_duration;
    total_forced_style_and_layout_duration += script->UnsafeStyleDuration();
    total_forced_style_and_layout_duration += script->UnsafeLayoutDuration();
    ThirdPartyScriptDetector::Technology third_party_technology =
        ThirdPartyScriptDetector::From(window).Detect(
            script->GetSourceLocation().url);
    uint64_t technology_bits = static_cast<uint64_t>(third_party_technology);
    switch (script->GetInvokerType()) {
      case ScriptTimingInfo::InvokerType::kClassicScript:
      case ScriptTimingInfo::InvokerType::kModuleScript:
        script_type_duration_script_block += execution_duration;
        third_party_script_execution_contributors |= technology_bits;
        break;
      case ScriptTimingInfo::InvokerType::kEventHandler:
        script_type_duration_event_listener += execution_duration;
        third_party_script_callback_contributors |= technology_bits;
        break;
      case ScriptTimingInfo::InvokerType::kPromiseResolve:
      case ScriptTimingInfo::InvokerType::kPromiseReject:
        script_type_duration_promise_handler += execution_duration;
        third_party_script_callback_contributors |= technology_bits;
        break;
      case ScriptTimingInfo::InvokerType::kUserCallback:
        script_type_duration_user_callback += execution_duration;
        third_party_script_callback_contributors |= technology_bits;
        break;
      case ScriptTimingInfo::InvokerType::kUserEntryPoint:
        break;
    }
  }
  builder.SetDuration_LongScript_JSCompilation(
      total_compilation_duration.InMilliseconds());
  builder.SetDuration_LongScript_JSExecution(
      total_execution_duration.InMilliseconds());
  builder.SetDuration_LongScript_JSExecution_ScriptBlocks(
      script_type_duration_script_block.InMilliseconds());
  builder.SetDuration_LongScript_JSExecution_EventListeners(
      script_type_duration_event_listener.InMilliseconds());
  builder.SetDuration_LongScript_JSExecution_PromiseHandlers(
      script_type_duration_promise_handler.InMilliseconds());
  builder.SetDuration_LongScript_JSExecution_UserCallbacks(
      script_type_duration_user_callback.InMilliseconds());
  builder.SetDuration_StyleAndLayout_Forced(
      total_forced_style_and_layout_duration.InMilliseconds());
  builder.SetDidPause(info.DidPause());
  builder.SetCategorized3PScriptLongAnimationFrameCallbackContributors(
      third_party_script_callback_contributors);
  builder.SetCategorized3PScriptLongAnimationFrameScriptExecutionContributors(
      third_party_script_execution_contributors);
  builder.Record(recorder);
}

void AnimationFrameTimingMonitor::Trace(Visitor* visitor) const {
  visitor->Trace(current_frame_timing_info_);
  visitor->Trace(current_scripts_);
  visitor->Trace(conditional_marks_);
  visitor->Trace(conditional_measures_);
  visitor->Trace(window_to_conditional_mark_timestamps_);
  visitor->Trace(pending_script_context_);
  visitor->Trace(frame_handling_input_);
  visitor->Trace(task_attributed_window_);
  visitor->Trace(congestion_scripts_);
  visitor->Trace(client_);
  visitor->Trace(probe_sink_);
}

BASE_FEATURE(kAlwaysLogLOAFURL, base::FEATURE_DISABLED_BY_DEFAULT);

namespace {

bool ShouldAllowScriptURL(const String& url) {
  if (base::FeatureList::IsEnabled(kAlwaysLogLOAFURL)) {
    return true;
  }

  return url.empty() || ProtocolIs(url, "data") || ProtocolIs(url, "http") ||
         ProtocolIs(url, "https") || ProtocolIs(url, "blob");
}

}  // namespace

bool AnimationFrameTimingMonitor::PushScriptEntryPoint(
    ScriptState* script_state) {
  entry_point_depth_++;

  ExecutionContext* context = ToExecutionContext(script_state);
  if (script_state->World().IsMainWorld()) {
    if (auto* window = DynamicTo<LocalDOMWindow>(context)) {
      if (!task_attributed_window_) {
        task_attributed_window_ = window;
      } else if (task_attributed_window_ != window) {
        task_has_multiple_attributed_windows_ = true;
      }
    }
  }

  // These conditions must hold on both the main thread and workers: the
  // monitor is enabled, this is the script entry point rather than a nested
  // script (entry_point_depth is 1), and the client wants long animation frame
  // timing reported.
  if (!enabled_ || entry_point_depth_ != 1 || !context ||
      !client_->ShouldReportLongAnimationFrameTiming()) {
    return false;
  }

  // For web workers, there is no window and no rendering frame; allow the
  // top-level script entry point through so its scripts can be captured.
  if (!IsMainThread()) {
    CHECK(RuntimeEnabledFeatures::LongAnimationFrameWorkerEnabled());
    pending_script_context_ = context;
    return true;
  }

  // On the main thread there's a potential long animation frame only when we're
  // in a visible window.
  if (script_state->World().IsMainWorld() && context->IsWindow()) {
    pending_script_context_ = context;
    return true;
  }
  return false;
}

ScriptTimingInfo* AnimationFrameTimingMonitor::PopScriptEntryPoint(
    const probe::ProbeBase* probe,
    base::TimeTicks end_time) {
  if (!entry_point_depth_) {
    return nullptr;
  }
  entry_point_depth_--;
  if (entry_point_depth_ > 0) {
    return nullptr;
  }
  ExecutionContext* context = pending_script_context_.Release();
  if (!pending_script_info_) {
    return nullptr;
  }
  CHECK(probe || !end_time.is_null());

  if (probe && end_time.is_null()) {
    end_time = probe->CaptureEndTime();
  }

  ScriptTimingInfo* timing_info = PopScriptEntryPointInternal(
      context, end_time, std::move(*pending_script_info_));
  pending_script_info_ = std::nullopt;
  return timing_info;
}

ScriptTimingInfo* AnimationFrameTimingMonitor::PopScriptEntryPointInternal(
    ExecutionContext* context,
    base::TimeTicks end_time,
    PendingScriptInfo&& script_info) {
  // Worker contexts are not windows; allow them through in worker mode.
  if (!enabled_ || !context || (!context->IsWindow() && IsMainThread()) ||
      !client_->ShouldReportLongAnimationFrameTiming()) {
    return nullptr;
  }

  if (state_ == State::kIdle) {
    return nullptr;
  }

  // Only count entry points whose source URL we would surface. This excludes
  // non-web scripts such as chrome-extension://, so scriptCount reflects the
  // page's own top-level JS entry points.
  if (!ShouldAllowScriptURL(script_info.source_location.url)) {
    return nullptr;
  }

  // A top-level script entry point of the current reporting interval (a window
  // LoAF or a congested moment). Count it per origin for scriptCount regardless
  // of its duration when LongAnimationFrameWorker is enabled.
  if (RuntimeEnabledFeatures::LongAnimationFrameWorkerEnabled()) {
    AddOriginScriptCount(script_counts_, context->GetSecurityOrigin());
  }

  // Scripts shorter than kLongScriptDuration do not get a ScriptTimingInfo, so
  // they are not included/reported in the entry's scripts[] list (they were
  // still counted in scriptCount above).
  if ((end_time - script_info.start_time) < kLongScriptDuration) {
    return nullptr;
  }

  ScriptTimingInfo* script_timing_info = MakeGarbageCollected<ScriptTimingInfo>(
      context, script_info.invoker_type, script_info.start_time,
      script_info.execution_start_time, end_time,
      std::move(script_info.style_intervals),
      std::move(script_info.layout_intervals),
      std::move(script_info.style_during_layout_intervals),
      std::move(script_info.pause_intervals));

  script_timing_info->SetSourceLocation(script_info.source_location);
  if (script_info.class_like_name) {
    script_timing_info->SetClassLikeName(
        AtomicString(script_info.class_like_name));
  }

  if (const auto* property_name =
          std::get_if<const char*>(&script_info.property_like_name)) {
    script_timing_info->SetPropertyLikeName(AtomicString(*property_name));
  } else if (auto* property_name_string =
                 std::get_if<String>(&script_info.property_like_name)) {
    if (!property_name_string->IsNull()) {
      script_timing_info->SetPropertyLikeName(
          AtomicString(*property_name_string));
    }
  }

  current_scripts_.push_back(script_timing_info);
  return script_timing_info;
}

void AnimationFrameTimingMonitor::WillHandlePromise(
    ScriptState* script_state,
    bool resolving,
    const char* class_like_name,
    std::variant<const char*, String> property_like_name,
    LazySourceLocation* location) {
  // Unlike other script entry points, promise resolvers don't have a "Did"
  // probe, so we keep its depth at 1 and reset only at task end.
  if (entry_point_depth_) {
    return;
  }

  if (!PushScriptEntryPoint(script_state)) {
    return;
  }

  // Make sure we only monitor top-level promise resolvers that are outside the
  // update-the-rendering phase (promise resolvers directly handled from a
  // posted task).
  if (state_ != State::kProcessingTask && state_ != State::kPendingFrame) {
    return;
  }

  // The isolate can be null during shutdown. Return early to prevent a crash
  // when accessing location->Url()
  if (!script_state->GetIsolate()) {
    return;
  }

  base::TimeTicks now = base::TimeTicks::Now();
  pending_script_info_ = PendingScriptInfo{
      .invoker_type = resolving ? ScriptTimingInfo::InvokerType::kPromiseResolve
                                : ScriptTimingInfo::InvokerType::kPromiseReject,
      .start_time = now,
      .execution_start_time = now,
      .class_like_name = class_like_name,
      .property_like_name = property_like_name,
      .source_location = {.url = location->Url(script_state->GetIsolate()),
                          .char_position = location->CharPosition(),
                          .line_number = location->LineNumber(),
                          .column_number = location->ColumnNumber()}};
}

void AnimationFrameTimingMonitor::Will(
    const probe::EvaluateScriptBlock& probe_data) {
  if (!PushScriptEntryPoint(&probe_data.script_state)) {
    return;
  }
  KURL url(probe_data.source_url);
  if (url.IsEmpty() || url.IsNull()) {
    ExecutionContext* context = ToExecutionContext(&probe_data.script_state);
    auto* worker_scope = DynamicTo<WorkerGlobalScope>(context);
    if (!worker_scope || worker_scope->IsUrlValid()) {
      url = context->Url();
    }
  }

  pending_script_info_ = PendingScriptInfo{
      .invoker_type = probe_data.is_module
                          ? ScriptTimingInfo::InvokerType::kModuleScript
                          : ScriptTimingInfo::InvokerType::kClassicScript,
      .start_time = probe_data.CaptureStartTime(),
      .source_location = {.url = url,
                          .char_position = 0,
                          .line_number = 0,
                          .column_number = 0}};
  if (probe_data.sanitize) {
    pending_script_info_->execution_start_time =
        pending_script_info_->start_time;
  }
}

void AnimationFrameTimingMonitor::Will(const probe::ExecuteScript& probe_data) {
  // In some cases we get here without a EvaluateScriptBlock, e.g. when
  // executing an imported module script.
  // This is true for both imported and element-created scripts.
  v8::Isolate* isolate = probe_data.context->GetIsolate();
  ScriptState* script_state = ScriptState::ForCurrentRealm(isolate);
  if (PushScriptEntryPoint(script_state)) {
    pending_script_info_ = PendingScriptInfo{
        .invoker_type = ScriptTimingInfo::InvokerType::kModuleScript,
        .start_time = probe_data.CaptureStartTime(),
        .source_location = {.url = probe_data.script_url}};
  }

  if (pending_script_info_ &&
      pending_script_info_->execution_start_time.is_null()) {
    pending_script_info_->execution_start_time = probe_data.CaptureStartTime();
  }
}

namespace {

ScriptTimingInfo::ScriptSourceLocation CaptureScriptSourceLocation(
    v8::Isolate* isolate,
    v8::MaybeLocal<v8::Value> maybe_value) {
  v8::Local<v8::Value> value;

  if (!maybe_value.ToLocal(&value)) {
    return ScriptTimingInfo::ScriptSourceLocation();
  }

  if (!value->IsFunction()) {
    return ScriptTimingInfo::ScriptSourceLocation();
  }

  while (value->IsFunction()) {
    v8::Local<v8::Value> bound = value.As<v8::Function>()->GetBoundFunction();
    if (bound.IsEmpty() || !bound->IsFunction()) {
      break;
    }
    value = bound;
  }

  v8::Local<v8::Function> function = value.As<v8::Function>();
  if (!function->IsFunction()) {
    return ScriptTimingInfo::ScriptSourceLocation();
  }

  v8::ScriptOrigin origin = function->GetScriptOrigin();

  // Opaque scripts don't report character index/function name, and must not
  // expose //# sourceURL overrides.
  if (origin.Options().IsOpaque()) {
    return ScriptTimingInfo::ScriptSourceLocation{
        .url = ToCoreStringWithUndefinedOrNullCheck(isolate,
                                                    function->GetScriptName())};
  }

  ScriptTimingInfo::ScriptSourceLocation source_location{
      .url =
          ToCoreStringWithUndefinedOrNullCheck(isolate, origin.ResourceName())};

  source_location.function_name =
      ToCoreStringWithUndefinedOrNullCheck(isolate, function->GetName());
  source_location.char_position = function->GetScriptStartPosition();
  if (RuntimeEnabledFeatures::LongAnimationFrameSourceLineColumnEnabled()) {
    v8::Location location = function->GetScriptLocation();
    source_location.line_number = location.GetLineNumber() + 1;
    source_location.column_number = location.GetColumnNumber() + 1;
  }
  return source_location;
}

}  // namespace

void AnimationFrameTimingMonitor::Will(
    const probe::InvokeCallback& probe_data) {
  if (!PushScriptEntryPoint(&probe_data.script_state)) {
    return;
  }

  ScriptState::Scope scope(&probe_data.script_state);
  pending_script_info_ = PendingScriptInfo{
      .invoker_type = ScriptTimingInfo::InvokerType::kUserCallback,
      .start_time = probe_data.CaptureStartTime(),
      .execution_start_time = probe_data.CaptureStartTime(),
      .property_like_name = probe_data.name,
      .source_location = CaptureScriptSourceLocation(
          probe_data.script_state.GetIsolate(),
          probe_data.callback ? probe_data.callback->CallbackObject()
                              : probe_data.function)};
}

void AnimationFrameTimingMonitor::Did(const probe::FrameRelatedTask& probe) {
  if (auto* window = DynamicTo<LocalDOMWindow>(probe.context)) {
    OnMainThreadTaskCompleted(probe.CaptureStartTime(), probe.CaptureEndTime(),
                              window->GetFrame());
  }
}

void AnimationFrameTimingMonitor::Will(
    const probe::UserEntryPoint& probe_data) {
  CHECK(RuntimeEnabledFeatures::UserDefinedEntryPointTimingEnabled());
  probe_data.CaptureStartTime();
  user_entry_points_.insert(probe_data.index, PendingScriptInfo{});
}

void AnimationFrameTimingMonitor::Did(const probe::UserEntryPoint& probe_data) {
  CHECK(RuntimeEnabledFeatures::UserDefinedEntryPointTimingEnabled());
  // TODO(crbug.com/378698650) Perhaps we don't need all the null-checks?
  if (!pending_script_info_ || user_entry_points_.empty()) {
    return;
  }
  auto it = user_entry_points_.find(probe_data.index);
  if (it == user_entry_points_.end()) {
    return;
  }

  PendingScriptInfo& user_entry_point = it->value;

  user_entry_point.start_time = probe_data.CaptureStartTime();
  user_entry_point.execution_start_time = user_entry_point.start_time;
  user_entry_point.invoker_type =
      ScriptTimingInfo::InvokerType::kUserEntryPoint;
  user_entry_point.source_location = CaptureScriptSourceLocation(
      v8::Isolate::GetCurrent(), probe_data.callback_object);
  PopScriptEntryPointInternal(probe_data.context, probe_data.CaptureEndTime(),
                              std::move(user_entry_point));
  user_entry_points_.erase(it);
}

void AnimationFrameTimingMonitor::Will(
    const probe::InvokeEventHandler& probe_data) {
  ScriptState::Scope scope(&probe_data.script_state);
  if (!PushScriptEntryPoint(&probe_data.script_state)) {
    return;
  }

  EventTarget* target = probe_data.event->currentTarget();
  pending_script_info_ = PendingScriptInfo{
      .invoker_type = ScriptTimingInfo::InvokerType::kEventHandler,
      .start_time = probe_data.CaptureStartTime(),
      .execution_start_time = probe_data.CaptureStartTime(),
      .source_location = CaptureScriptSourceLocation(
          probe_data.script_state.GetIsolate(),
          probe_data.listener->GetListenerObject(*target))};
}

void AnimationFrameTimingMonitor::Did(
    const probe::InvokeEventHandler& probe_data) {
  if (probe_data.event->IsUIEvent() && first_ui_event_timestamp_.is_null() &&
      probe_data.script_state.World().IsMainWorld()) {
    if (ExecutionContext* context =
            ExecutionContext::From(&probe_data.script_state)) {
      base::TimeTicks timestamp = probe_data.event->PlatformTimeStamp();
      if (!timestamp.is_null()) {
        first_ui_event_timestamp_ = timestamp;
        first_ui_event_origin_ = context->GetSecurityOrigin();
      }
    }
  }
  did_see_ui_events_ = true;

  ScriptTimingInfo* info = PopScriptEntryPoint(&probe_data);
  if (!info) {
    return;
  }

  info->SetPropertyLikeName(probe_data.event->type());
  EventTarget* target = probe_data.event->currentTarget();
  info->SetClassLikeName(EventTargetToString(target));
}

void AnimationFrameTimingMonitor::Will(
    const probe::RecalculateStyle& probe_data) {
  if (pending_script_info_ || state_ == State::kRenderingFrame) {
    probe_data.CaptureStartTime();
  }
}
void AnimationFrameTimingMonitor::Did(
    const probe::RecalculateStyle& probe_data) {
  if (pending_script_info_) {
    TimingInterval interval(probe_data.CaptureStartTime(),
                            probe_data.CaptureEndTime());
    pending_script_info_->style_intervals.push_back(interval);
    // Track style intervals that occur during layout (e.g. container query
    // style recalc) so they can be subtracted from layout duration later.
    if (pending_script_info_->layout_depth > 0) {
      pending_script_info_->style_during_layout_intervals.push_back(interval);
    }
  } else if (state_ == State::kRenderingFrame) {
    TimingInterval interval(probe_data.CaptureStartTime(),
                            probe_data.CaptureEndTime());
    render_style_intervals_.push_back(interval);
    if (render_layout_depth_ > 0) {
      render_style_during_layout_intervals_.push_back(interval);
    }
  }
}
void AnimationFrameTimingMonitor::Will(const probe::UpdateLayout& probe_data) {
  if (pending_script_info_) {
    if (!pending_script_info_->layout_depth) {
      probe_data.CaptureStartTime();
    }
    pending_script_info_->layout_depth++;
  } else if (state_ == State::kRenderingFrame) {
    if (!render_layout_depth_) {
      probe_data.CaptureStartTime();
    }
    render_layout_depth_++;
  }
}

void AnimationFrameTimingMonitor::Did(const probe::UpdateLayout& probe_data) {
  if (pending_script_info_) {
    pending_script_info_->layout_depth--;
    if (!pending_script_info_->layout_depth) {
      // Store the raw layout interval. Style-during-layout intervals are
      // tracked separately and subtracted at reporting time.
      pending_script_info_->layout_intervals.push_back(TimingInterval(
          probe_data.CaptureStartTime(), probe_data.CaptureEndTime()));
    }
  } else if (state_ == State::kRenderingFrame) {
    render_layout_depth_--;
    if (!render_layout_depth_) {
      render_layout_intervals_.push_back(TimingInterval(
          probe_data.CaptureStartTime(), probe_data.CaptureEndTime()));
    }
  }
}

void AnimationFrameTimingMonitor::WillRunJavaScriptDialog() {
  javascript_dialog_start_ = base::TimeTicks::Now();
  did_pause_ = true;
}
void AnimationFrameTimingMonitor::DidRunJavaScriptDialog() {
  // javascript_dialog_start_ can be null if DidRunJavaScriptDialog was run
  // without WillRunJavaScriptDialog, which can happen in the case of
  // WebView/browser-initiated dialogs.
  if (!pending_script_info_ || javascript_dialog_start_.is_null()) {
    return;
  }

  pending_script_info_->pause_intervals.push_back(
      TimingInterval(javascript_dialog_start_, base::TimeTicks::Now()));
  javascript_dialog_start_ = base::TimeTicks();
}

void AnimationFrameTimingMonitor::DidFinishSyncXHR(base::TimeTicks start_time,
                                                   base::TimeTicks end_time) {
  if (pending_script_info_) {
    pending_script_info_->pause_intervals.push_back(
        TimingInterval(start_time, end_time));
  }

  // We record did_pause_ regardless of having long scripts (e.g. short scripts
  // with a sync XHR.
  did_pause_ = true;
}

}  // namespace blink
