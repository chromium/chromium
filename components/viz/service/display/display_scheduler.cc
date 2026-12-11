// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/viz/service/display/display_scheduler.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "base/feature_list.h"
#include "base/memory/raw_ptr.h"
#include "base/notimplemented.h"
#include "base/task/delay_policy.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/default_tick_clock.h"
#include "base/time/time.h"
#include "base/trace_event/trace_event.h"
#include "components/viz/common/features.h"
#include "components/viz/common/frame_sinks/begin_frame_args.h"
#include "components/viz/common/frame_sinks/begin_frame_source.h"
#include "components/viz/service/display/display_damage_tracker.h"
#include "components/viz/service/display/frame_deadline_decider.h"
#include "components/viz/service/performance_hint/hint_session.h"
#include "third_party/perfetto/include/perfetto/tracing/track.h"
#include "ui/gfx/presentation_feedback.h"

namespace viz {

namespace {

base::TimeDelta ComputeAdpfTarget(const BeginFrameArgs& args) {
  if (!args.possible_deadlines.empty()) {
    const size_t deadline_index =
        FrameDeadlineDecider::GetPlatformPreferredDeadlineIndex(
            args.possible_deadlines, args.interval,
            args.vsync_subsampling_factor);
    const auto& deadline =
        args.possible_deadlines.GetDeadlineByIndex(deadline_index);
    // Arbitrarily use 75% of the deadline for CPU work.
    return deadline.latch_delta * 3 / 4;
  }
  return base::Milliseconds(12);
}

bool AdpfCanUseSetThreads() {
#if BUILDFLAG(IS_ANDROID)
  return android_get_device_api_level() >= __ANDROID_API_U__;
#else
  return false;
#endif
}

}  // namespace

DisplayScheduler::BeginFrameObserver::BeginFrameObserver(
    DisplayScheduler& scheduler)
    : scheduler_(scheduler) {
  // The DisplayScheduler handles animate_only BeginFrames as if they were
  // normal BeginFrames: Clients won't commit a CompositorFrame but will still
  // acknowledge when they have completed the BeginFrame via BeginFrameAcks
  // and the DisplayScheduler will still indicate when all clients have
  // finished via DisplayObserver::OnDisplayDidFinishFrame.
  wants_animate_only_begin_frames_ = true;
}

DisplayScheduler::BeginFrameObserver::~BeginFrameObserver() = default;

void DisplayScheduler::BeginFrameObserver::OnBeginFrameSourcePausedChanged(
    bool paused) {
  // TODO(crbug.com/40663506): DisplayScheduler doesn't handle
  // BeginFrameSource pause but it can happen on WebXR.
  if (paused) {
    NOTIMPLEMENTED();
  }
}

bool DisplayScheduler::BeginFrameObserver::OnBeginFrameDerivedImpl(
    const BeginFrameArgs& args) {
  return true;
}

DisplayScheduler::DisplayScheduler(BeginFrameSource* begin_frame_source,
                                   base::SingleThreadTaskRunner* task_runner,
                                   PendingSwapParams pending_swap_params,
                                   HintSessionFactory* hint_session_factory,
                                   bool wait_for_all_surfaces_before_draw)
    : begin_frame_observer_(*this),
      begin_frame_source_(begin_frame_source),
      task_runner_(task_runner),
      last_undrawn_begin_frame_args_(std::nullopt),
      visible_(false),
      output_surface_lost_(false),
      inside_begin_frame_deadline_interval_(false),
      needs_draw_(false),
      has_pending_surfaces_(false),
      next_swap_id_(1),
      pending_swaps_(0),
      pending_swap_params_(std::move(pending_swap_params)),
      wait_for_all_surfaces_before_draw_(wait_for_all_surfaces_before_draw),
      allow_multiple_swaps_per_vsync_(
          base::FeatureList::IsEnabled(features::kAllowMultipleSwapsPerVsync)),
#if BUILDFLAG(IS_ANDROID)
      use_platform_preferred_deadlines_(!base::FeatureList::IsEnabled(
          features::kUseAndroidCustomFrameDeadlines)),
#endif
      observing_begin_frame_source_(false),
      hint_session_factory_(hint_session_factory),
      tick_clock_(base::DefaultTickClock::GetInstance()),
      decider_(use_platform_preferred_deadlines_) {
  begin_frame_source_->SetSchedulerClient(this);
  begin_frame_deadline_timer_.SetTaskRunner(task_runner);
  begin_frame_deadline_closure_ = base::BindRepeating(
      &DisplayScheduler::OnBeginFrameDeadline, weak_ptr_factory_.GetWeakPtr());
  if (hint_session_factory_) {
    wake_up_subscription_ =
        hint_session_factory_->AddWakeUpCallback(base::BindRepeating(
            &DisplayScheduler::OnAdpfWakeUp, weak_ptr_factory_.GetWeakPtr()));
  }
}

DisplayScheduler::~DisplayScheduler() {
  begin_frame_source_->SetSchedulerClient(nullptr);
  // It is possible for DisplayScheduler to be destroyed while there's an
  // in-flight swap. So always mark the gpu as not busy during destruction.
  begin_frame_source_->SetIsGpuBusy(false);
  StopObservingBeginFrames();
}

void DisplayScheduler::SetTickClockForTesting(  // IN-TEST
    const base::TickClock* tick_clock) {
  tick_clock_ = tick_clock;
  decider_.SetTickClockForTesting(tick_clock_);  // IN-TEST
}

base::TimeTicks DisplayScheduler::NowTicks() const {
  return tick_clock_->NowTicks();
}

void DisplayScheduler::SetDamageTracker(DisplayDamageTracker* damage_tracker) {
  DisplaySchedulerBase::SetDamageTracker(damage_tracker);
  damage_tracker->SetDisplayBeginFrameSourceId(
      begin_frame_source_->source_id());
}

void DisplayScheduler::SetVisible(bool visible) {
  if (visible_ == visible) {
    return;
  }

  visible_ = visible;
  if (visible_) {
    // Reset any stale passive-video relaxation so the first frame back in the
    // foreground uses the normal interactive target duration.
    SetPassiveVideoInterval(std::nullopt);
  } else {
    last_undrawn_begin_frame_args_ = std::nullopt;
    swap_for_previous_frame_task_.Cancel();
    if (damage_tracker_) {
      damage_tracker_->ClearLowLatencyDamage();
    }
    decider_.OnDisplayInvisible();
  }
  // If going invisible, we'll stop observing begin frames once we try
  // to draw and fail.
  MaybeStartObservingBeginFrames();
  ScheduleBeginFrameDeadline();
}

void DisplayScheduler::OnRootFrameMissing(bool missing) {
  MaybeStartObservingBeginFrames();
  ScheduleBeginFrameDeadline();
}

void DisplayScheduler::OnDisplayDamaged(SurfaceId surface_id,
                                        BeginFrameId frame_id) {
  needs_draw_ = true;

  if (allow_multiple_swaps_per_vsync_ && CanDrawForPreviousFrame(frame_id)) {
    // Post the swap task before`MaybeStartObservingBeginFrames() so that if
    // re-adding the BeginFrameObserver triggers a `MISSED` BeginFrame, the
    // previous frame swap task is queued ahead of `missed_begin_frame_task_`.
    if (swap_for_previous_frame_task_.IsCancelled()) {
      swap_for_previous_frame_task_.Reset(
          base::BindOnce(&DisplayScheduler::AttemptSwapForPreviousFrame,
                         base::Unretained(this)));
      task_runner_->PostTask(FROM_HERE,
                             swap_for_previous_frame_task_.callback());
    }
  }

  MaybeStartObservingBeginFrames();
  UpdateHasPendingSurfaces();
  ScheduleBeginFrameDeadline();
}

void DisplayScheduler::OnPendingSurfacesChanged() {
  if (UpdateHasPendingSurfaces())
    ScheduleBeginFrameDeadline();
}

base::TimeDelta DisplayScheduler::GetDeadlineOffset(
    base::TimeDelta interval) const {
  return BeginFrameArgs::DefaultEstimatedDisplayDrawTime(interval);
}

// This is used to force an immediate swap before a resize.
void DisplayScheduler::ForceImmediateSwapIfPossible() {
  TRACE_EVENT0("viz", "DisplayScheduler::ForceImmediateSwapIfPossible");
  bool in_begin = inside_begin_frame_deadline_interval_;
  bool did_draw = AttemptDrawAndSwap(current_begin_frame_args_);
  if (in_begin) {
    const DisplaySchedulerDrawResult result =
        did_draw ? DisplaySchedulerDrawResult::kDrawn
                 : DisplaySchedulerDrawResult::kDidNotDraw;
    DidFinishFrame(current_begin_frame_args_.frame_id, result);
  }
}

bool DisplayScheduler::UpdateHasPendingSurfaces() {
  // If we're not currently inside a deadline interval, we will call
  // UpdateHasPendingSurfaces() again during OnBeginFrameImpl().
  if (!inside_begin_frame_deadline_interval_ || !client_)
    return false;

  bool old_value = has_pending_surfaces_;
  has_pending_surfaces_ =
      damage_tracker_->HasPendingSurfaces(current_begin_frame_args_);
  return has_pending_surfaces_ != old_value;
}

void DisplayScheduler::OutputSurfaceLost() {
  TRACE_EVENT0("viz", "DisplayScheduler::OutputSurfaceLost");
  output_surface_lost_ = true;
  ScheduleBeginFrameDeadline();
}

void DisplayScheduler::MaybeCreateHintSession(
    base::flat_set<base::PlatformThreadId> thread_ids,
    base::flat_set<base::PlatformThreadId> excluded_renderer_main_thread_ids) {
  if (!hint_session_factory_)
    return;

  excluded_renderer_main_thread_ids_ =
      std::move(excluded_renderer_main_thread_ids);

  // Use SetThreads whenever possible - it's cheaper than recreating the
  // session.
  if (hint_session_ && current_thread_ids_ != thread_ids &&
      AdpfCanUseSetThreads()) {
    current_thread_ids_ = std::move(thread_ids);
    hint_session_->SetThreads(
        hint_session_factory_->GetSessionThreadIds(current_thread_ids_));
    return;
  }
  // If SetThreads cannot be used, (re)create the ADPF session - this is a
  // more expensive operation.
  if ((!create_session_for_current_thread_ids_failed_ && !hint_session_) ||
      current_thread_ids_ != thread_ids) {
    hint_session_.reset();
    current_thread_ids_ = std::move(thread_ids);
    hint_session_ = hint_session_factory_->CreateSession(
        current_thread_ids_, ComputeAdpfTarget(current_begin_frame_args_));
    create_session_for_current_thread_ids_failed_ = !hint_session_;
  }
}

void DisplayScheduler::OnAdpfWakeUp() {
  CHECK(hint_session_factory_);
  if (!AdpfCanUseSetThreads()) {
    return;
  }

  last_wake_up_time_ = NowTicks();
  if (excluded_renderer_main_thread_ids_.empty()) {
    return;
  }

  if (hint_session_) {
    auto new_thread_ids = current_thread_ids_;
    new_thread_ids.insert(excluded_renderer_main_thread_ids_.begin(),
                          excluded_renderer_main_thread_ids_.end());
    if (new_thread_ids != current_thread_ids_) {
      current_thread_ids_ = std::move(new_thread_ids);
      hint_session_->SetThreads(
          hint_session_factory_->GetSessionThreadIds(current_thread_ids_));
    }
  }
  excluded_renderer_main_thread_ids_.clear();
}

void DisplayScheduler::SetPassiveVideoInterval(
    std::optional<base::TimeDelta> video_interval) {
  if (hint_session_) {
    hint_session_->SetPassiveVideoInterval(video_interval);
  }
}

void DisplayScheduler::ReportFrameTime(
    base::TimeDelta frame_time,
    base::flat_set<base::PlatformThreadId> thread_ids,
    base::flat_set<base::PlatformThreadId> excluded_renderer_main_thread_ids,
    base::TimeTicks draw_start,
    HintSession::BoostType boost_type) {
  // If a scroll frame was drawn before a `WakeUp()` (touch start) and its swap
  // completes afterward, don't re-exclude the renderer main threads that
  // `WakeUp()` just restored.
  if (!excluded_renderer_main_thread_ids.empty() &&
      draw_start < last_wake_up_time_) {
    thread_ids.insert(excluded_renderer_main_thread_ids.begin(),
                      excluded_renderer_main_thread_ids.end());
    excluded_renderer_main_thread_ids.clear();
  }
  MaybeCreateHintSession(std::move(thread_ids),
                         std::move(excluded_renderer_main_thread_ids));
  if (hint_session_) {
    hint_session_->ReportCpuCompletionTime(frame_time, draw_start, boost_type);
  }
}

void DisplayScheduler::OnPresentationFeedback(
    const gfx::PresentationFeedback& feedback,
    int64_t choreographer_vsync_id,
    base::TimeTicks frame_time,
    base::TimeDelta interval,
    std::optional<PossibleDeadline> selected_deadline) {
  if (selected_deadline.has_value() && !feedback.failed()) {
    base::TimeTicks target_latch_time =
        frame_time + selected_deadline->latch_delta;
    // The `feedback.latch_timestamp` can be later than the `target_latch_time
    // = it->frame_time + it->deadline.latch_delta`. This could be because we
    // missed the latch, measured by `feedback.ready_timestamp`. If we did not
    // miss that, then we could be enqueue in Android SurfaceControl, either
    // due to missed a buffer in the past, or an underlying delay in the OS.
    // If the delta between the latch times is larger than `it->interval` we
    // can detect this issue. It currently happens too often to emit a metric
    // or trace for.
    if (feedback.ready_timestamp > target_latch_time) {
      TRACE_EVENT_INSTANT("viz", "DisplayScheduler::ReadyAfterTargetLatch",
                          "delta",
                          feedback.ready_timestamp - target_latch_time);
    }
  }
}

void DisplayScheduler::NotifyMinSupportedVsyncInterval(
    base::TimeDelta min_vsync_interval) {
  decider_.NotifyMinSupportedVsyncInterval(min_vsync_interval);
}

bool DisplayScheduler::DrawAndSwap(const BeginFrameArgs& begin_frame_args) {
  TRACE_EVENT0("viz", "DisplayScheduler::DrawAndSwap");
  DCHECK_LT(pending_swaps_,
            std::max(pending_swap_params_.max_pending_swaps,
                     pending_swap_params_.max_pending_swaps_120hz.value_or(0)));
  DCHECK(!output_surface_lost_);

  DrawAndSwapParams params;
  params.begin_frame_args = begin_frame_args;
  params.expected_display_time = current_frame_display_time(begin_frame_args);
  std::optional<PendingDeadlineCommit> pending_deadline_commit;
  if (!begin_frame_args.possible_deadlines.empty()) {
    pending_deadline_commit = QueryDeadlineForFrame(begin_frame_args);
    const auto& selected_deadline =
        begin_frame_args.possible_deadlines.GetDeadlineByIndex(
            pending_deadline_commit->query.deadline_index);
    params.choreographer_vsync_id = selected_deadline.vsync_id;
    params.selected_deadline = selected_deadline;
    if (!use_platform_preferred_deadlines_ &&
        !pending_deadline_commit->query.is_low_latency_selection()) {
      int max_pending_swaps_for_refresh_rate =
          MaxPendingSwapsForRefreshRate(begin_frame_args.interval);
      int current_allocated_buffers =
          client_ ? client_->GetCurrentAllocatedBuffers() : 0;
      int max_allowed_swaps = std::max(current_allocated_buffers - 1,
                                       max_pending_swaps_for_refresh_rate);
      params.max_pending_swaps =
          std::clamp(MaxPendingSwapsForDeadline(*params.selected_deadline,
                                                begin_frame_args.interval),
                     1, max_allowed_swaps);
    } else {
      params.max_pending_swaps = MaxPendingSwaps(
          begin_frame_args,
          pending_deadline_commit->query.is_low_latency_selection());
    }
  } else {
    params.max_pending_swaps = MaxPendingSwaps(begin_frame_args);
  }

  const int pending_swaps_before = pending_swaps_;
  bool success = client_ && client_->DrawAndSwap(params);
  if (!success) {
    return false;
  }

  // `Display::DrawAndSwap()` returns true on skipped swaps without leaving
  // `pending_swaps_` incremented (`skips_draw` skips `DidSwapBuffers()`, and
  // `!should_swap` pairs it with a synchronous `DidReceiveSwapBuffersAck()`),
  // whereas real async swaps leave `pending_swaps_` incremented until ack.
  if (pending_swaps_ > pending_swaps_before &&
      pending_deadline_commit.has_value()) {
    decider_.CommitDeadline(
        begin_frame_args.possible_deadlines, begin_frame_args.interval,
        pending_deadline_commit->max_allowed_buffers,
        begin_frame_args.frame_time,
        pending_deadline_commit->is_handling_interaction,
        pending_deadline_commit->query,
        pending_deadline_commit->prefers_low_latency,
        pending_deadline_commit->has_active_low_latency_surface);
  }
  if (damage_tracker_) {
    damage_tracker_->ClearLowLatencyDamage();
  }
  last_undrawn_begin_frame_args_ = std::nullopt;
  needs_draw_ = false;
  return true;
}

bool DisplayScheduler::OnBeginFrame(const BeginFrameArgs& args) {
  base::TimeTicks now = NowTicks();
  TRACE_EVENT2("viz", "DisplayScheduler::BeginFrame", "args", args.AsValue(),
               "now", now);

  // Save the |BeginFrameArgs| as the callback (missed_begin_frame_task_) can be
  // destroyed if we StopObservingBeginFrames(), and it would take the |args|
  // with it. Instead save the args and cancel the |missed_begin_frame_task_|.
  BeginFrameArgs save_args = args;
  // If we get another BeginFrame before a posted missed frame, just drop the
  // missed frame. Also if this was the missed frame, drop the Callback inside
  // it.
  missed_begin_frame_task_.Cancel();

  // Although this always runs "in sequence" with the VizCompositorThread, it
  // may run on another thread (see use of `RunOrPostTask` in
  // `ExternalBeginFrameSourceWin`). To keep that other thread responsive, run
  // the continuation on the VizCompositorThread if a potentially expensive call
  // to `OnBeginFrameDeadline()` or `AttemptSwapForPreviousFrame()` is needed.
  CHECK(task_runner_->RunsTasksInCurrentSequence());
  if ((inside_begin_frame_deadline_interval_ ||
       !swap_for_previous_frame_task_.IsCancelled()) &&
      !task_runner_->BelongsToCurrentThread()) {
    task_runner_->PostTask(
        FROM_HERE, base::BindOnce(&DisplayScheduler::OnBeginFrameContinuation,
                                  weak_ptr_factory_.GetWeakPtr(), save_args));
  } else {
    OnBeginFrameContinuation(save_args);
  }

  return true;
}

void DisplayScheduler::OnBeginFrameContinuation(const BeginFrameArgs& args) {
  // If we get another BeginFrame before the previous deadline,
  // synchronously trigger the previous deadline before progressing.
  if (inside_begin_frame_deadline_interval_) {
    OnBeginFrameDeadline();
  } else if (!swap_for_previous_frame_task_.IsCancelled()) {
    AttemptSwapForPreviousFrame();
  }

  // Schedule the deadline.
  current_begin_frame_args_ = args;
  if (hint_session_) {
    hint_session_->UpdateTargetDuration(ComputeAdpfTarget(args));
  }

  current_begin_frame_args_.deadline -=
      BeginFrameArgs::DefaultEstimatedDisplayDrawTime(args.interval);

  inside_begin_frame_deadline_interval_ = true;

  UpdateHasPendingSurfaces();
  ScheduleBeginFrameDeadline();
}

int DisplayScheduler::MaxPendingSwapsForRefreshRate(
    base::TimeDelta interval) const {
  // Interval for 72, 90, and 120hz with some delta for margin of error.
  constexpr base::TimeDelta k72HzInterval = base::Microseconds(14000);
  constexpr base::TimeDelta k90HzInterval = base::Microseconds(11500);
  constexpr base::TimeDelta k120HzInterval = base::Microseconds(8500);
  if (interval < k120HzInterval &&
      pending_swap_params_.max_pending_swaps_120hz) {
    return pending_swap_params_.max_pending_swaps_120hz.value();
  } else if (interval < k90HzInterval &&
             pending_swap_params_.max_pending_swaps_90hz) {
    return pending_swap_params_.max_pending_swaps_90hz.value();
  } else if (interval < k72HzInterval &&
             pending_swap_params_.max_pending_swaps_72hz) {
    return pending_swap_params_.max_pending_swaps_72hz.value();
  }

  return pending_swap_params_.max_pending_swaps;
}

int DisplayScheduler::MaxPendingSwapsForDeadline(
    const PossibleDeadline& deadline,
    base::TimeDelta interval) const {
  int64_t total_time_nanos = deadline.present_delta.InNanoseconds();
  int64_t interval_nanos = interval.InNanoseconds();
  // Assuming no frames are dropped, then:
  // * A new frame is started every `interval_nanos`.
  // * A buffer is returned after its present time is passed.
  // This gives us the formula that number of pending swaps needed (ie the
  // max) is the number of new frames that can be started before the buffer
  // for a frame is returned: total_time_nanos / interval_nanos.
  // However present time is generally not an exact multiple of interval, and
  // here the 0.8 constant is chosen to bias rounding up.
  int deadline_max_pending_swaps =
      (total_time_nanos + 0.8 * interval_nanos) / interval_nanos;
  return deadline_max_pending_swaps;
}

int DisplayScheduler::MaxPendingSwaps(
    const BeginFrameArgs& args,
    std::optional<bool> prefer_low_latency_override) const {
  int max_pending_swaps_for_refresh_rate =
      MaxPendingSwapsForRefreshRate(args.interval);

  if (args.possible_deadlines.empty()) {
    return max_pending_swaps_for_refresh_rate;
  }

  if (use_platform_preferred_deadlines_) {
    // Estimate the max pending swap based on the frame rate and presentation
    // time.
    const size_t deadline_index =
        FrameDeadlineDecider::GetPlatformPreferredDeadlineIndex(
            args.possible_deadlines, args.interval,
            args.vsync_subsampling_factor);
    int deadline_max_pending_swaps = MaxPendingSwapsForDeadline(
        args.possible_deadlines.GetDeadlineByIndex(deadline_index),
        args.interval);
    return std::clamp(deadline_max_pending_swaps, 1,
                      max_pending_swaps_for_refresh_rate);
  }

  // Keep the refresh-rate swap limit during low-latency draws (matching
  // DrawAndSwap() skipping the deadline-based swap-limit override) so a
  // shallow deadline's smaller allocated-buffer count does not swap-throttle
  // the draw or mark the GPU busy in DidSwapBuffers().
  const bool prefer_low_latency = prefer_low_latency_override.has_value()
                                      ? *prefer_low_latency_override
                                      : ShouldPreferLowLatency(args.frame_time);
  if (prefer_low_latency) {
    return max_pending_swaps_for_refresh_rate;
  }

  // Try to use all the buffers that we have already allocated.
  // When `use_platform_preferred_deadlines_` is false, DrawAndSwap will
  // explicitly check max pending swaps for custom chosen deadline and update
  // DrawAndSwapParams.max_pending_swaps, which in turn will update buffers
  // allocated for future frames.
  int current_allocated_buffers =
      client_ ? client_->GetCurrentAllocatedBuffers() : 0;
  return current_allocated_buffers > 0
             ? std::max(1, current_allocated_buffers - 1)
             : pending_swap_params_.max_pending_swaps;
}

void DisplayScheduler::SetNeedsOneBeginFrame(const BeginFrameArgs& args,
                                             bool needs_draw) {
  // If we are not currently observing BeginFrames because needs_draw_ is false,
  // we will stop observing again after one BeginFrame in AttemptDrawAndSwap().
  StartObservingBeginFrames(/*post_missed_begin_frame=*/false);
  if (needs_draw)
    needs_draw_ = true;
}

void DisplayScheduler::MaybeStartObservingBeginFrames() {
  if (ShouldDraw())
    StartObservingBeginFrames(/*post_missed_begin_frame=*/true);
}

void DisplayScheduler::StartObservingBeginFrames(bool post_missed_begin_frame) {
  if (!observing_begin_frame_source_) {
    observing_begin_frame_source_ = true;
    begin_frame_source_->AddObserver(&begin_frame_observer_);
    // TODO(crbug.com/40900977): Some tests still have reliance on Missed
    // begin frames. We should update the test helpers.
    auto args = begin_frame_observer_.LastUsedBeginFrameArgs();
    if (args.IsValid() && args.type == BeginFrameArgs::MISSED &&
        args.frame_time > current_begin_frame_args_.frame_time) {
      if (post_missed_begin_frame) {
        // Post the missed begin frame to avoid running unexpected scheduler
        // actions immediately while inside some other action.
        DCHECK(missed_begin_frame_task_.IsCancelled());
        missed_begin_frame_task_.Reset(
            base::BindOnce(base::IgnoreResult(&DisplayScheduler::OnBeginFrame),
                           // The CancelableOnceCallback will not run after it
                           // is destroyed, which happens when |this| is
                           // destroyed.
                           base::Unretained(this), args));
        task_runner_->PostTask(FROM_HERE, missed_begin_frame_task_.callback());
      } else {
        OnBeginFrame(args);
      }
    }
  }
}

void DisplayScheduler::StopObservingBeginFrames() {
  if (observing_begin_frame_source_) {
    begin_frame_source_->RemoveObserver(&begin_frame_observer_);
    observing_begin_frame_source_ = false;

    // A missed BeginFrame may be queued, so drop that too if we're going to
    // stop listening.
    missed_begin_frame_task_.Cancel();
  }
}

DisplayScheduler::PendingDeadlineCommit DisplayScheduler::QueryDeadlineForFrame(
    const BeginFrameArgs& begin_frame_args) const {
  auto earliest_input_time =
      damage_tracker_
          ? damage_tracker_->GetEarliestInputGenerationTimeOfDamagedSurfaces()
          : std::nullopt;
  const bool is_handling_interaction =
      damage_tracker_ ? damage_tracker_->HasDamageDueToInteraction() : false;
  const bool prefers_low_latency =
      damage_tracker_ ? damage_tracker_->HasDamageForLowLatency() : false;
  const bool has_active_low_latency_surface =
      damage_tracker_ ? damage_tracker_->HasActiveLowLatencySurface() : false;
  const int max_allowed_buffers =
      GetMaxAllowedBuffers(begin_frame_args.interval);
  const FrameDeadlineDecider::QueryResult query = decider_.QueryDeadline(
      begin_frame_args.possible_deadlines, begin_frame_args.interval,
      max_allowed_buffers, begin_frame_args.frame_time, earliest_input_time,
      is_handling_interaction, prefers_low_latency,
      has_active_low_latency_surface,
      begin_frame_args.vsync_subsampling_factor);
  return PendingDeadlineCommit{
      .query = query,
      .max_allowed_buffers = max_allowed_buffers,
      .is_handling_interaction = is_handling_interaction,
      .prefers_low_latency = prefers_low_latency,
      .has_active_low_latency_surface = has_active_low_latency_surface,
  };
}

bool DisplayScheduler::ShouldDraw() const {
  // Note: When any of these cases becomes true, MaybeStartObservingBeginFrames
  // must be called to ensure the draw will happen.
  return needs_draw_ && !output_surface_lost_ && visible_ &&
         !damage_tracker_->root_frame_missing();
}

bool DisplayScheduler::ShouldPreferLowLatency(
    base::TimeTicks frame_time) const {
  if (!damage_tracker_) {
    return false;
  }
  return decider_.ShouldPreferLowLatency(
      frame_time, damage_tracker_->HasDamageDueToInteraction(),
      damage_tracker_->HasDamageForLowLatency(),
      damage_tracker_->HasActiveLowLatencySurface());
}

int DisplayScheduler::GetMaxAllowedBuffers(base::TimeDelta interval) const {
  int current_allocated_buffers =
      client_ ? client_->GetCurrentAllocatedBuffers() : 0;
  return std::max(MaxPendingSwapsForRefreshRate(interval) + 1,
                  current_allocated_buffers);
}

bool DisplayScheduler::CanDrawForPreviousFrame(
    const BeginFrameId& begin_frame_id) const {
  if (!begin_frame_id.IsSequenceValid()) {
    return false;
  }
  if (inside_begin_frame_deadline_interval_) {
    return false;
  }
  if (!last_undrawn_begin_frame_args_ ||
      begin_frame_id != last_undrawn_begin_frame_args_->frame_id) {
    return false;
  }
  if (last_undrawn_begin_frame_args_->possible_deadlines.empty()) {
    // The frame can't be drawn late if there are no late deadlines to choose
    // from.
    return false;
  }

  const auto& begin_frame_args = *last_undrawn_begin_frame_args_;
  const PendingDeadlineCommit pending_commit =
      QueryDeadlineForFrame(begin_frame_args);

  // Check if we have exceeded pending swaps limit based on current config.
  if (pending_swaps_ >=
      MaxPendingSwaps(begin_frame_args,
                      pending_commit.query.is_low_latency_selection())) {
    return false;
  }

  const auto& deadlines = begin_frame_args.possible_deadlines;
  const auto& selected_deadline =
      deadlines.GetDeadlineByIndex(pending_commit.query.deadline_index);

  base::TimeTicks latch_time =
      begin_frame_args.frame_time + selected_deadline.latch_delta;
  base::TimeDelta draw_time = GetDeadlineOffset(begin_frame_args.interval);

  if (NowTicks() + draw_time >= latch_time) {
    return false;
  }

  return true;
}

void DisplayScheduler::AttemptSwapForPreviousFrame() {
  TRACE_EVENT("viz", "DisplayScheduler::AttemptSwapForPreviousFrame");
  swap_for_previous_frame_task_.Cancel();

  if (!last_undrawn_begin_frame_args_.has_value() ||
      !CanDrawForPreviousFrame(last_undrawn_begin_frame_args_->frame_id)) {
    return;
  }

  // `last_undrawn_begin_frame_args_` could be reset in case of successful draw
  // and swap, so make a copy.
  auto begin_frame_args = *last_undrawn_begin_frame_args_;
  bool did_draw = AttemptDrawAndSwap(begin_frame_args);
  const DisplaySchedulerDrawResult result =
      did_draw ? DisplaySchedulerDrawResult::kDrawnLate
               : DisplaySchedulerDrawResult::kDidNotDraw;
  DidFinishFrame(begin_frame_args.frame_id, result);
}

// static
base::TimeTicks DisplayScheduler::DesiredBeginFrameDeadlineTime(
    BeginFrameDeadlineMode deadline_mode,
    BeginFrameArgs begin_frame_args) {
  switch (deadline_mode) {
    case BeginFrameDeadlineMode::kImmediate:
      return base::TimeTicks();
    case BeginFrameDeadlineMode::kRegular:
      return begin_frame_args.deadline;
    case BeginFrameDeadlineMode::kLate:
      return begin_frame_args.frame_time + begin_frame_args.interval;
    case BeginFrameDeadlineMode::kNone:
      return base::TimeTicks::Max();
    default:
      NOTREACHED();
  }
}

DisplayScheduler::BeginFrameDeadlineMode
DisplayScheduler::AdjustedBeginFrameDeadlineMode() const {
  BeginFrameDeadlineMode mode = DesiredBeginFrameDeadlineMode();

  // In blocking mode, late and regular deadline should not apply. Wait
  // indefinitely instead.
  if (wait_for_all_surfaces_before_draw_ &&
      (mode == BeginFrameDeadlineMode::kRegular ||
       mode == BeginFrameDeadlineMode::kLate)) {
    return BeginFrameDeadlineMode::kNone;
  }

  return mode;
}

DisplayScheduler::BeginFrameDeadlineMode
DisplayScheduler::DesiredBeginFrameDeadlineMode() const {
  if (output_surface_lost_) {
    TRACE_EVENT_INSTANT("viz", "Lost output surface");
    return BeginFrameDeadlineMode::kImmediate;
  }

  const int max_pending_swaps = MaxPendingSwaps(current_begin_frame_args_);
  if (pending_swaps_ >= max_pending_swaps) {
    TRACE_EVENT_INSTANT("viz", "Swap throttled", "pending_swaps",
                        pending_swaps_, "max_pending_swaps", max_pending_swaps);
    return BeginFrameDeadlineMode::kLate;
  }

  if (damage_tracker_->root_frame_missing()) {
    TRACE_EVENT_INSTANT("viz", "Root frame missing");
    return BeginFrameDeadlineMode::kLate;
  }

  // Only wait if we actually have pending surfaces and we're not forcing draw
  // due to an ongoing interaction.
  bool wait_for_pending_surfaces =
      has_pending_surfaces_ && !(damage_tracker_->HasDamageDueToInteraction());

  bool all_surfaces_ready =
      !wait_for_pending_surfaces && damage_tracker_->IsRootSurfaceValid() &&
      !damage_tracker_->expecting_root_surface_damage_because_of_resize();

  // When no draw is needed, only allow an early deadline in full-pipe mode.
  // This way, we can unblock the BeginFrame in full-pipe mode if no draw is
  // necessary, but accommodate damage as a result of missed BeginFrames from
  // clients otherwise.
  bool allow_early_deadline_without_draw = wait_for_all_surfaces_before_draw_;

  if (all_surfaces_ready &&
      (needs_draw_ || allow_early_deadline_without_draw)) {
    TRACE_EVENT_INSTANT("viz", "All active surfaces ready");
    return BeginFrameDeadlineMode::kImmediate;
  }

  if (!needs_draw_) {
    TRACE_EVENT_INSTANT("viz", "No damage yet");
    return BeginFrameDeadlineMode::kLate;
  }

  // TODO(mithro): Be smarter about resize deadlines.
  if (damage_tracker_->expecting_root_surface_damage_because_of_resize()) {
    TRACE_EVENT_INSTANT("viz", "Entire display damaged");
    return BeginFrameDeadlineMode::kLate;
  }

  TRACE_EVENT_INSTANT("viz", "More damage expected soon");
  return BeginFrameDeadlineMode::kRegular;
}

void DisplayScheduler::ScheduleBeginFrameDeadline() {
  TRACE_EVENT0("viz", "DisplayScheduler::ScheduleBeginFrameDeadline");

  // We need to wait for the next BeginFrame before scheduling a deadline.
  if (!inside_begin_frame_deadline_interval_) {
    TRACE_EVENT_INSTANT("viz", "Waiting for next BeginFrame");
    DCHECK(!begin_frame_deadline_timer_.IsRunning());
    return;
  }

  // Determine the deadline we want to use.
  BeginFrameDeadlineMode deadline_mode = AdjustedBeginFrameDeadlineMode();
  base::TimeTicks desired_deadline =
      DesiredBeginFrameDeadlineTime(deadline_mode, current_begin_frame_args_);

  // Avoid re-scheduling the deadline if it's already correctly scheduled.
  if (begin_frame_deadline_timer_.IsRunning() &&
      desired_deadline == begin_frame_deadline_task_time_) {
    TRACE_EVENT_INSTANT("viz", "Using existing deadline");
    return;
  }

  // Schedule the deadline.
  begin_frame_deadline_task_time_ = desired_deadline;
  begin_frame_deadline_timer_.Stop();

  if (begin_frame_deadline_task_time_ == base::TimeTicks::Max()) {
    TRACE_EVENT_INSTANT("viz", "Using infinite deadline");
    return;
  }

  begin_frame_deadline_timer_.Start(FROM_HERE, desired_deadline,
                                    begin_frame_deadline_closure_,
                                    base::subtle::DelayPolicy::kPrecise);
  TRACE_EVENT2("viz", "Using new deadline", "deadline_mode", deadline_mode,
               "desired_deadline", desired_deadline);
}

bool DisplayScheduler::AttemptDrawAndSwap(
    const BeginFrameArgs& begin_frame_args) {
  swap_for_previous_frame_task_.Cancel();

  if (!last_undrawn_begin_frame_args_ ||
      begin_frame_args.frame_id != last_undrawn_begin_frame_args_->frame_id) {
    inside_begin_frame_deadline_interval_ = false;
    begin_frame_deadline_timer_.Stop();
    begin_frame_deadline_task_time_ = base::TimeTicks();
  }

  if (ShouldDraw()) {
    if (pending_swaps_ < MaxPendingSwaps(begin_frame_args)) {
      return DrawAndSwap(begin_frame_args);
    }
  } else {
    // We are going idle, so reset expectations.
    // TODO(eseckler): Should we avoid going idle if
    // |expecting_root_surface_damage_because_of_resize_| is true?
    damage_tracker_->reset_expecting_root_surface_damage_because_of_resize();

    StopObservingBeginFrames();
  }
  return false;
}

void DisplayScheduler::OnBeginFrameDeadline() {
  TRACE_EVENT0("viz,input.scrolling", "DisplayScheduler::OnBeginFrameDeadline");
  DCHECK(inside_begin_frame_deadline_interval_);

  bool did_draw = AttemptDrawAndSwap(current_begin_frame_args_);
  DisplaySchedulerDrawResult result;
  if (did_draw) {
    result = DisplaySchedulerDrawResult::kDrawn;
  } else {
    bool can_draw_late = allow_multiple_swaps_per_vsync_ &&
                         !current_begin_frame_args_.possible_deadlines.empty();
    if (can_draw_late) {
      last_undrawn_begin_frame_args_ = current_begin_frame_args_;
      result = DisplaySchedulerDrawResult::kMayDrawLate;
    } else {
      last_undrawn_begin_frame_args_ = std::nullopt;
      result = DisplaySchedulerDrawResult::kDidNotDraw;
    }
  }
  DidFinishFrame(current_begin_frame_args_.frame_id, result);
}

void DisplayScheduler::DidFinishFrame(BeginFrameId frame_id,
                                      DisplaySchedulerDrawResult result) {
  DCHECK(begin_frame_source_);
  begin_frame_source_->DidFinishFrame(&begin_frame_observer_, result);
  if (client_)
    client_->DidFinishFrame(frame_id, result);
  damage_tracker_->DidFinishFrame();
}

void DisplayScheduler::DidSwapBuffers() {
  pending_swaps_++;
  if (pending_swaps_ >= MaxPendingSwaps(current_begin_frame_args_)) {
    begin_frame_source_->SetIsGpuBusy(true);
  }

  uint32_t swap_id = next_swap_id_++;
  TRACE_EVENT_BEGIN(
      "viz", "DisplayScheduler:pending_swaps",
      perfetto::NamedTrack("DisplayScheduler:pending_swaps", swap_id));
}

void DisplayScheduler::DidReceiveSwapBuffersAck() {
  uint32_t swap_id = next_swap_id_ - pending_swaps_;
  pending_swaps_--;

  // It is important to call this after updating |pending_swaps_| above to
  // ensure any callback from BeginFrameSource observes the correct swap
  // throttled state.
  begin_frame_source_->SetIsGpuBusy(false);
  TRACE_EVENT_END(
      "viz", perfetto::NamedTrack("DisplayScheduler:pending_swaps", swap_id));
  ScheduleBeginFrameDeadline();
}

void DisplayScheduler::OnBeginFrameForScheduling(const BeginFrameArgs& args) {
  if (observing_begin_frame_source_) {
    OnBeginFrame(args);
  }
}

}  // namespace viz
