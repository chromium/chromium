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
const webrtc::DesktopSize kBouncedSize(1918, 1080);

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
      PipewireCaptureStream::FrameRateUpdateMode frame_rate_update_mode =
          PipewireCaptureStream::FrameRateUpdateMode::kInPlace,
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
        std::move(mock_stream), frame_rate_update_mode,
        std::move(on_frame_rate_change));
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

  void ExpectStartStream(const webrtc::DesktopSize& size = kDefaultSize,
                         bool result = true,
                         std::uint32_t node_id = kTestNodeId) {
    EXPECT_CALL(*mock_stream_,
                StartScreenCastStream(node_id, webrtc::kInvalidPipeWireFd,
                                      size.width(), size.height(), false, _))
        .WillOnce([this, result](std::uint32_t, int, std::uint32_t,
                                 std::uint32_t, bool,
                                 webrtc::DesktopCapturer::Callback* cb) {
          if (result) {
            proxy_callback_ = cb;
            expect_stop_on_teardown_ = true;
          }
          return result;
        });
  }

  void EmitAndExpectFrame(
      std::unique_ptr<webrtc::DesktopFrame> frame,
      std::optional<webrtc::DesktopRect> expected_dirty_rect = std::nullopt) {
    const webrtc::DesktopSize expected_size = frame->size();
    EXPECT_CALL(callback_, OnFrameCaptureStart());
    EXPECT_CALL(callback_,
                OnCaptureResult(webrtc::DesktopCapturer::Result::SUCCESS, _))
        .WillOnce([expected_size, expected_dirty_rect](
                      webrtc::DesktopCapturer::Result,
                      std::unique_ptr<webrtc::DesktopFrame> delivered) {
          ASSERT_NE(delivered, nullptr);
          EXPECT_TRUE(delivered->size().equals(expected_size));
          if (expected_dirty_rect.has_value()) {
            EXPECT_TRUE(delivered->updated_region().Equals(
                webrtc::DesktopRegion(*expected_dirty_rect)));
          }
        });
    EmitFrameFromPipeWire(std::move(frame));
    testing::Mock::VerifyAndClearExpectations(&callback_);
  }

  void EmitAndExpectDroppedBounceFrame() {
    EXPECT_CALL(callback_, OnFrameCaptureStart());
    EXPECT_CALL(callback_, OnCaptureResult(
                               webrtc::DesktopCapturer::Result::ERROR_TEMPORARY,
                               testing::IsNull()));
    EmitFrameFromPipeWire(CreateFrame(kBouncedSize));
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

  void StopStream() {
    EXPECT_CALL(*mock_stream_, StopScreenCastStream());
    stream_->StopVideoCapture();
    expect_stop_on_teardown_ = false;
    testing::Mock::VerifyAndClearExpectations(mock_stream_);
  }

  void EmitFormatChanged(const webrtc::DesktopSize& size,
                         std::optional<std::uint32_t> max_frame_rate,
                         std::uint32_t fixed_frame_rate = 0) {
    ASSERT_NE(proxy_observer_, nullptr);
    if (max_frame_rate.has_value()) {
      proxy_observer_->OnFrameRateChanged(*max_frame_rate);
    }
    proxy_observer_->OnFormatChanged(/*format=*/0, size.width(), size.height(),
                                     fixed_frame_rate, /*modifier=*/0);
    FlushPostedTasks();
  }

  void TriggerBounce(std::uint32_t frame_rate,
                     const webrtc::DesktopSize& bounced_size = kBouncedSize) {
    EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamFrameRate(frame_rate));
    EXPECT_CALL(*mock_stream_,
                UpdateScreenCastStreamResolution(bounced_size.width(),
                                                 bounced_size.height()));
    stream_->SetMaxFrameRate(frame_rate);
    testing::Mock::VerifyAndClearExpectations(mock_stream_);
  }

  void ConfirmBounce(std::uint32_t frame_rate,
                     const webrtc::DesktopSize& bounced_size = kBouncedSize,
                     const webrtc::DesktopSize& target_size = kDefaultSize) {
    EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamResolution(
                                   target_size.width(), target_size.height()));
    EmitFormatChanged(bounced_size, frame_rate);
    testing::Mock::VerifyAndClearExpectations(mock_stream_);
  }

  void ExpectFallbackRestore(
      base::TimeDelta delay = base::Milliseconds(500),
      const webrtc::DesktopSize& target_size = kDefaultSize) {
    EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamResolution(
                                   target_size.width(), target_size.height()));
    task_environment_.FastForwardBy(delay);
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

class PipewireCaptureStreamFrameRateModeTest
    : public PipewireCaptureStreamTest,
      public testing::WithParamInterface<
          PipewireCaptureStream::FrameRateUpdateMode> {};

TEST_P(PipewireCaptureStreamFrameRateModeTest,
       HandlesActiveFrameRateChangeAndNotification) {
  constexpr webrtc::ScreenId kScreenId = 9;
  const auto mode = GetParam();
  const bool bounces =
      mode == PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce;

  testing::StrictMock<
      base::MockCallback<PipewireCaptureStream::FrameRateChangeCallback>>
      on_frame_rate_change;
  CreateStream(mode, kDefaultSize, on_frame_rate_change.Get());
  stream_->set_screen_id(kScreenId);
  StartCaptureWithCallback();

  // Setting the initial default frame rate (60 FPS) on a fresh stream is a
  // no-op and must not notify or renegotiate.
  stream_->SetMaxFrameRate(60);

  {
    testing::InSequence seq;
    ExpectFrameRateNotify(
        on_frame_rate_change, kScreenId,
        bounces ? std::make_optional(kDefaultSize) : std::nullopt);
    EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamFrameRate(30));
    if (bounces) {
      EXPECT_CALL(*mock_stream_,
                  UpdateScreenCastStreamResolution(kBouncedSize.width(),
                                                   kBouncedSize.height()));
    } else {
      EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamResolution(_, _))
          .Times(0);
    }
  }
  stream_->SetMaxFrameRate(30);
  testing::Mock::VerifyAndClearExpectations(&on_frame_rate_change);
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  // Duplicate rate is a no-op and must not invoke the callback or renegotiate.
  EXPECT_CALL(on_frame_rate_change, Run(_, _)).Times(0);
  stream_->SetMaxFrameRate(30);
  testing::Mock::VerifyAndClearExpectations(&on_frame_rate_change);

  if (bounces) {
    ConfirmBounce(30);
  } else {
    // Advancing past the fallback timer must not issue any resolution updates.
    task_environment_.FastForwardBy(base::Milliseconds(600));
  }

  // Post-clamp deduplication: 1 FPS followed by 0 FPS (which clamps to 1 FPS)
  // must notify and forward only once.
  {
    testing::InSequence seq;
    ExpectFrameRateNotify(
        on_frame_rate_change, kScreenId,
        bounces ? std::make_optional(kDefaultSize) : std::nullopt);
    EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamFrameRate(1));
    if (bounces) {
      EXPECT_CALL(*mock_stream_,
                  UpdateScreenCastStreamResolution(kBouncedSize.width(),
                                                   kBouncedSize.height()));
    }
  }
  stream_->SetMaxFrameRate(1);
  testing::Mock::VerifyAndClearExpectations(&on_frame_rate_change);
  testing::Mock::VerifyAndClearExpectations(mock_stream_);
  stream_->SetMaxFrameRate(0);
  if (bounces) {
    ConfirmBounce(1);
  }
}

INSTANTIATE_TEST_SUITE_P(
    All,
    PipewireCaptureStreamFrameRateModeTest,
    testing::Values(
        PipewireCaptureStream::FrameRateUpdateMode::kInPlace,
        PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce),
    [](const testing::TestParamInfo<PipewireCaptureStream::FrameRateUpdateMode>&
           info) {
      return info.param == PipewireCaptureStream::FrameRateUpdateMode::kInPlace
                 ? "InPlace"
                 : "ResolutionBounce";
    });

TEST_F(PipewireCaptureStreamTest,
       SkipsFrameRateNotificationWhileStoppedOrUnassignedScreenId) {
  testing::StrictMock<
      base::MockCallback<PipewireCaptureStream::FrameRateChangeCallback>>
      on_frame_rate_change;
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kInPlace,
               kDefaultSize, on_frame_rate_change.Get());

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

TEST_F(PipewireCaptureStreamTest,
       RapidFrameRateChangeMidBounceExtendsTimerAndIgnoresStaleEvents) {
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce);
  StartCaptureWithCallback();

  TriggerBounce(30);
  task_environment_.FastForwardBy(base::Milliseconds(300));

  // Changing rate again mid-bounce forwards the rate and resets the 500 ms
  // fallback timer without re-sending the bounce resolution.
  EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamFrameRate(20));
  EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamResolution(_, _)).Times(0);
  stream_->SetMaxFrameRate(20);
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  // A stale format confirmation or bounce-sized frame from 30 FPS must not
  // restore early.
  EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamResolution(_, _)).Times(0);
  EmitFormatChanged(kBouncedSize, /*max_frame_rate=*/30);
  EmitAndExpectDroppedBounceFrame();
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  // 250 ms later (550 ms after first change, 250 ms after second): still
  // pending; another 250 ms later (500 ms after second change): restores size.
  EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamResolution(_, _)).Times(0);
  task_environment_.FastForwardBy(base::Milliseconds(250));
  testing::Mock::VerifyAndClearExpectations(mock_stream_);
  ExpectFallbackRestore(base::Milliseconds(250));

  // Confirming the newer rate immediately restores after a rapid rate change.
  TriggerBounce(30);
  EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamFrameRate(20));
  stream_->SetMaxFrameRate(20);
  testing::Mock::VerifyAndClearExpectations(mock_stream_);
  ConfirmBounce(20);
}

TEST_F(PipewireCaptureStreamTest,
       RevertingRateMidBounceStillNotifiesWithTargetResolutionAndRestores) {
  constexpr webrtc::ScreenId kScreenId = 13;
  testing::StrictMock<
      base::MockCallback<PipewireCaptureStream::FrameRateChangeCallback>>
      on_frame_rate_change;
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce,
               kDefaultSize, on_frame_rate_change.Get());
  stream_->set_screen_id(kScreenId);
  StartCaptureWithCallback();

  {
    testing::InSequence seq;
    ExpectFrameRateNotify(on_frame_rate_change, kScreenId, kDefaultSize);
    EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamFrameRate(30));
    EXPECT_CALL(*mock_stream_,
                UpdateScreenCastStreamResolution(kBouncedSize.width(),
                                                 kBouncedSize.height()));
  }
  stream_->SetMaxFrameRate(30);
  testing::Mock::VerifyAndClearExpectations(&on_frame_rate_change);
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  // Revert back to the pre-bounce rate (60 FPS) while restore is still pending:
  // `pending_resolution_restore_` keeps `will_bounce` true so the resizer still
  // receives the target resolution rather than std::nullopt.
  {
    testing::InSequence seq;
    ExpectFrameRateNotify(on_frame_rate_change, kScreenId, kDefaultSize);
    EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamFrameRate(60));
  }
  stream_->SetMaxFrameRate(60);
  testing::Mock::VerifyAndClearExpectations(&on_frame_rate_change);
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  ConfirmBounce(60);
}

TEST_F(PipewireCaptureStreamTest, NarrowResolutionBouncesWidthUpward) {
  const webrtc::DesktopSize kNarrowSize(2, 100);
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce,
               kNarrowSize);

  ExpectStartStream(kNarrowSize);
  stream_->StartVideoCapture();
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  TriggerBounce(30, webrtc::DesktopSize(4, 100));
}

TEST_F(PipewireCaptureStreamTest,
       SetResolutionUpdatesCompositorModeForSubsequentFrameRateBounce) {
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce);
  StartCaptureWithCallback();

  const webrtc::DesktopSize kResized(1280, 720);
  EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamResolution(
                                 kResized.width(), kResized.height()));
  stream_->SetResolution(kResized);
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  // Subsequent frame-rate change must bounce relative to the updated size.
  TriggerBounce(30, webrtc::DesktopSize(1278, 720));
  ConfirmBounce(30, webrtc::DesktopSize(1278, 720), kResized);
}

TEST_F(PipewireCaptureStreamTest, SetResolutionMidBounceCancelsRestoreTimer) {
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce);
  StartCaptureWithCallback();

  TriggerBounce(30);

  // Calling SetResolution with the unchanged target size must be a no-op and
  // let the pending bounce complete normally.
  EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamResolution(_, _)).Times(0);
  stream_->SetResolution(kDefaultSize);
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  ConfirmBounce(30);

  // Resizing mid-bounce cancels the 500 ms restore timer so it does not revert
  // the newly requested resolution.
  TriggerBounce(60);

  const webrtc::DesktopSize kNewSize(1280, 720);
  EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamResolution(
                                 kNewSize.width(), kNewSize.height()));
  stream_->SetResolution(kNewSize);
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamResolution(_, _)).Times(0);
  task_environment_.FastForwardBy(base::Milliseconds(600));
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  // Late bounce-sized frames are still filtered until explicitly resizing to
  // the bounce resolution clears the filter.
  EmitAndExpectDroppedBounceFrame();

  EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamResolution(
                                 kBouncedSize.width(), kBouncedSize.height()));
  stream_->SetResolution(kBouncedSize);
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  EmitAndExpectFrame(CreateFrame(kBouncedSize));
}

TEST_F(PipewireCaptureStreamTest,
       StopVideoCaptureMidBounceCancelsRestoreTimer) {
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce);
  StartCaptureWithCallback();

  TriggerBounce(30);
  StopStream();

  // The 500 ms restore timer must not fire after stopping video capture.
  EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamResolution(_, _)).Times(0);
  task_environment_.FastForwardBy(base::Milliseconds(600));
}

TEST_F(PipewireCaptureStreamTest,
       FallbackUnconfirmedModeTriggersRebounceUntilLateConfirmation) {
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce);
  StartCaptureWithCallback();

  TriggerBounce(30);
  ConfirmBounce(30);

  // Request 120 FPS, but PipeWire reports a capped/rounded rate (60 FPS), so
  // confirmation does not match and restore remains pending.
  TriggerBounce(120);
  EmitFormatChanged(kBouncedSize, /*max_frame_rate=*/60);

  // A target-size format while restore is still pending must not clear the
  // bounce filter even after a mismatched-rate bounce format was observed.
  EmitFormatChanged(kDefaultSize, /*max_frame_rate=*/120);
  EmitAndExpectDroppedBounceFrame();

  // Fallback restores target width and marks compositor rate unknown (0).
  ExpectFallbackRestore();

  // Stopping and restarting at 120 FPS must still bounce because 120 FPS was
  // never confirmed.
  StopStream();
  ExpectStartStream(kBouncedSize);
  stream_->StartVideoCapture();
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  // Fallback restores again, then a late matching confirmation commits 120 FPS
  // without sending a duplicate resolution update.
  ExpectFallbackRestore();
  EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamResolution(_, _)).Times(0);
  EmitFormatChanged(kBouncedSize, /*max_frame_rate=*/120);
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  // Now stopping and restarting at 120 FPS connects directly at target size.
  StopStream();
  ExpectStartStream(kDefaultSize);
  stream_->StartVideoCapture();
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  // Trigger another unconfirmed fallback for 20 FPS, then verify reverting to
  // 120 FPS still bounces because the compositor rate was marked unknown.
  TriggerBounce(20);
  ExpectFallbackRestore();

  TriggerBounce(120);
  ConfirmBounce(120);
}

struct FormatConfirmationCase {
  const char* name;
  std::optional<std::uint32_t> first_rate_report;
  std::optional<std::uint32_t> second_rate_report;
  bool emit_prior_format_before_bounce;
  std::uint32_t fixed_frame_rate;
  bool expect_restore;
};

class PipewireCaptureStreamFormatConfirmationTest
    : public PipewireCaptureStreamTest,
      public testing::WithParamInterface<FormatConfirmationCase> {};

TEST_P(PipewireCaptureStreamFormatConfirmationTest,
       RestoresOnlyOnMatchingBounceFormat) {
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce);
  StartCaptureWithCallback();
  TriggerBounce(30);

  const FormatConfirmationCase& param = GetParam();
  if (param.first_rate_report.has_value()) {
    proxy_observer_->OnFrameRateChanged(*param.first_rate_report);
  }
  if (param.second_rate_report.has_value()) {
    proxy_observer_->OnFrameRateChanged(*param.second_rate_report);
  }
  if (param.emit_prior_format_before_bounce) {
    // Emitting a non-bounce format first must consume any pending
    // `negotiated_frame_rate_` via std::exchange so it cannot leak onto the
    // subsequent bounce format.
    proxy_observer_->OnFormatChanged(/*format=*/0, kDefaultSize.width(),
                                     kDefaultSize.height(), /*frame_rate=*/0,
                                     /*modifier=*/0);
  }

  if (param.expect_restore) {
    EXPECT_CALL(*mock_stream_,
                UpdateScreenCastStreamResolution(kDefaultSize.width(),
                                                 kDefaultSize.height()));
  } else {
    EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamResolution(_, _)).Times(0);
  }
  proxy_observer_->OnFormatChanged(/*format=*/0, kBouncedSize.width(),
                                   kBouncedSize.height(),
                                   param.fixed_frame_rate, /*modifier=*/0);
  FlushPostedTasks();
}

INSTANTIATE_TEST_SUITE_P(
    All,
    PipewireCaptureStreamFormatConfirmationTest,
    testing::Values(
        FormatConfirmationCase{"MatchingNegotiatedRate", 30, std::nullopt,
                               false, 0, true},
        FormatConfirmationCase{"MismatchedNegotiatedRate", 20, std::nullopt,
                               false, 0, false},
        FormatConfirmationCase{"NegotiatedRateTakesPrecedenceOverFixed", 30,
                               std::nullopt, false, 20, true},
        FormatConfirmationCase{"FixedFrameRateFallbackMatches", std::nullopt,
                               std::nullopt, false, 30, true},
        FormatConfirmationCase{"FixedFrameRateFallbackMismatches", std::nullopt,
                               std::nullopt, false, 20, false},
        FormatConfirmationCase{"ZeroNegotiatedRateResetsPriorRate", 20, 0,
                               false, 30, true},
        FormatConfirmationCase{"NulloptRateAccepted", std::nullopt,
                               std::nullopt, false, 0, true},
        FormatConfirmationCase{"PriorTargetFormatKeepsBouncePending",
                               std::nullopt, std::nullopt, true, 0, true},
        FormatConfirmationCase{"PriorFormatConsumesNegotiatedRate", 30,
                               std::nullopt, true, 20, false}),
    [](const testing::TestParamInfo<FormatConfirmationCase>& info) {
      return info.param.name;
    });

TEST_F(PipewireCaptureStreamTest,
       RestartAfterRateChangedWhileStoppedBouncesAndNotifies) {
  constexpr webrtc::ScreenId kScreenId = 11;
  testing::StrictMock<
      base::MockCallback<PipewireCaptureStream::FrameRateChangeCallback>>
      on_frame_rate_change;
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce,
               kDefaultSize, on_frame_rate_change.Get());
  stream_->set_screen_id(kScreenId);
  StartCaptureWithCallback();

  StopStream();
  SetRateWhileStopped(30);

  {
    testing::InSequence seq;
    ExpectFrameRateNotify(on_frame_rate_change, kScreenId, kDefaultSize);
    ExpectStartStream(kBouncedSize);
  }
  stream_->StartVideoCapture();
  testing::Mock::VerifyAndClearExpectations(&on_frame_rate_change);
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  ConfirmBounce(30);
}

TEST_F(PipewireCaptureStreamTest,
       RestartAfterRateRevertedWhileStoppedSkipsBounceAndNotification) {
  constexpr webrtc::ScreenId kScreenId = 11;
  testing::StrictMock<
      base::MockCallback<PipewireCaptureStream::FrameRateChangeCallback>>
      on_frame_rate_change;
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce,
               kDefaultSize, on_frame_rate_change.Get());
  stream_->set_screen_id(kScreenId);
  StartCaptureWithCallback();

  EXPECT_CALL(on_frame_rate_change, Run(kScreenId, _));
  TriggerBounce(30);
  ConfirmBounce(30);
  testing::Mock::VerifyAndClearExpectations(&on_frame_rate_change);

  StopStream();
  SetRateWhileStopped(60);
  SetRateWhileStopped(30);

  ExpectStartStream(kDefaultSize);
  stream_->StartVideoCapture();
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  task_environment_.FastForwardBy(base::Milliseconds(600));
}

TEST_F(PipewireCaptureStreamTest,
       RestartAfterRateAndResolutionChangedWhileStoppedNotifiesWithoutBounce) {
  constexpr webrtc::ScreenId kScreenId = 11;
  testing::StrictMock<
      base::MockCallback<PipewireCaptureStream::FrameRateChangeCallback>>
      on_frame_rate_change;
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce,
               kDefaultSize, on_frame_rate_change.Get());
  stream_->set_screen_id(kScreenId);
  StartCaptureWithCallback();

  StopStream();
  SetRateWhileStopped(30);
  const webrtc::DesktopSize kNewSize(1280, 720);
  stream_->SetResolution(kNewSize);

  // Pass the new target resolution so GnomeDesktopResizer expects `kNewSize`
  // rather than the stale pre-stop monitor size.
  {
    testing::InSequence seq;
    ExpectFrameRateNotify(on_frame_rate_change, kScreenId, kNewSize);
    ExpectStartStream(kNewSize);
  }
  stream_->StartVideoCapture();
  testing::Mock::VerifyAndClearExpectations(&on_frame_rate_change);
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  task_environment_.FastForwardBy(base::Milliseconds(600));
}

TEST_F(PipewireCaptureStreamTest,
       RestartAfterStopDuringPendingBounceRebouncesAndNotifies) {
  constexpr webrtc::ScreenId kScreenId = 11;
  testing::StrictMock<
      base::MockCallback<PipewireCaptureStream::FrameRateChangeCallback>>
      on_frame_rate_change;
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce,
               kDefaultSize, on_frame_rate_change.Get());
  stream_->set_screen_id(kScreenId);
  StartCaptureWithCallback();

  EXPECT_CALL(on_frame_rate_change, Run(kScreenId, _));
  TriggerBounce(30);
  testing::Mock::VerifyAndClearExpectations(&on_frame_rate_change);

  StopStream();

  {
    testing::InSequence seq;
    ExpectFrameRateNotify(on_frame_rate_change, kScreenId, kDefaultSize);
    ExpectStartStream(kBouncedSize);
  }
  stream_->StartVideoCapture();
  testing::Mock::VerifyAndClearExpectations(&on_frame_rate_change);
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  ConfirmBounce(30);
}

TEST_F(PipewireCaptureStreamTest,
       RestartAfterRateRevertedDuringPendingBounceCancelsTimerAndSkipsBounce) {
  constexpr webrtc::ScreenId kScreenId = 11;
  testing::StrictMock<
      base::MockCallback<PipewireCaptureStream::FrameRateChangeCallback>>
      on_frame_rate_change;
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce,
               kDefaultSize, on_frame_rate_change.Get());
  stream_->set_screen_id(kScreenId);
  StartCaptureWithCallback();

  // Stopping mid-bounce must cancel `pending_resolution_restore_` and its
  // fallback timer; reverting to 60 FPS and restarting within 500 ms takes the
  // non-bounce path, so any uncancelled timer would fire a stray
  // UpdateScreenCastStreamResolution() during the trailing FastForwardBy.
  EXPECT_CALL(on_frame_rate_change, Run(kScreenId, _));
  TriggerBounce(30);
  testing::Mock::VerifyAndClearExpectations(&on_frame_rate_change);

  StopStream();
  SetRateWhileStopped(60);

  ExpectStartStream(kDefaultSize);
  stream_->StartVideoCapture();
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  task_environment_.FastForwardBy(base::Milliseconds(600));
}

TEST_F(PipewireCaptureStreamTest,
       RestartAfterRateChangedWithUnassignedScreenIdBouncesWithoutNotify) {
  testing::StrictMock<
      base::MockCallback<PipewireCaptureStream::FrameRateChangeCallback>>
      on_frame_rate_change;
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce,
               kDefaultSize, on_frame_rate_change.Get());
  StartCaptureWithCallback();

  StopStream();
  SetRateWhileStopped(30);

  ExpectStartStream(kBouncedSize);
  stream_->StartVideoCapture();
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  ConfirmBounce(30);
}

TEST_F(PipewireCaptureStreamTest,
       SetSharedMemoryFactoryDuringPendingBounceRebouncesAndDropsStaleFormat) {
  constexpr webrtc::ScreenId kScreenId = 12;
  testing::StrictMock<
      base::MockCallback<PipewireCaptureStream::FrameRateChangeCallback>>
      on_frame_rate_change;
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce,
               kDefaultSize, on_frame_rate_change.Get());
  stream_->set_screen_id(kScreenId);
  StartCaptureWithCallback();

  EXPECT_CALL(on_frame_rate_change, Run(kScreenId, _));
  TriggerBounce(30);
  testing::Mock::VerifyAndClearExpectations(&on_frame_rate_change);

  // Queue a matching bounce format from session 1 without flushing.
  proxy_observer_->OnFrameRateChanged(30);
  proxy_observer_->OnFormatChanged(/*format=*/0, kBouncedSize.width(),
                                   kBouncedSize.height(), /*frame_rate=*/0,
                                   /*modifier=*/0);

  {
    testing::InSequence seq;
    EXPECT_CALL(*mock_stream_, StopScreenCastStream());
    EXPECT_CALL(*mock_stream_, SetSharedMemoryFactory(_));
    ExpectFrameRateNotify(on_frame_rate_change, kScreenId, kDefaultSize);
    ExpectStartStream(kBouncedSize);
  }
  stream_->SetSharedMemoryFactory(nullptr);
  testing::Mock::VerifyAndClearExpectations(&on_frame_rate_change);
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  // Flushing the queued session 1 format event must NOT restore session 2.
  EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamResolution(_, _)).Times(0);
  FlushPostedTasks();
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  ConfirmBounce(30);
}

TEST_F(PipewireCaptureStreamTest,
       StartFailurePreservesPendingBounceAndNotifiesBeforeEachAttempt) {
  constexpr webrtc::ScreenId kScreenId = 15;
  testing::StrictMock<
      base::MockCallback<PipewireCaptureStream::FrameRateChangeCallback>>
      on_frame_rate_change;
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce,
               kDefaultSize, on_frame_rate_change.Get());
  stream_->set_screen_id(kScreenId);
  StartCaptureWithCallback();

  StopStream();
  SetRateWhileStopped(30);

  // First start attempt notifies the resizer right before StartScreenCastStream
  // and cleans up on failure without arming the restore timer.
  {
    testing::InSequence seq;
    ExpectFrameRateNotify(on_frame_rate_change, kScreenId, kDefaultSize);
    ExpectStartStream(kBouncedSize, /*result=*/false);
    EXPECT_CALL(*mock_stream_, StopScreenCastStream());
  }
  stream_->StartVideoCapture();
  testing::Mock::VerifyAndClearExpectations(&on_frame_rate_change);
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  // Retry notifies again, succeeds, and bounces as expected.
  {
    testing::InSequence seq;
    ExpectFrameRateNotify(on_frame_rate_change, kScreenId, kDefaultSize);
    ExpectStartStream(kBouncedSize, /*result=*/true);
  }
  stream_->StartVideoCapture();
  testing::Mock::VerifyAndClearExpectations(&on_frame_rate_change);
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  ConfirmBounce(30);

  // Verify a failed bounce start does not arm a stale restore timer that would
  // fire during a subsequent non-bounce start within 500 ms.
  StopStream();
  SetRateWhileStopped(20);
  {
    testing::InSequence seq;
    ExpectFrameRateNotify(on_frame_rate_change, kScreenId, kDefaultSize);
    ExpectStartStream(kBouncedSize, /*result=*/false);
    EXPECT_CALL(*mock_stream_, StopScreenCastStream());
  }
  stream_->StartVideoCapture();
  testing::Mock::VerifyAndClearExpectations(&on_frame_rate_change);
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  SetRateWhileStopped(30);
  ExpectStartStream(kDefaultSize, /*result=*/true);
  stream_->StartVideoCapture();
  testing::Mock::VerifyAndClearExpectations(&on_frame_rate_change);
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamResolution(_, _)).Times(0);
  task_environment_.FastForwardBy(base::Milliseconds(600));
}

TEST_F(PipewireCaptureStreamTest,
       OnFormatChangedBeforeSetCallbackStillRestoresBounce) {
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce);

  ExpectStartStream(kDefaultSize);
  stream_->StartVideoCapture();
  StopStream();
  SetRateWhileStopped(30);

  // Start without SetCallback() ever called; bounce format confirmation must
  // still restore the target resolution.
  ExpectStartStream(kBouncedSize);
  stream_->StartVideoCapture();
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  ConfirmBounce(30);
}

TEST_F(PipewireCaptureStreamTest,
       DropsBounceFramesMarksNextFrameDirtyAndClearsFilterAfterTargetFrame) {
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce);
  // Assign a valid screen ID with a null FrameRateChangeCallback to exercise
  // the null-callback guard.
  stream_->set_screen_id(7);
  StartCaptureWithCallback();
  ConsumeInitialDirtyFrame();

  TriggerBounce(30);
  ConfirmBounce(30);

  // Receiving a bounce-sized frame converts the callback result to
  // ERROR_TEMPORARY without sending a duplicate resolution restore.
  EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamResolution(_, _)).Times(0);
  EmitAndExpectDroppedBounceFrame();
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  // The next target-sized frame must be marked fully dirty to recover any
  // damage discarded with the dropped bounce frame.
  EmitAndExpectFrame(
      CreateFrame(kDefaultSize, webrtc::DesktopRect::MakeXYWH(5, 5, 10, 10)),
      webrtc::DesktopRect::MakeSize(kDefaultSize));

  // Confirming the restored target format keeps the bounce filter armed across
  // transient null-frame errors until the first non-bounce frame arrives, then
  // clears it so subsequent frames of any size are delivered.
  EmitFormatChanged(kDefaultSize, /*max_frame_rate=*/30);
  EXPECT_CALL(callback_, OnFrameCaptureStart());
  EXPECT_CALL(callback_,
              OnCaptureResult(webrtc::DesktopCapturer::Result::ERROR_TEMPORARY,
                              testing::IsNull()));
  proxy_callback_->OnFrameCaptureStart();
  proxy_callback_->OnCaptureResult(
      webrtc::DesktopCapturer::Result::ERROR_TEMPORARY, nullptr);
  FlushPostedTasks();
  testing::Mock::VerifyAndClearExpectations(&callback_);

  EmitAndExpectDroppedBounceFrame();
  EmitAndExpectFrame(
      CreateFrame(kDefaultSize, webrtc::DesktopRect::MakeXYWH(2, 2, 6, 6)),
      webrtc::DesktopRect::MakeSize(kDefaultSize));
  EmitAndExpectFrame(CreateFrame(kBouncedSize));
}

TEST_F(PipewireCaptureStreamTest,
       RecaptureFiltersCachedBounceFrameAfterRestoredFormat) {
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce);
  StartCaptureWithCallback();
  ConsumeInitialDirtyFrame();

  TriggerBounce(30);
  ConfirmBounce(30);
  EmitFormatChanged(kDefaultSize, /*max_frame_rate=*/30);

  // The cached frame in SharedScreenCastStream is still bounce-sized until the
  // first target-sized buffer arrives, so a recapture must still filter it.
  EXPECT_CALL(*mock_stream_, SetUseDamageRegion(false));
  EXPECT_CALL(*mock_stream_, CaptureFrame()).WillOnce([]() {
    return CreateFrame(kBouncedSize);
  });
  EXPECT_CALL(callback_, OnFrameCaptureStart());
  EXPECT_CALL(callback_,
              OnCaptureResult(webrtc::DesktopCapturer::Result::ERROR_TEMPORARY,
                              testing::IsNull()));
  stream_->SetUseDamageRegion(false);
  testing::Mock::VerifyAndClearExpectations(mock_stream_);
  testing::Mock::VerifyAndClearExpectations(&callback_);

  // Delivering a target-sized frame recovers full damage and clears the filter.
  EmitAndExpectFrame(
      CreateFrame(kDefaultSize, webrtc::DesktopRect::MakeXYWH(1, 1, 4, 4)),
      webrtc::DesktopRect::MakeSize(kDefaultSize));
  EmitAndExpectFrame(CreateFrame(kBouncedSize));
}

TEST_F(PipewireCaptureStreamTest,
       StartPathBounceDropsBounceFramesThenFullDirty) {
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce);
  StartCaptureWithCallback();
  ConsumeInitialDirtyFrame();

  StopStream();
  SetRateWhileStopped(30);
  ExpectStartStream(kBouncedSize);
  stream_->StartVideoCapture();
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  // Bounce-sized frames are dropped both before and after the bounce format is
  // confirmed.
  EmitAndExpectDroppedBounceFrame();
  ConfirmBounce(30);
  EmitAndExpectDroppedBounceFrame();

  // The first target-sized frame is fully dirty; later frames keep their own
  // damage.
  const auto kRect = webrtc::DesktopRect::MakeXYWH(1, 1, 4, 4);
  EmitAndExpectFrame(CreateFrame(kDefaultSize, kRect),
                     webrtc::DesktopRect::MakeSize(kDefaultSize));
  EmitAndExpectFrame(CreateFrame(kDefaultSize, kRect), kRect);
}

TEST_F(PipewireCaptureStreamTest,
       NewBounceAfterRestoredFormatKeepsRestorePending) {
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce);
  StartCaptureWithCallback();
  ConsumeInitialDirtyFrame();

  TriggerBounce(30);
  ConfirmBounce(30);
  EmitFormatChanged(kDefaultSize, /*max_frame_rate=*/30);

  // A new bounce starts before any target-sized frame arrived. A queued
  // target-sized frame from the previous cycle must not clear its filter or
  // cancel its pending restore.
  TriggerBounce(20);
  EmitAndExpectFrame(CreateFrame(kDefaultSize));
  EmitAndExpectDroppedBounceFrame();
  ConfirmBounce(20);
}

TEST_F(PipewireCaptureStreamTest,
       StopAndRestartBounceAfterRestoredFormatKeepsRestorePending) {
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce);
  StartCaptureWithCallback();
  ConsumeInitialDirtyFrame();

  TriggerBounce(30);
  ConfirmBounce(30);
  EmitFormatChanged(kDefaultSize, /*max_frame_rate=*/30);

  // StopVideoCapture() -> CancelResolutionBounce(true) must clear
  // `restored_format_observed_` so a non-bounce frame after a start-path bounce
  // cannot prematurely cancel the new bounce.
  StopStream();
  SetRateWhileStopped(20);
  ExpectStartStream(kBouncedSize);
  stream_->StartVideoCapture();
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  EmitAndExpectFrame(CreateFrame(kDefaultSize));
  EmitAndExpectDroppedBounceFrame();
  ConfirmBounce(20);
}

TEST_F(PipewireCaptureStreamTest,
       StuckBounceFilterClearsAfterDeadlineAndResetsCompositorRate) {
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce);
  StartCaptureWithCallback();
  ConsumeInitialDirtyFrame();

  TriggerBounce(30);
  ConfirmBounce(30);

  // Active bounce-sized frames arriving within the 2 s deadline are dropped
  // (steps stay under the 1 s idle timer interval).
  EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamResolution(_, _)).Times(0);
  EmitAndExpectDroppedBounceFrame();
  task_environment_.FastForwardBy(base::Milliseconds(950));
  EmitAndExpectDroppedBounceFrame();
  task_environment_.FastForwardBy(base::Milliseconds(950));
  EmitAndExpectDroppedBounceFrame();

  // At 2 s post-restore, clear the filter and deliver the frame fully dirty so
  // video never stalls indefinitely.
  task_environment_.FastForwardBy(base::Milliseconds(100));
  const auto kSmallRect = webrtc::DesktopRect::MakeXYWH(1, 1, 4, 4);
  EmitAndExpectFrame(CreateFrame(kBouncedSize, kSmallRect),
                     webrtc::DesktopRect::MakeSize(kBouncedSize));
  // A subsequent bounce-sized frame preserves its own damage rect, proving
  // recovery cleared `bounce_resolution_` rather than re-entering the deadline
  // branch on every frame.
  EmitAndExpectFrame(CreateFrame(kBouncedSize, kSmallRect), kSmallRect);
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  // Because recovery marked `compositor_mode_->frame_rate` unknown (0),
  // restarting at the unchanged 30 FPS rate bounces again.
  StopStream();
  ExpectStartStream(kBouncedSize);
  stream_->StartVideoCapture();
}

TEST_F(PipewireCaptureStreamTest, StuckBounceFilterRecoversViaIdleFrameTimer) {
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce);
  StartCaptureWithCallback();
  ConsumeInitialDirtyFrame();

  TriggerBounce(30);
  ConfirmBounce(30);

  // On a static desktop, the 1 s idle tick skips the cached bounce frame.
  EXPECT_CALL(*mock_stream_, CaptureFrame()).WillOnce([]() {
    return CreateFrame(kBouncedSize);
  });
  EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamResolution(_, _)).Times(0);
  EXPECT_CALL(callback_, OnFrameCaptureStart()).Times(0);
  task_environment_.FastForwardBy(base::Seconds(1));
  testing::Mock::VerifyAndClearExpectations(mock_stream_);
  testing::Mock::VerifyAndClearExpectations(&callback_);

  // At 2 s, clears the bounce filter and emits the cached frame marked fully
  // dirty so static-desktop PLI/keep-alive resumes.
  EXPECT_CALL(*mock_stream_, CaptureFrame()).WillOnce([]() {
    return CreateFrame(kBouncedSize);
  });
  EXPECT_CALL(callback_, OnFrameCaptureStart());
  EXPECT_CALL(callback_,
              OnCaptureResult(webrtc::DesktopCapturer::Result::SUCCESS, _))
      .WillOnce([](webrtc::DesktopCapturer::Result,
                   std::unique_ptr<webrtc::DesktopFrame> frame) {
        ASSERT_NE(frame, nullptr);
        EXPECT_TRUE(frame->size().equals(kBouncedSize));
        EXPECT_TRUE(frame->updated_region().Equals(webrtc::DesktopRegion(
            webrtc::DesktopRect::MakeSize(kBouncedSize))));
      });
  task_environment_.FastForwardBy(base::Seconds(1));
}

TEST_F(PipewireCaptureStreamTest,
       StuckBounceFilterAfterRestoredFormatPreservesCompositorMode) {
  constexpr webrtc::ScreenId kScreenId = 19;
  testing::StrictMock<
      base::MockCallback<PipewireCaptureStream::FrameRateChangeCallback>>
      on_frame_rate_change;
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce,
               kDefaultSize, on_frame_rate_change.Get());
  stream_->set_screen_id(kScreenId);
  StartCaptureWithCallback();
  ConsumeInitialDirtyFrame();

  EXPECT_CALL(on_frame_rate_change, Run(kScreenId, _));
  TriggerBounce(30);
  testing::Mock::VerifyAndClearExpectations(&on_frame_rate_change);
  ConfirmBounce(30);
  EmitFormatChanged(kDefaultSize, /*max_frame_rate=*/30);

  // No target-sized buffer arrives before the 2 s deadline; idle tick skips at
  // 1 s and clears the filter at 2 s.
  EXPECT_CALL(*mock_stream_, CaptureFrame()).WillOnce([]() {
    return CreateFrame(kBouncedSize);
  });
  EXPECT_CALL(callback_, OnFrameCaptureStart()).Times(0);
  task_environment_.FastForwardBy(base::Seconds(1));
  testing::Mock::VerifyAndClearExpectations(mock_stream_);
  testing::Mock::VerifyAndClearExpectations(&callback_);

  EXPECT_CALL(*mock_stream_, CaptureFrame()).WillOnce([]() {
    return CreateFrame(kBouncedSize);
  });
  EXPECT_CALL(callback_, OnFrameCaptureStart());
  EXPECT_CALL(callback_,
              OnCaptureResult(webrtc::DesktopCapturer::Result::SUCCESS, _));
  task_environment_.FastForwardBy(base::Seconds(1));
  testing::Mock::VerifyAndClearExpectations(mock_stream_);
  testing::Mock::VerifyAndClearExpectations(&callback_);

  // Because the restored format was already confirmed, `compositor_mode_`
  // remains valid: restarting at 30 FPS skips both bounce and notification.
  StopStream();
  ExpectStartStream(kDefaultSize);
  stream_->StartVideoCapture();
}

TEST_F(PipewireCaptureStreamTest,
       SetResolutionMidBounceClearsFilterAfterDeadline) {
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce);
  StartCaptureWithCallback();
  ConsumeInitialDirtyFrame();

  TriggerBounce(30);

  const webrtc::DesktopSize kNewSize(1280, 720);
  EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamResolution(
                                 kNewSize.width(), kNewSize.height()));
  stream_->SetResolution(kNewSize);
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  // Stale bounce-sized frames are dropped within the 2 s window after the
  // mid-bounce resize, then allowed through once the deadline elapses.
  task_environment_.FastForwardBy(base::Milliseconds(950));
  EmitAndExpectDroppedBounceFrame();
  task_environment_.FastForwardBy(base::Milliseconds(950));
  EmitAndExpectDroppedBounceFrame();
  task_environment_.FastForwardBy(base::Milliseconds(100));
  EmitAndExpectFrame(
      CreateFrame(kBouncedSize, webrtc::DesktopRect::MakeXYWH(1, 1, 4, 4)),
      webrtc::DesktopRect::MakeSize(kBouncedSize));
}

TEST_F(PipewireCaptureStreamTest,
       FallbackTimerRestoresAndFiltersLateBounceFrames) {
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce);
  StartCaptureWithCallback();
  ConsumeInitialDirtyFrame();

  TriggerBounce(30);

  // No bounce format arrives within 500 ms; fallback timer restores target
  // size.
  ExpectFallbackRestore();

  // A pre-bounce target-size format emitted before PipeWire processed the width
  // update must not clear the bounce filter when no bounce format has been seen
  // yet for this bounce.
  EmitFormatChanged(kDefaultSize, /*max_frame_rate=*/30);

  // A pre-bounce target-sized frame arrives first and is delivered normally.
  EmitAndExpectFrame(CreateFrame(kDefaultSize));

  // A late bounce-sized frame arriving afterwards must still be filtered as
  // ERROR_TEMPORARY without sending a duplicate resolution restore.
  EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamResolution(_, _)).Times(0);
  EmitAndExpectDroppedBounceFrame();
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  // The subsequent target-sized frame must be marked fully dirty.
  EmitAndExpectFrame(
      CreateFrame(kDefaultSize, webrtc::DesktopRect::MakeXYWH(1, 1, 4, 4)),
      webrtc::DesktopRect::MakeSize(kDefaultSize));
}

TEST_F(PipewireCaptureStreamTest,
       FallbackTimerFiltersLateBounceFramesAfterPriorConfirmedBounce) {
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce);
  StartCaptureWithCallback();
  ConsumeInitialDirtyFrame();

  // Exercise resetting `bounce_format_observed_` when starting a new bounce
  // after a previously confirmed bounce whose restored target format has not
  // yet arrived.
  TriggerBounce(30);
  ConfirmBounce(30);

  TriggerBounce(20);
  ExpectFallbackRestore();

  // A pre-bounce target-size format must not clear the bounce filter because
  // `bounce_format_observed_` was reset for the new 20 FPS bounce.
  EmitFormatChanged(kDefaultSize, /*max_frame_rate=*/20);
  EmitAndExpectFrame(CreateFrame(kDefaultSize));

  EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamResolution(_, _)).Times(0);
  EmitAndExpectDroppedBounceFrame();
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  EmitAndExpectFrame(
      CreateFrame(kDefaultSize, webrtc::DesktopRect::MakeXYWH(1, 1, 4, 4)),
      webrtc::DesktopRect::MakeSize(kDefaultSize));
}

TEST_F(PipewireCaptureStreamTest,
       IdleFrameTimerRearmsDuringPendingRestoreAndOnBounceCachedFrame) {
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce);
  StartCaptureWithCallback();
  ConsumeInitialDirtyFrame();

  // Advance just under the 1 s idle interval, then start a bounce so the idle
  // timer fires inside the 500 ms restore window.
  task_environment_.FastForwardBy(base::Milliseconds(950));
  TriggerBounce(30);

  // At t=1000 ms, `pending_resolution_restore_` is true: idle timer must not
  // emit a frame and must re-arm itself for another 1 s.
  EXPECT_CALL(*mock_stream_, CaptureFrame()).Times(0);
  EXPECT_CALL(callback_, OnFrameCaptureStart()).Times(0);
  task_environment_.FastForwardBy(base::Milliseconds(50));
  testing::Mock::VerifyAndClearExpectations(mock_stream_);
  testing::Mock::VerifyAndClearExpectations(&callback_);

  // At t=1450 ms (500 ms after SetMaxFrameRate), fallback timer restores size.
  ExpectFallbackRestore(base::Milliseconds(450));

  // At t=2000 ms (1 s after the re-armed tick), CaptureFrame() still returns a
  // bounce-sized frame: must not emit, and must re-arm again.
  EXPECT_CALL(*mock_stream_, CaptureFrame()).WillOnce([]() {
    return CreateFrame(kBouncedSize);
  });
  EXPECT_CALL(callback_, OnFrameCaptureStart()).Times(0);
  task_environment_.FastForwardBy(base::Milliseconds(550));
  testing::Mock::VerifyAndClearExpectations(mock_stream_);
  testing::Mock::VerifyAndClearExpectations(&callback_);

  // At t=3000 ms, CaptureFrame() returns a target-sized frame: idle frame is
  // delivered with an empty updated region.
  EXPECT_CALL(*mock_stream_, CaptureFrame()).WillOnce([]() {
    return CreateFrame(kDefaultSize);
  });
  EXPECT_CALL(callback_, OnFrameCaptureStart());
  EXPECT_CALL(callback_,
              OnCaptureResult(webrtc::DesktopCapturer::Result::SUCCESS, _))
      .WillOnce([](webrtc::DesktopCapturer::Result,
                   std::unique_ptr<webrtc::DesktopFrame> frame) {
        ASSERT_NE(frame, nullptr);
        EXPECT_TRUE(frame->size().equals(kDefaultSize));
        EXPECT_TRUE(frame->updated_region().is_empty());
      });
  task_environment_.FastForwardBy(base::Seconds(1));
}

TEST_F(PipewireCaptureStreamTest, RecaptureFiltersCachedBounceFrame) {
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce);
  StartCaptureWithCallback();
  ConsumeInitialDirtyFrame();

  TriggerBounce(30);
  ConfirmBounce(30);

  // SetUseDamageRegion() triggers RecaptureLatestFrameAsDirty(). If the cached
  // frame is still bounce-sized, it must be converted to ERROR_TEMPORARY.
  EXPECT_CALL(*mock_stream_, SetUseDamageRegion(false));
  EXPECT_CALL(*mock_stream_, CaptureFrame()).WillOnce([]() {
    return CreateFrame(kBouncedSize);
  });
  EXPECT_CALL(callback_, OnFrameCaptureStart());
  EXPECT_CALL(callback_,
              OnCaptureResult(webrtc::DesktopCapturer::Result::ERROR_TEMPORARY,
                              testing::IsNull()));
  stream_->SetUseDamageRegion(false);
  testing::Mock::VerifyAndClearExpectations(mock_stream_);
  testing::Mock::VerifyAndClearExpectations(&callback_);

  // Next delivered frame must be marked fully dirty.
  EmitAndExpectFrame(
      CreateFrame(kDefaultSize, webrtc::DesktopRect::MakeXYWH(2, 2, 8, 8)),
      webrtc::DesktopRect::MakeSize(kDefaultSize));
}

TEST_F(PipewireCaptureStreamTest, SetPipeWireStreamResetsBounceState) {
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce);
  StartCaptureWithCallback();

  TriggerBounce(30);

  // Rebinding to a new PipeWire stream must cancel the pending fallback timer,
  // clear the bounce filter immediately (before StopStream()), and clear prior
  // compositor mode state.
  constexpr std::uint32_t kNewNodeId = 99;
  stream_->SetPipeWireStream(kNewNodeId, kDefaultSize, "new-mapping",
                             webrtc::kInvalidPipeWireFd);
  EXPECT_CALL(*mock_stream_, UpdateScreenCastStreamResolution(_, _)).Times(0);
  task_environment_.FastForwardBy(base::Milliseconds(600));
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  EmitAndExpectFrame(CreateFrame(kBouncedSize));

  StopStream();
  ExpectStartStream(kDefaultSize, /*result=*/true, kNewNodeId);
  stream_->StartVideoCapture();
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  // The rebound stream starts at the target size with no bounce filter active.
  EmitAndExpectFrame(CreateFrame(kBouncedSize));
}

TEST_F(PipewireCaptureStreamTest, DroppingBounceFrameRearmsIdleFrameTimer) {
  CreateStream(PipewireCaptureStream::FrameRateUpdateMode::kResolutionBounce);
  StartCaptureWithCallback();
  ConsumeInitialDirtyFrame();

  TriggerBounce(30);
  ConfirmBounce(30);

  // Begin capturing a bounce frame just before the idle timer fires so
  // OnIdleFrameTimer() returns early while `is_capturing_frame_` is true.
  task_environment_.FastForwardBy(base::Milliseconds(950));
  EXPECT_CALL(callback_, OnFrameCaptureStart());
  proxy_callback_->OnFrameCaptureStart();
  FlushPostedTasks();
  testing::Mock::VerifyAndClearExpectations(&callback_);

  EXPECT_CALL(*mock_stream_, CaptureFrame()).Times(0);
  task_environment_.FastForwardBy(base::Milliseconds(50));
  testing::Mock::VerifyAndClearExpectations(mock_stream_);

  // Dropping the bounce frame must re-arm `idle_frame_timer_` for another 1 s.
  EXPECT_CALL(callback_,
              OnCaptureResult(webrtc::DesktopCapturer::Result::ERROR_TEMPORARY,
                              testing::IsNull()));
  proxy_callback_->OnCaptureResult(webrtc::DesktopCapturer::Result::SUCCESS,
                                   CreateFrame(kBouncedSize));
  FlushPostedTasks();
  testing::Mock::VerifyAndClearExpectations(&callback_);

  // 1 s later, the re-armed idle timer fires and delivers a fully dirty frame
  // (recovering the damage discarded with the dropped bounce frame).
  EXPECT_CALL(*mock_stream_, CaptureFrame()).WillOnce([]() {
    return CreateFrame(kDefaultSize);
  });
  EXPECT_CALL(callback_, OnFrameCaptureStart());
  EXPECT_CALL(callback_,
              OnCaptureResult(webrtc::DesktopCapturer::Result::SUCCESS, _))
      .WillOnce([](webrtc::DesktopCapturer::Result,
                   std::unique_ptr<webrtc::DesktopFrame> frame) {
        ASSERT_NE(frame, nullptr);
        EXPECT_TRUE(frame->size().equals(kDefaultSize));
        EXPECT_TRUE(frame->updated_region().Equals(webrtc::DesktopRegion(
            webrtc::DesktopRect::MakeSize(kDefaultSize))));
      });
  task_environment_.FastForwardBy(base::Seconds(1));
}

}  // namespace
}  // namespace remoting
