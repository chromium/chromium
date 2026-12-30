// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/viz/service/display/display_scheduler.h"

#include <cstdint>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/memory/raw_ptr.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/null_task_runner.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/simple_test_tick_clock.h"
#include "base/time/time.h"
#include "base/trace_event/trace_event.h"
#include "build/build_config.h"
#if BUILDFLAG(IS_ANDROID)
#include <android/api-level.h>
#endif
#include "cc/test/scheduler_test_common.h"
#include "components/viz/common/constants.h"
#include "components/viz/common/display/display_scheduler_draw_result.h"
#include "components/viz/common/features.h"
#include "components/viz/common/frame_sinks/begin_frame_args.h"
#include "components/viz/common/surfaces/surface_info.h"
#include "components/viz/service/display/display.h"
#include "components/viz/service/display/display_resource_provider_software.h"
#include "components/viz/test/begin_frame_args_test.h"
#include "components/viz/test/fake_external_begin_frame_source.h"
#include "gpu/command_buffer/service/scheduler.h"
#include "gpu/command_buffer/service/shared_image/shared_image_manager.h"
#include "gpu/command_buffer/service/sync_point_manager.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/latency/latency_info.h"

namespace viz {
namespace {

constexpr base::TimeDelta k1Usec = base::Microseconds(1);
constexpr base::TimeDelta kVSyncInterval = base::Milliseconds(16);

const int kMaxPendingSwaps = 1;

static constexpr FrameSinkId kArbitraryFrameSinkId(1, 1);

class TestDisplayDamageTracker : public DisplayDamageTracker {
 public:
  using DisplayDamageTracker::DisplayDamageTracker;
  ~TestDisplayDamageTracker() override = default;

  void SurfaceDamagedForTest(
      const SurfaceId& surface_id,
      const BeginFrameAck& ack,
      bool display_damaged,
      bool is_handling_interaction = false,
      const std::vector<ui::LatencyInfo>& latency_info = {}) {
    if (display_damaged) {
      undrawn_surfaces_.insert(surface_id);
    }
    if (surface_id == root_surface_id_) {
      UpdateRootFrameMissing();
    }
    HandleInteraction interaction = is_handling_interaction
                                        ? HandleInteraction::kYes
                                        : HandleInteraction::kNo;
    ProcessSurfaceDamage(surface_id, ack, display_damaged, interaction,
                         latency_info);
  }
  void ClearUndrawnSurfaces() { undrawn_surfaces_.clear(); }
  void SetRootFrameMissingForTest(bool missing) {
    SetRootFrameMissing(missing);
  }
  void SetLowLatencyDamageForTest(bool has_damage) {
    low_latency_has_damage_ = has_damage;
  }
  void SetActiveLowLatencySurfaceForTest(bool has_active) {
    has_active_low_latency_surface_ = has_active;
  }

  // DisplayDamageTracker overrides
  bool HasDamageForLowLatency() const override {
    return low_latency_has_damage_;
  }
  bool HasActiveLowLatencySurface() const override {
    return has_active_low_latency_surface_;
  }
  void ClearLowLatencyDamage() override { low_latency_has_damage_ = false; }
  bool SurfaceHasUnackedFrame(const SurfaceId& surface_id) const override {
    return undrawn_surfaces_.contains(surface_id);
  }

  void UpdateRootFrameMissing() override {
    // We don't create actual surfaces, so make sure they are not missing
    SetRootFrameMissing(false);
  }

 private:
  std::set<SurfaceId> undrawn_surfaces_;
  bool low_latency_has_damage_ = false;
  bool has_active_low_latency_surface_ = false;
};

class FakeDisplaySchedulerClient : public DisplaySchedulerClient {
 public:
  explicit FakeDisplaySchedulerClient(TestDisplayDamageTracker* damage_tracker)
      : damage_tracker_(std::move(damage_tracker)),
        draw_and_swap_count_(0),
        next_draw_and_swap_fails_(false) {}

  ~FakeDisplaySchedulerClient() override = default;

  bool DrawAndSwap(const DrawAndSwapParams& params) override {
    draw_and_swap_count_++;
    last_params_ = params;

    const bool success = !next_draw_and_swap_fails_;
    const bool skips_swap = next_draw_skips_swap_;
    next_draw_and_swap_fails_ = false;
    next_draw_skips_swap_ = false;

    if (success) {
      damage_tracker_->ClearUndrawnSurfaces();
      if (swap_scheduler_) {
        swap_scheduler_->DidSwapBuffers();
        // Matches Display::DrawAndSwap(), which pairs DidSwapBuffers() with an
        // immediate DidReceiveSwapBuffersAck() when !should_swap so
        // pending_swaps_ remains unchanged.
        if (skips_swap) {
          swap_scheduler_->DidReceiveSwapBuffersAck();
        }
      }
    }
    return success;
  }

  struct DidFinishFrameCall {
    BeginFrameId frame_id;
    DisplaySchedulerDrawResult result;
  };

  void DidFinishFrame(const BeginFrameId& frame_id,
                      DisplaySchedulerDrawResult result) override {
    bool has_damage = (result == DisplaySchedulerDrawResult::kDrawn ||
                       result == DisplaySchedulerDrawResult::kDrawnLate);
    last_begin_frame_ack_ =
        BeginFrameAck(frame_id.source_id, frame_id.sequence_number, has_damage);
    last_result_ = result;
    did_finish_frame_calls_.push_back({frame_id, result});
  }

  int GetCurrentAllocatedBuffers() const override {
    return current_allocated_buffers_;
  }
  void SetCurrentAllocatedBuffers(int n) { current_allocated_buffers_ = n; }

  int draw_and_swap_count() const { return draw_and_swap_count_; }

  void SetNextDrawAndSwapFails() { next_draw_and_swap_fails_ = true; }
  void SetNextDrawSkipsSwap() { next_draw_skips_swap_ = true; }
  base::AutoReset<raw_ptr<DisplayScheduler>> NotifySwapsTo(
      DisplayScheduler* scheduler) {
    return base::AutoReset<raw_ptr<DisplayScheduler>>(&swap_scheduler_,
                                                      scheduler);
  }

  const BeginFrameAck& last_begin_frame_ack() { return last_begin_frame_ack_; }
  const DrawAndSwapParams& last_params() const { return last_params_; }
  DisplaySchedulerDrawResult last_result() const { return last_result_; }
  const std::vector<DidFinishFrameCall>& did_finish_frame_calls() const {
    return did_finish_frame_calls_;
  }
  std::vector<DidFinishFrameCall> GetAndClearDidFinishFrameCalls() {
    auto calls = std::move(did_finish_frame_calls_);
    did_finish_frame_calls_.clear();
    return calls;
  }

 protected:
  raw_ptr<TestDisplayDamageTracker> damage_tracker_ = nullptr;
  int draw_and_swap_count_;
  bool next_draw_and_swap_fails_;
  bool next_draw_skips_swap_ = false;
  raw_ptr<DisplayScheduler> swap_scheduler_ = nullptr;
  BeginFrameAck last_begin_frame_ack_;
  DisplaySchedulerDrawResult last_result_;
  std::vector<DidFinishFrameCall> did_finish_frame_calls_;
  DrawAndSwapParams last_params_;
  int current_allocated_buffers_ = 0;
};

class TestDisplayScheduler : public DisplayScheduler {
 public:
  TestDisplayScheduler(DisplayDamageTracker* damage_tracker,
                       BeginFrameSource* begin_frame_source,
                       SurfaceManager* surface_manager,
                       base::SingleThreadTaskRunner* task_runner,
                       PendingSwapParams pending_swap_params,
                       bool wait_for_all_surfaces_before_draw)
      : DisplayScheduler(begin_frame_source,
                         task_runner,
                         pending_swap_params,
                         /*hint_session_factory=*/nullptr,
                         wait_for_all_surfaces_before_draw),
        scheduler_begin_frame_deadline_count_(0) {
    SetDamageTracker(damage_tracker);
  }

  base::TimeTicks DesiredBeginFrameDeadlineTimeForTest() {
    BeginFrameDeadlineMode deadline_mode = AdjustedBeginFrameDeadlineMode();
    return DesiredBeginFrameDeadlineTime(deadline_mode,
                                         current_begin_frame_args_);
  }

  void BeginFrameDeadlineForTest() {
    RunMissedBeginFrameIfScheduled();
    OnBeginFrameDeadline();
  }

  void RunMissedBeginFrameIfScheduled() {
    // Ensure that any missed BeginFrames were handled by the scheduler. We need
    // to run the scheduled task ourselves since the NullTaskRunner won't.
    if (!missed_begin_frame_task_.IsCancelled()) {
      missed_begin_frame_task_.callback().Run();
    }
  }

  void ForceSwapForPreviousFrameIfScheduled() {
    if (!swap_for_previous_frame_task_.IsCancelled()) {
      swap_for_previous_frame_task_.callback().Run();
    }
  }

  void ScheduleBeginFrameDeadline() override {
    scheduler_begin_frame_deadline_count_++;
    DisplayScheduler::ScheduleBeginFrameDeadline();
  }

  int scheduler_begin_frame_deadline_count() {
    return scheduler_begin_frame_deadline_count_;
  }

  bool inside_begin_frame_deadline_interval() {
    return inside_begin_frame_deadline_interval_;
  }

  base::TimeTicks current_frame_time() const {
    return current_begin_frame_args_.frame_time;
  }

  bool has_pending_surfaces() { return has_pending_surfaces_; }

  bool is_swap_throttled() const {
    return pending_swaps_ >= pending_swap_params_.max_pending_swaps;
  }

 protected:
  int scheduler_begin_frame_deadline_count_;
};

class DisplaySchedulerTest : public testing::Test {
 public:
  explicit DisplaySchedulerTest(bool wait_for_all_surfaces_before_draw = false)
      : wait_for_all_surfaces_before_draw_(wait_for_all_surfaces_before_draw),
        fake_begin_frame_source_(0.f, false),
        task_runner_(new base::NullTaskRunner),
        surface_manager_(nullptr,
                         /*activation_deadline_in_frames=*/4u,
                         /*max_uncommitted_frames=*/0),
        resource_provider_(&shared_image_manager_, gpu_scheduler_.get()),
        aggregator_(&surface_manager_, &resource_provider_, false),
        damage_tracker_(
            std::make_unique<TestDisplayDamageTracker>(&surface_manager_,
                                                       &aggregator_)),
        client_(damage_tracker_.get()) {
    now_src_.Advance(base::Microseconds(10000));
  }

  ~DisplaySchedulerTest() override {}

  void SetUp() override;

  void SetNewRootSurface(SurfaceId surface_id) {
    damage_tracker_->SetNewRootSurface(surface_id);
  }

  PossibleDeadlines CreatePossibleDeadlines() {
    return PossibleDeadlines(
        /*os_preferred_index=*/0,
        {PossibleDeadline(1, base::Milliseconds(8), base::Milliseconds(16))});
  }

  void AdvanceTimeAndBeginFrameForTest(
      const std::vector<SurfaceId>& observing_surfaces,
      PossibleDeadlines possible_deadlines = PossibleDeadlines()) {
    now_src_.Advance(BeginFrameArgs::DefaultInterval());
    // FakeBeginFrameSource deals with |source_id| and |sequence_number|.
    last_begin_frame_args_ = fake_begin_frame_source_.CreateBeginFrameArgs(
        BEGINFRAME_FROM_HERE, &now_src_);
    last_begin_frame_args_.possible_deadlines = std::move(possible_deadlines);
    fake_begin_frame_source_.TestOnBeginFrame(last_begin_frame_args_);
    for (const auto& surface_id : observing_surfaces) {
      damage_tracker_->OnSurfaceDamageExpected(surface_id,
                                               last_begin_frame_args_);
    }
  }

  void SurfaceDamaged(const SurfaceId& surface_id) {
    damage_tracker_->SurfaceDamagedForTest(surface_id,
                                           AckForCurrentBeginFrame(), true);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;

 protected:
  base::SimpleTestTickClock& now_src() { return now_src_; }
  FakeDisplaySchedulerClient& client() { return client_; }
  DisplayScheduler* scheduler() { return scheduler_.get(); }
  BeginFrameAck AckForCurrentBeginFrame() {
    DCHECK(last_begin_frame_args_.IsValid());
    return BeginFrameAck(last_begin_frame_args_, true);
  }
  std::unique_ptr<TestDisplayScheduler> CreateCustomDeadlineScheduler() {
    PendingSwapParams params(2);
    params.max_pending_swaps_120hz = 4;
    auto custom_scheduler = std::make_unique<TestDisplayScheduler>(
        damage_tracker_.get(), &fake_begin_frame_source_, &surface_manager_,
        task_runner_.get(), params, wait_for_all_surfaces_before_draw_);
    custom_scheduler->SetClient(&client_);
    custom_scheduler->SetTickClockForTesting(&now_src_);
    custom_scheduler->SetVisible(true);
    custom_scheduler->OnRootFrameMissing(false);
    return custom_scheduler;
  }

  bool wait_for_all_surfaces_before_draw_;
  FakeExternalBeginFrameSource fake_begin_frame_source_;
  BeginFrameArgs last_begin_frame_args_;

  base::SimpleTestTickClock now_src_;
  scoped_refptr<base::NullTaskRunner> task_runner_;
  SurfaceManager surface_manager_;
  gpu::SharedImageManager shared_image_manager_;
  gpu::SyncPointManager sync_point_manager_;
  std::unique_ptr<gpu::Scheduler> gpu_scheduler_ =
      gpu::Scheduler::Create(&sync_point_manager_);
  DisplayResourceProviderSoftware resource_provider_;
  SurfaceAggregator aggregator_;
  std::unique_ptr<TestDisplayDamageTracker> damage_tracker_;
  FakeDisplaySchedulerClient client_;
  std::unique_ptr<TestDisplayScheduler> scheduler_;
};

void DisplaySchedulerTest::SetUp() {
  scheduler_ = std::make_unique<TestDisplayScheduler>(
      damage_tracker_.get(), &fake_begin_frame_source_, &surface_manager_,
      task_runner_.get(), PendingSwapParams(kMaxPendingSwaps),
      wait_for_all_surfaces_before_draw_);
  damage_tracker_->SetRootFrameMissingForTest(false);
  scheduler_->SetClient(&client_);
  scheduler_->SetTickClockForTesting(&now_src_);
}

TEST_F(DisplaySchedulerTest, ResizeHasLateDeadlineUntilNewRootSurface) {
  SurfaceId root_surface_id1(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));
  SurfaceId root_surface_id2(
      kArbitraryFrameSinkId,
      LocalSurfaceId(2, base::UnguessableToken::Create()));
  SurfaceId sid1(kArbitraryFrameSinkId,
                 LocalSurfaceId(3, base::UnguessableToken::Create()));
  base::TimeTicks late_deadline;

  scheduler_->SetVisible(true);

  // Go trough an initial BeginFrame cycle with the root surface.
  AdvanceTimeAndBeginFrameForTest(std::vector<SurfaceId>());
  SetNewRootSurface(root_surface_id1);
  scheduler_->BeginFrameDeadlineForTest();

  // Resize on the next begin frame cycle should cause the deadline to wait
  // for a new root surface.
  AdvanceTimeAndBeginFrameForTest({root_surface_id1});
  late_deadline = now_src().NowTicks() + BeginFrameArgs::DefaultInterval();
  SurfaceDamaged(sid1);
  EXPECT_GT(late_deadline, scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  damage_tracker_->DisplayResized();
  EXPECT_EQ(late_deadline, scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  damage_tracker_->OnSurfaceMarkedForDestruction(root_surface_id1);
  SetNewRootSurface(root_surface_id2);
  EXPECT_GE(now_src().NowTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  scheduler_->BeginFrameDeadlineForTest();

  // Verify deadline goes back to normal after resize.
  AdvanceTimeAndBeginFrameForTest({root_surface_id2, sid1});
  late_deadline = now_src().NowTicks() + BeginFrameArgs::DefaultInterval();
  SurfaceDamaged(sid1);
  EXPECT_GT(late_deadline, scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  SurfaceDamaged(root_surface_id2);
  EXPECT_GE(now_src().NowTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  scheduler_->BeginFrameDeadlineForTest();
}

TEST_F(DisplaySchedulerTest, ResizeHasLateDeadlineUntilDamagedSurface) {
  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));
  SurfaceId sid1(kArbitraryFrameSinkId,
                 LocalSurfaceId(2, base::UnguessableToken::Create()));
  base::TimeTicks late_deadline;

  scheduler_->SetVisible(true);

  // Go trough an initial BeginFrame cycle with the root surface.
  AdvanceTimeAndBeginFrameForTest(std::vector<SurfaceId>());
  SetNewRootSurface(root_surface_id);
  scheduler_->BeginFrameDeadlineForTest();

  // Resize on the next begin frame cycle should cause the deadline to wait
  // for a new root surface.
  AdvanceTimeAndBeginFrameForTest({root_surface_id});
  late_deadline = now_src().NowTicks() + BeginFrameArgs::DefaultInterval();
  SurfaceDamaged(sid1);
  EXPECT_GT(late_deadline, scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  damage_tracker_->DisplayResized();
  EXPECT_EQ(late_deadline, scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  SurfaceDamaged(root_surface_id);
  EXPECT_GE(now_src().NowTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  scheduler_->BeginFrameDeadlineForTest();

  // Verify deadline goes back to normal after resize.
  AdvanceTimeAndBeginFrameForTest({root_surface_id, sid1});
  late_deadline = now_src().NowTicks() + BeginFrameArgs::DefaultInterval();
  SurfaceDamaged(sid1);
  EXPECT_GT(late_deadline, scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  SurfaceDamaged(root_surface_id);
  EXPECT_GE(now_src().NowTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  scheduler_->BeginFrameDeadlineForTest();
}

TEST_F(DisplaySchedulerTest, SurfaceDamaged) {
  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));
  SurfaceId sid1(kArbitraryFrameSinkId,
                 LocalSurfaceId(2, base::UnguessableToken::Create()));
  SurfaceId sid2(kArbitraryFrameSinkId,
                 LocalSurfaceId(3, base::UnguessableToken::Create()));

  scheduler_->SetVisible(true);
  SetNewRootSurface(root_surface_id);
  EXPECT_EQ(BeginFrameAck(), client_.last_begin_frame_ack());

  // Set surface1 as active via SurfaceDamageExpected().
  AdvanceTimeAndBeginFrameForTest({sid1});
  EXPECT_EQ(BeginFrameAck(), client_.last_begin_frame_ack());

  // Damage only from surface 2 (inactive) does not trigger deadline early.
  SurfaceDamaged(sid2);
  EXPECT_TRUE(scheduler_->has_pending_surfaces());
  EXPECT_LT(now_src().NowTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());

  // Damage from surface 1 triggers deadline early.
  SurfaceDamaged(sid1);
  EXPECT_FALSE(scheduler_->has_pending_surfaces());
  EXPECT_GE(now_src().NowTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  scheduler_->BeginFrameDeadlineForTest();
  EXPECT_EQ(BeginFrameAck(last_begin_frame_args_, true),
            client_.last_begin_frame_ack());

  // Set both surface 1 and 2 as active via SurfaceDamageExpected().
  AdvanceTimeAndBeginFrameForTest({sid1, sid2});

  // Deadline doesn't trigger early until surface 1 and 2 are both damaged.
  EXPECT_LT(now_src().NowTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  SurfaceDamaged(sid1);
  EXPECT_LT(now_src().NowTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  SurfaceDamaged(sid2);
  EXPECT_GE(now_src().NowTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  scheduler_->BeginFrameDeadlineForTest();
  EXPECT_EQ(BeginFrameAck(last_begin_frame_args_, true),
            client_.last_begin_frame_ack());

  // Surface damage with |!has_damage| triggers early deadline if other damage
  // exists.
  AdvanceTimeAndBeginFrameForTest({sid1, sid2});
  EXPECT_LT(now_src().NowTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  SurfaceDamaged(sid2);
  EXPECT_LT(now_src().NowTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  BeginFrameAck ack = AckForCurrentBeginFrame();
  ack.has_damage = false;
  damage_tracker_->SurfaceDamagedForTest(sid1, ack, false);
  EXPECT_GE(now_src().NowTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  scheduler_->BeginFrameDeadlineForTest();

  // Surface damage with |!has_damage| does not trigger early deadline if no
  // other damage exists.
  AdvanceTimeAndBeginFrameForTest({sid1});
  EXPECT_LT(now_src().NowTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  ack = AckForCurrentBeginFrame();
  ack.has_damage = false;
  damage_tracker_->SurfaceDamagedForTest(sid1, ack, false);
  EXPECT_LT(now_src().NowTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  scheduler_->BeginFrameDeadlineForTest();
  EXPECT_EQ(BeginFrameAck(last_begin_frame_args_, false),
            client_.last_begin_frame_ack());

  // System should be idle now.
  AdvanceTimeAndBeginFrameForTest(std::vector<SurfaceId>());
  EXPECT_FALSE(scheduler_->inside_begin_frame_deadline_interval());

  // Surface damage with |!display_damaged| does not affect needs_draw and
  // scheduler stays idle.
  damage_tracker_->SurfaceDamagedForTest(sid1, AckForCurrentBeginFrame(),
                                         false);
  EXPECT_FALSE(scheduler_->inside_begin_frame_deadline_interval());

  // Deadline should trigger early if child surfaces are idle and
  // we get damage on the root surface.
  damage_tracker_->OnSurfaceDamageExpected(root_surface_id,
                                           last_begin_frame_args_);
  EXPECT_FALSE(scheduler_->inside_begin_frame_deadline_interval());
  SurfaceDamaged(root_surface_id);
  EXPECT_GE(now_src().NowTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  scheduler_->BeginFrameDeadlineForTest();
}

class DisplaySchedulerWaitForAllSurfacesTest : public DisplaySchedulerTest {
 public:
  DisplaySchedulerWaitForAllSurfacesTest()
      : DisplaySchedulerTest(true /* wait_for_all_surfaces_before_draw */) {}
};

TEST_F(DisplaySchedulerWaitForAllSurfacesTest, WaitForAllSurfacesBeforeDraw) {
  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));
  SurfaceId sid1(kArbitraryFrameSinkId,
                 LocalSurfaceId(2, base::UnguessableToken::Create()));
  SurfaceId sid2(kArbitraryFrameSinkId,
                 LocalSurfaceId(3, base::UnguessableToken::Create()));

  scheduler_->SetVisible(true);
  SetNewRootSurface(root_surface_id);

  // Set surface1 as active via SurfaceDamageExpected().
  AdvanceTimeAndBeginFrameForTest({sid1});

  // Deadline is blocked indefinitely until surface 1 is damaged.
  EXPECT_EQ(base::TimeTicks::Max(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());

  // Damage only from surface 2 (inactive) does not change deadline.
  SurfaceDamaged(sid2);
  EXPECT_TRUE(scheduler_->has_pending_surfaces());
  EXPECT_EQ(base::TimeTicks::Max(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());

  // Damage from surface 1 triggers deadline immediately.
  SurfaceDamaged(sid1);
  EXPECT_FALSE(scheduler_->has_pending_surfaces());
  EXPECT_GE(now_src().NowTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  scheduler_->BeginFrameDeadlineForTest();

  // Surface damage with |!has_damage| triggers immediate deadline if other
  // damage exists.
  AdvanceTimeAndBeginFrameForTest({sid1, sid2});
  EXPECT_EQ(base::TimeTicks::Max(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  SurfaceDamaged(sid2);
  EXPECT_EQ(base::TimeTicks::Max(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  BeginFrameAck ack = AckForCurrentBeginFrame();
  ack.has_damage = false;
  damage_tracker_->SurfaceDamagedForTest(sid1, ack, false);
  EXPECT_GE(now_src().NowTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  scheduler_->BeginFrameDeadlineForTest();

  // Surface damage with |!has_damage| also triggers immediate deadline even if
  // no other damage exists.
  AdvanceTimeAndBeginFrameForTest({sid1});
  EXPECT_EQ(base::TimeTicks::Max(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  ack = AckForCurrentBeginFrame();
  ack.has_damage = false;
  damage_tracker_->SurfaceDamagedForTest(sid1, ack, false);
  EXPECT_GE(now_src().NowTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  // Stray BeginFrameAcks for older BeginFrames are ignored.
  ack.frame_id.sequence_number--;
  damage_tracker_->SurfaceDamagedForTest(sid1, ack, false);
  // If the acknowledgment above was not ignored and instead updated the surface
  // state for sid1, the surface would become a pending surface again, and the
  // deadline would no longer be immediate. Since it is ignored, we are
  // expecting the deadline to remain immedate.
  EXPECT_GE(now_src().NowTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  scheduler_->BeginFrameDeadlineForTest();

  // System should be idle now because we had a frame without damage. Restore it
  // to active state (DisplayScheduler observing BeginFrames) for the next test.
  AdvanceTimeAndBeginFrameForTest(std::vector<SurfaceId>());
  EXPECT_FALSE(scheduler_->inside_begin_frame_deadline_interval());
  SurfaceDamaged(sid1);
  scheduler_->BeginFrameDeadlineForTest();

  // BeginFrame without expected surface damage triggers immediate deadline.
  AdvanceTimeAndBeginFrameForTest(std::vector<SurfaceId>());
  EXPECT_TRUE(scheduler_->inside_begin_frame_deadline_interval());
  EXPECT_GE(now_src().NowTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  scheduler_->BeginFrameDeadlineForTest();
}

TEST_F(DisplaySchedulerTest, SelectFutureFrameDeadline) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kSelectFutureFrameDeadline);
  auto swap_notifier = client_.NotifySwapsTo(scheduler_.get());

  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));
  scheduler_->SetVisible(true);
  SetNewRootSurface(root_surface_id);

  // 1. Preferred deadline in the past.
  now_src().Advance(base::Milliseconds(10));
  last_begin_frame_args_ = fake_begin_frame_source_.CreateBeginFrameArgs(
      BEGINFRAME_FROM_HERE, &now_src());
  BeginFrameArgs args = last_begin_frame_args_;
  // frame_time = 20ms.

  // Create possible deadlines.
  // Deadline 0 is in the past relative to "now".
  base::TimeDelta latch_delta0 = base::Milliseconds(5);
  base::TimeDelta latch_delta1 = base::Milliseconds(50);
  args.possible_deadlines = PossibleDeadlines(
      /*os_preferred_index=*/0,
      {PossibleDeadline(100, latch_delta0, base::Milliseconds(15)),
       PossibleDeadline(101, latch_delta1, base::Milliseconds(60))});

  // Advance time so that now > frame_time + latch_delta0.
  now_src().Advance(latch_delta0 + base::Milliseconds(1));
  // now = 20 + 5 + 1 = 26ms.

  scheduler_->OnBeginFrameForScheduling(args);

  SurfaceDamaged(root_surface_id);
  scheduler_->BeginFrameDeadlineForTest();

  // Should have picked vsync_id 101 because 100 was in the past.
  EXPECT_EQ(101, client().last_params().choreographer_vsync_id);
  scheduler_->DidReceiveSwapBuffersAck();
  // Last targeted latch time = 20 + 50 = 70ms.

  // 2. Preferred deadline before last targeted latch time (70ms), and the next
  // candidate within half-VSync slot tolerance (8.33ms).
  now_src().Advance(base::Milliseconds(10));
  // now = 36ms.
  last_begin_frame_args_ = fake_begin_frame_source_.CreateBeginFrameArgs(
      BEGINFRAME_FROM_HERE, &now_src());
  args = last_begin_frame_args_;
  // frame_time = 36ms.
  // Deadline 200 latch time: 36 + 10 = 46ms (< 70ms).
  // Deadline 201 latch time: 36 + 40 = 76ms (within 8.33ms tolerance of 70ms).
  // Deadline 202 latch time: 36 + 50 = 86ms (> 78.33ms).
  args.possible_deadlines = PossibleDeadlines(
      /*os_preferred_index=*/0,
      {PossibleDeadline(200, base::Milliseconds(10), base::Milliseconds(15)),
       PossibleDeadline(201, base::Milliseconds(40), base::Milliseconds(45)),
       PossibleDeadline(202, base::Milliseconds(50), base::Milliseconds(55))});

  scheduler_->OnBeginFrameForScheduling(args);
  SurfaceDamaged(root_surface_id);
  scheduler_->BeginFrameDeadlineForTest();

  // Should have picked vsync_id 202 because 200 (46ms) precedes the last
  // targeted latch time (70ms) and 201 (76ms) collides within slot tolerance.
  EXPECT_EQ(202, client().last_params().choreographer_vsync_id);
}

TEST_F(DisplaySchedulerTest, OutputSurfaceLost) {
  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));
  SurfaceId sid1(kArbitraryFrameSinkId,
                 LocalSurfaceId(2, base::UnguessableToken::Create()));

  scheduler_->SetVisible(true);
  SetNewRootSurface(root_surface_id);

  // DrawAndSwap normally.
  AdvanceTimeAndBeginFrameForTest({sid1});
  EXPECT_LT(now_src().NowTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  EXPECT_EQ(0, client_.draw_and_swap_count());
  SurfaceDamaged(sid1);
  scheduler_->BeginFrameDeadlineForTest();
  EXPECT_EQ(1, client_.draw_and_swap_count());

  // Deadline triggers immediately on OutputSurfaceLost.
  AdvanceTimeAndBeginFrameForTest({sid1});
  EXPECT_LT(now_src().NowTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  scheduler_->OutputSurfaceLost();
  EXPECT_GE(now_src().NowTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());

  // Deadline does not DrawAndSwap after OutputSurfaceLost.
  EXPECT_EQ(1, client_.draw_and_swap_count());
  SurfaceDamaged(sid1);
  scheduler_->BeginFrameDeadlineForTest();
  EXPECT_EQ(1, client_.draw_and_swap_count());
}

TEST_F(DisplaySchedulerTest, VisibleWithoutDamageNoTicks) {
  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));

  EXPECT_EQ(0u, fake_begin_frame_source_.num_observers());
  scheduler_->SetVisible(true);

  // When becoming visible, don't start listening for begin frames until there
  // is some damage.
  EXPECT_EQ(0u, fake_begin_frame_source_.num_observers());
  SetNewRootSurface(root_surface_id);

  EXPECT_EQ(1u, fake_begin_frame_source_.num_observers());
}

TEST_F(DisplaySchedulerTest, VisibleWithDamageTicks) {
  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));
  SurfaceId sid1(kArbitraryFrameSinkId,
                 LocalSurfaceId(2, base::UnguessableToken::Create()));

  SetNewRootSurface(root_surface_id);

  // When there is damage, start listening for begin frames once becoming
  // visible.
  EXPECT_EQ(0u, fake_begin_frame_source_.num_observers());
  scheduler_->SetVisible(true);

  EXPECT_EQ(1u, fake_begin_frame_source_.num_observers());
}

TEST_F(DisplaySchedulerTest, Visibility) {
  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));
  SurfaceId sid1(kArbitraryFrameSinkId,
                 LocalSurfaceId(2, base::UnguessableToken::Create()));

  // Set the root surface.
  SetNewRootSurface(root_surface_id);
  scheduler_->SetVisible(true);
  EXPECT_EQ(1u, fake_begin_frame_source_.num_observers());

  // DrawAndSwap normally.
  AdvanceTimeAndBeginFrameForTest({sid1});
  EXPECT_LT(now_src().NowTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  EXPECT_EQ(0, client_.draw_and_swap_count());
  SurfaceDamaged(sid1);
  scheduler_->BeginFrameDeadlineForTest();
  EXPECT_EQ(1, client_.draw_and_swap_count());

  AdvanceTimeAndBeginFrameForTest({sid1});
  EXPECT_LT(now_src().NowTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());

  // Become not visible.
  scheduler_->SetVisible(false);

  // It will stop listening for begin frames after the current deadline.
  EXPECT_EQ(1u, fake_begin_frame_source_.num_observers());

  // Deadline does not DrawAndSwap when not visible.
  EXPECT_EQ(1, client_.draw_and_swap_count());
  scheduler_->BeginFrameDeadlineForTest();
  EXPECT_EQ(1, client_.draw_and_swap_count());
  // Now it stops listening for begin frames.
  EXPECT_EQ(0u, fake_begin_frame_source_.num_observers());

  // Does not start listening for begin frames when becoming visible without
  // damage.
  scheduler_->SetVisible(true);
  EXPECT_EQ(0u, fake_begin_frame_source_.num_observers());
  scheduler_->SetVisible(false);

  // Does not start listening for begin frames when damage arrives.
  SurfaceDamaged(sid1);
  EXPECT_EQ(0u, fake_begin_frame_source_.num_observers());

  // But does when becoming visible with damage again.
  scheduler_->SetVisible(true);
  EXPECT_EQ(1u, fake_begin_frame_source_.num_observers());
}

TEST_F(DisplaySchedulerTest, ResizeCausesSwap) {
  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));
  SurfaceId sid1(kArbitraryFrameSinkId,
                 LocalSurfaceId(2, base::UnguessableToken::Create()));

  scheduler_->SetVisible(true);
  SetNewRootSurface(root_surface_id);

  // DrawAndSwap normally.
  AdvanceTimeAndBeginFrameForTest({sid1});
  EXPECT_LT(now_src().NowTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  EXPECT_EQ(0, client_.draw_and_swap_count());
  SurfaceDamaged(sid1);
  scheduler_->BeginFrameDeadlineForTest();
  EXPECT_EQ(1, client_.draw_and_swap_count());

  damage_tracker_->DisplayResized();
  AdvanceTimeAndBeginFrameForTest(std::vector<SurfaceId>());
  // DisplayResizedd should trigger a swap to happen.
  scheduler_->BeginFrameDeadlineForTest();
  EXPECT_EQ(2, client_.draw_and_swap_count());
}

TEST_F(DisplaySchedulerTest, RootFrameMissing) {
  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));
  SurfaceId sid1(kArbitraryFrameSinkId,
                 LocalSurfaceId(2, base::UnguessableToken::Create()));
  base::TimeTicks late_deadline;

  scheduler_->SetVisible(true);
  SetNewRootSurface(root_surface_id);

  // DrawAndSwap normally.
  AdvanceTimeAndBeginFrameForTest({sid1});
  EXPECT_LT(now_src().NowTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  EXPECT_EQ(0, client_.draw_and_swap_count());
  SurfaceDamaged(sid1);
  scheduler_->BeginFrameDeadlineForTest();
  EXPECT_EQ(1, client_.draw_and_swap_count());

  // Deadline triggers late while root frame is missing.
  AdvanceTimeAndBeginFrameForTest({sid1});
  late_deadline = now_src().NowTicks() + BeginFrameArgs::DefaultInterval();
  SurfaceDamaged(sid1);
  EXPECT_GT(late_deadline, scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  damage_tracker_->SetRootFrameMissingForTest(true);
  EXPECT_EQ(late_deadline, scheduler_->DesiredBeginFrameDeadlineTimeForTest());

  // Deadline does not DrawAndSwap while root frame is missing.
  EXPECT_EQ(1, client_.draw_and_swap_count());
  SurfaceDamaged(sid1);
  scheduler_->BeginFrameDeadlineForTest();
  EXPECT_EQ(1, client_.draw_and_swap_count());

  //  Deadline triggers normally when root frame is not missing.
  AdvanceTimeAndBeginFrameForTest({sid1, root_surface_id});
  EXPECT_FALSE(scheduler_->inside_begin_frame_deadline_interval());
  SurfaceDamaged(sid1);

  // The deadline is not updated because the display scheduler does not receive
  // a BeginFrame while the root frame is missing.
  EXPECT_EQ(late_deadline, scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  damage_tracker_->SetRootFrameMissingForTest(false);
  EXPECT_FALSE(scheduler_->inside_begin_frame_deadline_interval());
  scheduler_->RunMissedBeginFrameIfScheduled();
  EXPECT_TRUE(scheduler_->inside_begin_frame_deadline_interval());
  EXPECT_LT(base::TimeTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  SurfaceDamaged(root_surface_id);
  EXPECT_EQ(base::TimeTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());

  EXPECT_EQ(1, client_.draw_and_swap_count());
  scheduler_->BeginFrameDeadlineForTest();
  EXPECT_EQ(2, client_.draw_and_swap_count());
}

TEST_F(DisplaySchedulerTest, RootFrameMissingDoesNotDrawSynchronously) {
  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));
  SurfaceId sid1(kArbitraryFrameSinkId,
                 LocalSurfaceId(2, base::UnguessableToken::Create()));

  scheduler_->SetVisible(true);
  SetNewRootSurface(root_surface_id);
  damage_tracker_->SetRootFrameMissingForTest(true);

  // Start a BeginFrame while the root frame is missing and damage a child
  // surface so `needs_draw_` is true, with a late deadline scheduled.
  AdvanceTimeAndBeginFrameForTest({sid1});
  SurfaceDamaged(sid1);
  EXPECT_TRUE(scheduler_->inside_begin_frame_deadline_interval());
  EXPECT_EQ(1u, fake_begin_frame_source_.num_observers());

  // A second BeginFrame arrives before the previous late deadline fires.
  // OnBeginFrameContinuation runs the previous deadline (which stops observing
  // BeginFrames because the root frame is still missing) and starts a new
  // deadline interval.
  AdvanceTimeAndBeginFrameForTest({sid1, root_surface_id});
  EXPECT_EQ(0u, fake_begin_frame_source_.num_observers());
  EXPECT_TRUE(scheduler_->inside_begin_frame_deadline_interval());
  EXPECT_EQ(0, client_.draw_and_swap_count());

  // A third BeginFrame ticks on the source while the scheduler is not
  // observing.
  AdvanceTimeAndBeginFrameForTest({sid1, root_surface_id});
  EXPECT_EQ(0u, fake_begin_frame_source_.num_observers());
  EXPECT_TRUE(scheduler_->inside_begin_frame_deadline_interval());

  // When the root frame becomes available during surface activation,
  // OnRootFrameMissing(false) re-adds the BeginFrameObserver and receives a
  // MISSED BeginFrame. It must not synchronously run DrawAndSwap().
  SurfaceDamaged(root_surface_id);
  EXPECT_EQ(1u, fake_begin_frame_source_.num_observers());
  EXPECT_EQ(0, client_.draw_and_swap_count());

  // Running the posted missed BeginFrame task triggers the pending deadline
  // from the second BeginFrame and draws asynchronously.
  scheduler_->RunMissedBeginFrameIfScheduled();
  EXPECT_EQ(1, client_.draw_and_swap_count());
  EXPECT_TRUE(scheduler_->inside_begin_frame_deadline_interval());
}

TEST_F(DisplaySchedulerTest, DidSwapBuffers) {
  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));
  SurfaceId sid1(kArbitraryFrameSinkId,
                 LocalSurfaceId(2, base::UnguessableToken::Create()));
  SurfaceId sid2(kArbitraryFrameSinkId,
                 LocalSurfaceId(3, base::UnguessableToken::Create()));

  scheduler_->SetVisible(true);
  SetNewRootSurface(root_surface_id);

  // Set surface 1 and 2 as active.
  AdvanceTimeAndBeginFrameForTest({sid1, sid2});

  // DrawAndSwap normally.
  EXPECT_LT(now_src().NowTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  EXPECT_EQ(0, client_.draw_and_swap_count());
  SurfaceDamaged(sid1);
  SurfaceDamaged(sid2);
  scheduler_->BeginFrameDeadlineForTest();
  EXPECT_EQ(1, client_.draw_and_swap_count());
  scheduler_->DidSwapBuffers();

  // Deadline triggers late when swap throttled.
  AdvanceTimeAndBeginFrameForTest({sid1, sid2});
  base::TimeTicks late_deadline =
      now_src().NowTicks() + BeginFrameArgs::DefaultInterval();
  // Damage surface 1, but not surface 2 so we avoid triggering deadline
  // early because all surfaces are ready.
  SurfaceDamaged(sid1);
  EXPECT_EQ(late_deadline, scheduler_->DesiredBeginFrameDeadlineTimeForTest());

  // Don't draw and swap in deadline while swap throttled.
  EXPECT_EQ(1, client_.draw_and_swap_count());
  scheduler_->BeginFrameDeadlineForTest();
  EXPECT_EQ(1, client_.draw_and_swap_count());

  // Deadline triggers normally once not swap throttled.
  // Damage from previous BeginFrame should cary over, so don't damage again.
  scheduler_->DidReceiveSwapBuffersAck();
  AdvanceTimeAndBeginFrameForTest({sid2});
  base::TimeTicks expected_deadline =
      last_begin_frame_args_.deadline -
      BeginFrameArgs::DefaultEstimatedDisplayDrawTime(
          last_begin_frame_args_.interval);
  EXPECT_EQ(expected_deadline,
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  // Still waiting for surface 2. Once it updates, deadline should trigger
  // immediately again.
  SurfaceDamaged(sid2);
  EXPECT_EQ(base::TimeTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
  // Draw and swap now that we aren't throttled.
  EXPECT_EQ(1, client_.draw_and_swap_count());
  scheduler_->BeginFrameDeadlineForTest();
  EXPECT_EQ(2, client_.draw_and_swap_count());
}

// This test verfies that we try to reschedule the deadline
// after any event that may change what deadline we want.
TEST_F(DisplaySchedulerTest, ScheduleBeginFrameDeadline) {
  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));
  SurfaceId sid1(kArbitraryFrameSinkId,
                 LocalSurfaceId(2, base::UnguessableToken::Create()));
  int count = 1;
  EXPECT_EQ(count, scheduler_->scheduler_begin_frame_deadline_count());

  scheduler_->SetVisible(true);
  EXPECT_EQ(++count, scheduler_->scheduler_begin_frame_deadline_count());

  scheduler_->SetVisible(true);
  EXPECT_EQ(count, scheduler_->scheduler_begin_frame_deadline_count());

  scheduler_->SetVisible(false);
  EXPECT_EQ(++count, scheduler_->scheduler_begin_frame_deadline_count());

  // Set the root surface while not visible.
  SetNewRootSurface(root_surface_id);
  EXPECT_EQ(++count, scheduler_->scheduler_begin_frame_deadline_count());

  scheduler_->SetVisible(true);
  EXPECT_EQ(++count, scheduler_->scheduler_begin_frame_deadline_count());

  // Set the root surface while visible.
  SetNewRootSurface(root_surface_id);
  EXPECT_EQ(++count, scheduler_->scheduler_begin_frame_deadline_count());

  AdvanceTimeAndBeginFrameForTest(std::vector<SurfaceId>());
  EXPECT_EQ(++count, scheduler_->scheduler_begin_frame_deadline_count());

  scheduler_->BeginFrameDeadlineForTest();
  scheduler_->DidSwapBuffers();
  AdvanceTimeAndBeginFrameForTest(std::vector<SurfaceId>());
  EXPECT_EQ(++count, scheduler_->scheduler_begin_frame_deadline_count());

  scheduler_->DidReceiveSwapBuffersAck();
  EXPECT_EQ(++count, scheduler_->scheduler_begin_frame_deadline_count());

  damage_tracker_->DisplayResized();
  EXPECT_EQ(++count, scheduler_->scheduler_begin_frame_deadline_count());

  SetNewRootSurface(root_surface_id);
  EXPECT_EQ(++count, scheduler_->scheduler_begin_frame_deadline_count());

  SurfaceDamaged(sid1);
  EXPECT_EQ(++count, scheduler_->scheduler_begin_frame_deadline_count());

  damage_tracker_->SetRootFrameMissingForTest(true);
  EXPECT_EQ(++count, scheduler_->scheduler_begin_frame_deadline_count());

  scheduler_->OutputSurfaceLost();
  EXPECT_EQ(++count, scheduler_->scheduler_begin_frame_deadline_count());
}

TEST_F(DisplaySchedulerTest, SetNeedsOneBeginFrame) {
  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));

  scheduler_->SetVisible(true);
  SetNewRootSurface(root_surface_id);

  // Make system idle.
  AdvanceTimeAndBeginFrameForTest({root_surface_id});
  SurfaceDamaged(root_surface_id);
  scheduler_->BeginFrameDeadlineForTest();
  AdvanceTimeAndBeginFrameForTest({root_surface_id});
  scheduler_->BeginFrameDeadlineForTest();

  AdvanceTimeAndBeginFrameForTest(std::vector<SurfaceId>());
  EXPECT_FALSE(scheduler_->inside_begin_frame_deadline_interval());

  // SetNeedsOneBeginFrame should make DisplayScheduler active for just a single
  // BeginFrame.
  scheduler_->SetNeedsOneBeginFrame(BeginFrameArgs(), false);
  EXPECT_TRUE(scheduler_->inside_begin_frame_deadline_interval());
  scheduler_->BeginFrameDeadlineForTest();
  EXPECT_EQ(BeginFrameAck(last_begin_frame_args_, false),
            client_.last_begin_frame_ack());

  // System should be idle again.
  AdvanceTimeAndBeginFrameForTest(std::vector<SurfaceId>());
  EXPECT_FALSE(scheduler_->inside_begin_frame_deadline_interval());
}

TEST_F(DisplaySchedulerTest, GpuBusyNotifications) {
  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));

  scheduler_->SetVisible(true);
  SetNewRootSurface(root_surface_id);

  // Swap one frame, since max pending swaps is 1 it puts us in a swap throttled
  // state.
  AdvanceTimeAndBeginFrameForTest({root_surface_id});
  EXPECT_EQ(scheduler_->current_frame_time(),
            last_begin_frame_args_.frame_time);
  EXPECT_EQ(client().draw_and_swap_count(), 0);
  SurfaceDamaged(root_surface_id);
  scheduler_->BeginFrameDeadlineForTest();
  EXPECT_EQ(client().draw_and_swap_count(), 1);
  scheduler_->DidSwapBuffers();
  EXPECT_TRUE(scheduler_->is_swap_throttled());

  // The next vsync should not be blocked from the swap throttling.
  EXPECT_FALSE(fake_begin_frame_source_.RequestCallbackOnGpuAvailable());

  // Send the next vsync, after which vsyncs will be blocked on busy gpu.
  EXPECT_TRUE(fake_begin_frame_source_.RequestCallbackOnGpuAvailable());

  // Ack the pending swap buffers, we should no longer be marked gpu busy.
  scheduler_->DidReceiveSwapBuffersAck();
  EXPECT_FALSE(fake_begin_frame_source_.RequestCallbackOnGpuAvailable());
}

TEST_F(DisplaySchedulerTest, OnBeginFrameDeadlineNoClient) {
  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));

  scheduler_->SetVisible(true);
  SetNewRootSurface(root_surface_id);

  AdvanceTimeAndBeginFrameForTest({root_surface_id});
  SurfaceDamaged(root_surface_id);

  // During teardown, we may get a BeginFrameDeadline while |client_| is null.
  // This should not crash.
  scheduler_->SetClient(nullptr);
  scheduler_->BeginFrameDeadlineForTest();
}

// Tests that when there is no dynamic scheduler adjustment, that the deadline
// is not shifted.
TEST_F(DisplaySchedulerTest, DefaultBeginFrameArgsDeadline) {
  const base::TimeTicks frame_time = base::TimeTicks() + k1Usec;
  const base::TimeTicks next_frame_time = frame_time + kVSyncInterval;
  BeginFrameArgs args =
      fake_begin_frame_source_.CreateBeginFrameArgsWithGenerator(
          frame_time, next_frame_time, kVSyncInterval);
  EXPECT_EQ(args.deadline, next_frame_time);
}

TEST_F(DisplaySchedulerTest, DoNotWaitWhenInteracting) {
  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));
  SurfaceId sid1(kArbitraryFrameSinkId,
                 LocalSurfaceId(2, base::UnguessableToken::Create()));
  SurfaceId sid2(kArbitraryFrameSinkId,
                 LocalSurfaceId(3, base::UnguessableToken::Create()));

  scheduler_->SetVisible(true);
  SetNewRootSurface(root_surface_id);
  EXPECT_EQ(BeginFrameAck(), client_.last_begin_frame_ack());

  AdvanceTimeAndBeginFrameForTest({sid1, sid2});
  EXPECT_EQ(BeginFrameAck(), client_.last_begin_frame_ack());

  BeginFrameAck ack = AckForCurrentBeginFrame();
  ack.has_damage = true;
  bool display_damaged = true;
  bool is_handling_interaction = true;
  damage_tracker_->SurfaceDamagedForTest(sid1, ack, display_damaged,
                                         is_handling_interaction);

  // Despite the fact that we have pending surfaces, we should still be
  // scheduled to draw immediately.
  EXPECT_TRUE(scheduler_->has_pending_surfaces());
  EXPECT_EQ(base::TimeTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
}

TEST_F(DisplaySchedulerTest, WaitWhenNotInteracting) {
  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));
  SurfaceId sid1(kArbitraryFrameSinkId,
                 LocalSurfaceId(2, base::UnguessableToken::Create()));
  SurfaceId sid2(kArbitraryFrameSinkId,
                 LocalSurfaceId(3, base::UnguessableToken::Create()));

  scheduler_->SetVisible(true);
  SetNewRootSurface(root_surface_id);
  EXPECT_EQ(BeginFrameAck(), client_.last_begin_frame_ack());

  AdvanceTimeAndBeginFrameForTest({sid1, sid2});
  EXPECT_EQ(BeginFrameAck(), client_.last_begin_frame_ack());

  BeginFrameAck ack = AckForCurrentBeginFrame();
  ack.has_damage = true;
  bool display_damaged = true;
  bool is_handling_interaction = false;
  damage_tracker_->SurfaceDamagedForTest(sid1, ack, display_damaged,
                                         is_handling_interaction);

  // Since the damage was not related to active scrolling, we should not be
  // attempting to draw immediately.
  EXPECT_TRUE(scheduler_->has_pending_surfaces());
  EXPECT_LT(base::TimeTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
}

TEST_F(DisplaySchedulerTest, ResetScrollingBitAfterDrawAndSwap) {
  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));
  SurfaceId sid1(kArbitraryFrameSinkId,
                 LocalSurfaceId(2, base::UnguessableToken::Create()));
  SurfaceId sid2(kArbitraryFrameSinkId,
                 LocalSurfaceId(3, base::UnguessableToken::Create()));

  scheduler_->SetVisible(true);
  SetNewRootSurface(root_surface_id);
  EXPECT_EQ(BeginFrameAck(), client_.last_begin_frame_ack());

  AdvanceTimeAndBeginFrameForTest({sid1, sid2});
  EXPECT_EQ(BeginFrameAck(), client_.last_begin_frame_ack());

  BeginFrameAck ack = AckForCurrentBeginFrame();
  ack.has_damage = true;
  bool display_damaged = true;
  bool is_handling_interaction = true;
  damage_tracker_->SurfaceDamagedForTest(sid1, ack, display_damaged,
                                         is_handling_interaction);

  // Despite the fact that we have pending surfaces, we should still be
  // scheduled to draw immediately.
  EXPECT_TRUE(scheduler_->has_pending_surfaces());
  EXPECT_EQ(base::TimeTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());

  // Trigger a draw and swap. This should reset the bit (even if the draw and
  // swap fails).
  client().SetNextDrawAndSwapFails();
  AdvanceTimeAndBeginFrameForTest({root_surface_id, sid1, sid2});

  is_handling_interaction = false;
  damage_tracker_->SurfaceDamagedForTest(sid1, ack, display_damaged,
                                         is_handling_interaction);
  EXPECT_TRUE(scheduler_->has_pending_surfaces());
  EXPECT_NE(base::TimeTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
}

TEST_F(DisplaySchedulerTest, ResetScrollingBitOnFrameFinished) {
  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));
  SurfaceId sid1(kArbitraryFrameSinkId,
                 LocalSurfaceId(2, base::UnguessableToken::Create()));
  SurfaceId sid2(kArbitraryFrameSinkId,
                 LocalSurfaceId(3, base::UnguessableToken::Create()));

  scheduler_->SetVisible(true);
  SetNewRootSurface(root_surface_id);
  EXPECT_EQ(BeginFrameAck(), client_.last_begin_frame_ack());

  AdvanceTimeAndBeginFrameForTest({sid1, sid2});
  EXPECT_EQ(BeginFrameAck(), client_.last_begin_frame_ack());

  BeginFrameAck ack = AckForCurrentBeginFrame();
  ack.has_damage = true;
  bool display_damaged = true;
  bool is_handling_interaction = true;
  damage_tracker_->SurfaceDamagedForTest(sid1, ack, display_damaged,
                                         is_handling_interaction);

  // Despite the fact that we have pending surfaces, we should still be
  // scheduled to draw immediately.
  EXPECT_TRUE(scheduler_->has_pending_surfaces());
  EXPECT_EQ(base::TimeTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());

  // Trigger a new frame. This should reset the bit even though, in this case,
  // we will not even attempt to draw.
  scheduler_->SetVisible(false);
  AdvanceTimeAndBeginFrameForTest({root_surface_id, sid1, sid2});

  is_handling_interaction = false;
  damage_tracker_->SurfaceDamagedForTest(sid1, ack, display_damaged,
                                         is_handling_interaction);
  EXPECT_TRUE(scheduler_->has_pending_surfaces());
  EXPECT_NE(base::TimeTicks(),
            scheduler_->DesiredBeginFrameDeadlineTimeForTest());
}

TEST_F(DisplaySchedulerTest, MaxPendingSwapsForRefreshRate) {
  PendingSwapParams params(2);  // 60Hz limit = 2
  params.max_pending_swaps_72hz = 3;
  params.max_pending_swaps_90hz = 4;
  params.max_pending_swaps_120hz = 5;

  auto custom_scheduler = std::make_unique<TestDisplayScheduler>(
      damage_tracker_.get(), &fake_begin_frame_source_, &surface_manager_,
      task_runner_.get(), params, wait_for_all_surfaces_before_draw_);
  custom_scheduler->SetClient(&client_);
  custom_scheduler->SetVisible(true);
  custom_scheduler->OnRootFrameMissing(false);
  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));

  auto trigger_frame = [&](base::TimeDelta interval) {
    base::TimeTicks now = now_src().NowTicks();
    BeginFrameArgs args =
        fake_begin_frame_source_.CreateBeginFrameArgsWithGenerator(
            now, now + interval, interval);
    args.possible_deadlines =
        PossibleDeadlines();  // Ensure we fall back to refresh rate logic

    damage_tracker_->ClearUndrawnSurfaces();
    custom_scheduler->OnDisplayDamaged(root_surface_id, BeginFrameId());
    custom_scheduler->OnBeginFrameForScheduling(args);
    custom_scheduler->BeginFrameDeadlineForTest();
  };

  trigger_frame(base::Milliseconds(16.666));  // 60Hz
  EXPECT_EQ(client_.last_params().max_pending_swaps, 2);

  trigger_frame(base::Milliseconds(13.888));  // 72Hz
  EXPECT_EQ(client_.last_params().max_pending_swaps, 3);

  trigger_frame(base::Milliseconds(11.111));  // 90Hz
  EXPECT_EQ(client_.last_params().max_pending_swaps, 4);

  trigger_frame(base::Milliseconds(8.333));  // 120Hz
  EXPECT_EQ(client_.last_params().max_pending_swaps, 5);
}

class DisplaySchedulerMultipleSwapsperVsyncTest : public DisplaySchedulerTest {
 public:
  DisplaySchedulerMultipleSwapsperVsyncTest() {
    multiple_swaps_feature_list_.InitAndEnableFeature(
        features::kAllowMultipleSwapsPerVsync);
  }

 private:
  base::test::ScopedFeatureList multiple_swaps_feature_list_;
};

TEST_F(DisplaySchedulerMultipleSwapsperVsyncTest, AllowMultipleSwapsPerVsync) {
  scheduler_->SetVisible(true);

  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));
  // Setup: Set root surface. Initial draw should NOT happen.
  damage_tracker_->SetNewRootSurface(root_surface_id);
  EXPECT_EQ(0, client_.draw_and_swap_count());
  EXPECT_FALSE(scheduler_->inside_begin_frame_deadline_interval());

  // --- VSYNC 1 ---
  // Send BF1.
  AdvanceTimeAndBeginFrameForTest({root_surface_id}, CreatePossibleDeadlines());
  // Should NOT draw immediately since it is current frame.
  EXPECT_TRUE(scheduler_->inside_begin_frame_deadline_interval());
  EXPECT_EQ(0, client_.draw_and_swap_count());

  // Damage for BF1 arrives ON TIME.
  BeginFrameAck bf1_ack(last_begin_frame_args_, true);
  damage_tracker_->SurfaceDamagedForTest(root_surface_id, bf1_ack, true);
  // Should NOT draw immediately.
  EXPECT_EQ(0, client_.draw_and_swap_count());

  // Trigger deadline manually to draw BF1.
  // Swap 1.
  scheduler_->BeginFrameDeadlineForTest();
  EXPECT_EQ(1, client_.draw_and_swap_count());
  EXPECT_FALSE(scheduler_->inside_begin_frame_deadline_interval());

  // Save BF1 args for later use.
  BeginFrameArgs bf1_args = last_begin_frame_args_;

  // Simulate client requesting next frame. This wakes up scheduler.
  scheduler_->SetNeedsOneBeginFrame(bf1_args, false);

  // --- VSYNC 2 ---
  // Send BF2.
  AdvanceTimeAndBeginFrameForTest({root_surface_id}, CreatePossibleDeadlines());
  EXPECT_TRUE(scheduler_->inside_begin_frame_deadline_interval());
  EXPECT_EQ(1, client_.draw_and_swap_count());

  // Trigger deadline for BF2 manually. No damage, so no draw.
  scheduler_->BeginFrameDeadlineForTest();
  EXPECT_EQ(1, client_.draw_and_swap_count());
  EXPECT_FALSE(scheduler_->inside_begin_frame_deadline_interval());

  BeginFrameArgs bf2_args = last_begin_frame_args_;

  // Late damage for BF2 arrives (after deadline, while idle).
  BeginFrameAck bf2_ack(bf2_args, true);
  damage_tracker_->SurfaceDamagedForTest(root_surface_id, bf2_ack, true);
  // Should not draw synchronously inside OnDisplayDamaged, but via posted task.
  EXPECT_EQ(1, client_.draw_and_swap_count());
  scheduler_->ForceSwapForPreviousFrameIfScheduled();
  // Swap 2.
  EXPECT_EQ(2, client_.draw_and_swap_count());
  EXPECT_FALSE(scheduler_->inside_begin_frame_deadline_interval());
  EXPECT_EQ(bf2_args.frame_id, client_.last_params().begin_frame_args.frame_id);
}

TEST_F(DisplaySchedulerMultipleSwapsperVsyncTest,
       AllowMultipleSwapsPerVsyncThreeVsyncs) {
  scheduler_->SetVisible(true);

  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));

  // Setup: Set root surface.
  damage_tracker_->SetNewRootSurface(root_surface_id);
  EXPECT_EQ(0, client_.draw_and_swap_count());

  // --- VSYNC 1 ---
  // Send BF1.
  AdvanceTimeAndBeginFrameForTest({root_surface_id}, CreatePossibleDeadlines());
  EXPECT_EQ(0, client_.draw_and_swap_count());
  EXPECT_TRUE(scheduler_->inside_begin_frame_deadline_interval());

  // Draw BF1 (Swap 1).
  scheduler_->BeginFrameDeadlineForTest();
  EXPECT_EQ(1, client_.draw_and_swap_count());
  EXPECT_FALSE(scheduler_->inside_begin_frame_deadline_interval());

  BeginFrameArgs bf1_args = last_begin_frame_args_;

  // Client requests BF2.
  // scheduler_->SetNeedsOneBeginFrame(bf1_args, false);

  // --- VSYNC 2 (Idle VSync) ---
  // Send BF2.
  const base::TimeDelta interval = last_begin_frame_args_.interval;
  const base::TimeDelta draw_time =
      BeginFrameArgs::DefaultEstimatedDisplayDrawTime(interval);
  const base::TimeDelta epsilon = base::Milliseconds(2);
  const base::TimeDelta latch_delta = interval + draw_time + epsilon;
  const base::TimeDelta present_delta = latch_delta + interval;

  PossibleDeadlines bf2_deadlines(
      /*os_preferred_index=*/0,
      {PossibleDeadline(1, latch_delta, present_delta)});
  AdvanceTimeAndBeginFrameForTest({root_surface_id}, bf2_deadlines);
  EXPECT_TRUE(scheduler_->inside_begin_frame_deadline_interval());
  EXPECT_EQ(1, client_.draw_and_swap_count());

  // Trigger deadline for BF2. No damage, so no draw.
  scheduler_->BeginFrameDeadlineForTest();
  EXPECT_EQ(1, client_.draw_and_swap_count());
  EXPECT_FALSE(scheduler_->inside_begin_frame_deadline_interval());

  BeginFrameArgs bf2_args = last_begin_frame_args_;

  // --- VSYNC 3 ---
  // Send BF3.
  AdvanceTimeAndBeginFrameForTest({root_surface_id}, CreatePossibleDeadlines());
  // Scheduler stopped observing begin frames after there was no damage in last
  // vsync.
  EXPECT_FALSE(scheduler_->inside_begin_frame_deadline_interval());
  EXPECT_EQ(1, client_.draw_and_swap_count());

  BeginFrameArgs bf3_args = last_begin_frame_args_;

  // Late damage for BF2 (Frame 2) arrives.
  BeginFrameAck bf2_ack(bf2_args, true);
  damage_tracker_->SurfaceDamagedForTest(root_surface_id, bf2_ack, true);

  // Causes Frame2 to be drawn when the posted immediate swap task runs.
  EXPECT_EQ(1, client_.draw_and_swap_count());
  scheduler_->ForceSwapForPreviousFrameIfScheduled();
  EXPECT_EQ(2, client_.draw_and_swap_count());
  EXPECT_FALSE(scheduler_->inside_begin_frame_deadline_interval());

  // Damage for BF3 (Frame 3) arrives.
  BeginFrameAck bf3_ack(bf3_args, true);
  damage_tracker_->SurfaceDamagedForTest(root_surface_id, bf3_ack, true);

  // Should NOT schedule an immediate swap for the current frame.
  scheduler_->ForceSwapForPreviousFrameIfScheduled();
  EXPECT_EQ(2, client_.draw_and_swap_count());

  // Trigger deadline for BF3 manually.
  // This will draw Frame3.
  scheduler_->BeginFrameDeadlineForTest();
  EXPECT_EQ(3, client_.draw_and_swap_count());
  EXPECT_FALSE(scheduler_->inside_begin_frame_deadline_interval());
}

TEST_F(DisplaySchedulerMultipleSwapsperVsyncTest,
       NoDoubleSyncDrawForSameFrameWhenIdle) {
  scheduler_->SetVisible(true);

  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));
  SurfaceId child1_sid(kArbitraryFrameSinkId,
                       LocalSurfaceId(2, base::UnguessableToken::Create()));
  SurfaceId child2_sid(kArbitraryFrameSinkId,
                       LocalSurfaceId(3, base::UnguessableToken::Create()));

  damage_tracker_->SetNewRootSurface(root_surface_id);
  EXPECT_EQ(0, client_.draw_and_swap_count());

  // --- VSYNC 1 ---
  // Send BF1.
  AdvanceTimeAndBeginFrameForTest({root_surface_id}, CreatePossibleDeadlines());
  EXPECT_EQ(0, client_.draw_and_swap_count());

  // Damage for BF1 (root) arrives on time.
  BeginFrameAck bf1_ack(last_begin_frame_args_, true);
  damage_tracker_->SurfaceDamagedForTest(root_surface_id, bf1_ack, true);

  // Trigger deadline manually to draw BF1.
  // Swap 1.
  scheduler_->BeginFrameDeadlineForTest();
  EXPECT_EQ(1, client_.draw_and_swap_count());

  BeginFrameArgs bf1_args = last_begin_frame_args_;
  scheduler_->SetNeedsOneBeginFrame(bf1_args, false);

  // --- VSYNC 2 ---
  // Send BF2.
  AdvanceTimeAndBeginFrameForTest({root_surface_id}, CreatePossibleDeadlines());
  EXPECT_EQ(1, client_.draw_and_swap_count());

  // Trigger deadline for BF2 manually (no damage) -> goes idle.
  scheduler_->BeginFrameDeadlineForTest();
  EXPECT_EQ(1, client_.draw_and_swap_count());
  EXPECT_FALSE(scheduler_->inside_begin_frame_deadline_interval());

  BeginFrameArgs bf2_args = last_begin_frame_args_;

  // Late damage for Child 1 (BF2) arrives.
  BeginFrameAck bf2_ack_child1(bf2_args, true);
  damage_tracker_->SurfaceDamagedForTest(child1_sid, bf2_ack_child1, true);
  EXPECT_EQ(1, client_.draw_and_swap_count());
  scheduler_->ForceSwapForPreviousFrameIfScheduled();
  // Swap 2.
  EXPECT_EQ(2, client_.draw_and_swap_count());
  EXPECT_EQ(bf2_args.frame_id, client_.last_params().begin_frame_args.frame_id);

  // Late damage for Child 2 (BF2) arrives.
  BeginFrameAck bf2_ack_child2(bf2_args, true);
  damage_tracker_->SurfaceDamagedForTest(child2_sid, bf2_ack_child2, true);
  scheduler_->ForceSwapForPreviousFrameIfScheduled();
  // Should NOT draw again because we already drew BF2.
  EXPECT_EQ(2, client_.draw_and_swap_count());
}

TEST_F(DisplaySchedulerMultipleSwapsperVsyncTest,
       NoMultipleSwapsPerVsyncWithoutDeadlines) {
  scheduler_->SetVisible(true);

  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));
  // --- VSYNC 1 ---
  // Send BF1.
  AdvanceTimeAndBeginFrameForTest(std::vector<SurfaceId>());
  SetNewRootSurface(root_surface_id);
  scheduler_->BeginFrameDeadlineForTest();
  EXPECT_EQ(1, client_.draw_and_swap_count());
  EXPECT_FALSE(scheduler_->inside_begin_frame_deadline_interval());

  // --- VSYNC 2 ---
  // Send BF2.
  AdvanceTimeAndBeginFrameForTest({root_surface_id});
  EXPECT_TRUE(scheduler_->inside_begin_frame_deadline_interval());
  EXPECT_EQ(1, client_.draw_and_swap_count());

  // Trigger deadline for BF2 manually. No damage, so no draw.
  scheduler_->BeginFrameDeadlineForTest();
  EXPECT_EQ(1, client_.draw_and_swap_count());
  EXPECT_FALSE(scheduler_->inside_begin_frame_deadline_interval());

  EXPECT_TRUE(last_begin_frame_args_.possible_deadlines.empty());
  // Late damage for BF2 arrives (after deadline, while idle).
  BeginFrameAck bf2_ack(last_begin_frame_args_, true);
  damage_tracker_->SurfaceDamagedForTest(root_surface_id, bf2_ack, true);
  scheduler_->ForceSwapForPreviousFrameIfScheduled();
  // Should NOT draw because we don't have possible deadlines.
  EXPECT_EQ(1, client_.draw_and_swap_count());
}

TEST_F(DisplaySchedulerMultipleSwapsperVsyncTest,
       DidFinishNotification_DrawnLate) {
  scheduler_->SetVisible(true);

  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));

  damage_tracker_->SetNewRootSurface(root_surface_id);

  // --- VSYNC 1 ---
  // Send BF1.
  AdvanceTimeAndBeginFrameForTest({root_surface_id}, CreatePossibleDeadlines());
  scheduler_->BeginFrameDeadlineForTest();

  // Verify BF1 finished as kDrawn.
  EXPECT_THAT(client_.GetAndClearDidFinishFrameCalls(),
              testing::ElementsAre(
                  testing::FieldsAre(last_begin_frame_args_.frame_id,
                                     DisplaySchedulerDrawResult::kDrawn)));

  // --- VSYNC 2 ---
  // Send BF2.
  AdvanceTimeAndBeginFrameForTest({root_surface_id}, CreatePossibleDeadlines());

  // Trigger deadline for BF2. No damage, so no draw.
  scheduler_->BeginFrameDeadlineForTest();

  EXPECT_THAT(client_.GetAndClearDidFinishFrameCalls(),
              testing::ElementsAre(testing::FieldsAre(
                  last_begin_frame_args_.frame_id,
                  DisplaySchedulerDrawResult::kMayDrawLate)));

  // Late damage for BF2 arrives (while idle).
  BeginFrameAck bf2_ack(last_begin_frame_args_, true);
  damage_tracker_->SurfaceDamagedForTest(root_surface_id, bf2_ack, true);
  scheduler_->ForceSwapForPreviousFrameIfScheduled();

  // Verify it was resolved as kDrawnLate.
  EXPECT_THAT(client_.GetAndClearDidFinishFrameCalls(),
              testing::ElementsAre(
                  testing::FieldsAre(last_begin_frame_args_.frame_id,
                                     DisplaySchedulerDrawResult::kDrawnLate)));
}

TEST_F(DisplaySchedulerMultipleSwapsperVsyncTest,
       NoMultipleSwapsPerVsyncIfDeadlineMissed) {
  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));
  scheduler_->SetVisible(true);
  SetNewRootSurface(root_surface_id);

  // --- VSYNC 1 ---
  // Send BF1.
  AdvanceTimeAndBeginFrameForTest(std::vector<SurfaceId>());
  SetNewRootSurface(root_surface_id);
  scheduler_->BeginFrameDeadlineForTest();
  EXPECT_EQ(1, client_.draw_and_swap_count());
  EXPECT_FALSE(scheduler_->inside_begin_frame_deadline_interval());

  const base::TimeDelta interval = last_begin_frame_args_.interval;
  const base::TimeDelta latch_delta = interval - base::Milliseconds(8);
  const base::TimeDelta present_delta = latch_delta + interval;
  PossibleDeadlines possible_deadlines(
      /*os_preferred_index=*/0,
      {PossibleDeadline(1, latch_delta, present_delta)});

  // --- VSYNC 2 ---
  // Send BF2.
  AdvanceTimeAndBeginFrameForTest({root_surface_id}, possible_deadlines);

  // Trigger deadline to draw BF2.
  scheduler_->BeginFrameDeadlineForTest();
  // No damage submitted and nothing new to draw and swap.
  EXPECT_EQ(1, client().draw_and_swap_count());

  // Advance time explicitly past BF2 latch.
  const base::TimeDelta draw_time =
      BeginFrameArgs::DefaultEstimatedDisplayDrawTime(interval);
  now_src().Advance(latch_delta - draw_time + base::Milliseconds(1));

  // Late damage for BF2 arrives.
  BeginFrameAck bf2_ack(last_begin_frame_args_, true);
  damage_tracker_->SurfaceDamagedForTest(root_surface_id, bf2_ack, true);
  scheduler_->ForceSwapForPreviousFrameIfScheduled();

  // Should NOT draw because deadline was missed.
  EXPECT_EQ(1, client().draw_and_swap_count());
}

TEST_F(DisplaySchedulerMultipleSwapsperVsyncTest,
       SwapForPreviousFrameBeforeNextBeginFrame) {
  scheduler_->SetVisible(true);

  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));
  damage_tracker_->SetNewRootSurface(root_surface_id);
  EXPECT_EQ(0, client_.draw_and_swap_count());

  // --- VSYNC 1 ---
  // Send BF1 and draw at deadline (Swap 1).
  AdvanceTimeAndBeginFrameForTest({root_surface_id}, CreatePossibleDeadlines());
  scheduler_->BeginFrameDeadlineForTest();
  EXPECT_EQ(1, client_.draw_and_swap_count());
  EXPECT_FALSE(scheduler_->inside_begin_frame_deadline_interval());

  // --- VSYNC 2 (Idle VSync) ---
  const base::TimeDelta interval = last_begin_frame_args_.interval;
  const base::TimeDelta draw_time =
      BeginFrameArgs::DefaultEstimatedDisplayDrawTime(interval);
  const base::TimeDelta epsilon = base::Milliseconds(2);
  const base::TimeDelta latch_delta = interval + draw_time + epsilon;
  const base::TimeDelta present_delta = latch_delta + interval;

  PossibleDeadlines bf2_deadlines(
      /*os_preferred_index=*/0,
      {PossibleDeadline(1, latch_delta, present_delta)});
  AdvanceTimeAndBeginFrameForTest({root_surface_id}, bf2_deadlines);
  EXPECT_TRUE(scheduler_->inside_begin_frame_deadline_interval());
  EXPECT_EQ(1, client_.draw_and_swap_count());

  // Trigger deadline for BF2 with no damage -> scheduler goes idle.
  scheduler_->BeginFrameDeadlineForTest();
  EXPECT_EQ(1, client_.draw_and_swap_count());
  EXPECT_FALSE(scheduler_->inside_begin_frame_deadline_interval());

  BeginFrameArgs bf2_args = last_begin_frame_args_;

  // Late damage for BF2 arrives before VSync 3. This posts
  // `swap_for_previous_frame_task_` and re-subscribes DisplayScheduler to
  // BeginFrameSource.
  BeginFrameAck bf2_ack(bf2_args, true);
  damage_tracker_->SurfaceDamagedForTest(root_surface_id, bf2_ack, true);
  EXPECT_EQ(1, client_.draw_and_swap_count());

  // --- VSYNC 3 ---
  // Send BF3 BEFORE `swap_for_previous_frame_task_` executes.
  // OnBeginFrame(BF3) should run the pending swap for BF2 (Swap 2) before
  // starting the BF3 deadline interval.
  AdvanceTimeAndBeginFrameForTest({root_surface_id}, CreatePossibleDeadlines());
  EXPECT_EQ(2, client_.draw_and_swap_count());
  EXPECT_EQ(bf2_args.frame_id, client_.last_params().begin_frame_args.frame_id);
  EXPECT_TRUE(scheduler_->inside_begin_frame_deadline_interval());

  BeginFrameArgs bf3_args = last_begin_frame_args_;

  // Damage for BF3 arrives and draws at BF3 deadline (Swap 3).
  BeginFrameAck bf3_ack(bf3_args, true);
  damage_tracker_->SurfaceDamagedForTest(root_surface_id, bf3_ack, true);
  scheduler_->BeginFrameDeadlineForTest();
  EXPECT_EQ(3, client_.draw_and_swap_count());
  EXPECT_EQ(bf3_args.frame_id, client_.last_params().begin_frame_args.frame_id);
  EXPECT_FALSE(scheduler_->inside_begin_frame_deadline_interval());
}

TEST_F(DisplaySchedulerTest, NoSyncDrawForCurrentFrameWhenPendingSurfaces) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kAllowMultipleSwapsPerVsync);

  scheduler_.reset();

  PendingSwapParams params(2);
  auto custom_scheduler = std::make_unique<TestDisplayScheduler>(
      damage_tracker_.get(), &fake_begin_frame_source_, &surface_manager_,
      task_runner_.get(), params, wait_for_all_surfaces_before_draw_);
  custom_scheduler->SetClient(&client_);
  custom_scheduler->SetVisible(true);

  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));
  SurfaceId child_sid(kArbitraryFrameSinkId,
                      LocalSurfaceId(2, base::UnguessableToken::Create()));

  damage_tracker_->SetNewRootSurface(root_surface_id);
  // Initial draw should NOT happen.
  EXPECT_EQ(0, client_.draw_and_swap_count());

  // 1. Send BF1 to clear initial damage.
  AdvanceTimeAndBeginFrameForTest({root_surface_id});
  // Should NOT draw immediately.
  EXPECT_EQ(0, client_.draw_and_swap_count());
  EXPECT_TRUE(custom_scheduler->inside_begin_frame_deadline_interval());

  // Trigger deadline manually to draw BF1.
  custom_scheduler->BeginFrameDeadlineForTest();
  EXPECT_EQ(1, client_.draw_and_swap_count());
  EXPECT_FALSE(custom_scheduler->inside_begin_frame_deadline_interval());

  // Save BF1 args for later use.
  BeginFrameArgs bf1_args = last_begin_frame_args_;

  // Simulate client requesting next frame. This wakes up scheduler.
  custom_scheduler->SetNeedsOneBeginFrame(bf1_args, false);

  // 2. Send BF2, expecting damage from root and child.
  AdvanceTimeAndBeginFrameForTest({root_surface_id, child_sid});
  EXPECT_TRUE(custom_scheduler->inside_begin_frame_deadline_interval());
  EXPECT_EQ(1, client_.draw_and_swap_count());

  // Damage for BF2 arrives ONLY for root surface.
  BeginFrameAck bf2_ack(last_begin_frame_args_, true);
  damage_tracker_->SurfaceDamagedForTest(root_surface_id, bf2_ack, true);

  // Since child_sid is still pending, it should NOT draw immediately.
  EXPECT_EQ(1, client_.draw_and_swap_count());
  EXPECT_TRUE(custom_scheduler->inside_begin_frame_deadline_interval());

  // Now child_sid damage arrives.
  damage_tracker_->SurfaceDamagedForTest(child_sid, bf2_ack, true);

  // Since it is current frame, it should NOT draw immediately even when all
  // ready.
  EXPECT_EQ(1, client_.draw_and_swap_count());
  EXPECT_TRUE(custom_scheduler->inside_begin_frame_deadline_interval());

  // Trigger deadline manually to draw BF2.
  custom_scheduler->BeginFrameDeadlineForTest();
  EXPECT_EQ(2, client_.draw_and_swap_count());
  EXPECT_FALSE(custom_scheduler->inside_begin_frame_deadline_interval());
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(DisplaySchedulerTest, MaxPendingSwapsWithAndroidCustomDeadlines) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kUseAndroidCustomFrameDeadlines,
      {{"presentation_offset", "0"}});

  PendingSwapParams params(2);
  params.max_pending_swaps_120hz = 4;  // 120Hz limit = 4
  auto custom_scheduler = std::make_unique<TestDisplayScheduler>(
      damage_tracker_.get(), &fake_begin_frame_source_, &surface_manager_,
      task_runner_.get(), params, wait_for_all_surfaces_before_draw_);
  custom_scheduler->SetClient(&client_);
  custom_scheduler->SetVisible(true);
  custom_scheduler->OnRootFrameMissing(false);

  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));

  auto trigger_frame = [&](int allocated_buffers, bool large_deadline) {
    client_.SetCurrentAllocatedBuffers(allocated_buffers);
    base::TimeTicks now = now_src().NowTicks();
    base::TimeDelta interval = base::Milliseconds(8.33);  // 120Hz
    BeginFrameArgs args =
        fake_begin_frame_source_.CreateBeginFrameArgsWithGenerator(
            now, now + interval, interval);

    int multiplier = large_deadline ? 5 : 3;
    args.possible_deadlines = PossibleDeadlines(
        /*os_preferred_index=*/0,
        {PossibleDeadline(1, interval / 2, interval),
         PossibleDeadline(2, interval * (multiplier - 1),
                          interval * multiplier)});

    damage_tracker_->ClearUndrawnSurfaces();
    custom_scheduler->OnDisplayDamaged(root_surface_id, BeginFrameId());
    custom_scheduler->OnBeginFrameForScheduling(args);
    custom_scheduler->BeginFrameDeadlineForTest();
  };

  auto reset_sequence = [&]() {
    custom_scheduler->SetVisible(false);
    base::TimeTicks now = now_src().NowTicks();
    BeginFrameArgs args =
        fake_begin_frame_source_.CreateBeginFrameArgsWithGenerator(
            now, now + base::Milliseconds(8.33), base::Milliseconds(8.33));
    custom_scheduler->OnBeginFrameForScheduling(args);
    custom_scheduler->BeginFrameDeadlineForTest();
    custom_scheduler->SetVisible(true);
  };

  // 120Hz refresh rate limit is 4 swaps.

  // Case 1: Target = 3 swaps, allocated = 3.
  // max_allowed_swaps = std::max(3-1, 4) = 4.
  // Target (3) fits in max_allowed_swaps (4).
  // Expect result = 3 swaps.
  trigger_frame(3, false);
  EXPECT_EQ(client_.last_params().max_pending_swaps, 3);
  reset_sequence();

  // Case 2: Target = 3 swaps, allocated = 6.
  // max_allowed_swaps = std::max(6-1, 4) = 5.
  // Target (3) fits in max_allowed_swaps (5).
  // Expect result = 3 swaps.
  trigger_frame(6, false);
  EXPECT_EQ(client_.last_params().max_pending_swaps, 3);
  reset_sequence();

  // Case 3: Target = 5 swaps, allocated = 5.
  // max_allowed_swaps = std::max(5-1, 4) = 4.
  // Target (5) is clamped to max_allowed_swaps (4).
  // Expect result = 4 swaps.
  trigger_frame(5, true);
  EXPECT_EQ(client_.last_params().max_pending_swaps, 4);
  reset_sequence();

  // Case 4: Target = 5 swaps, allocated = 6.
  // max_allowed_swaps = std::max(6-1, 4) = 5.
  // Target (5) fits in max_allowed_swaps (5).
  // Expect result = 5 swaps.
  trigger_frame(6, true);
  EXPECT_EQ(client_.last_params().max_pending_swaps, 5);
}

TEST_F(DisplaySchedulerTest, MaxPendingSwapsTransition) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kUseAndroidCustomFrameDeadlines,
      {{"presentation_offset", "0"}});

  PendingSwapParams params(2);  // 60Hz limit = 2
  params.max_pending_swaps_90hz = 3;
  params.max_pending_swaps_120hz = 4;

  auto custom_scheduler = std::make_unique<TestDisplayScheduler>(
      damage_tracker_.get(), &fake_begin_frame_source_, &surface_manager_,
      task_runner_.get(), params, wait_for_all_surfaces_before_draw_);
  custom_scheduler->SetClient(&client_);
  custom_scheduler->SetVisible(true);
  custom_scheduler->OnRootFrameMissing(false);

  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));

  auto trigger_frame = [&](int allocated_buffers, base::TimeDelta interval,
                           int target_swaps) {
    client_.SetCurrentAllocatedBuffers(allocated_buffers);
    base::TimeTicks now = now_src().NowTicks();
    BeginFrameArgs args =
        fake_begin_frame_source_.CreateBeginFrameArgsWithGenerator(
            now, now + interval, interval);

    args.possible_deadlines = PossibleDeadlines(
        /*os_preferred_index=*/0,
        {PossibleDeadline(1, interval / 2, interval),
         PossibleDeadline(2, interval * target_swaps - interval / 2,
                          interval * target_swaps)});

    damage_tracker_->ClearUndrawnSurfaces();
    custom_scheduler->OnDisplayDamaged(root_surface_id, BeginFrameId());
    custom_scheduler->OnBeginFrameForScheduling(args);
    custom_scheduler->BeginFrameDeadlineForTest();
  };

  auto reset_sequence = [&]() {
    custom_scheduler->SetVisible(false);
    base::TimeTicks now = now_src().NowTicks();
    BeginFrameArgs args =
        fake_begin_frame_source_.CreateBeginFrameArgsWithGenerator(
            now, now + base::Milliseconds(8.33), base::Milliseconds(8.33));
    custom_scheduler->OnBeginFrameForScheduling(args);
    custom_scheduler->BeginFrameDeadlineForTest();
    custom_scheduler->SetVisible(true);
  };

  // Frame 0: 60Hz, 0 allocated (initial state), expect fallback to 2 swaps
  trigger_frame(0, base::Milliseconds(16.666), 2);
  EXPECT_EQ(client_.last_params().max_pending_swaps, 2);
  reset_sequence();

  // Frame 1: 60Hz, 3 allocated, expect 2 swaps
  trigger_frame(3, base::Milliseconds(16.666), 2);
  EXPECT_EQ(client_.last_params().max_pending_swaps, 2);
  reset_sequence();

  // Frame 2: 90Hz, 3 allocated, expect 3 swaps
  trigger_frame(3, base::Milliseconds(11.111), 3);
  EXPECT_EQ(client_.last_params().max_pending_swaps, 3);
  reset_sequence();

  // Frame 3: 120Hz, 3 allocated, expect 4 swaps (this signals client to grow)
  trigger_frame(3, base::Milliseconds(8.333), 4);
  EXPECT_EQ(client_.last_params().max_pending_swaps, 4);
  reset_sequence();

  // Frame 4: 60Hz, 5 allocated (client grew), expect 4 swaps (retains larger
  // limit)
  trigger_frame(5, base::Milliseconds(16.666), 4);
  EXPECT_EQ(client_.last_params().max_pending_swaps, 4);
}

class DisplaySchedulerNonSwappingDrawTest
    : public DisplaySchedulerTest,
      public testing::WithParamInterface<bool> {};

TEST_P(DisplaySchedulerNonSwappingDrawTest,
       NonSwappingDrawDoesNotCommitCustomDeadline) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kUseAndroidCustomFrameDeadlines,
      {{"presentation_offset", "-2"},
       {"sequence_strategy", "presentation_delta_locking"}});
  auto custom_scheduler = CreateCustomDeadlineScheduler();
  auto swap_notifier = client_.NotifySwapsTo(custom_scheduler.get());
  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));
  constexpr base::TimeDelta k120HzInterval = base::Microseconds(8333);
  client_.SetCurrentAllocatedBuffers(5);
  if (GetParam()) {
    client_.SetNextDrawSkipsSwap();
  } else {
    client_.SetNextDrawAndSwapFails();
  }
  const base::TimeTicks t0 = now_src().NowTicks();
  BeginFrameArgs bf1 =
      fake_begin_frame_source_.CreateBeginFrameArgsWithGenerator(
          t0, t0 + k120HzInterval, k120HzInterval);
  bf1.possible_deadlines = PossibleDeadlines(
      /*os_preferred_index=*/0,
      {PossibleDeadline(10, base::Milliseconds(28), base::Milliseconds(36))});
  custom_scheduler->OnDisplayDamaged(root_surface_id, BeginFrameId());
  custom_scheduler->OnBeginFrameForScheduling(bf1);
  custom_scheduler->BeginFrameDeadlineForTest();
  ASSERT_EQ(client_.draw_and_swap_count(), 1);
  ASSERT_EQ(client_.last_params().choreographer_vsync_id, 10);
  now_src().Advance(k120HzInterval);
  BeginFrameArgs bf2 =
      fake_begin_frame_source_.CreateBeginFrameArgsWithGenerator(
          now_src().NowTicks(), now_src().NowTicks() + k120HzInterval,
          k120HzInterval);
  bf2.possible_deadlines = PossibleDeadlines(
      /*os_preferred_index=*/0,
      {PossibleDeadline(20, base::Milliseconds(8), base::Milliseconds(16)),
       PossibleDeadline(21, base::Milliseconds(16), base::Milliseconds(24)),
       PossibleDeadline(22, base::Milliseconds(32), base::Milliseconds(40))});
  custom_scheduler->OnDisplayDamaged(root_surface_id, BeginFrameId());
  custom_scheduler->OnBeginFrameForScheduling(bf2);

  custom_scheduler->BeginFrameDeadlineForTest();

  EXPECT_EQ(client_.draw_and_swap_count(), 2);
  // Because bf1 did not swap, its 36ms deadline was not committed; bf2 starts a
  // new sequence and picks an earlier deadline (vsync_id 21, 24ms) instead of
  // holding bf1's 36ms presentation delta (vsync_id 22, 40ms).
  EXPECT_EQ(client_.last_params().choreographer_vsync_id, 21);
  EXPECT_LT(client_.last_params().selected_deadline->present_delta,
            bf1.possible_deadlines.GetDeadlineByIndex(0).present_delta);
}

INSTANTIATE_TEST_SUITE_P(All,
                         DisplaySchedulerNonSwappingDrawTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "SkipsSwap" : "DrawFails";
                         });

class FakeHintSession : public HintSession {
 public:
  FakeHintSession(base::flat_set<base::PlatformThreadId> initial_threads,
                  base::OnceClosure on_destroyed)
      : current_threads_(std::move(initial_threads)),
        on_destroyed_(std::move(on_destroyed)) {}
  ~FakeHintSession() override { std::move(on_destroyed_).Run(); }

  void UpdateTargetDuration(base::TimeDelta target_duration) override {}
  void ReportCpuCompletionTime(base::TimeDelta actual_duration,
                               base::TimeTicks draw_start,
                               BoostType preferable_boost_type) override {}
  void SetThreads(
      const base::flat_set<base::PlatformThreadId>& thread_ids) override {
    current_threads_ = thread_ids;
    ++set_threads_count_;
  }
  void NotifyWorkloadReset() override {}
  void NotifyWorkloadIncrease() override {}
  void SetPassiveVideoInterval(
      std::optional<base::TimeDelta> video_interval) override {}

  const base::flat_set<base::PlatformThreadId>& current_threads() const {
    return current_threads_;
  }
  int set_threads_count() const { return set_threads_count_; }

 private:
  base::flat_set<base::PlatformThreadId> current_threads_;
  base::OnceClosure on_destroyed_;
  int set_threads_count_ = 0;
};

class FakeHintSessionFactory : public HintSessionFactory {
 public:
  std::unique_ptr<HintSession> CreateSession(
      base::flat_set<base::PlatformThreadId> transient_thread_ids,
      base::TimeDelta target_duration) override {
    auto session = std::make_unique<FakeHintSession>(
        std::move(transient_thread_ids),
        base::BindOnce(&FakeHintSessionFactory::OnSessionDestroyed,
                       base::Unretained(this)));
    last_session_ = session.get();
    return session;
  }

  void WakeUp() override { wake_up_callbacks_.Notify(); }

  base::CallbackListSubscription AddWakeUpCallback(
      base::RepeatingClosure callback) override {
    return wake_up_callbacks_.Add(std::move(callback));
  }

  void NotifyWorkloadIncrease() override {}

  base::flat_set<base::PlatformThreadId> GetSessionThreadIds(
      base::flat_set<base::PlatformThreadId> transient_thread_ids) override {
    return transient_thread_ids;
  }

  FakeHintSession* last_session() const { return last_session_; }

 private:
  void OnSessionDestroyed() { last_session_ = nullptr; }

  raw_ptr<FakeHintSession> last_session_ = nullptr;
  base::RepeatingClosureList wake_up_callbacks_;
};

TEST_F(DisplaySchedulerTest, AdpfRestoreExcludedRendererMainOnWakeUp) {
  if (android_get_device_api_level() < __ANDROID_API_U__) {
    GTEST_SKIP() << "SetThreads requires Android U+";
  }

  FakeHintSessionFactory factory;
  DisplayScheduler scheduler(&fake_begin_frame_source_, task_runner_.get(),
                             PendingSwapParams(kMaxPendingSwaps), &factory,
                             /*wait_for_all_surfaces_before_draw=*/false);
  scheduler.SetTickClockForTesting(&now_src());
  scheduler.SetClient(&client_);

  const base::PlatformThreadId kAnimTid = base::PlatformThreadId::ForTest(100);
  const base::PlatformThreadId kRendererMainTid =
      base::PlatformThreadId::ForTest(200);

  // Initial non-scroll frame creates the session with both threads.
  scheduler.ReportFrameTime(base::Milliseconds(8), {kAnimTid, kRendererMainTid},
                            {}, now_src().NowTicks(),
                            HintSession::BoostType::kDefault);
  ASSERT_NE(factory.last_session(), nullptr);
  EXPECT_EQ(
      factory.last_session()->current_threads(),
      base::flat_set<base::PlatformThreadId>({kAnimTid, kRendererMainTid}));
  EXPECT_EQ(factory.last_session()->set_threads_count(), 0);

  // Scroll frame excludes kRendererMainTid and records it for wake-up restore.
  const base::TimeTicks pre_wake_up_draw = now_src().NowTicks();
  scheduler.ReportFrameTime(base::Milliseconds(8), {kAnimTid},
                            {kRendererMainTid}, pre_wake_up_draw,
                            HintSession::BoostType::kDefault);
  EXPECT_EQ(factory.last_session()->current_threads(),
            base::flat_set<base::PlatformThreadId>({kAnimTid}));
  EXPECT_EQ(factory.last_session()->set_threads_count(), 1);

  // WakeUp restores kRendererMainTid.
  now_src().Advance(base::Milliseconds(5));
  factory.WakeUp();
  EXPECT_EQ(
      factory.last_session()->current_threads(),
      base::flat_set<base::PlatformThreadId>({kAnimTid, kRendererMainTid}));
  EXPECT_EQ(factory.last_session()->set_threads_count(), 2);

  // A second consecutive WakeUp is a no-op (no extra SetThreads).
  factory.WakeUp();
  EXPECT_EQ(factory.last_session()->set_threads_count(), 2);

  // An in-flight scroll frame drawn before WakeUp() whose swap completes
  // afterward should not re-exclude kRendererMainTid.
  scheduler.ReportFrameTime(base::Milliseconds(8), {kAnimTid},
                            {kRendererMainTid}, pre_wake_up_draw,
                            HintSession::BoostType::kDefault);
  EXPECT_EQ(
      factory.last_session()->current_threads(),
      base::flat_set<base::PlatformThreadId>({kAnimTid, kRendererMainTid}));
  EXPECT_EQ(factory.last_session()->set_threads_count(), 2);

  // A subsequent non-scroll frame should not issue a redundant SetThreads.
  now_src().Advance(base::Milliseconds(16));
  scheduler.ReportFrameTime(base::Milliseconds(8), {kAnimTid, kRendererMainTid},
                            {}, now_src().NowTicks(),
                            HintSession::BoostType::kDefault);
  EXPECT_EQ(factory.last_session()->set_threads_count(), 2);

  // If the touch started a new scroll drawn after WakeUp(), kRendererMainTid
  // is excluded again.
  now_src().Advance(base::Milliseconds(16));
  scheduler.ReportFrameTime(base::Milliseconds(8), {kAnimTid},
                            {kRendererMainTid}, now_src().NowTicks(),
                            HintSession::BoostType::kDefault);
  EXPECT_EQ(factory.last_session()->current_threads(),
            base::flat_set<base::PlatformThreadId>({kAnimTid}));
  EXPECT_EQ(factory.last_session()->set_threads_count(), 3);
}

TEST_F(DisplaySchedulerTest,
       LowLatencyMetadata_PicksEarlySlotAndHoldsRefreshRateSwapLimit) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kUseAndroidCustomFrameDeadlines,
      {{"enable_navigation_low_latency", "true"},
       {"presentation_offset", "0"}});
  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));
  damage_tracker_->SetNewRootSurface(root_surface_id);
  auto custom_scheduler = CreateCustomDeadlineScheduler();
  auto swap_notifier = client_.NotifySwapsTo(custom_scheduler.get());
  client_.SetCurrentAllocatedBuffers(3);
  custom_scheduler->DidSwapBuffers();
  custom_scheduler->DidSwapBuffers();
  constexpr base::TimeDelta k120HzInterval = base::Microseconds(8333);
  auto make_bf = [&](base::TimeTicks t, int64_t base_id) {
    BeginFrameArgs bf =
        fake_begin_frame_source_.CreateBeginFrameArgsWithGenerator(
            t, t + k120HzInterval, k120HzInterval);
    bf.possible_deadlines = PossibleDeadlines(
        /*os_preferred_index=*/1,
        {PossibleDeadline(base_id, base::Microseconds(10),
                          base::Milliseconds(8)),
         PossibleDeadline(base_id + 1, base::Milliseconds(8),
                          base::Milliseconds(16)),
         PossibleDeadline(base_id + 2, base::Milliseconds(16),
                          base::Milliseconds(24)),
         PossibleDeadline(base_id + 3, base::Milliseconds(24),
                          base::Milliseconds(32))});
    return bf;
  };
  damage_tracker_->SetLowLatencyDamageForTest(/*has_damage=*/true);
  BeginFrameArgs bf1 = make_bf(now_src().NowTicks(), 100);
  custom_scheduler->OnDisplayDamaged(root_surface_id, BeginFrameId());
  custom_scheduler->OnBeginFrameForScheduling(bf1);
  damage_tracker_->SurfaceDamagedForTest(
      root_surface_id, BeginFrameAck(bf1, /*has_damage=*/true),
      /*display_damaged=*/true);

  custom_scheduler->BeginFrameDeadlineForTest();
  const int draw_count_bf1 = client_.draw_and_swap_count();
  const std::optional<int64_t> vsync_id_bf1 =
      client_.last_params().choreographer_vsync_id;
  const int max_swaps_bf1 = client_.last_params().max_pending_swaps;
  const bool cleared_after_draw = !damage_tracker_->HasDamageForLowLatency();
  // RequestCallbackOnGpuAvailable() returns false on the first call when
  // is_gpu_busy_ is true and true on the second; two false returns verify
  // DidSwapBuffers() did not mark the GPU busy during the low-latency swap.
  const bool gpu_busy_probe_1 =
      fake_begin_frame_source_.RequestCallbackOnGpuAvailable();
  const bool gpu_busy_probe_2 =
      fake_begin_frame_source_.RequestCallbackOnGpuAvailable();
  auto draw_non_low_latency = [&](int64_t base_id) {
    now_src().Advance(k120HzInterval);
    custom_scheduler->DidReceiveSwapBuffersAck();
    BeginFrameArgs bf = make_bf(now_src().NowTicks(), base_id);
    custom_scheduler->OnDisplayDamaged(root_surface_id, BeginFrameId());
    custom_scheduler->OnBeginFrameForScheduling(bf);
    damage_tracker_->SurfaceDamagedForTest(
        root_surface_id, BeginFrameAck(bf, /*has_damage=*/true),
        /*display_damaged=*/true);
    custom_scheduler->BeginFrameDeadlineForTest();
  };
  // Two non-low-latency draws hold via hysteresis before returning to buffered
  // selection on bf4. Ack one extra pending swap so buffered mode
  // (`current_allocated_buffers - 1 == 2`) is not swap-throttled on exit.
  draw_non_low_latency(200);
  const std::optional<int64_t> vsync_id_bf2 =
      client_.last_params().choreographer_vsync_id;
  draw_non_low_latency(300);
  const std::optional<int64_t> vsync_id_bf3 =
      client_.last_params().choreographer_vsync_id;
  custom_scheduler->DidReceiveSwapBuffersAck();
  draw_non_low_latency(400);

  EXPECT_EQ(draw_count_bf1, 1);
  EXPECT_EQ(vsync_id_bf1, 101);
  EXPECT_EQ(max_swaps_bf1, 4);
  EXPECT_TRUE(cleared_after_draw);
  EXPECT_FALSE(gpu_busy_probe_1);
  EXPECT_FALSE(gpu_busy_probe_2);
  EXPECT_EQ(vsync_id_bf2, 201);
  EXPECT_EQ(vsync_id_bf3, 301);
  EXPECT_EQ(client_.draw_and_swap_count(), 4);
  EXPECT_EQ(client_.last_params().choreographer_vsync_id, 403);
}

TEST_F(DisplaySchedulerTest,
       LowLatencyMetadata_LateSwapUsesLowLatencyDeadline) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{features::kAllowMultipleSwapsPerVsync, {}},
       {features::kUseAndroidCustomFrameDeadlines,
        {{"enable_navigation_low_latency", "true"},
         {"presentation_offset", "0"}}}},
      {});
  auto custom_scheduler = CreateCustomDeadlineScheduler();
  auto swap_notifier = client_.NotifySwapsTo(custom_scheduler.get());
  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));
  damage_tracker_->SetNewRootSurface(root_surface_id);
  client_.SetCurrentAllocatedBuffers(3);
  constexpr base::TimeDelta k120HzInterval = base::Microseconds(8333);
  auto make_bf = [&](base::TimeTicks t, int64_t base_id) {
    BeginFrameArgs bf =
        fake_begin_frame_source_.CreateBeginFrameArgsWithGenerator(
            t, t + k120HzInterval, k120HzInterval);
    bf.possible_deadlines = PossibleDeadlines(
        /*os_preferred_index=*/1,
        {PossibleDeadline(base_id, base::Microseconds(10),
                          base::Milliseconds(8)),
         PossibleDeadline(base_id + 1, base::Milliseconds(8),
                          base::Milliseconds(16)),
         PossibleDeadline(base_id + 2, base::Milliseconds(16),
                          base::Milliseconds(24)),
         PossibleDeadline(base_id + 3, base::Milliseconds(24),
                          base::Milliseconds(32))});
    return bf;
  };
  // Draw an initial root-surface frame so `custom_scheduler` stays observing
  // BeginFrames with `needs_draw_ == false` for the idle `bf1` below.
  BeginFrameArgs bf0 = make_bf(now_src().NowTicks(), 0);
  custom_scheduler->OnBeginFrameForScheduling(bf0);
  custom_scheduler->BeginFrameDeadlineForTest();
  ASSERT_EQ(client_.draw_and_swap_count(), 1);
  custom_scheduler->DidReceiveSwapBuffersAck();
  now_src().Advance(base::Seconds(1));
  BeginFrameArgs bf1 = make_bf(now_src().NowTicks(), 100);
  custom_scheduler->OnBeginFrameForScheduling(bf1);
  custom_scheduler->BeginFrameDeadlineForTest();
  ASSERT_EQ(client_.last_result(), DisplaySchedulerDrawResult::kMayDrawLate);

  // At +6ms, the low-latency 8ms latch cannot be met with ~2.78ms draw time, so
  // late low-latency damage skips drawing while preserving late-draw
  // eligibility for interaction damage arriving later in the same VSync.
  now_src().Advance(base::Milliseconds(6));
  damage_tracker_->SetLowLatencyDamageForTest(/*has_damage=*/true);
  damage_tracker_->SurfaceDamagedForTest(
      root_surface_id, BeginFrameAck(bf1, /*has_damage=*/true),
      /*display_damaged=*/true);
  custom_scheduler->ForceSwapForPreviousFrameIfScheduled();
  const int draws_after_too_late_low_latency = client_.draw_and_swap_count();
  damage_tracker_->SurfaceDamagedForTest(
      root_surface_id, BeginFrameAck(bf1, /*has_damage=*/true),
      /*display_damaged=*/true, /*is_handling_interaction=*/true);
  custom_scheduler->ForceSwapForPreviousFrameIfScheduled();
  const int draws_after_late_interaction = client_.draw_and_swap_count();
  const DisplaySchedulerDrawResult interaction_result = client_.last_result();
  custom_scheduler->DidReceiveSwapBuffersAck();
  // Advance past the 3s interaction grace period and start a fresh frame where
  // late low-latency damage arrives early enough (+3ms + ~2.78ms < 8ms) to draw
  // late on the early latch slot.
  now_src().Advance(base::Seconds(4));
  BeginFrameArgs bf2 = make_bf(now_src().NowTicks(), 200);
  custom_scheduler->OnBeginFrameForScheduling(bf2);
  custom_scheduler->BeginFrameDeadlineForTest();
  ASSERT_EQ(client_.last_result(), DisplaySchedulerDrawResult::kMayDrawLate);
  now_src().Advance(base::Milliseconds(3));
  damage_tracker_->SetLowLatencyDamageForTest(/*has_damage=*/true);
  damage_tracker_->SurfaceDamagedForTest(
      root_surface_id, BeginFrameAck(bf2, /*has_damage=*/true),
      /*display_damaged=*/true);
  custom_scheduler->ForceSwapForPreviousFrameIfScheduled();

  EXPECT_EQ(draws_after_too_late_low_latency, 1);
  EXPECT_EQ(draws_after_late_interaction, 2);
  EXPECT_EQ(interaction_result, DisplaySchedulerDrawResult::kDrawnLate);
  EXPECT_EQ(client_.draw_and_swap_count(), 3);
  EXPECT_EQ(client_.last_result(), DisplaySchedulerDrawResult::kDrawnLate);
  EXPECT_EQ(client_.last_params().choreographer_vsync_id, 201);
}

TEST_F(DisplaySchedulerTest, LowLatencyMetadata_SetVisibleFalseClearsDamage) {
  auto custom_scheduler = CreateCustomDeadlineScheduler();
  damage_tracker_->SetLowLatencyDamageForTest(/*has_damage=*/true);
  ASSERT_TRUE(damage_tracker_->HasDamageForLowLatency());

  custom_scheduler->SetVisible(false);

  EXPECT_FALSE(damage_tracker_->HasDamageForLowLatency());
}

TEST_F(DisplaySchedulerTest,
       LowLatencyMetadata_CapNotResetWhileActiveSurfacePrefersLowLatency) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kUseAndroidCustomFrameDeadlines,
      {{"enable_navigation_low_latency", "true"},
       {"presentation_offset", "0"}});
  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));
  damage_tracker_->SetNewRootSurface(root_surface_id);
  auto custom_scheduler = CreateCustomDeadlineScheduler();
  auto swap_notifier = client_.NotifySwapsTo(custom_scheduler.get());
  client_.SetCurrentAllocatedBuffers(3);
  constexpr base::TimeDelta k120HzInterval = base::Microseconds(8333);
  auto draw_frame = [&](int64_t base_id, bool has_damage,
                        bool has_active_surface) {
    damage_tracker_->SetLowLatencyDamageForTest(has_damage);
    damage_tracker_->SetActiveLowLatencySurfaceForTest(has_active_surface);
    const base::TimeTicks t = now_src().NowTicks();
    BeginFrameArgs bf =
        fake_begin_frame_source_.CreateBeginFrameArgsWithGenerator(
            t, t + k120HzInterval, k120HzInterval);
    bf.possible_deadlines = PossibleDeadlines(
        /*os_preferred_index=*/1,
        {PossibleDeadline(base_id, base::Microseconds(10),
                          base::Milliseconds(8)),
         PossibleDeadline(base_id + 1, base::Milliseconds(8),
                          base::Milliseconds(16)),
         PossibleDeadline(base_id + 2, base::Milliseconds(16),
                          base::Milliseconds(24)),
         PossibleDeadline(base_id + 3, base::Milliseconds(24),
                          base::Milliseconds(32))});
    custom_scheduler->OnDisplayDamaged(root_surface_id, BeginFrameId());
    custom_scheduler->OnBeginFrameForScheduling(bf);
    damage_tracker_->SurfaceDamagedForTest(
        root_surface_id, BeginFrameAck(bf, /*has_damage=*/true),
        /*display_damaged=*/true);
    custom_scheduler->BeginFrameDeadlineForTest();
    custom_scheduler->DidReceiveSwapBuffersAck();
    return client_.last_params().choreographer_vsync_id;
  };
  for (int i = 0; i < 5; ++i) {
    ASSERT_EQ(draw_frame(100 + i * 10, /*has_damage=*/true,
                         /*has_active_surface=*/true),
              100 + i * 10 + 1);
    now_src().Advance(kAndroidCustomFrameDeadlineNavigationMaxHoldDuration / 5);
  }

  const std::optional<int64_t> at_cap_vsync_id =
      draw_frame(200, /*has_damage=*/true, /*has_active_surface=*/true);
  now_src().Advance(k120HzInterval);
  const std::optional<int64_t> unrelated_draw_vsync_id =
      draw_frame(300, /*has_damage=*/false, /*has_active_surface=*/true);
  now_src().Advance(5 * k120HzInterval);
  const std::optional<int64_t> stuck_client_vsync_id =
      draw_frame(400, /*has_damage=*/true, /*has_active_surface=*/true);
  now_src().Advance(5 * k120HzInterval);
  const std::optional<int64_t> all_cleared_vsync_id =
      draw_frame(500, /*has_damage=*/false, /*has_active_surface=*/false);
  now_src().Advance(5 * k120HzInterval);
  const std::optional<int64_t> rearmed_vsync_id =
      draw_frame(600, /*has_damage=*/true, /*has_active_surface=*/true);

  EXPECT_EQ(at_cap_vsync_id, 203);
  EXPECT_EQ(unrelated_draw_vsync_id, 303);
  EXPECT_EQ(stuck_client_vsync_id, 403);
  EXPECT_EQ(all_cleared_vsync_id, 503);
  EXPECT_EQ(rearmed_vsync_id, 601);
}

TEST_F(DisplaySchedulerTest,
       LowLatencyMetadata_RootDrawResetsTrippedChildSurfaceCap) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kUseAndroidCustomFrameDeadlines,
      {{"enable_navigation_low_latency", "true"},
       {"presentation_offset", "0"}});
  SurfaceId root_surface_id(
      kArbitraryFrameSinkId,
      LocalSurfaceId(1, base::UnguessableToken::Create()));
  damage_tracker_->SetNewRootSurface(root_surface_id);
  auto custom_scheduler = CreateCustomDeadlineScheduler();
  auto swap_notifier = client_.NotifySwapsTo(custom_scheduler.get());
  client_.SetCurrentAllocatedBuffers(3);
  constexpr base::TimeDelta k120HzInterval = base::Microseconds(8333);
  auto draw_frame = [&](int64_t base_id, bool has_damage,
                        bool has_active_surface) {
    damage_tracker_->SetLowLatencyDamageForTest(has_damage);
    damage_tracker_->SetActiveLowLatencySurfaceForTest(has_active_surface);
    const base::TimeTicks t = now_src().NowTicks();
    BeginFrameArgs bf =
        fake_begin_frame_source_.CreateBeginFrameArgsWithGenerator(
            t, t + k120HzInterval, k120HzInterval);
    bf.possible_deadlines = PossibleDeadlines(
        /*os_preferred_index=*/1,
        {PossibleDeadline(base_id, base::Microseconds(10),
                          base::Milliseconds(8)),
         PossibleDeadline(base_id + 1, base::Milliseconds(8),
                          base::Milliseconds(16)),
         PossibleDeadline(base_id + 2, base::Milliseconds(16),
                          base::Milliseconds(24)),
         PossibleDeadline(base_id + 3, base::Milliseconds(24),
                          base::Milliseconds(32))});
    custom_scheduler->OnDisplayDamaged(root_surface_id, BeginFrameId());
    custom_scheduler->OnBeginFrameForScheduling(bf);
    damage_tracker_->SurfaceDamagedForTest(
        root_surface_id, BeginFrameAck(bf, /*has_damage=*/true),
        /*display_damaged=*/true);
    custom_scheduler->BeginFrameDeadlineForTest();
    custom_scheduler->DidReceiveSwapBuffersAck();
    return client_.last_params().choreographer_vsync_id;
  };
  for (int i = 0; i < 5; ++i) {
    ASSERT_EQ(draw_frame(100 + i * 10, /*has_damage=*/true,
                         /*has_active_surface=*/true),
              100 + i * 10 + 1);
    now_src().Advance(kAndroidCustomFrameDeadlineNavigationMaxHoldDuration / 5);
  }

  const std::optional<int64_t> at_cap_vsync_id =
      draw_frame(200, /*has_damage=*/true, /*has_active_surface=*/true);
  now_src().Advance(5 * k120HzInterval);
  const std::optional<int64_t> root_after_clear_vsync_id =
      draw_frame(300, /*has_damage=*/true, /*has_active_surface=*/false);

  EXPECT_EQ(at_cap_vsync_id, 203);
  EXPECT_EQ(root_after_clear_vsync_id, 301);
}

#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace
}  // namespace viz
