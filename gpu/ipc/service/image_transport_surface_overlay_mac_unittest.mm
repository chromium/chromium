// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/ipc/service/image_transport_surface_overlay_mac.h"

#include <memory>
#include <utility>

#include "base/feature_list.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ptr_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "build/buildflag.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accelerated_widget_mac/ca_layer_tree_coordinator.h"
#include "ui/accelerated_widget_mac/ca_renderer_layer_tree.h"

using testing::_;
using testing::NiceMock;

namespace gpu {
namespace {

// Mock for CALayerTreeCoordinator to verify interactions.
class MockCALayerTreeCoordinator : public ui::CALayerTreeCoordinator {
 public:
  MockCALayerTreeCoordinator()
      : CALayerTreeCoordinator(false,
                               base::DoNothing(),
                               base::BindRepeating([] { return true; }),
                               nil),
        ca_renderer_layer_tree_(new ui::CARendererLayerTree(true, true)) {}

  ~MockCALayerTreeCoordinator() override = default;

  MOCK_METHOD(void,
              CommitPresentedFrameToCA,
              (base::TimeDelta, base::TimeTicks, const ui::DisplayLinkMac*),
              (override));

  void Present(
      gl::Presenter::SwapCompletionCallback completion_callback,
      gl::Presenter::PresentationCallback presentation_callback) override {
    num_pending_swaps_++;
  }

  int NumPendingSwaps() const override { return num_pending_swaps_; }

  void DecreasePendingSwaps() { num_pending_swaps_--; }

 private:
  std::unique_ptr<ui::CARendererLayerTree> ca_renderer_layer_tree_;
  int num_pending_swaps_ = 0;
};

}  // namespace
}  // namespace gpu

namespace gpu {

class ImageTransportSurfaceOverlayMacTest : public testing::Test {
 public:
  ImageTransportSurfaceOverlayMacTest() = default;
  ~ImageTransportSurfaceOverlayMacTest() override = default;

  // testing::Test:default
  void SetUp() override {
#if BUILDFLAG(IS_MAC)
    std::unique_ptr<ui::VSyncCallbackMac> vsync_callback_mac = base::WrapUnique(
        new ui::VSyncCallbackMac(base::DoNothing(), base::DoNothing(), false));
#endif

    auto* mock = new MockCALayerTreeCoordinator();
    mock_ca_layer_tree_coordinator_ = mock;

    surface_overlay_mac_ =
        base::MakeRefCounted<ImageTransportSurfaceOverlayMacEGL>(
#if BUILDFLAG(IS_MAC)
            base::WrapUnique(mock), std::move(vsync_callback_mac));
#else
            base::WrapUnique(mock));
#endif

    surface_overlay_mac_->SetMaxPendingSwaps(kMaxPendingSwaps);
  }

  void TearDown() override {
    // To prevent a dandling raw_ptr.
    mock_ca_layer_tree_coordinator_ = nullptr;
  }

 protected:
  static constexpr int kMaxPendingSwaps = 2;

  void PresentFrame(bool is_handling_interaction) {
    gfx::FrameData data;
#if BUILDFLAG(IS_MAC)
    data.is_handling_interaction = is_handling_interaction;
#endif
    surface_overlay_mac_->Present(base::DoNothing(), base::DoNothing(),
                                  std::move(data));
  }

#if BUILDFLAG(IS_MAC)
  void SendVSync(base::TimeTicks vsync_time, base::TimeDelta interval) {
    ui::VSyncParamsMac params;
    params.callback_times_valid = true;
    params.callback_timebase = vsync_time;
    params.callback_interval = interval;
    params.display_times_valid = true;
    params.display_timebase = vsync_time + interval;
    params.display_interval = interval;
    surface_overlay_mac_->OnVSyncPresentation(params);
  }

  // Commits a priming frame, aligns timing to `interval`, and commits a frame
  // at `t1 + 3ms` (past the 2ms post-VSync latch window), returning `t1`.
  base::TimeTicks CommitBaselineFrame(base::TimeDelta interval) {
    const base::TimeTicks t0 = base::TimeTicks::Now();
    EXPECT_CALL(*mock_ca_layer_tree_coordinator_,
                CommitPresentedFrameToCA(_, _, _))
        .WillOnce([this]() {
          mock_ca_layer_tree_coordinator_->DecreasePendingSwaps();
        });
    PresentFrame(/*is_handling_interaction=*/false);
    testing::Mock::VerifyAndClearExpectations(mock_ca_layer_tree_coordinator_);

    SendVSync(t0, interval);

    task_environment_.AdvanceClock(interval);
    const base::TimeTicks t1 = base::TimeTicks::Now();
    SendVSync(t1, interval);

    task_environment_.AdvanceClock(base::Milliseconds(3));
    EXPECT_CALL(*mock_ca_layer_tree_coordinator_,
                CommitPresentedFrameToCA(_, _, _))
        .WillOnce([this]() {
          mock_ca_layer_tree_coordinator_->DecreasePendingSwaps();
        });
    PresentFrame(/*is_handling_interaction=*/false);
    testing::Mock::VerifyAndClearExpectations(mock_ca_layer_tree_coordinator_);
    return t1;
  }
#endif

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  raw_ptr<MockCALayerTreeCoordinator> mock_ca_layer_tree_coordinator_;
  scoped_refptr<ImageTransportSurfaceOverlayMacEGL> surface_overlay_mac_;
};

TEST_F(ImageTransportSurfaceOverlayMacTest,
       PresentCommitsImmediatelyWhenNotInteracting) {
  // On IOS, it always commits immediately.
  // On Mac, it will commit immediately when it's not handling interaction.

  // The first frame is committed immediately.
  EXPECT_CALL(*mock_ca_layer_tree_coordinator_,
              CommitPresentedFrameToCA(_, _, _))
      .WillOnce([this]() {
        mock_ca_layer_tree_coordinator_->DecreasePendingSwaps();
      });
  PresentFrame(/*is_handling_interaction=*/false);
  testing::Mock::VerifyAndClearExpectations(mock_ca_layer_tree_coordinator_);

  // The second frame is committed immediately.
  EXPECT_CALL(*mock_ca_layer_tree_coordinator_,
              CommitPresentedFrameToCA(_, _, _))
      .WillOnce([this]() {
        mock_ca_layer_tree_coordinator_->DecreasePendingSwaps();
      });
  PresentFrame(/*is_handling_interaction=*/false);
  testing::Mock::VerifyAndClearExpectations(mock_ca_layer_tree_coordinator_);
}

#if BUILDFLAG(IS_MAC)
TEST_F(ImageTransportSurfaceOverlayMacTest,
       PresentDelaysCommitWhenHandlingInteraction) {
  // The first two frames will be pending.
  EXPECT_CALL(*mock_ca_layer_tree_coordinator_,
              CommitPresentedFrameToCA(_, _, _))
      .Times(0);
  PresentFrame(/*is_handling_interaction=*/true);
  PresentFrame(/*is_handling_interaction=*/true);
  testing::Mock::VerifyAndClearExpectations(mock_ca_layer_tree_coordinator_);

  // At the first VSync callback, the first frame is committed.
  EXPECT_CALL(*mock_ca_layer_tree_coordinator_,
              CommitPresentedFrameToCA(_, _, _))
      .WillOnce([this]() {
        mock_ca_layer_tree_coordinator_->DecreasePendingSwaps();
      });
  ui::VSyncParamsMac params;
  surface_overlay_mac_->OnVSyncPresentation(params);
  testing::Mock::VerifyAndClearExpectations(mock_ca_layer_tree_coordinator_);

  // At the second VSync callback, the second frame is committed.
  EXPECT_CALL(*mock_ca_layer_tree_coordinator_,
              CommitPresentedFrameToCA(_, _, _))
      .WillOnce([this]() {
        mock_ca_layer_tree_coordinator_->DecreasePendingSwaps();
      });
  surface_overlay_mac_->OnVSyncPresentation(params);
  testing::Mock::VerifyAndClearExpectations(mock_ca_layer_tree_coordinator_);
}

TEST_F(ImageTransportSurfaceOverlayMacTest,
       PresentDelaysCommitWhenFramesArePending) {
  // Simulate more than one pending frame.
  // The first frame is pending.
  EXPECT_CALL(*mock_ca_layer_tree_coordinator_,
              CommitPresentedFrameToCA(_, _, _))
      .Times(0);
  PresentFrame(/*is_handling_interaction=*/true);
  testing::Mock::VerifyAndClearExpectations(mock_ca_layer_tree_coordinator_);

  // With a previous pending frame, it can't commit the second frame
  // immediately even if it's not handling interaction.
  EXPECT_CALL(*mock_ca_layer_tree_coordinator_,
              CommitPresentedFrameToCA(_, _, _))
      .Times(0);
  PresentFrame(/*is_handling_interaction=*/false);
  testing::Mock::VerifyAndClearExpectations(mock_ca_layer_tree_coordinator_);
}

TEST_F(ImageTransportSurfaceOverlayMacTest,
       PresentCommitsImmediatelyIfTooManyFramesPending) {
  // Simulate that we have reached the maximum number of pending swaps.
  EXPECT_CALL(*mock_ca_layer_tree_coordinator_,
              CommitPresentedFrameToCA(_, _, _))
      .Times(0);

  PresentFrame(/*is_handling_interaction=*/true);
  PresentFrame(/*is_handling_interaction=*/true);
  testing::Mock::VerifyAndClearExpectations(mock_ca_layer_tree_coordinator_);

  // Even if interacting.
  EXPECT_CALL(*mock_ca_layer_tree_coordinator_,
              CommitPresentedFrameToCA(_, _, _))
      .Times(1);
  PresentFrame(/*is_handling_interaction=*/true);
  testing::Mock::VerifyAndClearExpectations(mock_ca_layer_tree_coordinator_);
}

TEST_F(ImageTransportSurfaceOverlayMacTest, UpdateVSyncSubsamplingFactor) {
  EXPECT_EQ(surface_overlay_mac_->vsync_subsampling_factor_for_testing(), 1);

  surface_overlay_mac_->UpdateVSyncSubsamplingFactor(4);
  EXPECT_EQ(surface_overlay_mac_->vsync_subsampling_factor_for_testing(), 4);

  surface_overlay_mac_->UpdateVSyncSubsamplingFactor(2);
  EXPECT_EQ(surface_overlay_mac_->vsync_subsampling_factor_for_testing(), 2);

  surface_overlay_mac_->UpdateVSyncSubsamplingFactor(1);
  EXPECT_EQ(surface_overlay_mac_->vsync_subsampling_factor_for_testing(), 1);

  // Non-positive factors are clamped to 1.
  surface_overlay_mac_->UpdateVSyncSubsamplingFactor(0);
  EXPECT_EQ(surface_overlay_mac_->vsync_subsampling_factor_for_testing(), 1);

  surface_overlay_mac_->UpdateVSyncSubsamplingFactor(-2);
  EXPECT_EQ(surface_overlay_mac_->vsync_subsampling_factor_for_testing(), 1);
}

TEST_F(ImageTransportSurfaceOverlayMacTest,
       DelayedCommitConsecutiveFramesWaitsPastLatchWindow) {
  constexpr base::TimeDelta kInterval = base::Milliseconds(16);
  surface_overlay_mac_->EnableDelayedCommitForTesting();

  // Baseline frame commits at t1 + 3ms.
  const base::TimeTicks t1 = CommitBaselineFrame(kInterval);

  // Advance to the next VSync (t2) and present 500us into the 2ms latch window.
  const base::TimeTicks t2 = t1 + kInterval;
  task_environment_.AdvanceClock(t2 - base::TimeTicks::Now());
  SendVSync(t2, kInterval);
  task_environment_.AdvanceClock(base::Microseconds(500));

  // Consecutive frame at factor=1 must wait until t2 + 2ms.
  EXPECT_CALL(*mock_ca_layer_tree_coordinator_,
              CommitPresentedFrameToCA(_, _, _))
      .Times(0);
  PresentFrame(/*is_handling_interaction=*/false);
  task_environment_.FastForwardBy(base::Microseconds(1499));
  testing::Mock::VerifyAndClearExpectations(mock_ca_layer_tree_coordinator_);

  EXPECT_CALL(*mock_ca_layer_tree_coordinator_,
              CommitPresentedFrameToCA(_, _, _))
      .WillOnce([this]() {
        mock_ca_layer_tree_coordinator_->DecreasePendingSwaps();
      });
  task_environment_.FastForwardBy(base::Microseconds(1));
  testing::Mock::VerifyAndClearExpectations(mock_ca_layer_tree_coordinator_);
}

TEST_F(ImageTransportSurfaceOverlayMacTest,
       DelayedCommitCommitsImmediatelyAfterIdleGap) {
  constexpr base::TimeDelta kInterval = base::Milliseconds(16);
  surface_overlay_mac_->EnableDelayedCommitForTesting();

  // Baseline frame commits at t1 + 3ms.
  const base::TimeTicks t1 = CommitBaselineFrame(kInterval);

  // Skip an interval (idle gap > 1 * kInterval) and present 500us after t3.
  const base::TimeTicks t3 = t1 + 2 * kInterval;
  task_environment_.AdvanceClock(t3 - base::TimeTicks::Now());
  SendVSync(t3, kInterval);
  task_environment_.AdvanceClock(base::Microseconds(500));

  // After an idle gap, the frame commits immediately with no follow-up timer.
  EXPECT_CALL(*mock_ca_layer_tree_coordinator_,
              CommitPresentedFrameToCA(_, _, _))
      .WillOnce([this]() {
        mock_ca_layer_tree_coordinator_->DecreasePendingSwaps();
      });
  PresentFrame(/*is_handling_interaction=*/false);
  testing::Mock::VerifyAndClearExpectations(mock_ca_layer_tree_coordinator_);

  EXPECT_CALL(*mock_ca_layer_tree_coordinator_,
              CommitPresentedFrameToCA(_, _, _))
      .Times(0);
  task_environment_.FastForwardBy(base::Milliseconds(5));
  testing::Mock::VerifyAndClearExpectations(mock_ca_layer_tree_coordinator_);
}

TEST_F(ImageTransportSurfaceOverlayMacTest,
       DelayedCommitThrottledStreamAccountsForSubsamplingFactor) {
  constexpr base::TimeDelta kInterval = base::Microseconds(8333);  // 120Hz.
  constexpr int kSubsamplingFactor = 4;                            // 30fps.
  surface_overlay_mac_->EnableDelayedCommitForTesting();
  surface_overlay_mac_->UpdateVSyncSubsamplingFactor(kSubsamplingFactor);

  // Baseline frame commits at t1 + 3ms.
  const base::TimeTicks t1 = CommitBaselineFrame(kInterval);

  // Present the next throttled frame 4 VSyncs later (t5), 500us into the 2ms
  // latch window. Even though > 1 hardware VSync elapsed, it is consecutive at
  // factor=4 and must wait until t5 + 2ms.
  const base::TimeTicks t5 = t1 + kSubsamplingFactor * kInterval;
  task_environment_.AdvanceClock(t5 - base::TimeTicks::Now());
  SendVSync(t5, kInterval);
  task_environment_.AdvanceClock(base::Microseconds(500));

  EXPECT_CALL(*mock_ca_layer_tree_coordinator_,
              CommitPresentedFrameToCA(_, _, _))
      .Times(0);
  PresentFrame(/*is_handling_interaction=*/false);
  task_environment_.FastForwardBy(base::Microseconds(1499));
  testing::Mock::VerifyAndClearExpectations(mock_ca_layer_tree_coordinator_);

  EXPECT_CALL(*mock_ca_layer_tree_coordinator_,
              CommitPresentedFrameToCA(_, _, _))
      .WillOnce([this]() {
        mock_ca_layer_tree_coordinator_->DecreasePendingSwaps();
      });
  task_environment_.FastForwardBy(base::Microseconds(1));
  testing::Mock::VerifyAndClearExpectations(mock_ca_layer_tree_coordinator_);

  // Now leave an idle gap exceeding one subsampled interval (5 VSyncs later,
  // at t10) and present 500us after t10: it must commit immediately with no
  // follow-up timer.
  const base::TimeTicks t10 = t5 + (kSubsamplingFactor + 1) * kInterval;
  task_environment_.AdvanceClock(t10 - base::TimeTicks::Now());
  SendVSync(t10, kInterval);
  task_environment_.AdvanceClock(base::Microseconds(500));

  EXPECT_CALL(*mock_ca_layer_tree_coordinator_,
              CommitPresentedFrameToCA(_, _, _))
      .WillOnce([this]() {
        mock_ca_layer_tree_coordinator_->DecreasePendingSwaps();
      });
  PresentFrame(/*is_handling_interaction=*/false);
  testing::Mock::VerifyAndClearExpectations(mock_ca_layer_tree_coordinator_);

  EXPECT_CALL(*mock_ca_layer_tree_coordinator_,
              CommitPresentedFrameToCA(_, _, _))
      .Times(0);
  task_environment_.FastForwardBy(base::Milliseconds(5));
  testing::Mock::VerifyAndClearExpectations(mock_ca_layer_tree_coordinator_);
}

// Verifies the 3 ms minimum frame interval for delayed commits. While the
// interval is below 3 ms, consecutive frames inside the 2 ms post-VSync latch
// window commit immediately without scheduling a delayed-commit timer. Once
// the interval reaches 3 ms, delayed commits resume and wait past the window.
TEST_F(ImageTransportSurfaceOverlayMacTest,
       DelayedCommitCommitsImmediatelyForShortFrameInterval) {
  constexpr base::TimeDelta kShortInterval =
      base::Microseconds(2778);  // 360Hz.
  constexpr base::TimeDelta kMinInterval = base::Milliseconds(3);
  surface_overlay_mac_->EnableDelayedCommitForTesting();

  // Commit a priming frame so VSync callbacks stay alive, then commit a
  // baseline frame at t0 + 2ms (CommitBaselineFrame() advances by 3ms, which
  // would step past `kShortInterval`).
  const base::TimeTicks t0 = base::TimeTicks::Now();
  EXPECT_CALL(*mock_ca_layer_tree_coordinator_,
              CommitPresentedFrameToCA(_, _, _))
      .WillOnce([this]() {
        mock_ca_layer_tree_coordinator_->DecreasePendingSwaps();
      });
  PresentFrame(/*is_handling_interaction=*/false);
  testing::Mock::VerifyAndClearExpectations(mock_ca_layer_tree_coordinator_);

  SendVSync(t0, kShortInterval);
  task_environment_.AdvanceClock(base::Milliseconds(2));
  EXPECT_CALL(*mock_ca_layer_tree_coordinator_,
              CommitPresentedFrameToCA(_, _, _))
      .WillOnce([this]() {
        mock_ca_layer_tree_coordinator_->DecreasePendingSwaps();
      });
  PresentFrame(/*is_handling_interaction=*/false);
  testing::Mock::VerifyAndClearExpectations(mock_ca_layer_tree_coordinator_);

  // Present a consecutive frame 500us into the 2ms latch window at t1.
  // Because `kShortInterval` is below 3ms, it commits immediately with no
  // follow-up timer.
  const base::TimeTicks t1 = t0 + kShortInterval;
  task_environment_.AdvanceClock(t1 - base::TimeTicks::Now());
  SendVSync(t1, kShortInterval);
  task_environment_.AdvanceClock(base::Microseconds(500));

  EXPECT_CALL(*mock_ca_layer_tree_coordinator_,
              CommitPresentedFrameToCA(_, _, _))
      .WillOnce([this]() {
        mock_ca_layer_tree_coordinator_->DecreasePendingSwaps();
      });
  PresentFrame(/*is_handling_interaction=*/false);
  testing::Mock::VerifyAndClearExpectations(mock_ca_layer_tree_coordinator_);

  const base::TimeTicks t2 = t1 + kShortInterval;
  EXPECT_CALL(*mock_ca_layer_tree_coordinator_,
              CommitPresentedFrameToCA(_, _, _))
      .Times(0);
  task_environment_.FastForwardBy(t2 - base::TimeTicks::Now());
  testing::Mock::VerifyAndClearExpectations(mock_ca_layer_tree_coordinator_);

  // Once the interval reaches 3ms, delayed commit applies again and waits until
  // t2 + 2ms.
  SendVSync(t2, kMinInterval);
  task_environment_.AdvanceClock(base::Microseconds(500));

  EXPECT_CALL(*mock_ca_layer_tree_coordinator_,
              CommitPresentedFrameToCA(_, _, _))
      .Times(0);
  PresentFrame(/*is_handling_interaction=*/false);
  task_environment_.FastForwardBy(base::Microseconds(1499));
  testing::Mock::VerifyAndClearExpectations(mock_ca_layer_tree_coordinator_);

  EXPECT_CALL(*mock_ca_layer_tree_coordinator_,
              CommitPresentedFrameToCA(_, _, _))
      .WillOnce([this]() {
        mock_ca_layer_tree_coordinator_->DecreasePendingSwaps();
      });
  task_environment_.FastForwardBy(base::Microseconds(1));
  testing::Mock::VerifyAndClearExpectations(mock_ca_layer_tree_coordinator_);
}
#endif

}  // namespace gpu
