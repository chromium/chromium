// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "cc/scheduler/scheduler.h"

#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/metrics/histogram_macros.h"
#include "base/numerics/safe_conversions.h"
#include "base/rand_util.h"
#include "base/task/delay_policy.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "base/trace_event/trace_event.h"
#include "base/trace_event/traced_value.h"
#include "cc/base/devtools_instrumentation.h"
#include "cc/base/features.h"
#include "cc/metrics/begin_main_frame_metrics.h"
#include "cc/metrics/compositor_frame_reporting_controller.h"
#include "cc/metrics/compositor_timing_history.h"
#include "cc/scheduler/headless_scheduler_state_machine.h"
#include "cc/scheduler/scheduler_state_machine.h"
#include "cc/scheduler/webview_scheduler_state_machine.h"
#include "components/viz/common/display/display_scheduler_draw_result.h"
#include "components/viz/common/features.h"
#include "components/viz/common/frame_sinks/begin_frame_args.h"
#include "components/viz/common/frame_sinks/delay_based_time_source.h"
#include "services/tracing/public/cpp/perfetto/macros.h"
#include "third_party/perfetto/include/perfetto/tracing/track_event_args.h"
#include "third_party/perfetto/protos/perfetto/trace/track_event/chrome_compositor_scheduler_state.pbzero.h"

namespace cc {

namespace {
// This is a fudge factor we subtract from the deadline to account
// for message latency and kernel scheduling variability.
const base::TimeDelta kDeadlineFudgeFactor = base::Microseconds(1000);

}  // namespace

Scheduler::Scheduler(
    SchedulerClient* client,
    const SchedulerSettings& settings,
    int layer_tree_host_id,
    base::SingleThreadTaskRunner* task_runner,
    std::unique_ptr<CompositorTimingHistory> compositor_timing_history,
    CompositorFrameReportingController* compositor_frame_reporting_controller)
    : settings_(settings),
      client_(client),
      layer_tree_host_id_(layer_tree_host_id),
      task_runner_(task_runner),
      compositor_timing_history_(std::move(compositor_timing_history)),
      compositor_frame_reporting_controller_(
          compositor_frame_reporting_controller),
      begin_impl_frame_tracker_(FROM_HERE) {
  if (settings.wait_for_all_pipeline_stages_before_draw) {
    state_machine_ = std::make_unique<HeadlessSchedulerStateMachine>(settings);
  } else if (settings.using_synchronous_renderer_compositor) {
    state_machine_ = std::make_unique<WebviewSchedulerStateMachine>(settings);
  } else {
    state_machine_ = std::make_unique<SchedulerStateMachine>(settings);
  }
  TRACE_EVENT1("cc", "Scheduler::Scheduler", "settings", settings_.AsValue());
  DCHECK(client_);
  DCHECK(!state_machine_->BeginFrameNeeded());

  begin_impl_frame_deadline_timer_.SetTaskRunner(task_runner);

  // We want to handle animate_only BeginFrames.
  wants_animate_only_begin_frames_ = true;

  ProcessScheduledActions();
}

Scheduler::~Scheduler() {
  SetBeginFrameSource(nullptr);
}

void Scheduler::TearDown() {
  DCHECK(stopped_);

  // CFRC is owned by the LayerTreeHostImpl, which gets destroyed before the
  // scheduler. Must clear it to avoid a dangling ptr.
  compositor_frame_reporting_controller_ = nullptr;
}

void Scheduler::Stop() {
  stopped_ = true;
}

void Scheduler::SetNeedsImplSideInvalidation(
    bool needs_first_draw_on_activation) {
  {
    TRACE_EVENT1(TRACE_DISABLED_BY_DEFAULT("cc.debug.scheduler"),
                 "Scheduler::SetNeedsImplSideInvalidation",
                 "needs_first_draw_on_activation",
                 needs_first_draw_on_activation);
    state_machine_->SetNeedsImplSideInvalidation(
        needs_first_draw_on_activation);
  }
  ProcessScheduledActions();
}

base::TimeTicks Scheduler::Now() const {
  base::TimeTicks now = base::TimeTicks::Now();
  TRACE_EVENT1(TRACE_DISABLED_BY_DEFAULT("cc.debug.scheduler.now"),
               "Scheduler::Now", "now", now);
  return now;
}

void Scheduler::SetVisible(bool visible) {
  state_machine_->SetVisible(visible);
  UpdateCompositorTimingHistoryRecordingEnabled();
  ProcessScheduledActions();
}

void Scheduler::SetShouldWarmUp() {
  state_machine_->SetShouldWarmUp();
  ProcessScheduledActions();
}

void Scheduler::SetCanDraw(bool can_draw) {
  state_machine_->SetCanDraw(can_draw);
  ProcessScheduledActions();
}

void Scheduler::NotifyReadyToActivate() {
  if (state_machine_->NotifyReadyToActivate()) {
    compositor_timing_history_->ReadyToActivate();
  }

  ProcessScheduledActions();
}

bool Scheduler::IsReadyToActivate() const {
  return state_machine_->IsReadyToActivate();
}

void Scheduler::NotifyReadyToDraw() {
  // Future work might still needed for crbug.com/352894.
  state_machine_->NotifyReadyToDraw();
  ProcessScheduledActions();
}

void Scheduler::SetBeginFrameSource(viz::BeginFrameSource* source) {
  if (source == begin_frame_source_)
    return;
  if (begin_frame_source_ && observing_begin_frame_source_)
    begin_frame_source_->RemoveObserver(this);
  begin_frame_source_ = source;
  if (!begin_frame_source_)
    return;
  if (observing_begin_frame_source_)
    begin_frame_source_->AddObserver(this);
}

void Scheduler::NotifyAnimationWorkletStateChange(AnimationWorkletState state,
                                                  TreeType tree) {
  state_machine_->NotifyAnimationWorkletStateChange(state, tree);
  ProcessScheduledActions();
}

void Scheduler::NotifyPaintWorkletStateChange(PaintWorkletState state) {
  state_machine_->NotifyPaintWorkletStateChange(state);
  ProcessScheduledActions();
}

void Scheduler::SetNeedsBeginMainFrame(bool now, bool unthrottled) {
  state_machine_->SetNeedsBeginMainFrame(now, unthrottled);
  ProcessScheduledActions();
}

void Scheduler::NotifyInputEvent() {
  const bool was_throttled = state_machine_->ShouldThrottleSendBeginMainFrame();
  state_machine_->NotifyInputEvent();
  // Only process scheduled actions when this event actually unthrottled a
  // suppressed BeginMainFrame, avoiding hot-path overhead and premature frame
  // actions on unthrottled input events. Callers must invoke NotifyInputEvent()
  // only after servicing or queuing the input event.
  if (was_throttled && !state_machine_->ShouldThrottleSendBeginMainFrame()) {
    ProcessScheduledActions();
  }
}

void Scheduler::SetNeedsOneBeginImplFrame() {
  state_machine_->SetNeedsOneBeginImplFrame();
  ProcessScheduledActions();
}

// This is an experimental method introduced for crbug.com/496610055
// in which we send an artificial BeginMainFrame if we know that we're
// in the last renderer frame of a cross-document view transition.
void Scheduler::SendEarlyFinalBeginMainFrame() {
  TRACE_EVENT0("cc", "Scheduler::SendEarlyFinalBeginMainFrame");

  // If we are no longer observing a begin_frame_source that means that
  // we either destroyed the LayerTreeFrameSink or ran the scheduler
  // destructor already. No BeginMainFrame should be sent.
  if (!observing_begin_frame_source_) {
    return;
  }

  // Start from the latest BeginFrameArgs that the scheduler knows about. The
  // new frame time must not be earlier than the frame time of a BeginFrame
  // that the scheduler already used, even if that BeginFrame never started an
  // impl frame.
  viz::BeginFrameArgs args = LatestKnownBeginFrameArgs();

  if (!args.IsValid() || args.interval.is_zero()) {
    return;
  }

  // Detach any pending BeginFrame before finishing the current impl frame so
  // that FinishImplFrame() -> ProcessScheduledActions() does not post or
  // cancel it prematurely.
  viz::BeginFrameArgs pending_args =
      std::exchange(pending_begin_frame_args_, viz::BeginFrameArgs());
  pending_begin_frame_task_.Cancel();

  if (state_machine_->begin_impl_frame_state() !=
      SchedulerStateMachine::BeginImplFrameState::IDLE) {
    begin_impl_frame_deadline_timer_.Stop();
    if (!settings_.using_synchronous_renderer_compositor) {
      compositor_frame_reporting_controller_->OnFinishImplFrame(
          begin_impl_frame_tracker_.Current().frame_id,
          /*waiting_for_main=*/false);
    }
    FinishImplFrame();
  }

  state_machine_->SetUrgentBeginMainFramePending();

  if (pending_args.IsValid()) {
    const bool can_use_pending =
        state_machine_->BeginFrameNeeded() &&
        !(pending_args.type == viz::BeginFrameArgs::MISSED &&
          pending_args.deadline < Now() &&
          !settings_.wait_for_all_pipeline_stages_before_draw);
    if (can_use_pending) {
      BeginImplFrameWithDeadline(pending_args);
      return;
    }
    TRACE_EVENT_INSTANT("cc", "Scheduler::BeginFrameDropped");
    SendDidNotProduceFrame(pending_args, FrameSkippedReason::kRecoverLatency);
  }

  if (!state_machine_->BeginFrameNeeded()) {
    ProcessScheduledActions();
    return;
  }

  // Calculate intervals after potentially finishing the current frame.
  base::TimeDelta elapsed = Now() - args.frame_time;
  uint64_t intervals =
      elapsed.is_positive() ? base::ClampRound(elapsed / args.interval) : 1;
  if (intervals <= 0) {
    intervals = 1;
  }
  args.frame_id.sequence_number =
      NextManualSequenceNumber(args.frame_id.sequence_number + intervals);
  args.frame_id.source_id = viz::BeginFrameArgs::kManualSourceId;
  args.frame_time += args.interval * intervals;
  args.deadline = args.frame_time + args.interval;
  args.on_critical_path = !state_machine_->ImplLatencyTakesPriority();

  // Send the next BeginMainFrame right away.
  OnBeginFrame(args);
}

viz::BeginFrameArgs Scheduler::LatestKnownBeginFrameArgs() const {
  viz::BeginFrameArgs latest = LastUsedBeginFrameArgs();
  for (const viz::BeginFrameArgs* args :
       {&begin_impl_frame_tracker_.DangerousMethodCurrentOrLast(),
        &last_dispatched_begin_main_frame_args_, &pending_begin_frame_args_}) {
    if (args->IsValid() &&
        (!latest.IsValid() || args->frame_time > latest.frame_time)) {
      latest = *args;
    }
  }
  return latest;
}

uint64_t Scheduler::NextManualSequenceNumber(uint64_t candidate) const {
  uint64_t next =
      std::max(candidate, viz::BeginFrameArgs::kStartingFrameNumber);
  for (const viz::BeginFrameArgs* args :
       {&LastUsedBeginFrameArgs(),
        &begin_impl_frame_tracker_.DangerousMethodCurrentOrLast(),
        &last_dispatched_begin_main_frame_args_, &pending_begin_frame_args_}) {
    if (args->IsValid() &&
        args->frame_id.source_id == viz::BeginFrameArgs::kManualSourceId) {
      next = std::max(next, args->frame_id.sequence_number + 1);
    }
  }
  return next;
}

void Scheduler::OnBeginFrame(const viz::BeginFrameArgs& args) {
  // A manual BeginFrame (e.g. from `SendEarlyFinalBeginMainFrame()`) can have
  // a later frame time than a BeginFrame that the BeginFrameSource sent before,
  // but that arrives after it. Such a BeginFrame is stale. Drop it, instead of
  // going back in time.
  const viz::BeginFrameArgs& last_used = LastUsedBeginFrameArgs();
  if (last_used.IsValid() &&
      last_used.frame_id.source_id == viz::BeginFrameArgs::kManualSourceId &&
      args.frame_id.source_id != viz::BeginFrameArgs::kManualSourceId &&
      args.frame_time < last_used.frame_time) {
    TRACE_EVENT_INSTANT("cc", "Scheduler::StaleBeginFrameDropped");
    ++dropped_begin_frame_args_;
    SendDidNotProduceFrame(args, FrameSkippedReason::kRecoverLatency);
    return;
  }
  viz::BeginFrameObserverBase::OnBeginFrame(args);
}

void Scheduler::SetNeedsRedraw() {
  state_machine_->SetNeedsRedraw();
  ProcessScheduledActions();
}

void Scheduler::SetNeedsPrepareTiles() {
  DCHECK(!IsInsideAction(SchedulerStateMachine::Action::PREPARE_TILES));
  state_machine_->SetNeedsPrepareTiles();
  ProcessScheduledActions();
}

void Scheduler::DidSubmitCompositorFrame(SubmitInfo& submit_info) {
  // Hardware and software draw may occur at the same frame simultaneously for
  // Android WebView. There is no need to call DidSubmitCompositorFrame here for
  // software draw.
  if (!settings_.using_synchronous_renderer_compositor ||
      !state_machine_->resourceless_draw()) {
    compositor_frame_reporting_controller_->DidSubmitCompositorFrame(
        submit_info, begin_main_frame_args_.frame_id,
        last_activate_origin_frame_args_.frame_id);
  }
  state_machine_->DidSubmitCompositorFrame();

  // There is no need to call ProcessScheduledActions here because
  // submitting a CompositorFrame should not trigger any new actions.
  if (!inside_process_scheduled_actions_) {
    DCHECK_EQ(state_machine_->NextAction(),
              SchedulerStateMachine::Action::NONE);
  }
}

void Scheduler::DidReceiveCompositorFrameAck() {
  DCHECK_GT(state_machine_->pending_submit_frames(), 0);
  state_machine_->DidReceiveCompositorFrameAck();
  ProcessScheduledActions();
}

void Scheduler::SetTreePrioritiesAndScrollState(
    TreePriority tree_priority,
    bool is_current_scroll_main_painted) {
  state_machine_->SetTreePrioritiesAndScrollState(
      tree_priority, is_current_scroll_main_painted);
  ProcessScheduledActions();
}

void Scheduler::NotifyReadyToCommit(
    std::unique_ptr<BeginMainFrameMetrics> details) {
  {
    TRACE_EVENT0("cc", "Scheduler::NotifyReadyToCommit");
    compositor_timing_history_->NotifyReadyToCommit();
    compositor_frame_reporting_controller_->NotifyReadyToCommit(
        std::move(details));
    state_machine_->NotifyReadyToCommit();
    next_commit_origin_frame_args_ = last_dispatched_begin_main_frame_args_;
  }
  ProcessScheduledActions();
}

void Scheduler::BeginMainFrameAborted(CommitEarlyOutReason reason) {
  {
    TRACE_EVENT1("cc", "Scheduler::BeginMainFrameAborted", "reason",
                 CommitEarlyOutReasonToString(reason));
    compositor_timing_history_->BeginMainFrameAborted();
    auto frame_id = last_dispatched_begin_main_frame_args_.frame_id;
    compositor_frame_reporting_controller_->BeginMainFrameAborted(frame_id,
                                                                  reason);

    state_machine_->BeginMainFrameAborted(reason);
  }
  ProcessScheduledActions();
}

void Scheduler::DidPrepareTiles() {
  state_machine_->DidPrepareTiles();
}

void Scheduler::DidPresentCompositorFrame(
    uint32_t frame_token,
    const viz::FrameTimingDetails& details) {
  compositor_frame_reporting_controller_->DidPresentCompositorFrame(frame_token,
                                                                    details);
}

void Scheduler::DidLoseLayerTreeFrameSink() {
  {
    TRACE_EVENT0("cc", "Scheduler::DidLoseLayerTreeFrameSink");
    state_machine_->DidLoseLayerTreeFrameSink();
    UpdateCompositorTimingHistoryRecordingEnabled();
  }
  ProcessScheduledActions();
}

void Scheduler::DidCreateAndInitializeLayerTreeFrameSink() {
  {
    TRACE_EVENT0("cc", "Scheduler::DidCreateAndInitializeLayerTreeFrameSink");
    DCHECK(!observing_begin_frame_source_);
    DCHECK(!begin_impl_frame_deadline_timer_.IsRunning());
    state_machine_->DidCreateAndInitializeLayerTreeFrameSink();
    UpdateCompositorTimingHistoryRecordingEnabled();
  }
  ProcessScheduledActions();
}

void Scheduler::NotifyBeginMainFrameStarted(
    base::TimeTicks main_thread_start_time) {
  TRACE_EVENT0("cc", "Scheduler::NotifyBeginMainFrameStarted");
  compositor_timing_history_->BeginMainFrameStarted(main_thread_start_time);
  compositor_frame_reporting_controller_->BeginMainFrameStarted(
      main_thread_start_time);
}

base::TimeTicks Scheduler::LastBeginImplFrameTime() {
  return begin_impl_frame_tracker_.Current().frame_time;
}

bool Scheduler::StartOrStopBeginFrames() {
  if (state_machine_->begin_impl_frame_state() !=
      SchedulerStateMachine::BeginImplFrameState::IDLE) {
    return false;
  }

  bool needs_begin_frames = state_machine_->ShouldSubscribeToBeginFrames();
  if (needs_begin_frames == observing_begin_frame_source_) {
    return false;
  }

  if (needs_begin_frames) {
    observing_begin_frame_source_ = true;
    if (begin_frame_source_)
      begin_frame_source_->AddObserver(this);
    devtools_instrumentation::NeedsBeginFrameChanged(layer_tree_host_id_, true);
  } else {
    observing_begin_frame_source_ = false;
    if (begin_frame_source_)
      begin_frame_source_->RemoveObserver(this);
    // We're going idle so drop pending begin frame.
    if (settings_.using_synchronous_renderer_compositor)
      FinishImplFrameSynchronous();
    CancelPendingBeginFrameTask();

    compositor_timing_history_->BeginImplFrameNotExpectedSoon();
    compositor_frame_reporting_controller_->OnStoppedRequestingBeginFrames();
    devtools_instrumentation::NeedsBeginFrameChanged(layer_tree_host_id_,
                                                     false);
    client_->WillNotReceiveBeginFrame();
  }
  return true;
}

void Scheduler::CancelPendingBeginFrameTask() {
  if (pending_begin_frame_args_.IsValid()) {
    TRACE_EVENT_INSTANT("cc", "Scheduler::BeginFrameDropped");
    SendDidNotProduceFrame(pending_begin_frame_args_,
                           FrameSkippedReason::kNoDamage);
    // Make pending begin frame invalid so that we don't accidentally use it.
    pending_begin_frame_args_ = viz::BeginFrameArgs();
  }
  pending_begin_frame_task_.Cancel();
}

void Scheduler::PostPendingBeginFrameTask() {
  bool is_idle = state_machine_->begin_impl_frame_state() ==
                 SchedulerStateMachine::BeginImplFrameState::IDLE;
  bool needs_begin_frames = state_machine_->BeginFrameNeeded();
  // We only post one pending begin frame task at a time, but we update the args
  // whenever we get a new begin frame.
  bool has_pending_begin_frame_args = pending_begin_frame_args_.IsValid();
  bool has_no_pending_begin_frame_task =
      pending_begin_frame_task_.IsCancelled();

  if (is_idle && needs_begin_frames && has_pending_begin_frame_args &&
      has_no_pending_begin_frame_task) {
    pending_begin_frame_task_.Reset(base::BindOnce(
        &Scheduler::HandlePendingBeginFrame, base::Unretained(this)));
    task_runner_->PostTask(FROM_HERE, pending_begin_frame_task_.callback());
  }
}

void Scheduler::OnBeginFrameSourcePausedChanged(bool paused) {
  if (state_machine_->begin_frame_source_paused() == paused) {
    return;
  }
  {
    TRACE_EVENT_INSTANT("cc", "Scheduler::SetBeginFrameSourcePaused", "paused",
                        paused);
    state_machine_->SetBeginFrameSourcePaused(paused);
    client_->DidChangeBeginFrameSourcePaused(paused);
  }
  ProcessScheduledActions();
}

// BeginFrame is the mechanism that tells us that now is a good time to start
// making a frame. Usually this means that user input for the frame is complete.
// If the scheduler is busy, we queue the BeginFrame to be handled later as a
// pending BeginMainFrame.
bool Scheduler::OnBeginFrameDerivedImpl(const viz::BeginFrameArgs& args) {
  // If the begin frame interval is different than last frame and bigger than
  // zero then let |client_| know about the new interval for animations. In
  // theory the interval should always be bigger than zero but the value is
  // provided by APIs outside our control.
  if (args.interval != last_frame_interval_ && args.interval.is_positive()) {
    last_frame_interval_ = args.interval;
    client_->FrameIntervalUpdated(last_frame_interval_);
    // Note that even if the call below ends up throttling BeginMainFrame()
    // calls, args.interval stays at the lower interval. This is done on
    // purpose, as "urgent" updates can happen sooner than the throttled
    // interval.
    state_machine_->FrameIntervalUpdated(last_frame_interval_);
  }

  // TODO(crbug.com/512813200): Audit uses of Dangerous* methods
  if (begin_impl_frame_tracker_.DangerousMethodHasStarted()) {
    const viz::BeginFrameArgs& last_args =
        begin_impl_frame_tracker_.DangerousMethodCurrentOrLast();
    if (args.frame_id.source_id == last_args.frame_id.source_id &&
        args.frame_id.sequence_number <= last_args.frame_id.sequence_number) {
      // We already processed this frame ID (e.g. from an early main frame).
      // Do not call SendDidNotProduceFrame, as that would abort the reporter
      // for the frame we are actively processing.
      return false;
    }
  }
  TRACE_EVENT1("cc,benchmark", "Scheduler::BeginFrame", "args", args.AsValue());

  // Drop the BeginFrame if we don't need one.
  if (!state_machine_->BeginFrameNeeded()) {
    TRACE_EVENT_INSTANT("cc", "Scheduler::BeginFrameDropped");
    // Since we don't use the BeginFrame, we may later receive the same
    // BeginFrame again. Thus, we can't confirm it at this point, even though we
    // don't have any updates right now.
    SendDidNotProduceFrame(args, FrameSkippedReason::kNoDamage);
    return false;
  }

  // Trace this begin frame time through the Chrome stack
  TRACE_EVENT(
      TRACE_DISABLED_BY_DEFAULT("cc.debug.scheduler.frames"),
      "viz::BeginFrameArgs",
      perfetto::Flow::Global(args.frame_time.since_origin().InMicroseconds()));

  if (settings_.using_synchronous_renderer_compositor) {
    BeginImplFrameSynchronous(args);
    return true;
  }

  bool inside_previous_begin_frame =
      state_machine_->begin_impl_frame_state() ==
      SchedulerStateMachine::BeginImplFrameState::INSIDE_BEGIN_FRAME;

  if (inside_process_scheduled_actions_ || inside_previous_begin_frame ||
      pending_begin_frame_args_.IsValid()) {
    // The BFS can send a begin frame while scheduler is processing previous
    // frame, or a MISSED begin frame inside the ProcessScheduledActions loop
    // when AddObserver is called. The BFS (e.g. mojo) may queue up many begin
    // frame calls, but we only want to process the last one. Saving the args,
    // and posting a task achieves that.
    if (pending_begin_frame_args_.IsValid()) {
      TRACE_EVENT_INSTANT("cc", "Scheduler::BeginFrameDropped");
      SendDidNotProduceFrame(pending_begin_frame_args_,
                             FrameSkippedReason::kRecoverLatency);
    }
    pending_begin_frame_args_ = args;
    // ProcessScheduledActions() will post the previous frame's deadline if it
    // hasn't run yet, or post the begin frame task if the previous frame's
    // deadline has already run. If we're already inside
    // ProcessScheduledActions() this call will be a nop and the above will
    // happen at end of the top most call to ProcessScheduledActions().
    ProcessScheduledActions();
  } else {
    // This starts the begin frame immediately, and puts us in the
    // INSIDE_BEGIN_FRAME state, so if the message loop calls a bunch of
    // BeginFrames immediately after this call, they will be posted as a single
    // task, and all but the last BeginFrame will be dropped.
    BeginImplFrameWithDeadline(args);
  }
  return true;
}

void Scheduler::SetVideoNeedsBeginFrames(bool video_needs_begin_frames) {
  state_machine_->SetVideoNeedsBeginFrames(video_needs_begin_frames);
  ProcessScheduledActions();
}

void Scheduler::SetIsScrolling(bool is_scrolling) {
  const bool was_waiting = state_machine_->ShouldWaitForScrollEvent();
  state_machine_->set_is_scrolling(is_scrolling);
  if (was_waiting != state_machine_->ShouldWaitForScrollEvent()) {
    ProcessScheduledActions();
  }
}

void Scheduler::SetWaitingForScrollEvent(bool waiting_for_scroll_event) {
  const bool was_waiting = state_machine_->ShouldWaitForScrollEvent();
  state_machine_->set_waiting_for_scroll_event(waiting_for_scroll_event);
  if (was_waiting != state_machine_->ShouldWaitForScrollEvent()) {
    ProcessScheduledActions();
  }
}

void Scheduler::OnDrawForLayerTreeFrameSink(bool resourceless_software_draw,
                                            bool skip_draw) {
  DCHECK(settings_.using_synchronous_renderer_compositor);
  if (state_machine_->begin_impl_frame_state() ==
      SchedulerStateMachine::BeginImplFrameState::INSIDE_BEGIN_FRAME) {
    DCHECK(needs_finish_frame_for_synchronous_compositor_);
  } else {
    DCHECK_EQ(state_machine_->begin_impl_frame_state(),
              SchedulerStateMachine::BeginImplFrameState::IDLE);
    DCHECK(!needs_finish_frame_for_synchronous_compositor_);
  }
  DCHECK(!begin_impl_frame_deadline_timer_.IsRunning());

  state_machine_->SetResourcelessSoftwareDraw(resourceless_software_draw);
  state_machine_->SetSkipDraw(skip_draw);
  OnBeginImplFrameDeadline();

  // If `OnBeginImplFrameDeadline()` did not finish an active impl frame (i.e.
  // we entered while `IDLE`), transition back to `IDLE` and process actions.
  if (state_machine_->begin_impl_frame_state() !=
      SchedulerStateMachine::BeginImplFrameState::IDLE) {
    state_machine_->OnBeginImplFrameIdle();
    ProcessScheduledActions();
  }
  state_machine_->SetResourcelessSoftwareDraw(false);
  state_machine_->SetSkipDraw(false);
}

// This is separate from BeginImplFrameWithDeadline() because we only want at
// most one outstanding task even if |pending_begin_frame_args_| changes.
void Scheduler::HandlePendingBeginFrame() {
  DCHECK(pending_begin_frame_args_.IsValid());
  viz::BeginFrameArgs args = pending_begin_frame_args_;
  pending_begin_frame_args_ = viz::BeginFrameArgs();
  pending_begin_frame_task_.Cancel();

  BeginImplFrameWithDeadline(args);
}

void Scheduler::BeginImplFrameWithDeadline(const viz::BeginFrameArgs& args) {
  DCHECK(pending_begin_frame_task_.IsCancelled());
  DCHECK(!pending_begin_frame_args_.IsValid());

  DCHECK_EQ(state_machine_->begin_impl_frame_state(),
            SchedulerStateMachine::BeginImplFrameState::IDLE);

  bool main_thread_is_in_high_latency_mode =
      state_machine_->main_thread_missed_last_deadline();
  TRACE_EVENT2("cc,benchmark", "Scheduler::BeginImplFrame", "args",
               args.AsValue(), "main_thread_missed_last_deadline",
               main_thread_is_in_high_latency_mode);
  TRACE_COUNTER1(TRACE_DISABLED_BY_DEFAULT("cc.debug.scheduler"),
                 "MainThreadLatency", main_thread_is_in_high_latency_mode);

  base::TimeTicks now = Now();
  // Discard missed begin frames if they are too late. In full-pipe mode, we
  // ignore BeginFrame deadlines.
  if (!settings_.wait_for_all_pipeline_stages_before_draw &&
      args.type == viz::BeginFrameArgs::MISSED && args.deadline < now) {
    TRACE_EVENT_INSTANT("cc", "Scheduler::MissedBeginFrameDropped");
    skipped_last_frame_missed_exceeded_deadline_ = true;
    SendDidNotProduceFrame(args, FrameSkippedReason::kRecoverLatency);
    // Re-run `ProcessScheduledActions()` in case this dropped a pending
    // BeginFrame that was suppressing a manual BeginFrame (e.g. for a
    // ViewTransition snapshot `kSave` frame).
    ProcessScheduledActions();
    return;
  }
  skipped_last_frame_missed_exceeded_deadline_ = false;

  viz::BeginFrameArgs adjusted_args = args;
  adjusted_args.deadline -= compositor_timing_history_->DrawDurationEstimate();
  adjusted_args.deadline -= kDeadlineFudgeFactor;

  // TODO(khushalsagar): We need to consider the deadline fudge factor here to
  // match the deadline used in BeginImplFrameDeadlineMode::REGULAR mode
  // (used in the case where the impl thread needs to redraw). In the case where
  // main_frame_to_active is fast, we should consider using
  // BeginImplFrameDeadlineMode::LATE instead to avoid putting the main
  // thread in high latency mode. See crbug.com/753146.
  base::TimeDelta bmf_to_activate_threshold =
      adjusted_args.interval -
      compositor_timing_history_->DrawDurationEstimate() - kDeadlineFudgeFactor;

  base::TimeDelta bmf_to_activate_estimate_critical =
      compositor_timing_history_
          ->BeginMainFrameQueueToActivateCriticalEstimate();
  state_machine_->SetCriticalBeginMainFrameToActivateIsFast(
      bmf_to_activate_estimate_critical < bmf_to_activate_threshold);

  // Update the BeginMainFrame args now that we know whether the main
  // thread will be on the critical path or not.
  begin_main_frame_args_ = adjusted_args;
  begin_main_frame_args_.on_critical_path = !ImplLatencyTakesPriority();

  // If we expect the main thread to respond within this frame, defer the
  // invalidation to merge it with the incoming main frame. Even if the response
  // is delayed such that the raster can not be completed within this frame's
  // draw, its better to delay the invalidation than blocking the pipeline with
  // an extra pending tree update to be flushed.
  base::TimeDelta time_since_main_frame_sent;
  if (compositor_timing_history_->begin_main_frame_sent_time() !=
      base::TimeTicks()) {
    time_since_main_frame_sent =
        now - compositor_timing_history_->begin_main_frame_sent_time();
  }
  base::TimeDelta bmf_sent_to_ready_to_commit_estimate;
  if (begin_main_frame_args_.on_critical_path) {
    bmf_sent_to_ready_to_commit_estimate =
        compositor_timing_history_
            ->BeginMainFrameStartToReadyToCommitCriticalEstimate();
  } else {
    bmf_sent_to_ready_to_commit_estimate =
        compositor_timing_history_
            ->BeginMainFrameStartToReadyToCommitNotCriticalEstimate();
  }

  bool main_thread_response_expected_soon;
  // Allow the main thread to delay N impl frame before we decide to give up
  // and create a pending tree instead.
  bmf_to_activate_threshold +=
      args.interval * settings_.delay_impl_invalidation_frames;
  if (time_since_main_frame_sent > bmf_to_activate_threshold) {
    // If the response to a main frame is pending past the desired duration
    // then proactively assume that the main thread is slow instead of late
    // correction through the frame history.
    main_thread_response_expected_soon = false;
  } else {
    main_thread_response_expected_soon =
        bmf_sent_to_ready_to_commit_estimate - time_since_main_frame_sent <
        bmf_to_activate_threshold;
  }
  state_machine_->set_should_defer_invalidation_for_fast_main_frame(
      main_thread_response_expected_soon);

  BeginImplFrame(adjusted_args, now);
}

void Scheduler::BeginImplFrameSynchronous(const viz::BeginFrameArgs& args) {
  // Finish the previous frame (if needed) before starting a new one.
  FinishImplFrameSynchronous();

  TRACE_EVENT1("cc,benchmark", "Scheduler::BeginImplFrame", "args",
               args.AsValue());
  // The main thread currently can't commit before we draw with the
  // synchronous compositor, so never consider the BeginMainFrame fast.
  state_machine_->SetCriticalBeginMainFrameToActivateIsFast(false);
  begin_main_frame_args_ = args;
  begin_main_frame_args_.on_critical_path = !ImplLatencyTakesPriority();

  viz::BeginFrameArgs adjusted_args = args;
  adjusted_args.deadline -= compositor_timing_history_->DrawDurationEstimate();
  adjusted_args.deadline -= kDeadlineFudgeFactor;

  BeginImplFrame(adjusted_args, Now());
  compositor_timing_history_->WillFinishImplFrame(
      state_machine_->needs_redraw());
  bool waiting_for_main =
      !(deadline_mode_ ==
            SchedulerStateMachine::BeginImplFrameDeadlineMode::IMMEDIATE ||
        deadline_mode_ ==
            SchedulerStateMachine::BeginImplFrameDeadlineMode::WAIT_FOR_SCROLL);
  compositor_frame_reporting_controller_->OnFinishImplFrame(
      adjusted_args.frame_id, waiting_for_main);
  // Delay the call to |FinishFrame()| if a draw is anticipated, so that it is
  // called after the draw happens (in |OnDrawForLayerTreeFrameSink()|).
  needs_finish_frame_for_synchronous_compositor_ = true;
  if (!state_machine_->did_invalidate_layer_tree_frame_sink()) {
    // If there was no invalidation, then finish the frame immediately.
    FinishImplFrameSynchronous();
  }
}

void Scheduler::FinishImplFrame() {
  TRACE_EVENT0("cc", __PRETTY_FUNCTION__);
  DCHECK(!needs_finish_frame_for_synchronous_compositor_);
  state_machine_->OnBeginImplFrameIdle();

  // Send ack before calling ProcessScheduledActions() because it might send an
  // ack for any pending begin frame if we are going idle after this. This
  // ensures that the acks are sent in order.
  if (!state_machine_->did_submit_in_last_frame()) {
    bool has_pending_tree = state_machine_->has_pending_tree();
    bool is_waiting_on_main = state_machine_->begin_main_frame_state() !=
                              SchedulerStateMachine::BeginMainFrameState::IDLE;
    bool is_draw_throttled =
        state_machine_->needs_redraw() && state_machine_->IsDrawThrottled();
    TRACE_EVENT2("cc", "DidNotSubmitInLastFrame", "has_pending_tree",
                 has_pending_tree, "is_waiting_on_main", is_waiting_on_main);

    FrameSkippedReason reason = FrameSkippedReason::kNoDamage;

    if (is_waiting_on_main || has_pending_tree)
      reason = FrameSkippedReason::kWaitingOnMain;
    else if (is_draw_throttled)
      reason = FrameSkippedReason::kDrawThrottled;

    SendDidNotProduceFrame(begin_impl_frame_tracker_.Current(), reason);

    // If the current finished impl frame is not the last activated frame, but
    // the last activated frame has succeeded draw, it means that the drawn
    // frame would not be submitted and is causing no visible damage.
    if (begin_impl_frame_tracker_.Current().frame_id !=
            last_activate_origin_frame_args_.frame_id &&
        state_machine_->draw_succeeded_in_last_frame()) {
      compositor_frame_reporting_controller_->DidNotProduceFrame(
          last_activate_origin_frame_args_.frame_id,
          FrameSkippedReason::kNoDamage);
    }
  }

  begin_impl_frame_tracker_.Finish();

  ProcessScheduledActions();
  DCHECK(!inside_scheduled_action_);
  {
    base::AutoReset<bool> mark_inside(&inside_scheduled_action_, true);
    client_->DidFinishImplFrame(last_activate_origin_frame_args());
  }

  if (begin_frame_source_) {
    begin_frame_source_->DidFinishFrame(
        this, viz::DisplaySchedulerDrawResult::kUnknown);
  }
}

void Scheduler::SendDidNotProduceFrame(const viz::BeginFrameArgs& args,
                                       FrameSkippedReason reason) {
  TRACE_EVENT1("cc", __PRETTY_FUNCTION__, "reason", reason);
  if (last_begin_frame_ack_.frame_id == args.frame_id)
    return;
  last_begin_frame_ack_ = viz::BeginFrameAck(args, false /* has_damage */);
  client_->DidNotProduceFrame(last_begin_frame_ack_, reason);
  compositor_frame_reporting_controller_->DidNotProduceFrame(args.frame_id,
                                                             reason);
}

// BeginImplFrame starts a compositor frame that will wait up until a deadline
// for a BeginMainFrame+activation to complete before it times out and draws
// any asynchronous animation and scroll/pinch updates.
void Scheduler::BeginImplFrame(const viz::BeginFrameArgs& args,
                               base::TimeTicks now) {
  DCHECK_EQ(state_machine_->begin_impl_frame_state(),
            SchedulerStateMachine::BeginImplFrameState::IDLE);
  DCHECK(!begin_impl_frame_deadline_timer_.IsRunning());
  DCHECK(state_machine_->HasInitializedLayerTreeFrameSink());

  {
    DCHECK(!inside_scheduled_action_);
    base::AutoReset<bool> mark_inside(&inside_scheduled_action_, true);

    begin_impl_frame_tracker_.Start(args);
    state_machine_->OnBeginImplFrame(args);
    compositor_frame_reporting_controller_->WillBeginImplFrame(
        args, state_machine_->ShouldThrottleSendBeginMainFrame());
    bool has_damage =
        client_->WillBeginImplFrame(begin_impl_frame_tracker_.Current());

    if (!has_damage)
      state_machine_->AbortDraw();
  }

  ProcessScheduledActions();
}

void Scheduler::ScheduleBeginImplFrameDeadline() {
  using DeadlineMode = SchedulerStateMachine::BeginImplFrameDeadlineMode;
  deadline_mode_ = state_machine_->CurrentBeginImplFrameDeadlineMode();

  base::TimeTicks new_deadline;
  switch (deadline_mode_) {
    case DeadlineMode::NONE:
      // NONE is returned when deadlines aren't used (synchronous compositor),
      // or when outside a begin frame. In either case deadline task shouldn't
      // be posted or should be cancelled already.
      DCHECK(!begin_impl_frame_deadline_timer_.IsRunning());
      return;
    case DeadlineMode::BLOCKED: {
      // TODO(sunnyps): Posting the deadline for pending begin frame is required
      // for browser compositor (commit_to_active_tree) to make progress in some
      // cases. Change browser compositor deadline to LATE in state machine to
      // fix this.
      //
      // TODO(sunnyps): Full pipeline mode should always go from blocking
      // deadline to triggering deadline immediately, but DCHECKing for this
      // causes layout test failures.
      bool has_pending_begin_frame = pending_begin_frame_args_.IsValid();
      if (has_pending_begin_frame) {
        new_deadline = base::TimeTicks();
        break;
      } else {
        begin_impl_frame_deadline_timer_.Stop();
        return;
      }
    }
    case DeadlineMode::LATE: {
      // We are waiting for a commit without needing active tree draw or we
      // have nothing to do.
      new_deadline = begin_impl_frame_tracker_.Current().frame_time +
                     begin_impl_frame_tracker_.Current().interval;
      // Send early DidNotProduceFrame if we don't expect to produce a frame
      // soon so that display scheduler doesn't wait unnecessarily.
      // Note: This will only send one DidNotProduceFrame ack per begin frame.
      if (!state_machine_->NewActiveTreeLikely()) {
        SendDidNotProduceFrame(begin_impl_frame_tracker_.Current(),
                               FrameSkippedReason::kNoDamage);
      }
      break;
    }
    case DeadlineMode::REGULAR:
      // We are animating the active tree but we're also waiting for commit.
      new_deadline = begin_impl_frame_tracker_.Current().deadline;
      break;
    case DeadlineMode::IMMEDIATE:
      // Avoid using Now() for immediate deadlines because it's expensive, and
      // this method is called in every ProcessScheduledActions() call. Using
      // base::TimeTicks() achieves the same result.
      new_deadline = base::TimeTicks();
      break;
    case DeadlineMode::WAIT_FOR_SCROLL:
      new_deadline = begin_impl_frame_tracker_.Current().frame_time +
                     begin_impl_frame_tracker_.Current().interval *
                         settings_.scroll_deadline_ratio;
      break;
  }

  // Post deadline task only if we didn't have one already or something caused
  // us to change the deadline.
  bool has_no_deadline_task = !begin_impl_frame_deadline_timer_.IsRunning();
  if (has_no_deadline_task || new_deadline != deadline_) {
    TRACE_EVENT2("cc", "Scheduler::ScheduleBeginImplFrameDeadline",
                 "new deadline", new_deadline, "deadline mode",
                 SchedulerStateMachine::BeginImplFrameDeadlineModeToString(
                     deadline_mode_));
    deadline_ = new_deadline;
    if (base::ShouldRecordSubsampledMetric(0.001)) {
      UMA_HISTOGRAM_ENUMERATION("Compositing.Scheduler.DeadlineMode",
                                deadline_mode_);
    }
    static const unsigned char* debug_tracing_enabled =
        TRACE_EVENT_API_GET_CATEGORY_GROUP_ENABLED(
            TRACE_DISABLED_BY_DEFAULT("cc.debug.scheduler"));
    if (debug_tracing_enabled)
      deadline_scheduled_at_ = Now();
    begin_impl_frame_deadline_timer_.Stop();
    begin_impl_frame_deadline_timer_.Start(
        FROM_HERE, deadline_,
        base::BindOnce(&Scheduler::OnBeginImplFrameDeadline,
                       base::Unretained(this)),
        base::subtle::DelayPolicy::kPrecise);
  }
}

void Scheduler::OnBeginImplFrameDeadline() {
  {
    TRACE_EVENT0("cc,benchmark", "Scheduler::OnBeginImplFrameDeadline");
    begin_impl_frame_deadline_timer_.Stop();
    // We split the deadline actions up into two phases so the state machine
    // has a chance to trigger actions that should occur during and after
    // the deadline separately. For example:
    // * Sending the BeginMainFrame will not occur after the deadline in
    //     order to wait for more user-input before starting the next commit.
    // * Creating a new OutputSurface will not occur during the deadline in
    //     order to allow the state machine to "settle" first.
    if (!settings_.using_synchronous_renderer_compositor) {
      compositor_timing_history_->WillFinishImplFrame(
          state_machine_->needs_redraw());
      bool waiting_for_main =
          !(deadline_mode_ ==
                SchedulerStateMachine::BeginImplFrameDeadlineMode::IMMEDIATE ||
            deadline_mode_ == SchedulerStateMachine::
                                  BeginImplFrameDeadlineMode::WAIT_FOR_SCROLL);
      compositor_frame_reporting_controller_->OnFinishImplFrame(
          begin_main_frame_args_.frame_id, waiting_for_main);
    }

    state_machine_->OnBeginImplFrameDeadline();
    client_->OnBeginImplFrameDeadline();
  }
  ProcessScheduledActions();

  if (settings_.using_synchronous_renderer_compositor)
    FinishImplFrameSynchronous();
  else
    FinishImplFrame();
}

void Scheduler::FinishImplFrameSynchronous() {
  DCHECK(settings_.using_synchronous_renderer_compositor);
  if (needs_finish_frame_for_synchronous_compositor_) {
    needs_finish_frame_for_synchronous_compositor_ = false;
    FinishImplFrame();
  }
}

void Scheduler::DrawIfPossible() {
  DCHECK(!inside_scheduled_action_);
  base::AutoReset<bool> mark_inside(&inside_scheduled_action_, true);
  compositor_timing_history_->WillDraw();
  state_machine_->WillDraw();
  DrawResult result = client_->ScheduledActionDrawIfPossible();
  state_machine_->DidDraw(result);
  compositor_timing_history_->DidDraw();
}

void Scheduler::DrawForced() {
  DCHECK(!inside_scheduled_action_);
  base::AutoReset<bool> mark_inside(&inside_scheduled_action_, true);
  bool drawing_with_new_active_tree =
      state_machine_->active_tree_needs_first_draw() &&
      !state_machine_->previous_pending_tree_was_impl_side();
  if (drawing_with_new_active_tree) {
    TRACE_EVENT(
        "viz,benchmark", "Graphics.Pipeline.DrawForced",
        perfetto::Flow::Global(last_activate_origin_frame_args().trace_id),
        "trace_id", last_activate_origin_frame_args().trace_id);
  }
  compositor_timing_history_->WillDraw();
  state_machine_->WillDraw();
  DrawResult result = client_->ScheduledActionDrawForced();
  state_machine_->DidDraw(result);
  compositor_timing_history_->DidDraw();
}

void Scheduler::SetDeferBeginMainFrame(bool defer_begin_main_frame) {
  {
    TRACE_EVENT1("cc", "Scheduler::SetDeferBeginMainFrame",
                 "defer_begin_main_frame", defer_begin_main_frame);
    state_machine_->SetDeferBeginMainFrame(defer_begin_main_frame);
  }
  ProcessScheduledActions();
}

void Scheduler::SetPauseRendering(bool pause_rendering) {
  {
    TRACE_EVENT1("cc", "Scheduler::SetPauseRendering", "pause_rendering",
                 pause_rendering);
    state_machine_->SetPauseRendering(pause_rendering);
  }
  ProcessScheduledActions();
}

void Scheduler::ProcessScheduledActions() {
  // Do not perform actions during compositor shutdown.
  if (stopped_)
    return;

  // We do not allow ProcessScheduledActions to be recursive.
  // The top-level call will iteratively execute the next action for us anyway.
  if (inside_process_scheduled_actions_ || inside_scheduled_action_)
    return;

  base::AutoReset<bool> mark_inside(&inside_process_scheduled_actions_, true);

  SchedulerStateMachine::Action action;
  bool reprocess = false;
  do {
    reprocess = false;
    action = state_machine_->NextAction();
    TRACE_EVENT(TRACE_DISABLED_BY_DEFAULT("cc.debug.scheduler"),
                "SchedulerStateMachine", [this](perfetto::EventContext ctx) {
                  this->AsProtozeroInto(
                      ctx,
                      ctx.event<perfetto::protos::pbzero::ChromeTrackEvent>()
                          ->set_cc_scheduler_state());
                });
    base::AutoReset<SchedulerStateMachine::Action> mark_inside_action(
        &inside_action_, action);
    switch (action) {
      case SchedulerStateMachine::Action::NONE:
        break;
      case SchedulerStateMachine::Action::SEND_BEGIN_MAIN_FRAME:
        compositor_timing_history_->WillBeginMainFrame(begin_main_frame_args_);
        compositor_frame_reporting_controller_->WillBeginMainFrame(
            begin_main_frame_args_);
        state_machine_->WillSendBeginMainFrame();
        client_->ScheduledActionSendBeginMainFrame(begin_main_frame_args_);
        last_dispatched_begin_main_frame_args_ = begin_main_frame_args_;
        break;
      case SchedulerStateMachine::Action::COMMIT:
        state_machine_->WillCommit(/*commit_had_no_updates=*/false);
        compositor_timing_history_->WillCommit();
        compositor_frame_reporting_controller_->WillCommit();
        client_->ScheduledActionCommit();
        compositor_timing_history_->DidCommit();
        compositor_frame_reporting_controller_->DidCommit();
        state_machine_->DidCommit();
        last_commit_origin_frame_args_ = next_commit_origin_frame_args_;
        break;
      case SchedulerStateMachine::Action::POST_COMMIT:
        client_->ScheduledActionPostCommit();
        state_machine_->DidPostCommit();
        break;
      case SchedulerStateMachine::Action::ACTIVATE_SYNC_TREE:
        compositor_timing_history_->WillActivate();
        compositor_frame_reporting_controller_->WillActivate();
        state_machine_->WillActivate();
        client_->ScheduledActionActivateSyncTree();
        compositor_timing_history_->DidActivate();
        compositor_frame_reporting_controller_->DidActivate();
        last_activate_origin_frame_args_ = last_commit_origin_frame_args_;
        break;
      case SchedulerStateMachine::Action::PERFORM_IMPL_SIDE_INVALIDATION:
        state_machine_->WillPerformImplSideInvalidation();
        compositor_timing_history_->WillInvalidateOnImplSide();
        compositor_frame_reporting_controller_->WillInvalidateOnImplSide();
        client_->ScheduledActionPerformImplSideInvalidation();
        break;
      case SchedulerStateMachine::Action::DRAW_IF_POSSIBLE:
        DrawIfPossible();
        break;
      case SchedulerStateMachine::Action::DRAW_FORCED:
        DrawForced();
        break;
      case SchedulerStateMachine::Action::DRAW_ABORT:
        // No action is actually performed, but this allows the state machine to
        // drain the pipeline without actually drawing.
        state_machine_->AbortDraw();
        break;
      case SchedulerStateMachine::Action::BEGIN_LAYER_TREE_FRAME_SINK_CREATION:
        state_machine_->WillBeginLayerTreeFrameSinkCreation();
        client_->ScheduledActionBeginLayerTreeFrameSinkCreation();
        break;
      case SchedulerStateMachine::Action::PREPARE_TILES:
        state_machine_->WillPrepareTiles();
        client_->ScheduledActionPrepareTiles();
        break;
      case SchedulerStateMachine::Action::INVALIDATE_LAYER_TREE_FRAME_SINK:
        state_machine_->WillInvalidateLayerTreeFrameSink();
        client_->ScheduledActionInvalidateLayerTreeFrameSink(
            state_machine_->RedrawPending());
        break;
    }

    // Subscribe/unsubscribe before issuing a snapshot-save manual BeginFrame or
    // posting a pending BeginFrame task. `AddObserver()` can synchronously
    // deliver `OnBeginFrameSourcePausedChanged()` (which may trigger actions
    // such as `ACTIVATE_SYNC_TREE` / `DRAW_ABORT`) or replay a `MISSED`
    // BeginFrame into `pending_begin_frame_args_`.
    //
    // Re-running terminates because `AddObserver()` only updates paused state
    // or replays a single `MISSED` BeginFrame (which may drain actions and
    // lead to at most one unsubscribe), and `RemoveObserver()` does not
    // re-enable begin frames.
    if (action == SchedulerStateMachine::Action::NONE) {
      if (StartOrStopBeginFrames()) {
        reprocess = state_machine_->NextAction() !=
                        SchedulerStateMachine::Action::NONE ||
                    state_machine_->ShouldSubscribeToBeginFrames() !=
                        observing_begin_frame_source_;
      }
    }
  } while (action != SchedulerStateMachine::Action::NONE || reprocess);

  MaybeIssueBeginFrameForSnapshotSave();

  ScheduleBeginImplFrameDeadline();

  PostPendingBeginFrameTask();
}

// If the cross-document ViewTransition `kSave` tree activates after the
// `BeginImplFrame` deadline has already passed (e.g. in high-latency mode
// where `DeadlineMode::IMMEDIATE` already drew the previous active tree, or
// when `pending_tree_` finishes rasterization while `IDLE`), the scheduler is
// in `BeginImplFrameState::IDLE` with a `kSave` frame ready to draw.
//
// Because `POST_COMMIT` already released the navigation in the browser, Viz
// may pause the external `BeginFrameSource` or the browser may tear down the
// `LayerTreeFrameSink` (e.g. for BFCache) before the next vsync `BeginFrame`
// arrives. Issue a manual `BeginFrame` so that `PostPendingBeginFrameTask()`
// immediately enters a `BeginImplFrame` and submits the `kSave`
// CompositorFrame without waiting for Viz.
void Scheduler::MaybeIssueBeginFrameForSnapshotSave() {
  if (settings_.using_synchronous_renderer_compositor ||
      pending_begin_frame_args_.IsValid() ||
      !state_machine_->ShouldIssueBeginFrameForSnapshotSave()) {
    return;
  }

  // Use the frame time of the latest BeginFrame that the scheduler knows about
  // and do not move it forward: a BeginFrame from the source that is already
  // in flight must not be older than this one, and impl-side animations do not
  // advance until the `kSave` frame is drawn (or dropped).
  const viz::BeginFrameArgs latest = LatestKnownBeginFrameArgs();
  const base::TimeTicks now = Now();
  const base::TimeDelta interval =
      latest.IsValid() && latest.interval.is_positive()
          ? latest.interval
          : viz::BeginFrameArgs::DefaultInterval();
  const base::TimeTicks frame_time = latest.IsValid() ? latest.frame_time : now;
  TRACE_EVENT_INSTANT("cc", "Scheduler::IssueBeginFrameForSnapshotSave");
  OnBeginFrame(viz::BeginFrameArgs::Create(
      BEGINFRAME_FROM_HERE, viz::BeginFrameArgs::kManualSourceId,
      NextManualSequenceNumber(viz::BeginFrameArgs::kStartingFrameNumber),
      frame_time, now + interval, interval, viz::BeginFrameArgs::NORMAL));
}

void Scheduler::AsProtozeroInto(
    perfetto::EventContext& ctx,
    perfetto::protos::pbzero::ChromeCompositorSchedulerStateV2* state) const {
  base::TimeTicks now = Now();

  state_machine_->AsProtozeroInto(state->set_state_machine());

  state->set_observing_begin_frame_source(observing_begin_frame_source_);
  state->set_begin_impl_frame_deadline_task(
      begin_impl_frame_deadline_timer_.IsRunning());
  state->set_pending_begin_frame_task(!pending_begin_frame_task_.IsCancelled());
  state->set_skipped_last_frame_missed_exceeded_deadline(
      skipped_last_frame_missed_exceeded_deadline_);
  state->set_inside_action(
      SchedulerStateMachine::ActionToProtozeroEnum(inside_action_));
  state->set_deadline_mode(
      SchedulerStateMachine::BeginImplFrameDeadlineModeToProtozeroEnum(
          deadline_mode_));

  state->set_deadline_us(deadline_.since_origin().InMicroseconds());
  state->set_deadline_scheduled_at_us(
      deadline_scheduled_at_.since_origin().InMicroseconds());

  state->set_now_us(Now().since_origin().InMicroseconds());
  state->set_now_to_deadline_delta_us((deadline_ - Now()).InMicroseconds());
  state->set_now_to_deadline_scheduled_at_delta_us(
      (deadline_scheduled_at_ - Now()).InMicroseconds());

  begin_impl_frame_tracker_.AsProtozeroInto(ctx, now,
                                            state->set_begin_impl_frame_args());

  BeginFrameObserverBase::AsProtozeroInto(
      ctx, state->set_begin_frame_observer_state());

  if (begin_frame_source_) {
    begin_frame_source_->AsProtozeroInto(ctx,
                                         state->set_begin_frame_source_state());
  }
}

void Scheduler::UpdateCompositorTimingHistoryRecordingEnabled() {
  compositor_timing_history_->SetRecordingEnabled(
      state_machine_->HasInitializedLayerTreeFrameSink() &&
      state_machine_->visible());
}

size_t Scheduler::CommitDurationSampleCountForTesting() const {
  return compositor_timing_history_
      ->CommitDurationSampleCountForTesting();  // IN-TEST
}

viz::BeginFrameAck Scheduler::CurrentBeginFrameAckForActiveTree() const {
  return viz::BeginFrameAck(begin_main_frame_args_, true);
}

void Scheduler::ClearHistory() {
  // Ensure we reset decisions based on history from the previous navigation.
  compositor_timing_history_->ClearHistory();
  ProcessScheduledActions();
}


void Scheduler::SetRequestHighFramerate(bool flag) {
  TRACE_EVENT("blink", __PRETTY_FUNCTION__);
  const base::TimeDelta old_interval =
      state_machine_->MainFrameThrottledInterval();
  state_machine_->SetRequestHighFramerate(flag);
  if (old_interval != state_machine_->MainFrameThrottledInterval()) {
    ProcessScheduledActions();
  }
}

void Scheduler::SetViewTransitionSnapshotCapturing(bool capturing) {
  if (state_machine_->view_transition_snapshot_state().IsCapturing() ==
      capturing) {
    return;
  }
  state_machine_->SetViewTransitionSnapshotCapturing(capturing);
  ProcessScheduledActions();
}

}  // namespace cc
