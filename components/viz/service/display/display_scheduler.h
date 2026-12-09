// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_VIZ_SERVICE_DISPLAY_DISPLAY_SCHEDULER_H_
#define COMPONENTS_VIZ_SERVICE_DISPLAY_DISPLAY_SCHEDULER_H_

#include <memory>
#include <optional>

#include "base/callback_list.h"
#include "base/cancelable_callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "components/viz/common/display/display_scheduler_draw_result.h"
#include "components/viz/common/display/renderer_settings.h"
#include "components/viz/common/frame_sinks/begin_frame_args.h"
#include "components/viz/common/frame_sinks/begin_frame_source.h"
#include "components/viz/common/surfaces/surface_id.h"
#include "components/viz/service/display/display_scheduler_base.h"
#include "components/viz/service/display/frame_deadline_decider.h"
#include "components/viz/service/display/pending_swap_params.h"
#include "components/viz/service/viz_service_export.h"
#include "ui/gfx/presentation_feedback.h"

namespace viz {

class HintSession;
class HintSessionFactory;

class VIZ_SERVICE_EXPORT DisplayScheduler
    : public DisplaySchedulerBase,
      public DynamicBeginFrameDeadlineOffsetSource,
      public BeginFrameSource::SchedulerClient {
 public:
  // `max_pending_swaps_120hz`, if positive, is used as the number of pending
  // swaps while running at 120hz. Otherwise, this will fallback to
  // `max_pending_swaps`.
  DisplayScheduler(BeginFrameSource* begin_frame_source,
                   base::SingleThreadTaskRunner* task_runner,
                   PendingSwapParams pending_swap_params,
                   HintSessionFactory* hint_session_factory = nullptr,
                   bool wait_for_all_surfaces_before_draw = false);

  DisplayScheduler(const DisplayScheduler&) = delete;
  DisplayScheduler& operator=(const DisplayScheduler&) = delete;

  ~DisplayScheduler() override;

  // DisplaySchedulerBase implementation.
  void SetDamageTracker(DisplayDamageTracker* damage_tracker) override;
  void SetVisible(bool visible) override;
  void ForceImmediateSwapIfPossible() override;
  void SetNeedsOneBeginFrame(const BeginFrameArgs& args,
                             bool needs_draw) override;
  void DidSwapBuffers() override;
  void DidReceiveSwapBuffersAck() override;
  void OutputSurfaceLost() override;
  void ReportFrameTime(
      base::TimeDelta frame_time,
      base::flat_set<base::PlatformThreadId> thread_ids,
      base::flat_set<base::PlatformThreadId> excluded_renderer_main_thread_ids,
      base::TimeTicks draw_start,
      HintSession::BoostType boost_type) override;
  void OnPresentationFeedback(
      const gfx::PresentationFeedback& feedback,
      int64_t choreographer_vsync_id,
      base::TimeTicks frame_time,
      base::TimeDelta interval,
      std::optional<PossibleDeadline> selected_deadline) override;
  void NotifyMinSupportedVsyncInterval(
      base::TimeDelta min_vsync_interval) override;
  void SetPassiveVideoInterval(
      std::optional<base::TimeDelta> video_interval) override;

  // DisplayDamageTracker::Delegate implementation.
  void OnDisplayDamaged(SurfaceId surface_id, BeginFrameId frame_id) override;
  void OnRootFrameMissing(bool missing) override;
  void OnPendingSurfacesChanged() override;

  // DynamicBeginFrameDeadlineOffsetSource:
  base::TimeDelta GetDeadlineOffset(base::TimeDelta interval) const override;

  // BeginFrameSource::SchedulerClient implementation.
  void OnBeginFrameForScheduling(const BeginFrameArgs& args) override;

  void SetTickClockForTesting(const base::TickClock* tick_clock);

 protected:
  class BeginFrameObserver : public BeginFrameObserverBase {
   public:
    explicit BeginFrameObserver(DisplayScheduler& scheduler);
    ~BeginFrameObserver() override;

    // BeginFrameObserverBase implementation.
    void OnBeginFrameSourcePausedChanged(bool paused) override;
    bool OnBeginFrameDerivedImpl(const BeginFrameArgs& args) override;

   private:
    const raw_ref<DisplayScheduler> scheduler_;
  };
  class BeginFrameRequestObserverImpl;

  bool OnBeginFrame(const BeginFrameArgs& args);
  void OnBeginFrameContinuation(const BeginFrameArgs& args);
  int MaxPendingSwapsForRefreshRate(base::TimeDelta interval) const;
  int MaxPendingSwapsForDeadline(const PossibleDeadline& deadline,
                                 base::TimeDelta interval) const;
  int MaxPendingSwaps(
      const BeginFrameArgs& args,
      std::optional<bool> prefer_low_latency_override = std::nullopt) const;

  base::TimeTicks current_frame_display_time(
      const BeginFrameArgs& begin_frame_args) const {
    return begin_frame_args.frame_time + begin_frame_args.interval;
  }

  base::TimeTicks NowTicks() const;

  // These values inidicate how a response to the BeginFrame should be
  // scheduled.
  enum class BeginFrameDeadlineMode {
    // Respond immediately. This means either all clients have responded with a
    // BeginFrameAck so there is nothing to wait for, or DrawAndSwap cannot
    // happen anymore (for example, OutputSurface is lost) and we might as well
    // respond right now.
    kImmediate,
    // Schedule a task at the the end of BeginFrame interval minus the estimated
    // time to run DrawAndSwap. This indicates that all requirements for calling
    // DrawAndSwap are met, but we just want to give clients as much time as
    // possible to send CompositorFrames.
    kRegular,
    // Schedule a response at the end of the BeginFrame interval. This usually
    // indicates that some requirements for calling DrawAndSwap are not
    // currently met (for example, the previous swap is not acked yet) and
    // we would like to wait as long as possible to see if DrawAndSwap becomes
    // possible.
    kLate,
    // A response to the BeginFrame cannot be scheduled right now. This means we
    // have an unlimited deadline and some clients haven't responded to the
    // BeginFrame yet so we need to wait longer.
    kNone
  };

  static base::TimeTicks DesiredBeginFrameDeadlineTime(
      BeginFrameDeadlineMode deadline_mode,
      BeginFrameArgs begin_frame_args);

  BeginFrameDeadlineMode AdjustedBeginFrameDeadlineMode() const;
  BeginFrameDeadlineMode DesiredBeginFrameDeadlineMode() const;
  virtual void ScheduleBeginFrameDeadline();
  bool AttemptDrawAndSwap(const BeginFrameArgs& begin_frame_args);
  void OnBeginFrameDeadline();
  bool DrawAndSwap(const BeginFrameArgs& begin_frame_args);
  void MaybeStartObservingBeginFrames();
  void StartObservingBeginFrames(bool post_missed_begin_frame);
  void StopObservingBeginFrames();
  struct PendingDeadlineCommit {
    FrameDeadlineDecider::QueryResult query;
    int max_allowed_buffers = 0;
    bool is_handling_interaction = false;
    bool prefers_low_latency = false;
    bool has_active_low_latency_surface = false;
  };

  PendingDeadlineCommit QueryDeadlineForFrame(
      const BeginFrameArgs& begin_frame_args) const;
  bool ShouldDraw() const;
  bool ShouldPreferLowLatency(base::TimeTicks frame_time) const;
  bool CanDrawForPreviousFrame(const BeginFrameId& begin_frame_id) const;
  void AttemptSwapForPreviousFrame();
  int GetMaxAllowedBuffers(base::TimeDelta interval) const;
  void DidFinishFrame(BeginFrameId frame_id, DisplaySchedulerDrawResult result);
  // Updates |has_pending_surfaces_| and returns whether its value changed.
  bool UpdateHasPendingSurfaces();
  void MaybeCreateHintSession(
      base::flat_set<base::PlatformThreadId> thread_ids,
      base::flat_set<base::PlatformThreadId> excluded_renderer_main_thread_ids);
  void OnAdpfWakeUp();

  BeginFrameObserver begin_frame_observer_;
  raw_ptr<BeginFrameSource> begin_frame_source_;
  raw_ptr<base::SingleThreadTaskRunner> task_runner_;

  BeginFrameArgs current_begin_frame_args_;
  std::optional<BeginFrameArgs> last_undrawn_begin_frame_args_;
  base::RepeatingClosure begin_frame_deadline_closure_;
  base::DeadlineTimer begin_frame_deadline_timer_;
  base::TimeTicks begin_frame_deadline_task_time_;

  base::CancelableOnceClosure missed_begin_frame_task_;
  base::CancelableOnceClosure swap_for_previous_frame_task_;

  bool visible_;
  bool output_surface_lost_;

  bool inside_begin_frame_deadline_interval_;
  bool needs_draw_;
  bool has_pending_surfaces_;

  int next_swap_id_;
  int pending_swaps_;
  const PendingSwapParams pending_swap_params_;
  bool wait_for_all_surfaces_before_draw_;
  const bool allow_multiple_swaps_per_vsync_ = false;
  const bool use_platform_preferred_deadlines_ = true;

  bool observing_begin_frame_source_;

  const raw_ptr<HintSessionFactory> hint_session_factory_;
  base::flat_set<base::PlatformThreadId> current_thread_ids_;
  std::unique_ptr<HintSession> hint_session_;
  bool create_session_for_current_thread_ids_failed_ = false;
  // Renderer main threads excluded during a scroll that should be restored to
  // the ADPF session on `WakeUp()`.
  base::flat_set<base::PlatformThreadId> excluded_renderer_main_thread_ids_;
  base::TimeTicks last_wake_up_time_;

  raw_ptr<const base::TickClock> tick_clock_;

  base::CallbackListSubscription wake_up_subscription_;

  FrameDeadlineDecider decider_;

  base::WeakPtrFactory<DisplayScheduler> weak_ptr_factory_{this};
};

}  // namespace viz

#endif  // COMPONENTS_VIZ_SERVICE_DISPLAY_DISPLAY_SCHEDULER_H_
