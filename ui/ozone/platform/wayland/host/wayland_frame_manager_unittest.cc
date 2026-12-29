// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/wayland/host/wayland_frame_manager.h"

#include <xdg-shell-client-protocol.h>

#include <memory>
#include <optional>
#include <vector>

#include "base/files/file_util.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_command_line.h"
#include "base/threading/platform_thread.h"
#include "base/time/time.h"
#include "mojo/public/cpp/system/platform_handle.h"
#include "skia/ext/skcolorspace_primaries.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/ui_base_switches.h"
#include "ui/gfx/color_space.h"
#include "ui/gfx/gpu_fence_handle.h"
#include "ui/gfx/hdr_metadata.h"
#include "ui/gfx/presentation_feedback.h"
#include "ui/gfx/swap_result.h"
#include "ui/ozone/platform/wayland/gpu/wayland_buffer_manager_gpu.h"
#include "ui/ozone/platform/wayland/gpu/wayland_surface_gpu.h"
#include "ui/ozone/platform/wayland/host/wayland_buffer_manager_host.h"
#include "ui/ozone/platform/wayland/host/wayland_connection.h"
#include "ui/ozone/platform/wayland/host/wayland_subsurface.h"
#include "ui/ozone/platform/wayland/host/wayland_wp_color_manager.h"
#include "ui/ozone/platform/wayland/test/mock_surface.h"
#include "ui/ozone/platform/wayland/test/mock_wp_presentation.h"
#include "ui/ozone/platform/wayland/test/scoped_wl_array.h"
#include "ui/ozone/platform/wayland/test/test_wayland_server_thread.h"
#include "ui/ozone/platform/wayland/test/test_wp_color_manager.h"
#include "ui/ozone/platform/wayland/test/wayland_test.h"

using ::testing::_;
using ::testing::ElementsAre;
using ::testing::Field;
using ::testing::InSequence;
using ::testing::InvokeWithoutArgs;
using ::testing::Mock;
using ::testing::Property;

namespace ui {

namespace {

class MockSurfaceGpu : public WaylandSurfaceGpu {
 public:
  MockSurfaceGpu(WaylandBufferManagerGpu* buffer_manager,
                 gfx::AcceleratedWidget widget)
      : buffer_manager_(buffer_manager), widget_(widget) {
    buffer_manager_->RegisterSurface(widget_, this);
  }
  MockSurfaceGpu(const MockSurfaceGpu&) = delete;
  MockSurfaceGpu& operator=(const MockSurfaceGpu&) = delete;
  ~MockSurfaceGpu() override { buffer_manager_->UnregisterSurface(widget_); }

  MOCK_METHOD(void,
              OnSubmission,
              (uint32_t frame_id,
               const gfx::SwapResult& swap_result,
               gfx::GpuFenceHandle release_fence),
              (override));
  MOCK_METHOD(void,
              OnPresentation,
              (uint32_t frame_id, const gfx::PresentationFeedback& feedback),
              (override));

 private:
  const raw_ptr<WaylandBufferManagerGpu> buffer_manager_;
  const gfx::AcceleratedWidget widget_;
};

base::ScopedFD MakeFD() {
  base::FilePath temp_path;
  EXPECT_TRUE(base::CreateTemporaryFile(&temp_path));
  auto file =
      base::File(temp_path, base::File::FLAG_READ | base::File::FLAG_WRITE |
                                base::File::FLAG_CREATE_ALWAYS);
  return base::ScopedFD(file.TakePlatformFile());
}

constexpr int kWidth = 800;
constexpr int kHeight = 600;
constexpr size_t kLength = 1024 * 768 * 4;
constexpr gfx::Size kBufferSize = {1024, 768};

}  // namespace

class WaylandFrameManagerTest : public WaylandTestSimple {
 public:
  WaylandFrameManagerTest() = default;
  explicit WaylandFrameManagerTest(wl::ServerConfig config)
      : WaylandTestSimple(config) {}

  void SetUp() override {
    WaylandTestSimple::SetUp();
    frame_manager_ =
        std::make_unique<WaylandFrameManager>(window_.get(), connection_.get());
    // Frame callbacks get reset on the client side when they are skipped. So
    // make MockSurface aware of that.
    PostToServerAndWait([id = window_->root_surface()->get_surface_id()](
                            wl::TestWaylandServerThread* server) {
      auto* mock_surface = server->GetObject<wl::MockSurface>(id);
      mock_surface->AllowResettingFrameCallback();
    });
  }

 protected:
  void InitBufferManager() {
    EXPECT_TRUE(connection_->buffer_manager_host());
    auto interface_ptr = connection_->buffer_manager_host()->BindInterface();
    buffer_manager_gpu_->Initialize(
        std::move(interface_ptr), {},
        ozone::mojom::WaylandBufferManagerCapabilities::New(
            /*supports_dma_buf=*/false, /*supports_viewporter=*/true,
            /*supports_acquire_fence=*/false, /*supports_overlays=*/true,
            /*supports_single_pixel_buffer=*/true,
            /*compositor_tone_maps_using_clli=*/false,
            /*compositor_tone_maps_using_mdcv=*/false));
  }

  // Records a frame. If `requires_acks` is true, the frame waits for
  // submission and presentation acks like the frames from the GPU process.
  void RecordFrame(bool requires_acks = false,
                   std::optional<gfx::ColorSpace> color_space = std::nullopt,
                   const gfx::HDRMetadata& hdr_metadata = gfx::HDRMetadata()) {
    buffer_manager_gpu_->CreateShmBasedBuffer(MakeFD(), kLength, kBufferSize,
                                              buffer_id_);
    base::RunLoop().RunUntilIdle();

    wl::WaylandOverlayConfig config;
    config.buffer_id = buffer_id_;
    config.bounds_rect = {0, 0, kWidth, kHeight};
    config.color_space = std::move(color_space);
    config.hdr_metadata = hdr_metadata;
    auto* surface = window_->root_surface();
    std::unique_ptr<WaylandFrame> frame =
        requires_acks
            ? std::make_unique<WaylandFrame>(buffer_id_, gfx::FrameData(),
                                             surface, std::move(config))
            : std::make_unique<WaylandFrame>(surface, std::move(config));
    frame_manager_->RecordFrame(std::move(frame));
    ++buffer_id_;
  }

  void CreateHostShmBuffer(uint32_t buffer_id) {
    connection_->buffer_manager_host()->CreateShmBasedBuffer(
        mojo::PlatformHandle(MakeFD()), kLength, kBufferSize, buffer_id);
  }

  // Synchronously registers an SHM buffer on the host and records a frame
  // without spinning the main-thread RunLoop, avoiding races with Mojo buffer
  // creation or the real-time 50ms `frame_callback_timer_`.
  void RecordHostShmFrame(bool requires_acks = false) {
    const uint32_t id = buffer_id_++;
    CreateHostShmBuffer(id);

    wl::WaylandOverlayConfig config;
    config.buffer_id = id;
    config.bounds_rect = {0, 0, kWidth, kHeight};
    auto* surface = window_->root_surface();
    std::unique_ptr<WaylandFrame> frame =
        requires_acks
            ? std::make_unique<WaylandFrame>(id, gfx::FrameData(), surface,
                                             std::move(config))
            : std::make_unique<WaylandFrame>(surface, std::move(config));
    frame_manager_->RecordFrame(std::move(frame));
  }

  // Like RecordFrame(), but goes through the window's own frame manager,
  // whose occlusion state the window reports to its delegate.
  void CommitWindowShmFrame() {
    const uint32_t id = buffer_id_++;
    buffer_manager_gpu_->CreateShmBasedBuffer(MakeFD(), kLength, kBufferSize,
                                              id);
    ASSERT_TRUE(base::test::RunUntil([&] {
      return connection_->buffer_manager_host()->EnsureBufferHandle(
          window_->root_surface(), id);
    }));

    wl::WaylandOverlayConfig config;
    config.buffer_id = id;
    config.bounds_rect = {0, 0, kWidth, kHeight};
    std::vector<wl::WaylandOverlayConfig> overlays;
    overlays.push_back(std::move(config));
    window_->CommitOverlays(id, gfx::FrameData(), overlays);
  }

  void TestSurfaceCommits(bool expect_surface_commits) {
    // Setup wl_buffers.
    InitBufferManager();
    buffer_manager_gpu_->CreateShmBasedBuffer(MakeFD(), kLength, kBufferSize,
                                              buffer_id_);
    base::RunLoop().RunUntilIdle();

    wl::WaylandOverlayConfig config;
    config.buffer_id = buffer_id_;
    config.bounds_rect = {0, 0, kWidth, kHeight};

    auto* surface = window_->root_surface();
    std::unique_ptr<WaylandFrame> frame =
        std::make_unique<WaylandFrame>(surface, std::move(config));

    PostToServerAndWait(
        [id = window_->root_surface()->get_surface_id(),
         expect_surface_commits](wl::TestWaylandServerThread* server) {
          auto* mock_surface = server->GetObject<wl::MockSurface>(id);
          int call_count = expect_surface_commits ? 1 : 0;
          EXPECT_CALL(*mock_surface, Attach(_, _, _)).Times(call_count);
          EXPECT_CALL(*mock_surface, Frame(_)).Times(call_count);
          EXPECT_CALL(*mock_surface, Commit()).Times(call_count);
        });
    frame_manager_->RecordFrame(std::move(frame));
    EXPECT_EQ(0u, NumPendingFrames());
    EXPECT_EQ(1u, NumSubmittedFrames());
    if (expect_surface_commits) {
      EXPECT_TRUE(HasPendingFrameCallback());
      EXPECT_TRUE(LastSubmittedFrameHasSubmittedBuffers());
    } else {
      EXPECT_FALSE(HasPendingFrameCallback());
      EXPECT_FALSE(LastSubmittedFrameHasSubmittedBuffers());
    }
  }

  size_t NumPendingFrames() { return frame_manager_->pending_frames_.size(); }

  size_t NumSubmittedFrames() {
    return frame_manager_->submitted_frames_.size();
  }

  bool HasPendingFrameCallback() {
    return !!frame_manager_->wl_frame_callback_;
  }

  bool HasFrameCallbackTimerRunning() {
    return frame_manager_->frame_callback_timer_.IsRunning();
  }

  bool LastSubmittedFrameAcked() {
    return frame_manager_->submitted_frames_.back()->submission_acked;
  }

  bool LastSubmittedFrameHasSubmittedBuffers() {
    return !frame_manager_->submitted_frames_.back()->submitted_buffers.empty();
  }

  bool SubmittedFrameHasSubmittedBuffers(size_t index) {
    return !frame_manager_->submitted_frames_[index]->submitted_buffers.empty();
  }

  const std::optional<gfx::PresentationFeedback>& LastSubmittedFrameFeedback() {
    return frame_manager_->submitted_frames_.back()->feedback;
  }

  void SendFrameCallback() {
    PostToServerAndWait([id = window_->root_surface()->get_surface_id()](
                            wl::TestWaylandServerThread* server) {
      auto* mock_surface = server->GetObject<wl::MockSurface>(id);
      mock_surface->SendFrameCallback();
    });
  }

  // Sends the frame callback for the last frame and releases the buffer that
  // was attached before the last one.
  void SendFrameCallbackAndReleasePrevBuffer() {
    PostToServerAndWait([id = window_->root_surface()->get_surface_id()](
                            wl::TestWaylandServerThread* server) {
      auto* mock_surface = server->GetObject<wl::MockSurface>(id);
      if (auto* buffer = mock_surface->prev_attached_buffer()) {
        mock_surface->ReleaseBuffer(buffer);
      }
      mock_surface->SendFrameCallback();
    });
  }

  std::unique_ptr<WaylandFrameManager> frame_manager_;
  size_t buffer_id_ = 1;
};

// Tests that frame callbacks are waited on during video capture if there is no
// frame callback timeout.
TEST_F(WaylandFrameManagerTest, WaitForFrameCallbacks_VideoCapturingNoTimeout) {
  InitBufferManager();

  frame_manager_->SetVideoCapture();

  // The first frame should be submitted.
  RecordFrame();
  EXPECT_EQ(0u, NumPendingFrames());
  EXPECT_EQ(1u, NumSubmittedFrames());

  // The second frame should be pending until frame callback is received from
  // the previous frame.
  RecordFrame();
  EXPECT_EQ(1u, NumPendingFrames());
  EXPECT_EQ(1u, NumSubmittedFrames());
}

// Tests frame callbacks are waited on when there is a timeout and video is not
// being captured.
TEST_F(WaylandFrameManagerTest,
       WaitForFrameCallbacks_TimeoutVideoNotCapturing) {
  InitBufferManager();

  frame_manager_->SetVideoCapture();
  frame_manager_->SetVideoCapture();
  frame_manager_->ReleaseVideoCapture();
  frame_manager_->ReleaseVideoCapture();
  frame_manager_->FrameCallbackTimeout();

  // The first frame should be submitted.
  RecordFrame();
  EXPECT_EQ(0u, NumPendingFrames());
  EXPECT_EQ(1u, NumSubmittedFrames());

  // The second frame should be pending until frame callback is received from
  // the previous frame.
  RecordFrame();
  EXPECT_EQ(1u, NumPendingFrames());
  EXPECT_EQ(1u, NumSubmittedFrames());
}

// Tests frame callbacks are NOT waited on when there is a timeout during video
// capture.
TEST_F(WaylandFrameManagerTest, FrameCallbacksSkipped_TimeoutVideoCapturing) {
  InitBufferManager();

  // Ensure at least one video capture exists.
  frame_manager_->SetVideoCapture();
  frame_manager_->SetVideoCapture();
  frame_manager_->ReleaseVideoCapture();
  // Trigger frame callback timeout, to detect the freeze.
  frame_manager_->FrameCallbackTimeout();

  // The first frame should be submitted.
  RecordFrame();
  EXPECT_EQ(0u, NumPendingFrames());
  EXPECT_EQ(1u, NumSubmittedFrames());

  // The second frame should be submitted without waiting for frame callback
  // from the first one to be received.
  RecordFrame();
  EXPECT_EQ(0u, NumPendingFrames());
  EXPECT_EQ(2u, NumSubmittedFrames());

  // Send last frame callback, which removes the freeze.
  SendFrameCallback();

  // Now this frame should be submitted as the frame callback for the last
  // submitted frame was received.
  RecordFrame();
  EXPECT_EQ(0u, NumPendingFrames());
  EXPECT_EQ(3u, NumSubmittedFrames());

  // Now it should go back to waiting as there is no longer a freeze.
  RecordFrame();
  EXPECT_EQ(1u, NumPendingFrames());
  EXPECT_EQ(3u, NumSubmittedFrames());
}

// Tests that frames are unblocked when both video capture state and frame
// callback frozen state become true and we transition to fallback rendering.
TEST_F(WaylandFrameManagerTest,
       UnblockFrames_OnTransitionToSkipFrameCallbacks) {
  // Setup wl_buffers.
  InitBufferManager();
  RecordFrame();
  EXPECT_EQ(1u, NumSubmittedFrames());
  EXPECT_TRUE(HasPendingFrameCallback());
  EXPECT_TRUE(LastSubmittedFrameHasSubmittedBuffers());
  EXPECT_EQ(0u, NumPendingFrames());

  // Ensure pending frame
  RecordFrame();
  EXPECT_EQ(1u, NumSubmittedFrames());
  EXPECT_EQ(1u, NumPendingFrames());

  // Trigger timeout
  frame_manager_->FrameCallbackTimeout();

  // Ensure at least one video capture is active.
  frame_manager_->SetVideoCapture();

  // The empty pending frame should be cleared.
  EXPECT_EQ(0u, NumPendingFrames());

  // The second frame should be submitted without waiting for a frame callback
  // from the first one.
  EXPECT_EQ(2u, NumSubmittedFrames());
}

// Tests video capture should not affect surface commit if window is not
// suspended and is active.
TEST_F(WaylandFrameManagerTest, SurfaceCommitted_WindowActiveNotSuspended) {
  WaylandWindow::WindowStates window_states;
  window_states.is_activated = true;
  window_states.is_suspended = false;
  window_->HandleToplevelConfigure(kWidth, kHeight, window_states);

  frame_manager_->SetVideoCapture();

  TestSurfaceCommits(/*expect_surface_commits=*/true);
}

// Tests surface commits are sent as usual when window is suspended but video is
// not being captured.
TEST_F(WaylandFrameManagerTest,
       SurfaceCommitted_WindowInactiveVideoNotCapturing) {
  WaylandWindow::WindowStates window_states;
  window_states.is_activated = true;
  window_states.is_suspended = true;
  window_->HandleToplevelConfigure(kWidth, kHeight, window_states);

  // Capture count should be zero.
  frame_manager_->SetVideoCapture();
  frame_manager_->SetVideoCapture();
  frame_manager_->ReleaseVideoCapture();
  frame_manager_->ReleaseVideoCapture();

  TestSurfaceCommits(/*expect_surface_commits=*/true);
}

// Tests that swaps are ACKed immediately without involving the compositor when
// window is suspended during video capture.
TEST_F(WaylandFrameManagerTest,
       AckSwapWithoutCommit_WindowSuspendedVideoCapturing) {
  // Make window suspended
  WaylandWindow::WindowStates window_states;
  window_states.is_activated = true;
  window_states.is_suspended = true;
  window_->HandleToplevelConfigure(kWidth, kHeight, window_states);

  // Ensure at least one video capture is active.
  frame_manager_->SetVideoCapture();
  frame_manager_->SetVideoCapture();
  frame_manager_->ReleaseVideoCapture();

  TestSurfaceCommits(/*expect_surface_commits=*/false);

  constexpr uint32_t kBufferId2 = 2;
  buffer_manager_gpu_->CreateShmBasedBuffer(MakeFD(), kLength, kBufferSize,
                                            kBufferId2);
  base::RunLoop().RunUntilIdle();

  wl::WaylandOverlayConfig config2;
  config2.buffer_id = kBufferId2;
  config2.bounds_rect = {0, 0, kWidth, kHeight};
  auto frame2 = std::make_unique<WaylandFrame>(window_->root_surface(),
                                               std::move(config2));

  PostToServerAndWait([id = window_->root_surface()->get_surface_id()](
                          wl::TestWaylandServerThread* server) {
    auto* mock_surface = server->GetObject<wl::MockSurface>(id);
    EXPECT_CALL(*mock_surface, Attach(_, _, _)).Times(0);
    EXPECT_CALL(*mock_surface, Frame(_)).Times(0);
    EXPECT_CALL(*mock_surface, Commit()).Times(0);
  });
  frame_manager_->RecordFrame(std::move(frame2));
  // The second frame should be submitted and ACK-ed and the first frame should
  // be cleared.
  EXPECT_EQ(0u, NumPendingFrames());
  EXPECT_EQ(1u, NumSubmittedFrames());
  EXPECT_FALSE(HasPendingFrameCallback());
  EXPECT_FALSE(LastSubmittedFrameHasSubmittedBuffers());
  EXPECT_TRUE(LastSubmittedFrameAcked());
  ASSERT_TRUE(LastSubmittedFrameFeedback().has_value());
  EXPECT_FALSE(LastSubmittedFrameFeedback()->flags &
               gfx::PresentationFeedback::Flags::kVSync);
}

TEST_F(WaylandFrameManagerTest, UnblockFrames_OnTransitionToSwapWithoutCommit) {
  // Setup wl_buffers.
  InitBufferManager();
  RecordFrame();
  EXPECT_EQ(1u, NumSubmittedFrames());
  EXPECT_EQ(0u, NumPendingFrames());
  EXPECT_TRUE(HasPendingFrameCallback());

  // Ensure pending frame
  RecordFrame();
  EXPECT_EQ(1u, NumSubmittedFrames());
  EXPECT_EQ(1u, NumPendingFrames());

  // Send frame callback and record another frame to end up with 2 submitted
  // frames and one pending.
  SendFrameCallback();
  RecordFrame();
  EXPECT_EQ(2u, NumSubmittedFrames());
  EXPECT_EQ(1u, NumPendingFrames());

  // Make window suspended
  WaylandWindow::WindowStates window_states;
  window_states.is_suspended = true;
  window_->HandleToplevelConfigure(kWidth, kHeight, window_states);

  // Ensure at least one video capture is active.
  frame_manager_->SetVideoCapture();

  // There should be no more pending frames.
  EXPECT_EQ(0u, NumPendingFrames());

  // 2 submitted frames should be cleared and one pending frame should be
  // submitted.
  EXPECT_EQ(1u, NumSubmittedFrames());
  EXPECT_FALSE(HasPendingFrameCallback());
  EXPECT_FALSE(LastSubmittedFrameHasSubmittedBuffers());
  EXPECT_TRUE(LastSubmittedFrameAcked());
}

// Tests that --disable-backgrounding-occluded-windows skips frame callbacks
// after a frame callback freeze and ACKs swaps without commit when suspended,
// even without active video capture.
TEST_F(WaylandFrameManagerTest,
       DisableBackgroundingOccludedWindows_BypassThrottling) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kDisableBackgroundingOccludedWindowsForTesting);

  InitBufferManager();
  RecordFrame();
  EXPECT_EQ(1u, NumSubmittedFrames());
  EXPECT_TRUE(HasPendingFrameCallback());
  EXPECT_EQ(0u, NumPendingFrames());

  // A second frame waits for the pending frame callback until it times out.
  RecordFrame();
  EXPECT_EQ(1u, NumSubmittedFrames());
  EXPECT_EQ(1u, NumPendingFrames());

  frame_manager_->FrameCallbackTimeout();
  EXPECT_EQ(0u, NumPendingFrames());
  EXPECT_EQ(2u, NumSubmittedFrames());

  // Entering suspended state ACKs swaps without committing to the compositor.
  WaylandWindow::WindowStates window_states;
  window_states.is_suspended = true;
  window_->HandleToplevelConfigure(kWidth, kHeight, window_states);
  frame_manager_->OnWindowSuspensionChanged();

  RecordFrame();
  EXPECT_EQ(0u, NumPendingFrames());
  EXPECT_EQ(1u, NumSubmittedFrames());
  EXPECT_FALSE(HasPendingFrameCallback());
  EXPECT_FALSE(LastSubmittedFrameHasSubmittedBuffers());
  EXPECT_TRUE(LastSubmittedFrameAcked());
}

// On Hide(), every buffer still held by a submitted frame must be released:
// a compositor that keeps an older frame's buffer past the null commit (e.g.
// libweston keeping the last painted buffer when a newer one was pending)
// otherwise blocks OnSubmission for later frames, so no further frames are
// produced and the window never reappears on Show().
TEST_F(WaylandFrameManagerTest, HideReleasesAllBuffersSoFramesResume) {
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    ASSERT_TRUE(server->EnsureAndGetWpPresentation());
  });
  InitBufferManager();
  ASSERT_TRUE(connection_->presentation());

  // Two submitted frames, both still holding their buffers; the oldest
  // holding its buffer blocks the OnSubmission pipeline.
  RecordFrame(/*requires_acks=*/true);
  SendFrameCallback();
  RecordFrame(/*requires_acks=*/true);
  EXPECT_EQ(2u, NumSubmittedFrames());
  EXPECT_TRUE(SubmittedFrameHasSubmittedBuffers(0));
  EXPECT_TRUE(SubmittedFrameHasSubmittedBuffers(1));

  frame_manager_->Hide();

  for (size_t i = 0; i < NumSubmittedFrames(); ++i) {
    EXPECT_FALSE(SubmittedFrameHasSubmittedBuffers(i));
  }

  // The root surface is reused on Show(); submit another frame and verify
  // OnSubmission still drains through it.
  SendFrameCallback();
  RecordFrame(/*requires_acks=*/true);
  EXPECT_TRUE(LastSubmittedFrameAcked());

  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    auto* presentation = server->EnsureAndGetWpPresentation();
    while (presentation->num_of_presentation_callbacks() > 0) {
      presentation->DropPresentationCallback();
    }
  });
}

// Tests that the submitted frames queue is trimmed when the compositor stops
// sending presentation feedback, even if a frame in the queue was already
// marked as failed (here by Hide()) while its presentation feedback request
// was still outstanding.
TEST_F(WaylandFrameManagerTest, TooManySubmittedFramesAfterHide) {
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    ASSERT_TRUE(server->EnsureAndGetWpPresentation());
  });
  InitBufferManager();
  ASSERT_TRUE(connection_->presentation());

  // The compositor never sends presentation feedback, so the first frame
  // blocks the queue.
  RecordFrame(/*requires_acks=*/true);
  SendFrameCallbackAndReleasePrevBuffer();
  RecordFrame(/*requires_acks=*/true);
  EXPECT_EQ(2u, NumSubmittedFrames());
  EXPECT_EQ(0u, NumPendingFrames());

  // Hiding marks the last frame as failed while its presentation feedback
  // request is still outstanding.
  frame_manager_->Hide();

  // Submit enough frames to hit the limit of submitted frames.
  for (int i = 0; i < 22; ++i) {
    SendFrameCallbackAndReleasePrevBuffer();
    RecordFrame(/*requires_acks=*/true);
    EXPECT_EQ(0u, NumPendingFrames());
  }

  // The frames without feedback are marked as failed and processed, so the
  // queue no longer grows.
  EXPECT_LT(NumSubmittedFrames(), 20u);

  // Destroy the feedback resources that the server never answered.
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    auto* presentation = server->EnsureAndGetWpPresentation();
    while (presentation->num_of_presentation_callbacks() > 0) {
      presentation->DropPresentationCallback();
    }
  });
}

class WaylandFrameManagerColorManagementTest : public WaylandFrameManagerTest {
 public:
  WaylandFrameManagerColorManagementTest()
      : WaylandFrameManagerTest({.supports_color_management = true}) {}

  void SetUp() override {
    WaylandFrameManagerTest::SetUp();
    ASSERT_TRUE(connection_->wp_color_manager());
    ASSERT_TRUE(connection_->wp_color_manager()->ready());
    // Record the reference luminance of the image description in effect after
    // each commit of the root surface.
    PostToServerAndWait([this, id = window_->root_surface()->get_surface_id()](
                            wl::TestWaylandServerThread* server) {
      auto* mock_surface = server->GetObject<wl::MockSurface>(id);
      ASSERT_TRUE(mock_surface);
      ON_CALL(*mock_surface, Commit())
          .WillByDefault([this, server, mock_surface]() {
            auto params =
                server->wp_color_manager()->GetSurfaceImageDescription(
                    mock_surface->resource());
            committed_reference_luminances_.push_back(
                params && params->luminances ? params->luminances->reference
                                             : 0u);
          });
    });
  }

 protected:
  // Records a frame whose root surface buffer holds SDR content composited
  // into PQ with SDR white at `sdr_white` nits, as viz does on HDR displays.
  void RecordPQFrame(float sdr_white) {
    RecordFrame(/*requires_acks=*/false,
                gfx::ColorSpace::CreateHDR10().GetWithSdrWhiteLevel(sdr_white),
                gfx::HDRMetadata(
                    skhdr::MasteringDisplayColorVolume{
                        .fDisplayPrimaries = SkNamedPrimaries::kRec2020,
                        .fMaximumDisplayMasteringLuminance = sdr_white,
                        .fMinimumDisplayMasteringLuminance = 0.f,
                    },
                    skhdr::ContentLightLevelInformation{
                        .fMaxCLL = sdr_white, .fMaxFALL = sdr_white}));
  }

  std::vector<uint32_t> CommittedReferenceLuminances() {
    std::vector<uint32_t> result;
    PostToServerAndWait([&](wl::TestWaylandServerThread* server) {
      result = committed_reference_luminances_;
    });
    return result;
  }

 private:
  // Only accessed on the server thread.
  std::vector<uint32_t> committed_reference_luminances_;
};

// A frame whose image description isn't created yet must be held until it is,
// so the description is latched by the same commit as the frame's buffer.
// Otherwise, when the SDR white level changes (e.g. the user changes the
// brightness of an HDR display), the first buffer rendered for the new white
// level is described with the old one, and stays that way for static content
// (https://crbug.com/471769943).
TEST_F(WaylandFrameManagerColorManagementTest, FrameWaitsForImageDescription) {
  InitBufferManager();

  RecordPQFrame(203.f);
  // The image description must become ready before the frame is played back.
  EXPECT_EQ(1u, NumPendingFrames());
  EXPECT_EQ(0u, NumSubmittedFrames());
  SyncDisplay();
  EXPECT_EQ(0u, NumPendingFrames());
  EXPECT_EQ(1u, NumSubmittedFrames());
  EXPECT_THAT(CommittedReferenceLuminances(), ElementsAre(203u));

  // A new SDR white level needs a new image description.
  SendFrameCallback();
  RecordPQFrame(150.f);
  EXPECT_EQ(1u, NumPendingFrames());
  SyncDisplay();
  EXPECT_EQ(0u, NumPendingFrames());
  EXPECT_THAT(CommittedReferenceLuminances(), ElementsAre(203u, 150u));

  // Going back to a cached image description doesn't wait.
  SendFrameCallback();
  RecordPQFrame(203.f);
  EXPECT_EQ(0u, NumPendingFrames());
  EXPECT_THAT(CommittedReferenceLuminances(), ElementsAre(203u, 150u, 203u));

  // Neither does a frame with an unchanged image description.
  SendFrameCallback();
  RecordPQFrame(203.f);
  EXPECT_EQ(0u, NumPendingFrames());
}

// A frame whose image description fails to be created is played back once the
// compositor sends `failed`, and later frames don't wait for that description
// again.
TEST_F(WaylandFrameManagerColorManagementTest,
       FrameDoesNotWaitForFailedImageDescription) {
  InitBufferManager();

  RecordPQFrame(203.f);
  SyncDisplay();
  EXPECT_EQ(1u, NumSubmittedFrames());
  EXPECT_THAT(CommittedReferenceLuminances(), ElementsAre(203u));

  size_t num_created_descriptions = 0;
  PostToServerAndWait([&](wl::TestWaylandServerThread* server) {
    server->wp_color_manager()->set_fail_parametric_descriptions(true);
    num_created_descriptions =
        server->wp_color_manager()->created_descriptions().size();
  });

  SendFrameCallback();
  RecordPQFrame(150.f);
  EXPECT_EQ(1u, NumPendingFrames());
  // On `failed`, the frame is played back. Committing it requests the same
  // description again from within the callbacks of the failed request.
  SyncDisplay();
  EXPECT_EQ(0u, NumPendingFrames());
  EXPECT_EQ(2u, NumSubmittedFrames());
  // Let the second request fail too.
  SyncDisplay();
  PostToServerAndWait([&](wl::TestWaylandServerThread* server) {
    EXPECT_EQ(num_created_descriptions + 2,
              server->wp_color_manager()->created_descriptions().size());
  });
  // The previous description stays in effect.
  EXPECT_THAT(CommittedReferenceLuminances(), ElementsAre(203u, 203u));

  // Switching to the cached description and back to the failed one doesn't
  // wait.
  SendFrameCallback();
  RecordPQFrame(203.f);
  EXPECT_EQ(0u, NumPendingFrames());
  SendFrameCallback();
  RecordPQFrame(150.f);
  EXPECT_EQ(0u, NumPendingFrames());
  EXPECT_EQ(4u, NumSubmittedFrames());
}

// Holding a frame also holds back the commit that would flush the image
// description requests. Poll the server without running the client's message
// loop, whose glib event watcher flushes on every iteration.
TEST_F(WaylandFrameManagerColorManagementTest, HeldFrameFlushesRequests) {
  InitBufferManager();
  RecordPQFrame(203.f);
  EXPECT_EQ(1u, NumPendingFrames());

  // TimeTicks::Now() is mocked here, so bound the wait by iterations.
  size_t created = 0;
  for (int i = 0; i < 2000 && created == 0; ++i) {
    server_.Post(base::BindLambdaForTesting([&] {
      created = server_.wp_color_manager()->created_descriptions().size();
    }));
    server_.FlushForTesting();
    if (created == 0) {
      base::PlatformThread::Sleep(base::Milliseconds(1));
    }
  }
  EXPECT_EQ(1u, created);

  // Once the loop runs, the requests get flushed and the frame drains.
  EXPECT_TRUE(base::test::RunUntil([&] { return NumSubmittedFrames() == 1u; }));
}

// Tests that skipping frame callbacks during video capture on an occluded
// window keeps at most one pending wl_surface.frame callback in flight and
// still recovers once the compositor delivers that callback, even after the
// frame that originally requested it has been popped from submitted_frames_.
TEST_F(WaylandFrameManagerTest,
       FrameCallbacksBounded_WhileSkippingFrameCallbacks) {
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    ASSERT_TRUE(server->EnsureAndGetWpPresentation());
  });
  InitBufferManager();
  ASSERT_TRUE(connection_->presentation());

  const uint32_t root_id = window_->root_surface()->get_surface_id();
  frame_manager_->SetVideoCapture();

  // First frame while becoming occluded requests a single frame callback.
  PostToServerAndWait([root_id](wl::TestWaylandServerThread* server) {
    auto* mock_surface = server->GetObject<wl::MockSurface>(root_id);
    EXPECT_CALL(*mock_surface, Frame(_)).Times(1);
  });
  RecordHostShmFrame(/*requires_acks=*/true);
  EXPECT_EQ(0u, NumPendingFrames());
  EXPECT_EQ(1u, NumSubmittedFrames());
  PostToServerAndWait([root_id](wl::TestWaylandServerThread* server) {
    Mock::VerifyAndClearExpectations(
        server->GetObject<wl::MockSurface>(root_id));
  });

  // Freeze detected: subsequent frames are submitted without waiting, and must
  // not request additional wl_surface.frame callbacks while the first callback
  // is still pending on the compositor.
  frame_manager_->FrameCallbackTimeout();

  PostToServerAndWait([root_id](wl::TestWaylandServerThread* server) {
    auto* mock_surface = server->GetObject<wl::MockSurface>(root_id);
    EXPECT_CALL(*mock_surface, Frame(_)).Times(0);
  });

  for (int i = 0; i < 10; ++i) {
    RecordHostShmFrame(/*requires_acks=*/true);
    PostToServerAndWait([root_id](wl::TestWaylandServerThread* server) {
      auto* mock_surface = server->GetObject<wl::MockSurface>(root_id);
      if (auto* buffer = mock_surface->prev_attached_buffer()) {
        mock_surface->ReleaseBuffer(buffer);
      }
      server->EnsureAndGetWpPresentation()->SendPresentationCallbackDiscarded();
    });
    EXPECT_EQ(0u, NumPendingFrames());
    // Older frames (including the first one) are cleared once their buffers are
    // released and their presentation feedbacks are discarded.
    EXPECT_LE(NumSubmittedFrames(), 2u);
  }

  // If video capture ends while still occluded, subsequent frames wait on the
  // existing pending callback without requesting another one.
  frame_manager_->ReleaseVideoCapture();
  RecordHostShmFrame(/*requires_acks=*/true);
  EXPECT_EQ(1u, NumPendingFrames());
  frame_manager_->SetVideoCapture();
  EXPECT_EQ(0u, NumPendingFrames());

  PostToServerAndWait([root_id](wl::TestWaylandServerThread* server) {
    Mock::VerifyAndClearExpectations(
        server->GetObject<wl::MockSurface>(root_id));
  });

  // Un-occluding delivers the single pending frame callback and recovers from
  // the freeze.
  PostToServerAndWait([root_id](wl::TestWaylandServerThread* server) {
    auto* mock_surface = server->GetObject<wl::MockSurface>(root_id);
    mock_surface->SendFrameCallback();
    server->EnsureAndGetWpPresentation()->SendPresentationCallback();
  });

  // Normal frame-callback-driven playback resumes: the next frame requests one
  // new callback, and the following frame waits for it. Submit both frames
  // synchronously and clear states before spinning RunLoops so the real-time
  // 50ms `frame_callback_timer_` cannot fire mid-check under load.
  PostToServerAndWait([root_id](wl::TestWaylandServerThread* server) {
    auto* mock_surface = server->GetObject<wl::MockSurface>(root_id);
    EXPECT_CALL(*mock_surface, Frame(_)).Times(1);
  });
  RecordHostShmFrame(/*requires_acks=*/true);
  EXPECT_EQ(0u, NumPendingFrames());
  RecordHostShmFrame(/*requires_acks=*/true);
  EXPECT_EQ(1u, NumPendingFrames());

  frame_manager_->ClearStates();

  // Verify the single Frame() call and clean up server-side presentation
  // callbacks now that no pending frames can be played back during TearDown.
  PostToServerAndWait([root_id](wl::TestWaylandServerThread* server) {
    Mock::VerifyAndClearExpectations(
        server->GetObject<wl::MockSurface>(root_id));
    auto* presentation = server->EnsureAndGetWpPresentation();
    while (presentation->num_of_presentation_callbacks() > 0) {
      presentation->DropPresentationCallback();
    }
  });
}

// Tests that if the single pending wl_surface.frame callback was requested on a
// subsurface that is subsequently hidden while skipping frame callbacks, a
// replacement callback is requested on a visible surface so recovery still
// works upon un-occlusion.
TEST_F(WaylandFrameManagerTest,
       FrameCallbackReplaced_WhenCallbackSubsurfaceHiddenDuringSkip) {
  InitBufferManager();
  WaylandSubsurface subsurface(connection_.get(), window_.get());
  SyncDisplay();

  const uint32_t root_id = window_->root_surface()->get_surface_id();
  const uint32_t sub_id = subsurface.wayland_surface()->get_surface_id();
  PostToServerAndWait([sub_id](wl::TestWaylandServerThread* server) {
    server->GetObject<wl::MockSurface>(sub_id)->AllowResettingFrameCallback();
  });

  // Frame 1 attaches root buffer 1 and completes its frame callback.
  const uint32_t kRootBuf1 = 100;
  CreateHostShmBuffer(kRootBuf1);
  {
    wl::WaylandOverlayConfig root_cfg;
    root_cfg.buffer_id = kRootBuf1;
    root_cfg.bounds_rect = {0, 0, kWidth, kHeight};
    frame_manager_->RecordFrame(std::make_unique<WaylandFrame>(
        window_->root_surface(), std::move(root_cfg)));
  }
  SendFrameCallback();

  // Frame 2 keeps the same root buffer (will_attach == false on root) and
  // attaches a new buffer on the subsurface, so the pending callback is created
  // on the subsurface.
  frame_manager_->SetVideoCapture();
  const uint32_t kSubBuf1 = 101;
  CreateHostShmBuffer(kSubBuf1);
  PostToServerAndWait([root_id, sub_id](wl::TestWaylandServerThread* server) {
    EXPECT_CALL(*server->GetObject<wl::MockSurface>(root_id), Frame(_))
        .Times(0);
    EXPECT_CALL(*server->GetObject<wl::MockSurface>(sub_id), Frame(_)).Times(1);
  });
  {
    wl::WaylandOverlayConfig root_cfg;
    root_cfg.buffer_id = kRootBuf1;
    root_cfg.bounds_rect = {0, 0, kWidth, kHeight};
    wl::WaylandOverlayConfig sub_cfg;
    sub_cfg.buffer_id = kSubBuf1;
    sub_cfg.bounds_rect = {0, 0, kWidth, kHeight};
    base::circular_deque<
        std::pair<WaylandSubsurface*, wl::WaylandOverlayConfig>>
        subs;
    subs.emplace_back(&subsurface, std::move(sub_cfg));
    frame_manager_->RecordFrame(std::make_unique<WaylandFrame>(
        window_->root_surface(), std::move(root_cfg), std::move(subs)));
  }
  PostToServerAndWait([root_id, sub_id](wl::TestWaylandServerThread* server) {
    Mock::VerifyAndClearExpectations(
        server->GetObject<wl::MockSurface>(root_id));
    Mock::VerifyAndClearExpectations(
        server->GetObject<wl::MockSurface>(sub_id));
  });

  // Enter skip-frame-callbacks mode, then hide the subsurface while attaching a
  // new buffer on root_surface: root_surface must request a replacement frame
  // callback once, and subsequent skipped frames must request none.
  frame_manager_->FrameCallbackTimeout();
  const uint32_t kRootBuf2 = 102;
  const uint32_t kRootBuf3 = 103;
  CreateHostShmBuffer(kRootBuf2);
  CreateHostShmBuffer(kRootBuf3);

  PostToServerAndWait([root_id, sub_id](wl::TestWaylandServerThread* server) {
    EXPECT_CALL(*server->GetObject<wl::MockSurface>(root_id), Frame(_))
        .Times(1);
    EXPECT_CALL(*server->GetObject<wl::MockSurface>(sub_id), Frame(_)).Times(0);
  });
  {
    wl::WaylandOverlayConfig root_cfg;
    root_cfg.buffer_id = kRootBuf2;
    root_cfg.bounds_rect = {0, 0, kWidth, kHeight};
    base::circular_deque<
        std::pair<WaylandSubsurface*, wl::WaylandOverlayConfig>>
        subs;
    subs.emplace_back(&subsurface, wl::WaylandOverlayConfig());
    frame_manager_->RecordFrame(std::make_unique<WaylandFrame>(
        window_->root_surface(), std::move(root_cfg), std::move(subs)));
  }
  {
    wl::WaylandOverlayConfig root_cfg;
    root_cfg.buffer_id = kRootBuf3;
    root_cfg.bounds_rect = {0, 0, kWidth, kHeight};
    frame_manager_->RecordFrame(std::make_unique<WaylandFrame>(
        window_->root_surface(), std::move(root_cfg)));
  }
  PostToServerAndWait([root_id, sub_id](wl::TestWaylandServerThread* server) {
    Mock::VerifyAndClearExpectations(
        server->GetObject<wl::MockSurface>(root_id));
    Mock::VerifyAndClearExpectations(
        server->GetObject<wl::MockSurface>(sub_id));
  });

  // Delivering the replacement callback on root_surface ends the freeze.
  SendFrameCallback();
  RecordHostShmFrame();
  EXPECT_EQ(0u, NumPendingFrames());
  RecordHostShmFrame();
  EXPECT_EQ(1u, NumPendingFrames());

  frame_manager_->ClearStates();
}

// Regression test for crbug.com/582622866: hiding a shown-but-unconfigured
// window after multiple GPU swaps have been committed queues >=2 unacked
// frames in `pending_frames_` and acks them in order on `Hide()`.
TEST_F(WaylandFrameManagerTest, HideWithMultipleUnconfiguredPendingFrames) {
  InitBufferManager();
  {
    MockSurfaceGpu mock_surface_gpu(buffer_manager_gpu_.get(),
                                    window_->GetWidget());
    PostToServerAndWait([] {});

    // Put `window_` into the shown-but-unconfigured state, where frames pile
    // up in `pending_frames_` until the initial configure.
    window_->Hide();
    window_->Show(/*inactive=*/false);
    ASSERT_TRUE(window_->IsVisible());
    ASSERT_FALSE(window_->received_configure_event());
    ASSERT_EQ(0u, NumPendingFrames());
    ASSERT_EQ(0u, NumSubmittedFrames());

    for (uint32_t frame_id = 1; frame_id <= 3; ++frame_id) {
      buffer_manager_gpu_->CreateShmBasedBuffer(MakeFD(), kLength, kBufferSize,
                                                frame_id);
      PostToServerAndWait([] {});

      wl::WaylandOverlayConfig config;
      config.buffer_id = frame_id;
      config.bounds_rect = {0, 0, kWidth, kHeight};
      auto frame = std::make_unique<WaylandFrame>(frame_id, gfx::FrameData(),
                                                  window_->root_surface(),
                                                  std::move(config));
      frame_manager_->RecordFrame(std::move(frame));
    }

    EXPECT_EQ(3u, NumPendingFrames());
    EXPECT_EQ(0u, NumSubmittedFrames());

    base::RunLoop presentation_loop;
    {
      InSequence submission_seq;
      EXPECT_CALL(mock_surface_gpu,
                  OnSubmission(1u, gfx::SwapResult::SWAP_ACK, _));
      EXPECT_CALL(mock_surface_gpu,
                  OnSubmission(2u, gfx::SwapResult::SWAP_ACK, _));
      EXPECT_CALL(mock_surface_gpu,
                  OnSubmission(3u, gfx::SwapResult::SWAP_ACK, _));
    }
    {
      InSequence presentation_seq;
      EXPECT_CALL(mock_surface_gpu,
                  OnPresentation(
                      1u, Property(&gfx::PresentationFeedback::failed, true)));
      EXPECT_CALL(mock_surface_gpu,
                  OnPresentation(
                      2u, Property(&gfx::PresentationFeedback::failed, true)));
      EXPECT_CALL(mock_surface_gpu,
                  OnPresentation(
                      3u, Property(&gfx::PresentationFeedback::failed, true)))
          .WillOnce(
              InvokeWithoutArgs(&presentation_loop, &base::RunLoop::Quit));
    }

    frame_manager_->Hide();
    presentation_loop.Run();

    EXPECT_EQ(0u, NumPendingFrames());
    EXPECT_EQ(1u, NumSubmittedFrames());
    EXPECT_TRUE(LastSubmittedFrameAcked());
    Mock::VerifyAndClearExpectations(&mock_surface_gpu);
  }
  PostToServerAndWait([] {});
}

// Regression test for crbug.com/479458083: a hidden window has no shell role,
// so no configure event or frame callback will ever arrive for it. Its swaps
// must be acked without committing to Wayland; holding them stalls the swap
// ack forever, viz treats the unacked swap as a busy GPU, frame production
// freezes, and the renderer never reaches its first meaningful layout. That
// deadlocks embedders that wait for the first paint of a hidden window before
// showing it (e.g. Electron's show:false + ready-to-show).
TEST_F(WaylandFrameManagerTest, AckSwapWithoutCommit_HiddenUnmappedWindow) {
  // Enable wp_presentation so ProcessOldSubmittedFrame()'s fake-feedback
  // fallback does not mask the explicit SetFakeFeedback() on the
  // ack-without-commit path.
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    ASSERT_TRUE(server->EnsureAndGetWpPresentation());
  });
  InitBufferManager();
  ASSERT_TRUE(connection_->presentation());

  // Put `window_` into the hidden, unmapped state with no shell role.
  window_->Hide();
  ASSERT_FALSE(window_->received_configure_event());
  ASSERT_FALSE(window_->IsVisible());

  const uint32_t surface_id = window_->root_surface()->get_surface_id();
  {
    MockSurfaceGpu mock_surface_gpu(buffer_manager_gpu_.get(),
                                    window_->GetWidget());
    // The hidden window must never commit to Wayland; its swaps are acked
    // without attaching a buffer or requesting a frame callback.
    PostToServerAndWait([surface_id](wl::TestWaylandServerThread* server) {
      auto* mock_surface = server->GetObject<wl::MockSurface>(surface_id);
      ASSERT_TRUE(mock_surface);
      EXPECT_CALL(*mock_surface, Attach(_, _, _)).Times(0);
      EXPECT_CALL(*mock_surface, Frame(_)).Times(0);
      EXPECT_CALL(*mock_surface, Commit()).Times(0);
    });

    auto commit_frame = [&](uint32_t id) {
      buffer_manager_gpu_->CreateShmBasedBuffer(MakeFD(), kLength, kBufferSize,
                                                id);
      PostToServerAndWait([] {});
      wl::WaylandOverlayConfig config;
      config.buffer_id = id;
      config.bounds_rect = {0, 0, kWidth, kHeight};
      frame_manager_->RecordFrame(std::make_unique<WaylandFrame>(
          id, gfx::FrameData(), window_->root_surface(), std::move(config)));
    };

    // Swaps on the hidden window are acked without commit as they arrive, so
    // frame production never stalls.
    for (uint32_t id = 1; id <= 3; ++id) {
      base::RunLoop loop;
      EXPECT_CALL(mock_surface_gpu,
                  OnSubmission(id, gfx::SwapResult::SWAP_ACK, _));
      EXPECT_CALL(mock_surface_gpu,
                  OnPresentation(
                      id, Property(&gfx::PresentationFeedback::failed, false)))
          .WillOnce(InvokeWithoutArgs(&loop, &base::RunLoop::Quit));
      commit_frame(id);
      loop.Run();
      Mock::VerifyAndClearExpectations(&mock_surface_gpu);
    }
    EXPECT_EQ(0u, NumPendingFrames());

    // Nothing has committed to Wayland while the window stayed hidden.
    PostToServerAndWait([surface_id](wl::TestWaylandServerThread* server) {
      Mock::VerifyAndClearExpectations(
          server->GetObject<wl::MockSurface>(surface_id));
    });

    // Showing the window gives it a shell role again and clears the
    // ack-without-commit state, so the next frame waits in `pending_frames_`
    // for the initial configure instead of being acked without commit.
    window_->Show(/*inactive=*/false);
    ASSERT_TRUE(window_->IsVisible());
    ASSERT_FALSE(window_->received_configure_event());
    PostToServerAndWait([] {});

    EXPECT_CALL(mock_surface_gpu, OnSubmission(_, _, _)).Times(0);
    EXPECT_CALL(mock_surface_gpu, OnPresentation(_, _)).Times(0);
    commit_frame(4u);
    PostToServerAndWait([] {});
    EXPECT_EQ(1u, NumPendingFrames());
    Mock::VerifyAndClearExpectations(&mock_surface_gpu);

    // Hiding again drains the held frame (failed feedback) and returns to
    // acking swaps without commit.
    {
      base::RunLoop loop;
      EXPECT_CALL(mock_surface_gpu, OnSubmission(4u, _, _));
      EXPECT_CALL(mock_surface_gpu, OnPresentation(4u, _))
          .WillOnce(InvokeWithoutArgs(&loop, &base::RunLoop::Quit));
      frame_manager_->Hide();
      loop.Run();
      Mock::VerifyAndClearExpectations(&mock_surface_gpu);
    }
    EXPECT_EQ(0u, NumPendingFrames());
  }

  // Fire the presentation flush timer and flush the mojo pipe so no task
  // (e.g. the surface unregistration posted by `~MockSurfaceGpu`) outlives
  // `buffer_manager_gpu_`.
  task_environment_.FastForwardBy(
      WaylandFrameManager::GetPresentationFlushTimerDurationForTesting());
  PostToServerAndWait([] {});
}

// End-to-end regression test for crbug.com/582622866: hiding an unconfigured
// `WaylandPopup` after multiple GPU swaps have been committed queues >=2
// unacked frames in `pending_frames_` and acks them in order on `Hide()`.
TEST_F(WaylandFrameManagerTest,
       HideUnconfiguredPopupWithMultiplePendingFrames) {
  InitBufferManager();

  ::testing::NiceMock<MockWaylandPlatformWindowDelegate> popup_delegate(
      connection_.get());
  auto popup = CreateWaylandWindowWithParams(
      PlatformWindowType::kTooltip, gfx::Rect(10, 10, 100, 40), &popup_delegate,
      window_->GetWidget());
  ASSERT_TRUE(popup);
  ASSERT_FALSE(popup->received_configure_event());

  {
    MockSurfaceGpu mock_surface_gpu(buffer_manager_gpu_.get(),
                                    popup->GetWidget());
    PostToServerAndWait([] {});

    constexpr gfx::Rect kPopupBounds(0, 0, 100, 40);
    for (uint32_t id = 1; id <= 2; ++id) {
      buffer_manager_gpu_->CreateShmBasedBuffer(MakeFD(), kLength, kBufferSize,
                                                id);
      buffer_manager_gpu_->CommitBuffer(
          popup->GetWidget(), /*frame_id=*/id, /*buffer_id=*/id,
          gfx::FrameData(), kPopupBounds, /*enable_blend=*/true,
          gfx::RoundedCornersF(), /*surface_scale_factor=*/1.0f, kPopupBounds);
    }
    PostToServerAndWait([] {});
    ASSERT_FALSE(popup->received_configure_event());

    base::RunLoop presentation_loop;
    {
      InSequence submission_seq;
      EXPECT_CALL(mock_surface_gpu,
                  OnSubmission(1u, gfx::SwapResult::SWAP_ACK, _));
      EXPECT_CALL(mock_surface_gpu,
                  OnSubmission(2u, gfx::SwapResult::SWAP_ACK, _));
    }
    {
      InSequence presentation_seq;
      EXPECT_CALL(mock_surface_gpu,
                  OnPresentation(
                      1u, Property(&gfx::PresentationFeedback::failed, true)));
      EXPECT_CALL(mock_surface_gpu,
                  OnPresentation(
                      2u, Property(&gfx::PresentationFeedback::failed, true)))
          .WillOnce(
              InvokeWithoutArgs(&presentation_loop, &base::RunLoop::Quit));
    }

    popup->Hide();
    presentation_loop.Run();
    Mock::VerifyAndClearExpectations(&mock_surface_gpu);
  }
  PostToServerAndWait([] {});
}

TEST_F(WaylandFrameManagerTest,
       FrameCallbackTimeoutMarksWindowOccludedUntilCallbackArrives) {
  base::test::ScopedFeatureList scoped_feature_list{kWaylandWindowOcclusion};
  InitBufferManager();

  CommitWindowShmFrame();

  const base::TimeDelta timeout =
      WaylandFrameManager::GetFrameCallbackOcclusionTimeoutForTesting();
  EXPECT_CALL(delegate_, OnOcclusionStateChanged(_)).Times(0);
  task_environment_.FastForwardBy(timeout - base::Milliseconds(1));
  Mock::VerifyAndClearExpectations(&delegate_);

  EXPECT_CALL(delegate_,
              OnOcclusionStateChanged(PlatformWindowOcclusionState::kOccluded))
      .Times(1);
  task_environment_.FastForwardBy(base::Milliseconds(1));
  Mock::VerifyAndClearExpectations(&delegate_);

  EXPECT_CALL(delegate_,
              OnOcclusionStateChanged(PlatformWindowOcclusionState::kVisible))
      .Times(1);
  SendFrameCallback();
  Mock::VerifyAndClearExpectations(&delegate_);
}

// Regression test: hiding the subsurface that owns `wl_frame_callback_` without
// attaching a replacement buffer must clear `frame_callback_occluded_` so it
// never outlives `wl_frame_callback_` or strands occlusion across Hide().
TEST_F(WaylandFrameManagerTest,
       SubsurfaceHideWithoutReplacementCallbackClearsOcclusion) {
  base::test::ScopedFeatureList scoped_feature_list{kWaylandWindowOcclusion};
  InitBufferManager();
  WaylandSubsurface subsurface(connection_.get(), window_.get());
  SyncDisplay();

  const uint32_t sub_id = subsurface.wayland_surface()->get_surface_id();
  PostToServerAndWait([sub_id](wl::TestWaylandServerThread* server) {
    server->GetObject<wl::MockSurface>(sub_id)->AllowResettingFrameCallback();
  });

  // Frame 1 attaches root buffer 1 and completes its frame callback.
  const uint32_t kRootBuf1 = 100;
  CreateHostShmBuffer(kRootBuf1);
  {
    wl::WaylandOverlayConfig root_cfg;
    root_cfg.buffer_id = kRootBuf1;
    root_cfg.bounds_rect = {0, 0, kWidth, kHeight};
    frame_manager_->RecordFrame(std::make_unique<WaylandFrame>(
        window_->root_surface(), std::move(root_cfg)));
  }
  SendFrameCallback();

  // Frame 2 keeps root buffer 1 (so root does not attach a new buffer) and
  // attaches a buffer on the subsurface, which therefore owns the callback.
  const uint32_t kSubBuf1 = 101;
  CreateHostShmBuffer(kSubBuf1);
  {
    wl::WaylandOverlayConfig root_cfg;
    root_cfg.buffer_id = kRootBuf1;
    root_cfg.bounds_rect = {0, 0, kWidth, kHeight};
    wl::WaylandOverlayConfig sub_cfg;
    sub_cfg.buffer_id = kSubBuf1;
    sub_cfg.bounds_rect = {0, 0, kWidth, kHeight};
    base::circular_deque<
        std::pair<WaylandSubsurface*, wl::WaylandOverlayConfig>>
        subs;
    subs.emplace_back(&subsurface, std::move(sub_cfg));
    frame_manager_->RecordFrame(std::make_unique<WaylandFrame>(
        window_->root_surface(), std::move(root_cfg), std::move(subs)));
  }
  ASSERT_TRUE(HasPendingFrameCallback());

  task_environment_.FastForwardBy(
      WaylandFrameManager::GetFrameCallbackOcclusionTimeoutForTesting());
  EXPECT_TRUE(frame_manager_->is_frame_callback_occluded());

  // Enable video capture so the next frame plays back while skipping frame
  // callbacks, hiding the subsurface without attaching a new root buffer.
  frame_manager_->SetVideoCapture();
  {
    wl::WaylandOverlayConfig root_cfg;
    root_cfg.buffer_id = kRootBuf1;
    root_cfg.bounds_rect = {0, 0, kWidth, kHeight};
    base::circular_deque<
        std::pair<WaylandSubsurface*, wl::WaylandOverlayConfig>>
        subs;
    subs.emplace_back(&subsurface, wl::WaylandOverlayConfig());
    frame_manager_->RecordFrame(std::make_unique<WaylandFrame>(
        window_->root_surface(), std::move(root_cfg), std::move(subs)));
  }
  EXPECT_FALSE(HasPendingFrameCallback());
  EXPECT_FALSE(frame_manager_->is_frame_callback_occluded());

  // Hide() also leaves occlusion cleared.
  frame_manager_->Hide();
  EXPECT_FALSE(frame_manager_->is_frame_callback_occluded());
}

// Regression test: when FrameCallbackTimeout() triggers playback that hides the
// subsurface owning `wl_frame_callback_` and creates a replacement callback,
// the replacement callback must keep its own full two-stage timeout rather than
// being overwritten by the prior callback's second-stage occlusion timer.
TEST_F(WaylandFrameManagerTest,
       FrameCallbackTimeoutReplacementCallbackKeepsFullTimeout) {
  base::test::ScopedFeatureList scoped_feature_list{kWaylandWindowOcclusion};
  InitBufferManager();
  WaylandSubsurface subsurface(connection_.get(), window_.get());
  SyncDisplay();

  const uint32_t sub_id = subsurface.wayland_surface()->get_surface_id();
  PostToServerAndWait([sub_id](wl::TestWaylandServerThread* server) {
    server->GetObject<wl::MockSurface>(sub_id)->AllowResettingFrameCallback();
  });

  // Frame 1 attaches root buffer 1 and completes its frame callback.
  const uint32_t kRootBuf1 = 100;
  CreateHostShmBuffer(kRootBuf1);
  {
    wl::WaylandOverlayConfig root_cfg;
    root_cfg.buffer_id = kRootBuf1;
    root_cfg.bounds_rect = {0, 0, kWidth, kHeight};
    frame_manager_->RecordFrame(std::make_unique<WaylandFrame>(
        window_->root_surface(), std::move(root_cfg)));
  }
  SendFrameCallback();

  // Frame 2 keeps root buffer 1 and attaches a buffer on the subsurface, which
  // therefore owns `wl_frame_callback_`.
  const uint32_t kSubBuf1 = 101;
  CreateHostShmBuffer(kSubBuf1);
  {
    wl::WaylandOverlayConfig root_cfg;
    root_cfg.buffer_id = kRootBuf1;
    root_cfg.bounds_rect = {0, 0, kWidth, kHeight};
    wl::WaylandOverlayConfig sub_cfg;
    sub_cfg.buffer_id = kSubBuf1;
    sub_cfg.bounds_rect = {0, 0, kWidth, kHeight};
    base::circular_deque<
        std::pair<WaylandSubsurface*, wl::WaylandOverlayConfig>>
        subs;
    subs.emplace_back(&subsurface, std::move(sub_cfg));
    frame_manager_->RecordFrame(std::make_unique<WaylandFrame>(
        window_->root_surface(), std::move(root_cfg), std::move(subs)));
  }
  ASSERT_TRUE(HasPendingFrameCallback());

  // Queue Frame 3 during video capture: it hides the subsurface and attaches a
  // new root buffer so playback inside FrameCallbackTimeout() replaces
  // `wl_frame_callback_`.
  frame_manager_->SetVideoCapture();
  const uint32_t kRootBuf2 = 102;
  CreateHostShmBuffer(kRootBuf2);
  {
    wl::WaylandOverlayConfig root_cfg;
    root_cfg.buffer_id = kRootBuf2;
    root_cfg.bounds_rect = {0, 0, kWidth, kHeight};
    base::circular_deque<
        std::pair<WaylandSubsurface*, wl::WaylandOverlayConfig>>
        subs;
    subs.emplace_back(&subsurface, wl::WaylandOverlayConfig());
    frame_manager_->RecordFrame(std::make_unique<WaylandFrame>(
        window_->root_surface(), std::move(root_cfg), std::move(subs)));
  }
  ASSERT_EQ(1u, NumPendingFrames());

  frame_manager_->FrameCallbackTimeout();
  ASSERT_EQ(0u, NumPendingFrames());
  ASSERT_TRUE(HasPendingFrameCallback());
  ASSERT_TRUE(HasFrameCallbackTimerRunning());

  const base::TimeDelta timeout =
      WaylandFrameManager::GetFrameCallbackOcclusionTimeoutForTesting();
  task_environment_.FastForwardBy(timeout - base::Milliseconds(1));
  EXPECT_FALSE(frame_manager_->is_frame_callback_occluded());

  task_environment_.FastForwardBy(base::Milliseconds(1));
  EXPECT_TRUE(frame_manager_->is_frame_callback_occluded());
}

class WaylandFrameManagerXdgShellV6Test : public WaylandFrameManagerTest {
 public:
  WaylandFrameManagerXdgShellV6Test()
      : WaylandFrameManagerTest(
            {.xdg_shell_version = XDG_TOPLEVEL_STATE_SUSPENDED_SINCE_VERSION}) {
  }
};

// Compositors advertising xdg_wm_base >= v6 report occlusion via
// xdg_toplevel::suspended, so the frame callback occlusion fallback is not
// armed.
TEST_F(WaylandFrameManagerXdgShellV6Test,
       FrameCallbackTimeoutDoesNotMarkOccludedOnXdgShellV6) {
  base::test::ScopedFeatureList scoped_feature_list{kWaylandWindowOcclusion};
  ASSERT_GE(wl::get_version_of_object(connection_->shell()),
            static_cast<uint32_t>(XDG_TOPLEVEL_STATE_SUSPENDED_SINCE_VERSION));
  InitBufferManager();

  CommitWindowShmFrame();

  EXPECT_CALL(delegate_, OnOcclusionStateChanged(_)).Times(0);
  task_environment_.FastForwardBy(
      WaylandFrameManager::GetFrameCallbackOcclusionTimeoutForTesting() * 2);
  Mock::VerifyAndClearExpectations(&delegate_);

  RecordHostShmFrame();
  ASSERT_TRUE(HasPendingFrameCallback());
  task_environment_.FastForwardBy(
      WaylandFrameManager::GetFrameCallbackOcclusionTimeoutForTesting() * 2);
  EXPECT_FALSE(frame_manager_->is_frame_callback_occluded());
  EXPECT_FALSE(HasFrameCallbackTimerRunning());
}

// Tests that a never-shown (unmapped) toplevel window acks swaps immediately
// without committing to Wayland, with or without video capture
// (crbug.com/479458083): toggling capture does not change the hidden-window
// behavior.
TEST_F(WaylandFrameManagerTest,
       AckSwapWithoutCommit_NeverShownWindowVideoCapturing) {
  InitBufferManager();
  ASSERT_FALSE(connection_->presentation());

  ::testing::NiceMock<MockWaylandPlatformWindowDelegate> hidden_delegate(
      connection_.get());
  PlatformWindowInitProperties properties;
  properties.bounds = gfx::Rect(0, 0, kWidth, kHeight);
  properties.type = PlatformWindowType::kWindow;
  auto hidden_window = hidden_delegate.CreateWaylandWindow(
      connection_.get(), std::move(properties));
  ASSERT_TRUE(hidden_window);
  ASSERT_FALSE(hidden_window->IsVisible());
  ASSERT_FALSE(hidden_window->received_configure_event());

  const uint32_t surface_id = hidden_window->root_surface()->get_surface_id();
  {
    MockSurfaceGpu mock_surface_gpu(buffer_manager_gpu_.get(),
                                    hidden_window->GetWidget());
    PostToServerAndWait([surface_id](wl::TestWaylandServerThread* server) {
      auto* mock_surface = server->GetObject<wl::MockSurface>(surface_id);
      ASSERT_TRUE(mock_surface);
      EXPECT_CALL(*mock_surface, Attach(_, _, _)).Times(0);
      EXPECT_CALL(*mock_surface, Frame(_)).Times(0);
      EXPECT_CALL(*mock_surface, Commit()).Times(0);
    });

    constexpr gfx::Rect kBounds(0, 0, kWidth, kHeight);
    auto commit_frame = [&](uint32_t id) {
      buffer_manager_gpu_->CreateShmBasedBuffer(MakeFD(), kLength, kBufferSize,
                                                id);
      buffer_manager_gpu_->CommitBuffer(
          hidden_window->GetWidget(), /*frame_id=*/id, /*buffer_id=*/id,
          gfx::FrameData(), kBounds, /*enable_blend=*/true,
          gfx::RoundedCornersF(), /*surface_scale_factor=*/1.0f, kBounds);
    };

    auto expect_acked = [&](uint32_t id) {
      base::RunLoop loop;
      EXPECT_CALL(mock_surface_gpu,
                  OnSubmission(id, gfx::SwapResult::SWAP_ACK, _));
      EXPECT_CALL(mock_surface_gpu,
                  OnPresentation(
                      id, Property(&gfx::PresentationFeedback::failed, false)))
          .WillOnce(InvokeWithoutArgs(&loop, &base::RunLoop::Quit));
      commit_frame(id);
      loop.Run();
      Mock::VerifyAndClearExpectations(&mock_surface_gpu);
    };

    // Even without video capture, a frame on a never-shown window is acked
    // without commit; its configure event can never arrive.
    expect_acked(1u);

    // Frames while hidden and captured are acked the same way.
    hidden_window->SetVideoCapture();
    expect_acked(2u);
    expect_acked(3u);

    // Releasing capture changes nothing while the window stays hidden.
    hidden_window->ReleaseVideoCapture();
    expect_acked(4u);

    PostToServerAndWait([surface_id](wl::TestWaylandServerThread* server) {
      Mock::VerifyAndClearExpectations(
          server->GetObject<wl::MockSurface>(surface_id));
    });
  }
  PostToServerAndWait([] {});
}

class AckSwapVisibilityTest
    : public WaylandFrameManagerTest,
      public ::testing::WithParamInterface<PlatformWindowType> {};

// Tests transitioning a video-captured window (toplevel or bubble) from hidden
// (never shown) to shown/configured and back to hidden with wp_presentation
// enabled: swaps commit normally while visible and resume acking without commit
// once hidden again.
TEST_P(AckSwapVisibilityTest, HiddenToShownAndBack) {
  const PlatformWindowType window_type = GetParam();
  const bool is_bubble = window_type == PlatformWindowType::kBubble;

  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    ASSERT_TRUE(server->EnsureAndGetWpPresentation());
  });
  InitBufferManager();
  ASSERT_TRUE(connection_->presentation());

  ::testing::NiceMock<MockWaylandPlatformWindowDelegate> hidden_delegate(
      connection_.get());
  PlatformWindowInitProperties properties;
  properties.bounds = gfx::Rect(0, 0, kWidth, kHeight);
  properties.type = window_type;
  if (is_bubble) {
    properties.parent_widget = window_->GetWidget();
  }
  auto hidden_window = hidden_delegate.CreateWaylandWindow(
      connection_.get(), std::move(properties));
  ASSERT_TRUE(hidden_window);
  ASSERT_FALSE(hidden_window->IsVisible());

  const uint32_t surface_id = hidden_window->root_surface()->get_surface_id();
  PostToServerAndWait([surface_id](wl::TestWaylandServerThread* server) {
    server->GetObject<wl::MockSurface>(surface_id)
        ->AllowResettingFrameCallback();
  });

  {
    MockSurfaceGpu mock_surface_gpu(buffer_manager_gpu_.get(),
                                    hidden_window->GetWidget());
    PostToServerAndWait([] {});

    constexpr gfx::Rect kBounds(0, 0, kWidth, kHeight);
    auto commit_frame = [&](uint32_t id) {
      buffer_manager_gpu_->CreateShmBasedBuffer(MakeFD(), kLength, kBufferSize,
                                                id);
      buffer_manager_gpu_->CommitBuffer(
          hidden_window->GetWidget(), /*frame_id=*/id, /*buffer_id=*/id,
          gfx::FrameData(), kBounds, /*enable_blend=*/true,
          gfx::RoundedCornersF(), /*surface_scale_factor=*/1.0f, kBounds);
    };

    hidden_window->SetVideoCapture();

    // Frame 1 while never shown is acked without committing to Wayland.
    PostToServerAndWait([surface_id](wl::TestWaylandServerThread* server) {
      auto* mock_surface = server->GetObject<wl::MockSurface>(surface_id);
      EXPECT_CALL(*mock_surface, Attach(_, _, _)).Times(0);
      EXPECT_CALL(*mock_surface, Frame(_)).Times(0);
      EXPECT_CALL(*mock_surface, Commit()).Times(0);
    });
    {
      base::RunLoop loop;
      EXPECT_CALL(mock_surface_gpu,
                  OnSubmission(1u, gfx::SwapResult::SWAP_ACK, _));
      EXPECT_CALL(mock_surface_gpu,
                  OnPresentation(
                      1u, Property(&gfx::PresentationFeedback::failed, false)))
          .WillOnce(InvokeWithoutArgs(&loop, &base::RunLoop::Quit));
      commit_frame(1u);
      loop.Run();
      Mock::VerifyAndClearExpectations(&mock_surface_gpu);
    }
    PostToServerAndWait([surface_id](wl::TestWaylandServerThread* server) {
      Mock::VerifyAndClearExpectations(
          server->GetObject<wl::MockSurface>(surface_id));
    });

    // Showing the window stops acking without commit. A toplevel waits for its
    // initial xdg_surface.configure before committing; a bubble is configured
    // immediately upon creating its subsurface.
    hidden_window->Show(/*inactive=*/false);
    ASSERT_TRUE(hidden_window->IsVisible());
    ASSERT_EQ(hidden_window->received_configure_event(), is_bubble);
    PostToServerAndWait([] {});

    if (!is_bubble) {
      EXPECT_CALL(mock_surface_gpu, OnSubmission(_, _, _)).Times(0);
      commit_frame(2u);
      PostToServerAndWait([] {});
      Mock::VerifyAndClearExpectations(&mock_surface_gpu);
    }

    // Once configured, Frame 2 is committed normally to the Wayland surface.
    PostToServerAndWait([surface_id](wl::TestWaylandServerThread* server) {
      auto* mock_surface = server->GetObject<wl::MockSurface>(surface_id);
      EXPECT_CALL(*mock_surface, Attach(_, _, _)).Times(1);
      EXPECT_CALL(*mock_surface, Frame(_)).Times(1);
      EXPECT_CALL(*mock_surface, Commit()).Times(1);
    });
    {
      base::RunLoop submission_loop;
      base::RunLoop presentation_loop;
      EXPECT_CALL(mock_surface_gpu,
                  OnSubmission(2u, gfx::SwapResult::SWAP_ACK, _))
          .WillOnce(InvokeWithoutArgs(&submission_loop, &base::RunLoop::Quit));
      EXPECT_CALL(mock_surface_gpu,
                  OnPresentation(
                      2u, Property(&gfx::PresentationFeedback::failed, false)))
          .WillOnce(
              InvokeWithoutArgs(&presentation_loop, &base::RunLoop::Quit));
      if (is_bubble) {
        commit_frame(2u);
      } else {
        wl::ScopedWlArray states({XDG_TOPLEVEL_STATE_ACTIVATED});
        SendConfigureEvent(surface_id, {kWidth, kHeight}, states);
      }
      submission_loop.Run();
      PostToServerAndWait([](wl::TestWaylandServerThread* server) {
        server->EnsureAndGetWpPresentation()->SendPresentationCallback();
      });
      presentation_loop.Run();
      Mock::VerifyAndClearExpectations(&mock_surface_gpu);
    }
    PostToServerAndWait([surface_id](wl::TestWaylandServerThread* server) {
      Mock::VerifyAndClearExpectations(
          server->GetObject<wl::MockSurface>(surface_id));
    });

    // Hiding the window while video capture remains active resumes acking swaps
    // without commit for subsequent frames.
    hidden_window->Hide();
    ASSERT_FALSE(hidden_window->IsVisible());
    PostToServerAndWait([] {});

    PostToServerAndWait([surface_id](wl::TestWaylandServerThread* server) {
      auto* mock_surface = server->GetObject<wl::MockSurface>(surface_id);
      EXPECT_CALL(*mock_surface, Attach(_, _, _)).Times(0);
      EXPECT_CALL(*mock_surface, Frame(_)).Times(0);
      EXPECT_CALL(*mock_surface, Commit()).Times(0);
    });
    {
      base::RunLoop loop;
      EXPECT_CALL(mock_surface_gpu,
                  OnSubmission(3u, gfx::SwapResult::SWAP_ACK, _));
      EXPECT_CALL(mock_surface_gpu,
                  OnPresentation(
                      3u, Property(&gfx::PresentationFeedback::failed, false)))
          .WillOnce(InvokeWithoutArgs(&loop, &base::RunLoop::Quit));
      commit_frame(3u);
      loop.Run();
      Mock::VerifyAndClearExpectations(&mock_surface_gpu);
    }
    PostToServerAndWait([surface_id](wl::TestWaylandServerThread* server) {
      Mock::VerifyAndClearExpectations(
          server->GetObject<wl::MockSurface>(surface_id));
    });
  }
  PostToServerAndWait([] {});
}

INSTANTIATE_TEST_SUITE_P(
    ,
    AckSwapVisibilityTest,
    ::testing::Values(PlatformWindowType::kWindow, PlatformWindowType::kBubble),
    [](const ::testing::TestParamInfo<PlatformWindowType>& info) {
      return info.param == PlatformWindowType::kBubble ? "Bubble" : "Toplevel";
    });

// Tests that the wl_output mode's refresh rate is used as the presentation
// interval when wp_presentation reports refresh == 0 (e.g. with variable
// refresh rate), instead of leaving it to consumers to assume 60Hz.
TEST_F(WaylandFrameManagerTest, ZeroPresentationRefreshUsesOutputMode) {
  const uint32_t surface_id = window_->root_surface()->get_surface_id();
  PostToServerAndWait([surface_id](wl::TestWaylandServerThread* server) {
    ASSERT_TRUE(server->EnsureAndGetWpPresentation());
    server->output()->SetRefresh(120000);
    server->output()->Flush();
    wl_surface_send_enter(
        server->GetObject<wl::MockSurface>(surface_id)->resource(),
        server->output()->resource());
  });
  InitBufferManager();
  ASSERT_TRUE(connection_->presentation());

  {
    MockSurfaceGpu mock_surface_gpu(buffer_manager_gpu_.get(),
                                    window_->GetWidget());
    base::RunLoop submission_loop;
    base::RunLoop presentation_loop;
    EXPECT_CALL(mock_surface_gpu,
                OnSubmission(1u, gfx::SwapResult::SWAP_ACK, _))
        .WillOnce(InvokeWithoutArgs(&submission_loop, &base::RunLoop::Quit));
    EXPECT_CALL(mock_surface_gpu,
                OnPresentation(1u, Field(&gfx::PresentationFeedback::interval,
                                         base::Hertz(120))))
        .WillOnce(InvokeWithoutArgs(&presentation_loop, &base::RunLoop::Quit));

    constexpr gfx::Rect kBounds(0, 0, kWidth, kHeight);
    buffer_manager_gpu_->CreateShmBasedBuffer(MakeFD(), kLength, kBufferSize,
                                              /*buffer_id=*/1u);
    buffer_manager_gpu_->CommitBuffer(window_->GetWidget(), /*frame_id=*/1u,
                                      /*buffer_id=*/1u, gfx::FrameData(),
                                      kBounds, /*enable_blend=*/true,
                                      gfx::RoundedCornersF(),
                                      /*surface_scale_factor=*/1.0f, kBounds);
    submission_loop.Run();

    PostToServerAndWait([](wl::TestWaylandServerThread* server) {
      server->EnsureAndGetWpPresentation()->SendPresentationFeedbackToClient(
          /*last=*/false,
          wl::MockWpPresentation::PresentationFeedbackParams{.tv_sec_hi = 0,
                                                             .tv_sec_lo = 1,
                                                             .tv_nsec = 0,
                                                             .refresh = 0,
                                                             .seq_hi = 0,
                                                             .seq_lo = 0,
                                                             .flags = 0});
    });
    presentation_loop.Run();
  }
  // Lets the surface unregistration posted by ~MockSurfaceGpu() run before
  // the buffer manager is destroyed.
  PostToServerAndWait([] {});
}

class WaylandFrameManagerBubbleFreezeTest : public WaylandFrameManagerTest {
 public:
  void SetUp() override {
    scoped_command_line_.GetProcessCommandLine()->AppendSwitch(
        switches::kDisableBackgroundingOccludedWindowsForTesting);
    WaylandFrameManagerTest::SetUp();
    PostToServerAndWait([](wl::TestWaylandServerThread* server) {
      ASSERT_TRUE(server->EnsureAndGetWpPresentation());
    });
    InitBufferManager();
    ASSERT_TRUE(connection_->presentation());

    bubble_delegate_ = std::make_unique<
        ::testing::NiceMock<MockWaylandPlatformWindowDelegate>>(
        connection_.get());
    PlatformWindowInitProperties properties;
    properties.bounds = gfx::Rect(0, 0, kWidth, kHeight);
    properties.type = PlatformWindowType::kBubble;
    properties.parent_widget = window_->GetWidget();
    bubble_ = bubble_delegate_->CreateWaylandWindow(connection_.get(),
                                                    std::move(properties));
    ASSERT_TRUE(bubble_);
    bubble_->Show(/*inactive=*/true);

    surface_id_ = bubble_->root_surface()->get_surface_id();
    PostToServerAndWait(
        [id = surface_id_](wl::TestWaylandServerThread* server) {
          server->GetObject<wl::MockSurface>(id)->AllowResettingFrameCallback();
        });
    mock_surface_gpu_ = std::make_unique<MockSurfaceGpu>(
        buffer_manager_gpu_.get(), bubble_->GetWidget());
    PostToServerAndWait([] {});
  }

  void TearDown() override {
    mock_surface_gpu_.reset();
    PostToServerAndWait([] {});
    bubble_.reset();
    bubble_delegate_.reset();
    WaylandFrameManagerTest::TearDown();
  }

 protected:
  void CommitAndWaitForSubmission(uint32_t id, bool expect_presentation) {
    constexpr gfx::Rect kBounds(0, 0, kWidth, kHeight);
    base::RunLoop loop;
    if (expect_presentation) {
      EXPECT_CALL(*mock_surface_gpu_,
                  OnSubmission(id, gfx::SwapResult::SWAP_ACK, _));
      EXPECT_CALL(*mock_surface_gpu_,
                  OnPresentation(
                      id, Property(&gfx::PresentationFeedback::failed, false)))
          .WillOnce(InvokeWithoutArgs(&loop, &base::RunLoop::Quit));
    } else {
      EXPECT_CALL(*mock_surface_gpu_,
                  OnSubmission(id, gfx::SwapResult::SWAP_ACK, _))
          .WillOnce(InvokeWithoutArgs(&loop, &base::RunLoop::Quit));
      EXPECT_CALL(*mock_surface_gpu_, OnPresentation(id, _)).Times(0);
    }
    buffer_manager_gpu_->CreateShmBasedBuffer(MakeFD(), kLength, kBufferSize,
                                              id);
    buffer_manager_gpu_->CommitBuffer(
        bubble_->GetWidget(), /*frame_id=*/id, /*buffer_id=*/id,
        gfx::FrameData(), kBounds, /*enable_blend=*/true,
        gfx::RoundedCornersF(), /*surface_scale_factor=*/1.0f, kBounds);
    loop.Run();
    Mock::VerifyAndClearExpectations(mock_surface_gpu_.get());
  }

  template <typename Trigger>
  void WaitForPresentation(uint32_t id, Trigger&& trigger) {
    base::RunLoop loop;
    EXPECT_CALL(
        *mock_surface_gpu_,
        OnPresentation(id, Property(&gfx::PresentationFeedback::failed, false)))
        .WillOnce(InvokeWithoutArgs(&loop, &base::RunLoop::Quit));
    trigger();
    loop.Run();
    Mock::VerifyAndClearExpectations(mock_surface_gpu_.get());
  }

  void TriggerFreezeAndFlush() {
    task_environment_.FastForwardBy(
        base::Milliseconds(50) +
        WaylandFrameManager::GetPresentationFlushTimerDurationForTesting());
  }

  base::test::ScopedCommandLine scoped_command_line_;
  std::unique_ptr<::testing::NiceMock<MockWaylandPlatformWindowDelegate>>
      bubble_delegate_;
  std::unique_ptr<WaylandWindow> bubble_;
  std::unique_ptr<MockSurfaceGpu> mock_surface_gpu_;
  uint32_t surface_id_ = 0;
};

// Under --disable-backgrounding-occluded-windows, an occluded bubble whose
// frame callback freezes synthesizes presentation feedback instead of waiting
// indefinitely for wp_presentation_feedback, avoids queuing extra server
// feedback while frozen, and recovers once the frame callback fires.
TEST_F(WaylandFrameManagerBubbleFreezeTest,
       FakesPresentationOnFreezeAndRecovers) {
  CommitAndWaitForSubmission(1u, /*expect_presentation=*/false);
  PostToServerAndWait([id = surface_id_](wl::TestWaylandServerThread* server) {
    auto* surface = server->GetObject<wl::MockSurface>(id);
    surface->ReleaseBuffer(surface->attached_buffer());
  });
  WaitForPresentation(1u, [&] { TriggerFreezeAndFlush(); });

  // Frame 2 while frozen synthesizes feedback without queuing a second server
  // wp_presentation_feedback.
  CommitAndWaitForSubmission(2u, /*expect_presentation=*/true);
  PostToServerAndWait([id = surface_id_](wl::TestWaylandServerThread* server) {
    auto* surface = server->GetObject<wl::MockSurface>(id);
    surface->ReleaseBuffer(surface->attached_buffer());
    auto* presentation = server->EnsureAndGetWpPresentation();
    EXPECT_EQ(1u, presentation->num_of_presentation_callbacks());
    presentation->DropPresentationCallback();
    surface->SendFrameCallback();
  });

  // Frame 3 after recovery waits for real compositor presentation feedback.
  CommitAndWaitForSubmission(3u, /*expect_presentation=*/false);
  WaitForPresentation(3u, [&] {
    PostToServerAndWait(
        [id = surface_id_](wl::TestWaylandServerThread* server) {
          server->GetObject<wl::MockSurface>(id)->SendFrameCallback();
          auto* presentation = server->EnsureAndGetWpPresentation();
          ASSERT_EQ(1u, presentation->num_of_presentation_callbacks());
          presentation->SendPresentationCallback();
        });
  });
}

// Hiding a frozen bubble clears freeze state so the next Show() waits for real
// presentation feedback instead of faking immediately.
TEST_F(WaylandFrameManagerBubbleFreezeTest, HideResetsFreezeState) {
  CommitAndWaitForSubmission(1u, /*expect_presentation=*/false);
  WaitForPresentation(1u, [&] { TriggerFreezeAndFlush(); });

  bubble_->Hide();
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    auto* presentation = server->EnsureAndGetWpPresentation();
    while (presentation->num_of_presentation_callbacks() > 0) {
      presentation->DropPresentationCallback();
    }
  });
  bubble_->Show(/*inactive=*/true);

  CommitAndWaitForSubmission(2u, /*expect_presentation=*/false);
  WaitForPresentation(2u, [&] {
    PostToServerAndWait([](wl::TestWaylandServerThread* server) {
      auto* presentation = server->EnsureAndGetWpPresentation();
      ASSERT_EQ(1u, presentation->num_of_presentation_callbacks());
      presentation->SendPresentationCallback();
    });
  });
}

}  // namespace ui
