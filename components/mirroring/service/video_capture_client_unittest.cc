// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/mirroring/service/video_capture_client.h"

#include "base/functional/bind.h"
#include "base/memory/read_only_shared_memory_region.h"
#include "base/memory/unsafe_shared_memory_region.h"
#include "base/run_loop.h"
#include "base/test/mock_callback.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "components/mirroring/service/fake_video_capture_host.h"
#include "components/mirroring/service/mirroring_features.h"
#include "media/base/video_frame.h"
#include "media/base/video_frame_metadata.h"
#include "media/capture/mojom/video_capture_buffer.mojom.h"
#include "media/capture/mojom/video_capture_types.mojom.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using ::testing::_;
using ::testing::InvokeWithoutArgs;

namespace mirroring {

namespace {

const media::VideoCaptureFeedback kFeedback(0.6, 30.0, 1000);

constexpr bool kNotPremapped = false;

media::mojom::VideoFrameInfoPtr GetVideoFrameInfo(
    const gfx::Size& size,
    media::VideoPixelFormat format = media::PIXEL_FORMAT_I420) {
  media::VideoFrameMetadata metadata;
  metadata.frame_rate = 30;
  metadata.reference_time = base::TimeTicks();
  return media::mojom::VideoFrameInfo::New(
      base::TimeDelta(), metadata, format, size, gfx::Rect(size),
      /*natural_size=*/size, kNotPremapped, gfx::ColorSpace::CreateREC709(),
      nullptr);
}

}  // namespace

class VideoCaptureClientTest : public ::testing::Test,
                               public ::testing::WithParamInterface<bool> {
 public:
  VideoCaptureClientTest() {
    mojo::PendingRemote<media::mojom::VideoCaptureHost> host;
    host_impl_ = std::make_unique<FakeVideoCaptureHost>(
        host.InitWithNewPipeAndPassReceiver());
    client_ = std::make_unique<VideoCaptureClient>(media::VideoCaptureParams(),
                                                   std::move(host));
  }

  VideoCaptureClientTest(const VideoCaptureClientTest&) = delete;
  VideoCaptureClientTest& operator=(const VideoCaptureClientTest&) = delete;

  ~VideoCaptureClientTest() override {
    if (client_) {
      base::RunLoop run_loop;
      EXPECT_CALL(*host_impl_, OnStopped())
          .WillOnce(InvokeWithoutArgs(&run_loop, &base::RunLoop::Quit));
      client_->Stop();
      run_loop.Run();
    }
    task_environment_.RunUntilIdle();
  }

  MOCK_METHOD2(OnFrameReceived,
               void(const gfx::Size&, media::VideoPixelFormat));
  void OnFrameReady(scoped_refptr<media::VideoFrame> video_frame) {
    last_frame_timestamp_ = video_frame->timestamp();
    client_->ProcessFeedback(kFeedback);
    OnFrameReceived(video_frame->coded_size(), video_frame->format());
  }

 protected:
  VideoCaptureClient* client() { return client_.get(); }
  FakeVideoCaptureHost* host_impl() { return host_impl_.get(); }
  base::TimeDelta last_frame_timestamp() const { return last_frame_timestamp_; }
  void ResetClientAndHost() {
    client_.reset();
    ResetHost();
  }

  void ResetHost() {
    if (host_impl_) {
      EXPECT_CALL(*host_impl_, OnStopped()).Times(::testing::AnyNumber());
      host_impl_.reset();
    }
  }

  void StartCapturing() {
    EXPECT_CALL(error_cb_, Run()).Times(0);
    base::RunLoop run_loop;
    // Expect to call RequestRefreshFrame() after capturing started.
    EXPECT_CALL(*host_impl_, RequestRefreshFrame(_))
        .WillOnce(InvokeWithoutArgs(&run_loop, &base::RunLoop::Quit));
    client_->Start(base::BindRepeating(&VideoCaptureClientTest::OnFrameReady,
                                       base::Unretained(this)),
                   error_cb_.Get());
    run_loop.Run();
    task_environment_.RunUntilIdle();
  }

  void OnNewBuffer(int buffer_id, int buffer_size) {
    EXPECT_CALL(error_cb_, Run()).Times(0);
    const bool use_shared_buffer = GetParam();
    if (use_shared_buffer) {
      client_->OnNewBuffer(
          buffer_id, media::mojom::VideoBufferHandle::NewUnsafeShmemRegion(
                         base::UnsafeSharedMemoryRegion::Create(buffer_size)));
    } else {
      client_->OnNewBuffer(
          buffer_id,
          media::mojom::VideoBufferHandle::NewReadOnlyShmemRegion(
              base::ReadOnlySharedMemoryRegion::Create(buffer_size).region));
    }
    task_environment_.RunUntilIdle();
  }

  void OnBufferReady(
      int buffer_id,
      const gfx::Size& frame_size,
      media::VideoPixelFormat format = media::PIXEL_FORMAT_I420,
      media::VideoPixelFormat expected_format = media::PIXEL_FORMAT_I420) {
    EXPECT_CALL(error_cb_, Run()).Times(0);
    base::RunLoop run_loop;
    // Expects to receive one frame.
    EXPECT_CALL(*this, OnFrameReceived(frame_size, expected_format)).Times(1);
    // Expects to return the buffer after the frame is consumed.
    EXPECT_CALL(*host_impl_, ReleaseBuffer(_, 0, kFeedback))
        .WillOnce(InvokeWithoutArgs(&run_loop, &base::RunLoop::Quit));
    client_->OnBufferReady(media::mojom::ReadyBuffer::New(
        buffer_id, GetVideoFrameInfo(frame_size, format)));
    run_loop.Run();
    task_environment_.RunUntilIdle();
  }

 private:
  base::test::TaskEnvironment task_environment_;
  base::MockCallback<base::OnceClosure> error_cb_;
  std::unique_ptr<FakeVideoCaptureHost> host_impl_;
  std::unique_ptr<VideoCaptureClient> client_;
  base::TimeDelta last_frame_timestamp_;
};

TEST_P(VideoCaptureClientTest, Basic) {
  StartCapturing();

  // A new buffer is created.
  OnNewBuffer(0, 100000);

  // One captured frame is ready. Expects to receive the frame.
  OnBufferReady(0, gfx::Size(126, 64));

  // A smaller size video frame is received in the same buffer.
  OnBufferReady(0, gfx::Size(64, 32));

  // A larger size video frame is received in the same buffer.
  OnBufferReady(0, gfx::Size(320, 180));
}

TEST_P(VideoCaptureClientTest, NV12) {
  StartCapturing();

  // A new buffer is created.
  const gfx::Size frame_size(128, 64);
  const int buffer_size =
      media::VideoFrame::AllocationSize(media::PIXEL_FORMAT_NV12, frame_size);
  OnNewBuffer(0, buffer_size);

  {
    // NV12 should be converted to I420 by default.
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(features::kCastMirroringNativeNV12);
    OnBufferReady(0, frame_size, media::PIXEL_FORMAT_NV12,
                  media::PIXEL_FORMAT_I420);
  }

  {
    // NV12 should be passed through when the feature is enabled.
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(features::kCastMirroringNativeNV12);
    OnBufferReady(0, frame_size, media::PIXEL_FORMAT_NV12,
                  media::PIXEL_FORMAT_NV12);
  }
}

TEST_P(VideoCaptureClientTest, RestartWithParamsPreservesMonotonicTimestamps) {
  StartCapturing();

  OnNewBuffer(0, 100000);
  OnBufferReady(0, gfx::Size(128, 64));
  const base::TimeDelta first_timestamp = last_frame_timestamp();

  media::VideoCaptureParams new_params;
  new_params.requested_format = media::VideoCaptureFormat(
      gfx::Size(128, 64), 30.0f, media::PIXEL_FORMAT_I420);

  base::RunLoop restart_loop;
  EXPECT_CALL(*host_impl(), OnStopped());
  EXPECT_CALL(*host_impl(), RequestRefreshFrame(_))
      .WillOnce(InvokeWithoutArgs(&restart_loop, &base::RunLoop::Quit));
  client()->RestartWithParams(
      new_params, base::BindRepeating(&VideoCaptureClientTest::OnFrameReady,
                                      base::Unretained(this)));
  EXPECT_FALSE(client()->CanResume());
  restart_loop.Run();

  EXPECT_TRUE(client()->CanResume());
  EXPECT_EQ(client()->params(), new_params);
  EXPECT_EQ(host_impl()->GetVideoCaptureParams(), new_params);

  // Even when the restarted capturer resets timestamps to zero, the delivered
  // frame timestamp must strictly advance past the previous frame.
  OnNewBuffer(0, 100000);
  OnBufferReady(0, gfx::Size(128, 64));
  EXPECT_GT(last_frame_timestamp(), first_timestamp);
}

TEST_P(VideoCaptureClientTest,
       SwitchVideoCaptureHostWhilePausedDoesNotCrashOnEnded) {
  StartCapturing();

  base::RunLoop pause_loop;
  EXPECT_CALL(*host_impl(), OnPaused())
      .WillOnce(InvokeWithoutArgs(&pause_loop, &base::RunLoop::Quit));
  client()->Pause();
  pause_loop.Run();

  mojo::PendingRemote<media::mojom::VideoCaptureHost> second_host;
  FakeVideoCaptureHost second_host_impl(
      second_host.InitWithNewPipeAndPassReceiver());
  base::MockOnceClosure on_second_started;
  EXPECT_CALL(on_second_started, Run()).Times(0);
  second_host_impl.set_on_started_callback(on_second_started.Get());
  EXPECT_CALL(second_host_impl, OnPaused()).Times(0);
  EXPECT_CALL(second_host_impl, OnResumed()).Times(0);

  client()->SwitchVideoCaptureHost(std::move(second_host));
  EXPECT_FALSE(client()->CanResume());

  // The old host ending while capture is paused must not call Start() with a
  // null callback on the new host.
  client()->OnStateChanged(media::mojom::VideoCaptureResult::NewState(
      media::mojom::VideoCaptureState::ENDED));
  EXPECT_FALSE(client()->CanResume());
  second_host_impl.FlushForTesting();

  ResetClientAndHost();
}

TEST_P(VideoCaptureClientTest,
       PauseDuringSwitchVideoCaptureHostDoesNotAllowResumeOnUnstartedHost) {
  StartCapturing();

  mojo::PendingRemote<media::mojom::VideoCaptureHost> second_host;
  FakeVideoCaptureHost second_host_impl(
      second_host.InitWithNewPipeAndPassReceiver());
  base::MockOnceClosure on_second_started;
  EXPECT_CALL(on_second_started, Run()).Times(0);
  second_host_impl.set_on_started_callback(on_second_started.Get());
  EXPECT_CALL(second_host_impl, OnPaused()).Times(0);
  EXPECT_CALL(second_host_impl, OnResumed()).Times(0);

  client()->SwitchVideoCaptureHost(std::move(second_host));
  client()->Pause();
  EXPECT_FALSE(client()->CanResume());

  // Resume() must remain a no-op because the new host has not been started yet.
  client()->Resume(base::BindRepeating(&VideoCaptureClientTest::OnFrameReady,
                                       base::Unretained(this)));
  second_host_impl.FlushForTesting();

  client()->OnStateChanged(media::mojom::VideoCaptureResult::NewState(
      media::mojom::VideoCaptureState::ENDED));
  EXPECT_FALSE(client()->CanResume());
  second_host_impl.FlushForTesting();

  ResetClientAndHost();
}

// The browser revokes the old host before it tells the Mirroring Service to
// switch sources, so the old host may report ENDED before
// SwitchVideoCaptureHost() is called. Capture must still restart on the new
// host. Regression test for https://crbug.com/581979270.
TEST_P(VideoCaptureClientTest, HostEndedBeforeSwitchRestartsCaptureOnNewHost) {
  StartCapturing();

  client()->OnStateChanged(media::mojom::VideoCaptureResult::NewState(
      media::mojom::VideoCaptureState::ENDED));
  EXPECT_FALSE(client()->CanResume());

  mojo::PendingRemote<media::mojom::VideoCaptureHost> second_host;
  FakeVideoCaptureHost second_host_impl(
      second_host.InitWithNewPipeAndPassReceiver());
  EXPECT_CALL(second_host_impl, RequestRefreshFrame(_))
      .Times(::testing::AnyNumber());
  EXPECT_CALL(second_host_impl, OnStopped()).Times(::testing::AnyNumber());
  base::RunLoop started_loop;
  second_host_impl.set_on_started_callback(started_loop.QuitClosure());

  client()->SwitchVideoCaptureHost(std::move(second_host));
  started_loop.Run();
  EXPECT_TRUE(client()->CanResume());

  ResetClientAndHost();
  second_host_impl.FlushForTesting();
}

// Same as above, but capture was paused when the old host ended, so capture
// must not start on the new host.
TEST_P(VideoCaptureClientTest, HostEndedWhilePausedBeforeSwitchDoesNotStart) {
  StartCapturing();

  base::RunLoop pause_loop;
  EXPECT_CALL(*host_impl(), OnPaused())
      .WillOnce(InvokeWithoutArgs(&pause_loop, &base::RunLoop::Quit));
  client()->Pause();
  pause_loop.Run();

  client()->OnStateChanged(media::mojom::VideoCaptureResult::NewState(
      media::mojom::VideoCaptureState::ENDED));

  mojo::PendingRemote<media::mojom::VideoCaptureHost> second_host;
  FakeVideoCaptureHost second_host_impl(
      second_host.InitWithNewPipeAndPassReceiver());
  base::MockOnceClosure on_second_started;
  EXPECT_CALL(on_second_started, Run()).Times(0);
  second_host_impl.set_on_started_callback(on_second_started.Get());

  client()->SwitchVideoCaptureHost(std::move(second_host));
  EXPECT_FALSE(client()->CanResume());
  second_host_impl.FlushForTesting();

  EXPECT_CALL(second_host_impl, OnStopped()).Times(::testing::AnyNumber());
  ResetClientAndHost();
}

// If the browser revokes the old host before it processes Start(), the host
// never reports ENDED; its connection to the observer just closes. Capture must
// still restart on the new host.
TEST_P(VideoCaptureClientTest, ObserverDisconnectAfterSwitchRestartsCapture) {
  StartCapturing();

  mojo::PendingRemote<media::mojom::VideoCaptureHost> second_host;
  FakeVideoCaptureHost second_host_impl(
      second_host.InitWithNewPipeAndPassReceiver());
  EXPECT_CALL(second_host_impl, RequestRefreshFrame(_))
      .Times(::testing::AnyNumber());
  EXPECT_CALL(second_host_impl, OnStopped()).Times(::testing::AnyNumber());
  base::RunLoop started_loop;
  second_host_impl.set_on_started_callback(started_loop.QuitClosure());

  client()->SwitchVideoCaptureHost(std::move(second_host));
  host_impl()->CloseObserverWithoutEnded();
  started_loop.Run();
  EXPECT_TRUE(client()->CanResume());

  ResetClientAndHost();
  second_host_impl.FlushForTesting();
}

// Same as above, but the observer connection closes before
// SwitchVideoCaptureHost() is called.
TEST_P(VideoCaptureClientTest, ObserverDisconnectBeforeSwitchRestartsCapture) {
  StartCapturing();

  host_impl()->CloseObserverWithoutEnded();
  ASSERT_TRUE(base::test::RunUntil([&] { return !client()->CanResume(); }));

  mojo::PendingRemote<media::mojom::VideoCaptureHost> second_host;
  FakeVideoCaptureHost second_host_impl(
      second_host.InitWithNewPipeAndPassReceiver());
  EXPECT_CALL(second_host_impl, RequestRefreshFrame(_))
      .Times(::testing::AnyNumber());
  EXPECT_CALL(second_host_impl, OnStopped()).Times(::testing::AnyNumber());
  base::RunLoop started_loop;
  second_host_impl.set_on_started_callback(started_loop.QuitClosure());

  client()->SwitchVideoCaptureHost(std::move(second_host));
  started_loop.Run();
  EXPECT_TRUE(client()->CanResume());

  ResetClientAndHost();
  second_host_impl.FlushForTesting();
}

// A parameter restart requested after the browser revoked the old host, but
// before SwitchVideoCaptureHost() arrives, must not restart on the old host.
// Capture restarts on the new host with the new parameters instead.
TEST_P(VideoCaptureClientTest, RestartWithParamsAfterHostRevokedUsesNewHost) {
  StartCapturing();

  host_impl()->CloseObserverWithoutEnded();
  ResetHost();
  ASSERT_TRUE(base::test::RunUntil([&] { return !client()->CanResume(); }));

  media::VideoCaptureParams new_params;
  new_params.requested_format = media::VideoCaptureFormat(
      gfx::Size(640, 360), 15.0f, media::PIXEL_FORMAT_I420);
  client()->RestartWithParams(
      new_params, base::BindRepeating(&VideoCaptureClientTest::OnFrameReady,
                                      base::Unretained(this)));

  mojo::PendingRemote<media::mojom::VideoCaptureHost> second_host;
  FakeVideoCaptureHost second_host_impl(
      second_host.InitWithNewPipeAndPassReceiver());
  EXPECT_CALL(second_host_impl, RequestRefreshFrame(_))
      .Times(::testing::AnyNumber());
  EXPECT_CALL(second_host_impl, OnStopped()).Times(::testing::AnyNumber());
  base::RunLoop started_loop;
  second_host_impl.set_on_started_callback(started_loop.QuitClosure());

  client()->SwitchVideoCaptureHost(std::move(second_host));
  started_loop.Run();
  EXPECT_EQ(second_host_impl.GetVideoCaptureParams().requested_format,
            new_params.requested_format);

  ResetClientAndHost();
  second_host_impl.FlushForTesting();
}

INSTANTIATE_TEST_SUITE_P(All,
                         VideoCaptureClientTest,
                         ::testing::Values(true, false));

}  // namespace mirroring
