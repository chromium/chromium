// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/linux/pipewire_capture_stream.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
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
      const webrtc::DesktopSize& initial_resolution = kDefaultSize) {
    auto mock_stream =
        std::make_unique<testing::StrictMock<MockScreenCastStream>>();
    mock_stream_ = mock_stream.get();
    EXPECT_CALL(*mock_stream_, SetObserver(_))
        .WillOnce([this](webrtc::SharedScreenCastStream::Observer* observer) {
          proxy_observer_ = observer;
        });
    stream_ = PipewireCaptureStream::CreateForTesting(std::move(mock_stream));
    stream_->SetPipeWireStream(kTestNodeId, initial_resolution, kTestMappingId,
                               webrtc::kInvalidPipeWireFd);
    testing::Mock::VerifyAndClearExpectations(mock_stream_);
  }

  void StartCaptureWithCallback() {
    EXPECT_CALL(*mock_stream_, CaptureFrame()).WillOnce(Return(nullptr));
    EXPECT_CALL(callback_, OnFrameCaptureStart());
    EXPECT_CALL(
        callback_,
        OnCaptureResult(webrtc::DesktopCapturer::Result::ERROR_TEMPORARY, _));
    stream_->SetCallback(callback_.GetWeakPtr());
    testing::Mock::VerifyAndClearExpectations(mock_stream_);
    testing::Mock::VerifyAndClearExpectations(&callback_);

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

  stream_->SetCallback(nullptr);
  // Emit an unpaired OnFrameCaptureStart() while callback is null. If the
  // proxy failed to stop forwarding callbacks, `is_capturing_frame_` would
  // become true and suppress recapture when a callback is re-attached.
  proxy_callback_->OnFrameCaptureStart();
  FlushPostedTasks();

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

}  // namespace
}  // namespace remoting
