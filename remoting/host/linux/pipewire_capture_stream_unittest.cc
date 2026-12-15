// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/linux/pipewire_capture_stream.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/mock_callback.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "remoting/host/linux/fake_capture_stream.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_capturer.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_frame.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_region.h"
#include "third_party/webrtc/modules/desktop_capture/linux/wayland/shared_screencast_stream.h"
#include "third_party/webrtc/modules/desktop_capture/mouse_cursor.h"
#include "third_party/webrtc/modules/portal/pipewire_utils.h"

namespace remoting {
namespace {

using ::testing::_;
using ::testing::Return;

constexpr uint32_t kTestNodeId = 42;
constexpr char kTestMappingId[] = "test-mapping";
const webrtc::DesktopSize kDefaultSize(1920, 1080);

std::unique_ptr<webrtc::DesktopFrame> CreateFrame(
    const webrtc::DesktopSize& size,
    const webrtc::DesktopRect& dirty_rect =
        webrtc::DesktopRect::MakeXYWH(0, 0, 10, 10)) {
  auto frame = std::make_unique<webrtc::BasicDesktopFrame>(size);
  frame->mutable_updated_region()->SetRect(dirty_rect);
  return frame;
}

class MockScreenCastStream : public PipewireCaptureStream::ScreenCastStream {
 public:
  MockScreenCastStream() = default;
  ~MockScreenCastStream() override = default;

  // PipewireCaptureStream::ScreenCastStream:
  MOCK_METHOD(bool,
              StartScreenCastStream,
              (uint32_t stream_node_id,
               int fd,
               uint32_t width,
               uint32_t height,
               bool is_cursor_embedded,
               webrtc::DesktopCapturer::Callback* callback),
              (override));
  MOCK_METHOD(void, StopScreenCastStream, (), (override));
  MOCK_METHOD(void,
              UpdateScreenCastStreamResolution,
              (uint32_t width, uint32_t height),
              (override));
  MOCK_METHOD(void,
              UpdateScreenCastStreamFrameRate,
              (uint32_t frame_rate),
              (override));
  MOCK_METHOD(void, SetUseDamageRegion, (bool use_damage_region), (override));
  MOCK_METHOD(void,
              SetObserver,
              (webrtc::SharedScreenCastStream::Observer * observer),
              (override));
  MOCK_METHOD(
      void,
      SetSharedMemoryFactory,
      (std::unique_ptr<webrtc::SharedMemoryFactory> shared_memory_factory),
      (override));
  MOCK_METHOD(std::unique_ptr<webrtc::DesktopFrame>,
              CaptureFrame,
              (),
              (override));
  MOCK_METHOD(std::unique_ptr<webrtc::MouseCursor>,
              CaptureCursor,
              (),
              (override));
  MOCK_METHOD(std::optional<webrtc::DesktopVector>,
              CaptureCursorPosition,
              (),
              (override));
};

class MockCursorObserver : public CaptureStream::CursorObserver {
 public:
  // CaptureStream::CursorObserver:
  MOCK_METHOD(void, OnCursorPositionChanged, (CaptureStream*), (override));
  MOCK_METHOD(void, OnCursorShapeChanged, (CaptureStream*), (override));
};

class PipewireCaptureStreamTest : public testing::Test {
 protected:
  // testing::Test:
  void TearDown() override {
    if (stream_) {
      testing::InSequence seq;
      if (expect_stop_on_teardown_) {
        EXPECT_CALL(*mock_stream_, StopScreenCastStream());
      }
      EXPECT_CALL(*mock_stream_, SetObserver(nullptr));
      proxy_observer_ = nullptr;
      proxy_callback_ = nullptr;
      mock_stream_ = nullptr;
      stream_.reset();
    }
  }

  void CreateStream(
      const webrtc::DesktopSize& initial_resolution = kDefaultSize,
      PipewireCaptureStream::FrameRateChangeCallback on_frame_rate_change =
          base::NullCallback()) {
    auto mock_stream =
        std::make_unique<testing::StrictMock<MockScreenCastStream>>();
    mock_stream_ = mock_stream.get();
    EXPECT_CALL(*mock_stream_, SetObserver(_))
        .WillOnce([this](webrtc::SharedScreenCastStream::Observer* observer) {
          proxy_observer_ = observer;
        });
    stream_ = PipewireCaptureStream::CreateForTesting(
        std::move(mock_stream), std::move(on_frame_rate_change));
    stream_->SetPipeWireStream(kTestNodeId, initial_resolution, kTestMappingId,
                               webrtc::kInvalidPipeWireFd);
    testing::Mock::VerifyAndClearExpectations(mock_stream_);
  }

  void StartCaptureWithCallback() {
    stream_->SetCallback(callback_.GetWeakPtr());

    EXPECT_CALL(*mock_stream_,
                StartScreenCastStream(kTestNodeId, webrtc::kInvalidPipeWireFd,
                                      stream_->resolution().width(),
                                      stream_->resolution().height(), false, _))
        .WillOnce([this](uint32_t /*stream_node_id*/, int /*fd*/,
                         uint32_t /*width*/, uint32_t /*height*/,
                         bool /*is_cursor_embedded*/,
                         webrtc::DesktopCapturer::Callback* callback) {
          proxy_callback_ = callback;
          return true;
        });
    stream_->StartVideoCapture();
    expect_stop_on_teardown_ = true;
    testing::Mock::VerifyAndClearExpectations(mock_stream_);
  }

  void FlushPostedTasks() {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  void EmitFrameFromPipeWire(std::unique_ptr<webrtc::DesktopFrame> frame) {
    ASSERT_NE(proxy_callback_, nullptr);
    proxy_callback_->OnFrameCaptureStart();
    proxy_callback_->OnCaptureResult(webrtc::DesktopCapturer::Result::SUCCESS,
                                     std::move(frame));
    FlushPostedTasks();
  }

  // Consumes the initial full-dirty frame emitted right after
  // StartVideoCapture() so steady-state damage/idle tests verify subsequent
  // frames.
  void ConsumeInitialDirtyFrame() {
    EXPECT_CALL(callback_, OnFrameCaptureStart());
    EXPECT_CALL(callback_,
                OnCaptureResult(webrtc::DesktopCapturer::Result::SUCCESS, _));
    EmitFrameFromPipeWire(CreateFrame(kDefaultSize));
    testing::Mock::VerifyAndClearExpectations(&callback_);
  }

  void ExpectFrameRateNotify(
      testing::StrictMock<base::MockCallback<
          PipewireCaptureStream::FrameRateChangeCallback>>& cb,
      webrtc::ScreenId screen_id,
      std::optional<webrtc::DesktopSize> expected_resolution) {
    EXPECT_CALL(cb, Run(screen_id, _))
        .WillOnce(
            [expected_resolution](webrtc::ScreenId,
                                  std::optional<webrtc::DesktopSize> actual) {
              ASSERT_EQ(actual.has_value(), expected_resolution.has_value());
              if (expected_resolution.has_value()) {
                EXPECT_TRUE(actual->equals(*expected_resolution));
              }
            });
  }

  void SetRateWhileStopped(std::uint32_t frame_rate) {
    EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamFrameRate(frame_rate));
    stream_->SetMaxFrameRate(frame_rate);
    testing::Mock::VerifyAndClearExpectations(mock_stream_);
  }

  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  std::unique_ptr<PipewireCaptureStream> stream_;
  raw_ptr<testing::StrictMock<MockScreenCastStream>> mock_stream_ = nullptr;
  testing::StrictMock<MockCapturerCallback> callback_;
  raw_ptr<webrtc::DesktopCapturer::Callback> proxy_callback_ = nullptr;
  raw_ptr<webrtc::SharedScreenCastStream::Observer> proxy_observer_ = nullptr;
  bool expect_stop_on_teardown_ = false;
};

struct DamageRectCase {
  const char* name;
  webrtc::DesktopRect rect;
  bool expect_fully_dirty;
};

class PipewireCaptureStreamDamageRectTest
    : public PipewireCaptureStreamTest,
      public testing::WithParamInterface<DamageRectCase> {};

TEST_P(PipewireCaptureStreamDamageRectTest, ValidatesUpdatedRegionBounds) {
  CreateStream();
  StartCaptureWithCallback();
  ConsumeInitialDirtyFrame();

  const DamageRectCase& param = GetParam();
  const webrtc::DesktopRegion expected_region(
      param.expect_fully_dirty ? webrtc::DesktopRect::MakeSize(kDefaultSize)
                               : param.rect);
  EXPECT_CALL(callback_, OnFrameCaptureStart());
  EXPECT_CALL(callback_,
              OnCaptureResult(webrtc::DesktopCapturer::Result::SUCCESS, _))
      .WillOnce([&](webrtc::DesktopCapturer::Result,
                    std::unique_ptr<webrtc::DesktopFrame> frame) {
        ASSERT_NE(frame, nullptr);
        EXPECT_TRUE(frame->size().equals(kDefaultSize));
        EXPECT_TRUE(frame->updated_region().Equals(expected_region));
      });
  EmitFrameFromPipeWire(CreateFrame(kDefaultSize, param.rect));
}

INSTANTIATE_TEST_SUITE_P(
    All,
    PipewireCaptureStreamDamageRectTest,
    testing::Values(
        DamageRectCase{"InteriorRect",
                       webrtc::DesktopRect::MakeXYWH(5, 10, 20, 30), false},
        DamageRectCase{"ExactTopLeftEdge",
                       webrtc::DesktopRect::MakeXYWH(0, 0, 10, 10), false},
        DamageRectCase{"ExactBottomRightEdge",
                       webrtc::DesktopRect::MakeLTRB(1900, 1060, 1920, 1080),
                       false},
        DamageRectCase{"NegativeLeft",
                       webrtc::DesktopRect::MakeLTRB(-1, 0, 10, 10), true},
        DamageRectCase{"NegativeTop",
                       webrtc::DesktopRect::MakeLTRB(0, -1, 10, 10), true},
        DamageRectCase{"ExceedsWidth",
                       webrtc::DesktopRect::MakeXYWH(1900, 0, 50, 10), true},
        DamageRectCase{"ExceedsHeight",
                       webrtc::DesktopRect::MakeXYWH(0, 1070, 10, 20), true}),
    [](const testing::TestParamInfo<DamageRectCase>& info) {
      return info.param.name;
    });

TEST_F(PipewireCaptureStreamTest,
       SetCallbackNullSuppressesFramesAndReattachRecapturesDirty) {
  CreateStream();
  StartCaptureWithCallback();

  testing::StrictMock<MockCursorObserver> observer;
  CaptureStream::CursorObserver::Subscription subscription =
      stream_->AddCursorObserver(&observer);

  // Queue an unpaired OnFrameCaptureStart() right before detaching the
  // callback; it must be invalidated by `callback_session_token_` so
  // `is_capturing_frame_` is not left true when flushed.
  proxy_callback_->OnFrameCaptureStart();
  stream_->SetCallback(nullptr);
  // Emit an unpaired OnFrameCaptureStart() while callback is null too.
  proxy_callback_->OnFrameCaptureStart();

  // Cursor metadata notifications must continue while video frame callbacks
  // are detached (paused) so PipewireLocalInputMonitor keeps working.
  EXPECT_CALL(observer, OnCursorPositionChanged(stream_.get()));
  EXPECT_CALL(observer, OnCursorShapeChanged(stream_.get()));
  proxy_observer_->OnCursorPositionChanged();
  proxy_observer_->OnCursorShapeChanged();
  FlushPostedTasks();
  testing::Mock::VerifyAndClearExpectations(&observer);

  // SetUseDamageRegion() while callback is null forwards without recapturing.
  EXPECT_CALL(*mock_stream_, SetUseDamageRegion(false));
  stream_->SetUseDamageRegion(false);
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  // Re-attaching must synchronously recapture the latest frame as fully dirty
  // (verifies `is_capturing_frame_` was not poisoned by the queued start).
  EXPECT_CALL(*mock_stream_, CaptureFrame()).WillOnce([]() {
    return CreateFrame(kDefaultSize, webrtc::DesktopRect::MakeXYWH(1, 2, 3, 4));
  });
  EXPECT_CALL(callback_, OnFrameCaptureStart());
  EXPECT_CALL(callback_,
              OnCaptureResult(webrtc::DesktopCapturer::Result::SUCCESS, _))
      .WillOnce([](webrtc::DesktopCapturer::Result,
                   std::unique_ptr<webrtc::DesktopFrame> frame) {
        ASSERT_NE(frame, nullptr);
        EXPECT_TRUE(frame->updated_region().Equals(webrtc::DesktopRegion(
            webrtc::DesktopRect::MakeSize(kDefaultSize))));
      });
  stream_->SetCallback(callback_.GetWeakPtr());
  testing::Mock::VerifyAndClearExpectations(&callback_);

  // Queue a stale OnCaptureResult() right before detaching and immediately
  // re-attaching without flushing in between; the stale frame must be dropped
  // when tasks flush so it is never delivered after the synchronous recapture.
  proxy_callback_->OnCaptureResult(webrtc::DesktopCapturer::Result::SUCCESS,
                                   CreateFrame(kDefaultSize));
  stream_->SetCallback(nullptr);
  EXPECT_CALL(*mock_stream_, CaptureFrame()).WillOnce([]() {
    return CreateFrame(kDefaultSize, webrtc::DesktopRect::MakeXYWH(1, 2, 3, 4));
  });
  EXPECT_CALL(callback_, OnFrameCaptureStart());
  EXPECT_CALL(callback_,
              OnCaptureResult(webrtc::DesktopCapturer::Result::SUCCESS, _));
  stream_->SetCallback(callback_.GetWeakPtr());
  FlushPostedTasks();
  testing::Mock::VerifyAndClearExpectations(&callback_);

  // Subsequent live PipeWire frames must still be delivered after re-attaching
  // (verifies SetCallback(nullptr) only disabled frame callbacks rather than
  // stopping the stream proxy).
  EXPECT_CALL(callback_, OnFrameCaptureStart());
  EXPECT_CALL(callback_,
              OnCaptureResult(webrtc::DesktopCapturer::Result::SUCCESS, _));
  EmitFrameFromPipeWire(CreateFrame(kDefaultSize));
}

TEST_F(PipewireCaptureStreamTest, ForwardsResolutionAndFrameRate) {
  CreateStream();
  StartCaptureWithCallback();

  const webrtc::DesktopSize kNewSize(1280, 720);
  EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamResolution(
                                 kNewSize.width(), kNewSize.height()));
  stream_->SetResolution(kNewSize);
  EXPECT_TRUE(stream_->resolution().equals(kNewSize));

  EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamFrameRate(30));
  stream_->SetMaxFrameRate(30);
}

TEST_F(PipewireCaptureStreamTest, SetUseDamageRegionRecapturesLatestFrame) {
  CreateStream();
  StartCaptureWithCallback();

  EXPECT_CALL(*mock_stream_, SetUseDamageRegion(false));
  EXPECT_CALL(*mock_stream_, CaptureFrame()).WillOnce([]() {
    return CreateFrame(kDefaultSize, webrtc::DesktopRect::MakeXYWH(2, 2, 8, 8));
  });
  EXPECT_CALL(callback_, OnFrameCaptureStart());
  EXPECT_CALL(callback_,
              OnCaptureResult(webrtc::DesktopCapturer::Result::SUCCESS, _))
      .WillOnce([](webrtc::DesktopCapturer::Result,
                   std::unique_ptr<webrtc::DesktopFrame> frame) {
        ASSERT_NE(frame, nullptr);
        EXPECT_TRUE(frame->updated_region().Equals(webrtc::DesktopRegion(
            webrtc::DesktopRect::MakeSize(kDefaultSize))));
      });
  stream_->SetUseDamageRegion(false);
}

TEST_F(PipewireCaptureStreamTest, SetSharedMemoryFactoryRestartsActiveStream) {
  CreateStream();
  StartCaptureWithCallback();

  {
    testing::InSequence seq;
    EXPECT_CALL(*mock_stream_, StopScreenCastStream());
    EXPECT_CALL(*mock_stream_, SetSharedMemoryFactory(_));
    EXPECT_CALL(*mock_stream_,
                StartScreenCastStream(kTestNodeId, webrtc::kInvalidPipeWireFd,
                                      kDefaultSize.width(),
                                      kDefaultSize.height(), false, _))
        .WillOnce(Return(true));
  }
  stream_->SetSharedMemoryFactory(nullptr);
}

TEST_F(PipewireCaptureStreamTest,
       SetSharedMemoryFactoryWhileStoppedDoesNotStartStream) {
  CreateStream();

  EXPECT_CALL(*mock_stream_, SetSharedMemoryFactory(_));
  stream_->SetSharedMemoryFactory(nullptr);
}

TEST_F(PipewireCaptureStreamTest,
       StaleSessionTokenCallbacksAreDroppedAcrossRestart) {
  CreateStream();
  StartCaptureWithCallback();

  testing::StrictMock<MockCursorObserver> observer;
  CaptureStream::CursorObserver::Subscription subscription =
      stream_->AddCursorObserver(&observer);

  // Queue callbacks from session 1 without flushing.
  proxy_callback_->OnFrameCaptureStart();
  proxy_callback_->OnCaptureResult(webrtc::DesktopCapturer::Result::SUCCESS,
                                   CreateFrame(kDefaultSize));
  proxy_observer_->OnCursorPositionChanged();
  proxy_observer_->OnCursorShapeChanged();

  // Restart the stream so `capture_session_token_` advances to session 2.
  {
    testing::InSequence seq;
    EXPECT_CALL(*mock_stream_, StopScreenCastStream());
    EXPECT_CALL(*mock_stream_,
                StartScreenCastStream(kTestNodeId, webrtc::kInvalidPipeWireFd,
                                      kDefaultSize.width(),
                                      kDefaultSize.height(), false, _))
        .WillOnce(Return(true));
  }
  stream_->StopVideoCapture();
  stream_->StartVideoCapture();
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  // Flushing queued session 1 tasks must not notify callback or observers.
  FlushPostedTasks();
}

TEST_F(PipewireCaptureStreamTest, IdleFrameTimerEmitsEmptyDamageFrame) {
  CreateStream();
  StartCaptureWithCallback();
  ConsumeInitialDirtyFrame();

  EXPECT_CALL(*mock_stream_, CaptureFrame()).WillOnce([]() {
    return CreateFrame(kDefaultSize);
  });
  EXPECT_CALL(callback_, OnFrameCaptureStart());
  EXPECT_CALL(callback_,
              OnCaptureResult(webrtc::DesktopCapturer::Result::SUCCESS, _))
      .WillOnce([](webrtc::DesktopCapturer::Result,
                   std::unique_ptr<webrtc::DesktopFrame> frame) {
        ASSERT_NE(frame, nullptr);
        EXPECT_TRUE(frame->updated_region().is_empty());
      });
  task_environment_.FastForwardBy(base::Seconds(1));
}

TEST_F(PipewireCaptureStreamTest, CursorObserverReceivesNotifications) {
  CreateStream();
  StartCaptureWithCallback();

  testing::StrictMock<MockCursorObserver> observer;
  CaptureStream::CursorObserver::Subscription subscription =
      stream_->AddCursorObserver(&observer);

  EXPECT_CALL(observer, OnCursorPositionChanged(stream_.get()));
  EXPECT_CALL(observer, OnCursorShapeChanged(stream_.get()));
  proxy_observer_->OnCursorPositionChanged();
  proxy_observer_->OnCursorShapeChanged();
  FlushPostedTasks();
  testing::Mock::VerifyAndClearExpectations(&observer);

  subscription = {};
  proxy_observer_->OnCursorPositionChanged();
  proxy_observer_->OnCursorShapeChanged();
  FlushPostedTasks();
}

TEST_F(PipewireCaptureStreamTest, ClampsZeroFrameRateAndForwardsWhileStopped) {
  CreateStream();

  // Stream is stopped; frame-rate updates are still clamped to >= 1 FPS and
  // forwarded so the next StartScreenCastStream() connects at the updated rate.
  EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamFrameRate(1));
  stream_->SetMaxFrameRate(0);
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamFrameRate(30));
  stream_->SetMaxFrameRate(30);
}

TEST_F(PipewireCaptureStreamTest,
       SetResolutionSkipsUnchangedAndDefersWhenStopped) {
  CreateStream();

  const webrtc::DesktopSize kNewSize(1280, 720);
  // Updating resolution while stopped records the new size without calling into
  // the inactive PipeWire stream; the next start connects at the new size.
  stream_->SetResolution(kNewSize);
  EXPECT_TRUE(stream_->resolution().equals(kNewSize));

  EXPECT_CALL(*mock_stream_, StartScreenCastStream(
                                 kTestNodeId, webrtc::kInvalidPipeWireFd,
                                 kNewSize.width(), kNewSize.height(), false, _))
      .WillOnce(Return(true));
  stream_->StartVideoCapture();
  expect_stop_on_teardown_ = true;
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  // Re-applying the same resolution while active is a no-op.
  stream_->SetResolution(kNewSize);
}

TEST_F(PipewireCaptureStreamTest,
       ProxyDropsCallbacksBeforeStartAndAfterStopVideoCapture) {
  CreateStream();

  // Attach callback before StartVideoCapture(): callbacks_enabled_ is true,
  // stream_active_ is false, and session tokens are both 0. Recapture is
  // skipped while stopped, and observer events must still be dropped until the
  // stream becomes active.
  stream_->SetCallback(callback_.GetWeakPtr());

  testing::StrictMock<MockCursorObserver> observer;
  CaptureStream::CursorObserver::Subscription subscription =
      stream_->AddCursorObserver(&observer);
  proxy_observer_->OnCursorPositionChanged();
  proxy_observer_->OnCursorShapeChanged();
  FlushPostedTasks();

  // Start, queue in-flight callbacks without flushing, then stop without
  // restarting: queued and post-stop callbacks must all be dropped.
  EXPECT_CALL(*mock_stream_,
              StartScreenCastStream(kTestNodeId, webrtc::kInvalidPipeWireFd,
                                    kDefaultSize.width(), kDefaultSize.height(),
                                    false, _))
      .WillOnce([this](uint32_t /*stream_node_id*/, int /*fd*/,
                       uint32_t /*width*/, uint32_t /*height*/,
                       bool /*is_cursor_embedded*/,
                       webrtc::DesktopCapturer::Callback* callback) {
        proxy_callback_ = callback;
        return true;
      });
  stream_->StartVideoCapture();
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  proxy_callback_->OnFrameCaptureStart();
  proxy_callback_->OnCaptureResult(webrtc::DesktopCapturer::Result::SUCCESS,
                                   CreateFrame(kDefaultSize));
  proxy_observer_->OnCursorPositionChanged();
  proxy_observer_->OnCursorShapeChanged();

  EXPECT_CALL(*mock_stream_, StopScreenCastStream()).WillOnce([this]() {
    // Verify CallbackProxy::StopStream() ran before stopping the PipeWire
    // stream so callbacks emitted while joining the PipeWire thread are dropped
    // without posting tasks.
    const size_t pending_tasks =
        task_environment_.GetPendingMainThreadTaskCount();
    proxy_callback_->OnFrameCaptureStart();
    proxy_callback_->OnCaptureResult(webrtc::DesktopCapturer::Result::SUCCESS,
                                     CreateFrame(kDefaultSize));
    proxy_observer_->OnCursorPositionChanged();
    proxy_observer_->OnCursorShapeChanged();
    EXPECT_EQ(task_environment_.GetPendingMainThreadTaskCount(), pending_tasks);
  });
  stream_->StopVideoCapture();
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  // Also emit post-stop events before flushing.
  proxy_callback_->OnFrameCaptureStart();
  proxy_callback_->OnCaptureResult(webrtc::DesktopCapturer::Result::SUCCESS,
                                   CreateFrame(kDefaultSize));
  proxy_observer_->OnCursorPositionChanged();
  proxy_observer_->OnCursorShapeChanged();
  FlushPostedTasks();
}

TEST_F(PipewireCaptureStreamTest,
       StartVideoCaptureBeforeSetCallbackDeliversSubsequentFrames) {
  CreateStream();

  // Starting before SetCallback() must still mark the proxy stream active so
  // attaching a callback later receives live PipeWire frames.
  EXPECT_CALL(*mock_stream_,
              StartScreenCastStream(kTestNodeId, webrtc::kInvalidPipeWireFd,
                                    kDefaultSize.width(), kDefaultSize.height(),
                                    false, _))
      .WillOnce([this](uint32_t /*stream_node_id*/, int /*fd*/,
                       uint32_t /*width*/, uint32_t /*height*/,
                       bool /*is_cursor_embedded*/,
                       webrtc::DesktopCapturer::Callback* callback) {
        proxy_callback_ = callback;
        return true;
      });
  stream_->StartVideoCapture();
  expect_stop_on_teardown_ = true;
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  EXPECT_CALL(*mock_stream_, CaptureFrame()).WillOnce(Return(nullptr));
  EXPECT_CALL(callback_, OnFrameCaptureStart());
  EXPECT_CALL(
      callback_,
      OnCaptureResult(webrtc::DesktopCapturer::Result::ERROR_TEMPORARY, _));
  stream_->SetCallback(callback_.GetWeakPtr());
  testing::Mock::VerifyAndClearExpectations(mock_stream_);
  testing::Mock::VerifyAndClearExpectations(&callback_);

  const webrtc::DesktopRect kSmallDirty =
      webrtc::DesktopRect::MakeXYWH(5, 5, 10, 10);
  EXPECT_CALL(callback_, OnFrameCaptureStart());
  EXPECT_CALL(callback_,
              OnCaptureResult(webrtc::DesktopCapturer::Result::SUCCESS, _))
      .WillOnce([](webrtc::DesktopCapturer::Result,
                   std::unique_ptr<webrtc::DesktopFrame> frame) {
        ASSERT_NE(frame, nullptr);
        EXPECT_TRUE(frame->updated_region().Equals(webrtc::DesktopRegion(
            webrtc::DesktopRect::MakeSize(kDefaultSize))));
      });
  EmitFrameFromPipeWire(CreateFrame(kDefaultSize, kSmallDirty));
  testing::Mock::VerifyAndClearExpectations(&callback_);

  // Once a real frame has been marked fully dirty, subsequent frames preserve
  // their damage region.
  EXPECT_CALL(callback_, OnFrameCaptureStart());
  EXPECT_CALL(callback_,
              OnCaptureResult(webrtc::DesktopCapturer::Result::SUCCESS, _))
      .WillOnce([&](webrtc::DesktopCapturer::Result,
                    std::unique_ptr<webrtc::DesktopFrame> frame) {
        ASSERT_NE(frame, nullptr);
        EXPECT_TRUE(
            frame->updated_region().Equals(webrtc::DesktopRegion(kSmallDirty)));
      });
  EmitFrameFromPipeWire(CreateFrame(kDefaultSize, kSmallDirty));
}

class PipewireCaptureStreamStartResultTest
    : public PipewireCaptureStreamTest,
      public testing::WithParamInterface<bool> {};

TEST_P(PipewireCaptureStreamStartResultTest,
       HandlesCallbackEmittedDuringStartScreenCastStream) {
  const bool start_succeeds = GetParam();
  CreateStream();

  stream_->SetCallback(callback_.GetWeakPtr());

  testing::StrictMock<MockCursorObserver> observer;
  CaptureStream::CursorObserver::Subscription subscription =
      stream_->AddCursorObserver(&observer);

  {
    testing::InSequence seq;
    EXPECT_CALL(*mock_stream_,
                StartScreenCastStream(kTestNodeId, webrtc::kInvalidPipeWireFd,
                                      kDefaultSize.width(),
                                      kDefaultSize.height(), false, _))
        .WillOnce([this, start_succeeds](
                      uint32_t /*stream_node_id*/, int /*fd*/,
                      uint32_t /*width*/, uint32_t /*height*/,
                      bool /*is_cursor_embedded*/,
                      webrtc::DesktopCapturer::Callback* callback) {
          proxy_callback_ = callback;
          // Simulate PipeWire emitting a callback before StartScreenCastStream
          // returns.
          proxy_callback_->OnFrameCaptureStart();
          return start_succeeds;
        });
    if (!start_succeeds) {
      EXPECT_CALL(*mock_stream_, StopScreenCastStream()).WillOnce([this]() {
        // CallbackProxy::StopStream() must run before StopScreenCastStream() so
        // callbacks during failure cleanup do not post new tasks.
        const size_t pending_tasks =
            task_environment_.GetPendingMainThreadTaskCount();
        proxy_callback_->OnFrameCaptureStart();
        proxy_observer_->OnCursorPositionChanged();
        EXPECT_EQ(task_environment_.GetPendingMainThreadTaskCount(),
                  pending_tasks);
      });
    }
  }
  stream_->StartVideoCapture();
  expect_stop_on_teardown_ = start_succeeds;
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  if (start_succeeds) {
    // On success, the callback posted during start must be delivered (verifies
    // StartStream() ran before StartScreenCastStream()).
    EXPECT_CALL(callback_, OnFrameCaptureStart());
    FlushPostedTasks();
  } else {
    // On failure, both in-start and post-failure callbacks must be dropped,
    // idle timer must not fire, and a later retry must succeed.
    proxy_callback_->OnFrameCaptureStart();
    proxy_observer_->OnCursorPositionChanged();
    FlushPostedTasks();
    task_environment_.FastForwardBy(base::Seconds(2));

    EXPECT_CALL(*mock_stream_,
                StartScreenCastStream(kTestNodeId, webrtc::kInvalidPipeWireFd,
                                      kDefaultSize.width(),
                                      kDefaultSize.height(), false, _))
        .WillOnce(Return(true));
    stream_->StartVideoCapture();
    expect_stop_on_teardown_ = true;
  }
}

INSTANTIATE_TEST_SUITE_P(All,
                         PipewireCaptureStreamStartResultTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "StartSucceeds" : "StartFails";
                         });

TEST_F(PipewireCaptureStreamTest,
       StartVideoCaptureMarksFirstFrameFullyDirtyAfterResume) {
  CreateStream();
  StartCaptureWithCallback();

  // First frame after initial start is forced fully dirty.
  const webrtc::DesktopRect kSmallDirty =
      webrtc::DesktopRect::MakeXYWH(5, 5, 10, 10);
  EXPECT_CALL(callback_, OnFrameCaptureStart());
  EXPECT_CALL(callback_,
              OnCaptureResult(webrtc::DesktopCapturer::Result::SUCCESS, _))
      .WillOnce([](webrtc::DesktopCapturer::Result,
                   std::unique_ptr<webrtc::DesktopFrame> frame) {
        ASSERT_NE(frame, nullptr);
        EXPECT_TRUE(frame->updated_region().Equals(webrtc::DesktopRegion(
            webrtc::DesktopRect::MakeSize(kDefaultSize))));
      });
  EmitFrameFromPipeWire(CreateFrame(kDefaultSize, kSmallDirty));
  testing::Mock::VerifyAndClearExpectations(&callback_);

  // Subsequent steady-state frame preserves its damage region.
  EXPECT_CALL(callback_, OnFrameCaptureStart());
  EXPECT_CALL(callback_,
              OnCaptureResult(webrtc::DesktopCapturer::Result::SUCCESS, _))
      .WillOnce([&](webrtc::DesktopCapturer::Result,
                    std::unique_ptr<webrtc::DesktopFrame> frame) {
        ASSERT_NE(frame, nullptr);
        EXPECT_TRUE(
            frame->updated_region().Equals(webrtc::DesktopRegion(kSmallDirty)));
      });
  EmitFrameFromPipeWire(CreateFrame(kDefaultSize, kSmallDirty));
  testing::Mock::VerifyAndClearExpectations(&callback_);

  // Pause (stop) and resume (start): the first frame after reconnect must again
  // be forced fully dirty.
  EXPECT_CALL(*mock_stream_, StopScreenCastStream());
  stream_->StopVideoCapture();
  EXPECT_CALL(*mock_stream_,
              StartScreenCastStream(kTestNodeId, webrtc::kInvalidPipeWireFd,
                                    kDefaultSize.width(), kDefaultSize.height(),
                                    false, _))
      .WillOnce(Return(true));
  stream_->StartVideoCapture();
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  // A transient null-frame error right after resume must not clear the pending
  // full-dirty flag before the first real frame arrives.
  EXPECT_CALL(callback_, OnFrameCaptureStart());
  EXPECT_CALL(callback_,
              OnCaptureResult(webrtc::DesktopCapturer::Result::ERROR_TEMPORARY,
                              testing::IsNull()));
  proxy_callback_->OnFrameCaptureStart();
  proxy_callback_->OnCaptureResult(
      webrtc::DesktopCapturer::Result::ERROR_TEMPORARY, nullptr);
  FlushPostedTasks();
  testing::Mock::VerifyAndClearExpectations(&callback_);

  EXPECT_CALL(callback_, OnFrameCaptureStart());
  EXPECT_CALL(callback_,
              OnCaptureResult(webrtc::DesktopCapturer::Result::SUCCESS, _))
      .WillOnce([](webrtc::DesktopCapturer::Result,
                   std::unique_ptr<webrtc::DesktopFrame> frame) {
        ASSERT_NE(frame, nullptr);
        EXPECT_TRUE(frame->updated_region().Equals(webrtc::DesktopRegion(
            webrtc::DesktopRect::MakeSize(kDefaultSize))));
      });
  EmitFrameFromPipeWire(CreateFrame(kDefaultSize, kSmallDirty));
}

TEST_F(PipewireCaptureStreamTest,
       StoppedStreamSkipsRecaptureOnSetCallbackAndSetUseDamageRegion) {
  CreateStream();

  // Before StartVideoCapture(), SetCallback() and SetUseDamageRegion() must not
  // call CaptureFrame() or emit capture callbacks.
  stream_->SetCallback(callback_.GetWeakPtr());
  EXPECT_CALL(*mock_stream_, SetUseDamageRegion(false));
  stream_->SetUseDamageRegion(false);
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  // Start and stop (pause) the stream, then verify SetUseDamageRegion() and
  // re-attaching SetCallback() while paused also skip recapture.
  EXPECT_CALL(*mock_stream_,
              StartScreenCastStream(kTestNodeId, webrtc::kInvalidPipeWireFd,
                                    kDefaultSize.width(), kDefaultSize.height(),
                                    false, _))
      .WillOnce(Return(true));
  stream_->StartVideoCapture();
  EXPECT_CALL(*mock_stream_, StopScreenCastStream());
  stream_->StopVideoCapture();
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  EXPECT_CALL(*mock_stream_, SetUseDamageRegion(true));
  stream_->SetUseDamageRegion(true);
  stream_->SetCallback(callback_.GetWeakPtr());
}

TEST_F(PipewireCaptureStreamTest,
       SetCallbackDetachingReentrantlyDuringRecaptureStaysDisabled) {
  CreateStream();
  StartCaptureWithCallback();

  // Queue a stale frame before re-attaching, then call SetCallback(nullptr)
  // re-entrantly from OnFrameCaptureStart() during RecaptureLatestFrameAsDirty.
  // Neither the queued stale frame, subsequent live frames, nor the idle timer
  // may fire afterward.
  proxy_callback_->OnCaptureResult(webrtc::DesktopCapturer::Result::SUCCESS,
                                   CreateFrame(kDefaultSize));
  EXPECT_CALL(callback_, OnFrameCaptureStart()).WillOnce([this]() {
    stream_->SetCallback(nullptr);
  });
  stream_->SetCallback(callback_.GetWeakPtr());
  testing::Mock::VerifyAndClearExpectations(mock_stream_);
  testing::Mock::VerifyAndClearExpectations(&callback_);

  FlushPostedTasks();
  EmitFrameFromPipeWire(CreateFrame(kDefaultSize));
  task_environment_.FastForwardBy(base::Seconds(2));
}

TEST_F(PipewireCaptureStreamTest,
       SetCallbackInvalidatedDuringRecaptureStaysDisabled) {
  CreateStream();
  StartCaptureWithCallback();

  auto ephemeral_callback =
      std::make_unique<testing::StrictMock<MockCapturerCallback>>();
  EXPECT_CALL(*mock_stream_, CaptureFrame()).WillOnce(Return(nullptr));
  EXPECT_CALL(*ephemeral_callback, OnFrameCaptureStart())
      .WillOnce([&ephemeral_callback]() { ephemeral_callback.reset(); });
  stream_->SetCallback(ephemeral_callback->GetWeakPtr());
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  // Callback was destroyed during recapture, so `callback_proxy_` must stay
  // disabled (zero tasks posted) and the idle timer must not run.
  const size_t pending_tasks =
      task_environment_.GetPendingMainThreadTaskCount();
  proxy_callback_->OnFrameCaptureStart();
  proxy_callback_->OnCaptureResult(webrtc::DesktopCapturer::Result::SUCCESS,
                                   CreateFrame(kDefaultSize));
  EXPECT_EQ(task_environment_.GetPendingMainThreadTaskCount(), pending_tasks);
  task_environment_.FastForwardBy(base::Seconds(2));
}

TEST_F(PipewireCaptureStreamTest,
       NotifiesFrameRateChangeCallbackAndDeduplicatesRate) {
  constexpr webrtc::ScreenId kScreenId = 9;
  testing::StrictMock<
      base::MockCallback<PipewireCaptureStream::FrameRateChangeCallback>>
      on_frame_rate_change;
  CreateStream(kDefaultSize, on_frame_rate_change.Get());
  stream_->set_screen_id(kScreenId);
  StartCaptureWithCallback();

  // Setting the initial default frame rate (60 FPS) on a fresh stream is a
  // no-op and must not notify or renegotiate.
  stream_->SetMaxFrameRate(60);

  {
    testing::InSequence seq;
    ExpectFrameRateNotify(on_frame_rate_change, kScreenId, std::nullopt);
    EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamFrameRate(30));
  }
  stream_->SetMaxFrameRate(30);
  testing::Mock::VerifyAndClearExpectations(&on_frame_rate_change);
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  // Duplicate rate is a no-op and must not notify or renegotiate.
  stream_->SetMaxFrameRate(30);

  // Post-clamp deduplication: 1 FPS followed by 0 FPS (which clamps to 1 FPS)
  // must notify and forward only once.
  {
    testing::InSequence seq;
    ExpectFrameRateNotify(on_frame_rate_change, kScreenId, std::nullopt);
    EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamFrameRate(1));
  }
  stream_->SetMaxFrameRate(1);
  testing::Mock::VerifyAndClearExpectations(&on_frame_rate_change);
  testing::Mock::VerifyAndClearExpectations(mock_stream_);
  stream_->SetMaxFrameRate(0);
}

TEST_F(PipewireCaptureStreamTest,
       SkipsFrameRateNotificationWhileStoppedOrUnassignedScreenId) {
  testing::StrictMock<
      base::MockCallback<PipewireCaptureStream::FrameRateChangeCallback>>
      on_frame_rate_change;
  CreateStream(kDefaultSize, on_frame_rate_change.Get());

  // While stopped, rate updates forward without notifying the resizer.
  SetRateWhileStopped(30);
  // Duplicate stopped rate is a no-op.
  stream_->SetMaxFrameRate(30);

  // Active stream with unassigned screen_id (kFullDesktopScreenId or
  // kInvalidScreenId) still skips notification.
  StartCaptureWithCallback();
  EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamFrameRate(20));
  stream_->SetMaxFrameRate(20);
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  stream_->set_screen_id(webrtc::kInvalidScreenId);
  EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamFrameRate(15));
  stream_->SetMaxFrameRate(15);
}

}  // namespace
}  // namespace remoting
