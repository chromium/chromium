// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/mediacapturefromelement/canvas_capture_handler.h"

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/test/gmock_callback_support.h"
#include "base/time/time.h"
#include "media/base/limits.h"
#include "media/base/video_frame_converter.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/scheduler/test/renderer_scheduler_test_support.h"
#include "third_party/blink/public/web/web_heap.h"
#include "third_party/blink/renderer/modules/mediacapturefromelement/auto_canvas_draw_listener.h"
#include "third_party/blink/renderer/modules/mediacapturefromelement/timed_canvas_draw_listener.h"
#include "third_party/blink/renderer/modules/mediastream/media_stream_video_capturer_source.h"
#include "third_party/blink/renderer/platform/graphics/static_bitmap_image_to_video_frame_copier.h"
#include "third_party/blink/renderer/platform/graphics/unaccelerated_static_bitmap_image.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_component.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_source.h"
#include "third_party/blink/renderer/platform/testing/io_task_runner_testing_platform_support.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/video_capture/video_capturer_source.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkImage.h"
#include "third_party/skia/include/core/SkImageInfo.h"
#include "third_party/skia/include/core/SkRefCnt.h"
#include "ui/gfx/geometry/size.h"

using base::test::RunOnceClosure;
using ::testing::_;
using ::testing::InSequence;
using ::testing::Mock;
using ::testing::SaveArg;
using ::testing::Test;
using ::testing::TestWithParam;

namespace blink {

namespace {

static const int kTestCanvasCaptureWidth = 320;
static const int kTestCanvasCaptureHeight = 240;
static const double kTestCanvasCaptureFramesPerSecond = 55.5;

static const int kTestCanvasCaptureFrameEvenSize = 2;
static const int kTestCanvasCaptureFrameOddSize = 3;
static const int kTestCanvasCaptureFrameColorErrorTolerance = 2;
static const int kTestAlphaValue = 175;

}  // namespace

class CanvasCaptureHandlerTest
    : public TestWithParam<testing::tuple<bool, int, int>> {
 public:
  CanvasCaptureHandlerTest() = default;

  CanvasCaptureHandlerTest(const CanvasCaptureHandlerTest&) = delete;
  CanvasCaptureHandlerTest& operator=(const CanvasCaptureHandlerTest&) = delete;

  void SetUp() override {
    MediaStreamComponent* component = nullptr;
    copier_ = std::make_unique<StaticBitmapImageToVideoFrameCopier>(
        /*allow_accelerated_frame_pool=*/false);
    canvas_capture_handler_ = CanvasCaptureHandler::CreateCanvasCaptureHandler(
        /*LocalFrame =*/nullptr,
        gfx::Size(kTestCanvasCaptureWidth, kTestCanvasCaptureHeight),
        kTestCanvasCaptureFramesPerSecond,
        scheduler::GetSingleThreadTaskRunnerForTesting(),
        scheduler::GetSingleThreadTaskRunnerForTesting(), &component);
    component_ = component;
  }

  void TearDown() override {
    component_ = nullptr;
    blink::WebHeap::CollectAllGarbageForTesting();
    canvas_capture_handler_.reset();

    // Let the message loop run to finish destroying the capturer.
    base::RunLoop().RunUntilIdle();
  }

  // Necessary callbacks and MOCK_METHODS for VideoCapturerSource.
  MOCK_METHOD2(DoOnDeliverFrame,
               void(scoped_refptr<media::VideoFrame>, base::TimeTicks));
  void OnDeliverFrame(
      scoped_refptr<media::VideoFrame> video_frame,
      base::TimeTicks estimated_capture_time) {
    DoOnDeliverFrame(std::move(video_frame), estimated_capture_time);
  }

  MOCK_METHOD1(DoOnRunning, void(bool));
  void OnRunning(blink::VideoCaptureRunState run_state) {
    bool state =
        (run_state == blink::VideoCaptureRunState::kRunning) ? true : false;
    DoOnRunning(state);
  }

  // Verify returned frames.
  static scoped_refptr<StaticBitmapImage> GenerateTestImage(bool opaque,
                                                            int width,
                                                            int height) {
    SkImageInfo info = SkImageInfo::MakeN32(
        width, height, opaque ? kOpaque_SkAlphaType : kPremul_SkAlphaType,
        SkColorSpace::MakeSRGB());
    SkBitmap testBitmap;
    testBitmap.allocPixels(info);
    testBitmap.eraseARGB(opaque ? 255 : kTestAlphaValue, 30, 60, 200);
    return UnacceleratedStaticBitmapImage::Create(
        SkImages::RasterFromBitmap(testBitmap));
  }

  void OnVerifyDeliveredFrame(
      bool opaque,
      int expected_width,
      int expected_height,
      scoped_refptr<media::VideoFrame> video_frame,
      base::TimeTicks estimated_capture_time) {
    if (video_frame->format() != media::PIXEL_FORMAT_I420 &&
        video_frame->format() != media::PIXEL_FORMAT_I420A) {
      auto size = video_frame->visible_rect().size();
      auto converted_format =
          opaque ? media::PIXEL_FORMAT_I420 : media::PIXEL_FORMAT_I420A;
      auto i420_frame = media::VideoFrame::CreateFrame(
          converted_format, size, gfx::Rect(size), size,
          video_frame->timestamp());
      auto status = converter_.ConvertAndScale(*video_frame, *i420_frame);
      EXPECT_TRUE(status.is_ok());
      video_frame = i420_frame;
    }

    if (opaque)
      EXPECT_EQ(media::PIXEL_FORMAT_I420, video_frame->format());
    else
      EXPECT_EQ(media::PIXEL_FORMAT_I420A, video_frame->format());

    const gfx::Size& size = video_frame->visible_rect().size();
    EXPECT_EQ(expected_width, size.width());
    EXPECT_EQ(expected_height, size.height());

    // Verify BT.709 full range for RGB -> YUV conversion.
    const uint8_t* y_plane =
        video_frame->visible_data(media::VideoFrame::Plane::kY);
    EXPECT_NEAR(64, y_plane[0], kTestCanvasCaptureFrameColorErrorTolerance);
    const uint8_t* u_plane =
        video_frame->visible_data(media::VideoFrame::Plane::kU);
    EXPECT_NEAR(201, u_plane[0], kTestCanvasCaptureFrameColorErrorTolerance);
    const uint8_t* v_plane =
        video_frame->visible_data(media::VideoFrame::Plane::kV);
    EXPECT_NEAR(106, v_plane[0], kTestCanvasCaptureFrameColorErrorTolerance);
    if (!opaque) {
      const uint8_t* a_plane =
          video_frame->visible_data(media::VideoFrame::Plane::kA);
      EXPECT_EQ(kTestAlphaValue, a_plane[0]);
    }
  }

  test::TaskEnvironment task_environment_;
  Persistent<MediaStreamComponent> component_;
  std::unique_ptr<StaticBitmapImageToVideoFrameCopier> copier_;
  // The Class under test. Needs to be scoped_ptr to force its destruction.
  std::unique_ptr<CanvasCaptureHandler> canvas_capture_handler_;
  media::VideoFrameConverter converter_;

 protected:
  VideoCapturerSource* GetVideoCapturerSource(
      blink::MediaStreamVideoCapturerSource* ms_source) {
    return ms_source->GetSourceForTesting();
  }

  ScopedTestingPlatformSupport<IOTaskRunnerTestingPlatformSupport> platform_;
};

// Checks that the initialization-destruction sequence works fine.
TEST_F(CanvasCaptureHandlerTest, ConstructAndDestruct) {
  EXPECT_TRUE(canvas_capture_handler_->NeedsNewFrame());
  base::RunLoop().RunUntilIdle();
}

// Checks that the destruction sequence works fine.
TEST_F(CanvasCaptureHandlerTest, DestructTrack) {
  EXPECT_TRUE(canvas_capture_handler_->NeedsNewFrame());
  component_ = nullptr;
  base::RunLoop().RunUntilIdle();
}

// Checks that the destruction sequence works fine.
TEST_F(CanvasCaptureHandlerTest, DestructHandler) {
  EXPECT_TRUE(canvas_capture_handler_->NeedsNewFrame());
  canvas_capture_handler_.reset();
  base::RunLoop().RunUntilIdle();
}

// Checks that VideoCapturerSource call sequence works fine.
TEST_P(CanvasCaptureHandlerTest, GetFormatsStartAndStop) {
  InSequence s;
  MediaStreamSource* const media_stream_source = component_->Source();
  EXPECT_TRUE(media_stream_source);
  blink::MediaStreamVideoCapturerSource* const ms_source =
      static_cast<blink::MediaStreamVideoCapturerSource*>(
          media_stream_source->GetPlatformSource());
  EXPECT_TRUE(ms_source);
  VideoCapturerSource* source = GetVideoCapturerSource(ms_source);
  EXPECT_TRUE(source);

  media::VideoCaptureFormats formats = source->GetPreferredFormats();
  ASSERT_EQ(2u, formats.size());
  EXPECT_EQ(kTestCanvasCaptureWidth, formats[0].frame_size.width());
  EXPECT_EQ(kTestCanvasCaptureHeight, formats[0].frame_size.height());
  media::VideoCaptureParams params;
  params.requested_format = formats[0];

  base::RunLoop run_loop;
  base::RepeatingClosure quit_closure = run_loop.QuitClosure();
  EXPECT_CALL(*this, DoOnRunning(true)).Times(1);
  EXPECT_CALL(*this, DoOnDeliverFrame(_, _))
      .Times(1)
      .WillOnce(RunOnceClosure(std::move(quit_closure)));

  VideoCaptureCallbacks video_capture_callbacks;
  video_capture_callbacks.deliver_frame_cb = base::BindRepeating(
      &CanvasCaptureHandlerTest::OnDeliverFrame, base::Unretained(this));
  video_capture_callbacks.frame_dropped_cb = base::DoNothing();
  video_capture_callbacks.capture_version_cb = base::DoNothing();
  source->StartCapture(params, std::move(video_capture_callbacks),
                       base::BindRepeating(&CanvasCaptureHandlerTest::OnRunning,
                                           base::Unretained(this)));
  copier_->Convert(GenerateTestImage(testing::get<0>(GetParam()),
                                     testing::get<1>(GetParam()),
                                     testing::get<2>(GetParam())),
                   canvas_capture_handler_->CanDiscardAlpha(),
                   /*context_provider=*/nullptr,
                   canvas_capture_handler_->GetNewFrameCallback());
  run_loop.Run();

  source->StopCapture();
}

// Verifies that SkImage is processed and produces VideoFrame as expected.
// TODO(crbug.com/582405819): Re-enable on MSan once libyuv rolls past the
// AVX-512 MSan fixes.
#if defined(MEMORY_SANITIZER)
#define MAYBE_VerifyFrame DISABLED_VerifyFrame
#else
#define MAYBE_VerifyFrame VerifyFrame
#endif
TEST_P(CanvasCaptureHandlerTest, MAYBE_VerifyFrame) {
  const bool opaque_frame = testing::get<0>(GetParam());
  const bool width = testing::get<1>(GetParam());
  const bool height = testing::get<1>(GetParam());
  InSequence s;
  VideoCapturerSource* const source = GetVideoCapturerSource(
      static_cast<blink::MediaStreamVideoCapturerSource*>(
          component_->Source()->GetPlatformSource()));
  EXPECT_TRUE(source);

  base::RunLoop run_loop;
  EXPECT_CALL(*this, DoOnRunning(true)).Times(1);
  media::VideoCaptureParams params;
  VideoCaptureCallbacks video_capture_callbacks;
  video_capture_callbacks.deliver_frame_cb =
      base::BindRepeating(&CanvasCaptureHandlerTest::OnVerifyDeliveredFrame,
                          base::Unretained(this), opaque_frame, width, height);
  video_capture_callbacks.frame_dropped_cb = base::DoNothing();
  video_capture_callbacks.capture_version_cb = base::DoNothing();
  source->StartCapture(params, std::move(video_capture_callbacks),
                       base::BindRepeating(&CanvasCaptureHandlerTest::OnRunning,
                                           base::Unretained(this)));
  copier_->Convert(GenerateTestImage(opaque_frame, width, height),
                   canvas_capture_handler_->CanDiscardAlpha(),
                   /*context_provider=*/nullptr,
                   canvas_capture_handler_->GetNewFrameCallback());
  run_loop.RunUntilIdle();
}

// Verifies that SkImage is processed and produces VideoFrame as expected.
TEST_F(CanvasCaptureHandlerTest, DropAlphaDeliversOpaqueFrame) {
  const int width = 2;
  const int height = 2;
  InSequence s;
  VideoCapturerSource* const source = GetVideoCapturerSource(
      static_cast<blink::MediaStreamVideoCapturerSource*>(
          component_->Source()->GetPlatformSource()));
  EXPECT_TRUE(source);

  base::RunLoop run_loop;
  EXPECT_CALL(*this, DoOnRunning(true)).Times(1);
  media::VideoCaptureParams params;
  source->SetCanDiscardAlpha(true);
  VideoCaptureCallbacks video_capture_callbacks;
  video_capture_callbacks.deliver_frame_cb = base::BindRepeating(
      &CanvasCaptureHandlerTest::OnVerifyDeliveredFrame, base::Unretained(this),
      /*opaque_frame=*/true, width, height);
  video_capture_callbacks.frame_dropped_cb = base::DoNothing();
  video_capture_callbacks.capture_version_cb = base::DoNothing();
  source->StartCapture(params, std::move(video_capture_callbacks),
                       base::BindRepeating(&CanvasCaptureHandlerTest::OnRunning,
                                           base::Unretained(this)));
  copier_->Convert(GenerateTestImage(/*opaque=*/false, width, height),
                   canvas_capture_handler_->CanDiscardAlpha(),
                   /*context_provider=*/nullptr,
                   canvas_capture_handler_->GetNewFrameCallback());
  run_loop.RunUntilIdle();
}

// Checks that needsNewFrame() works as expected.
TEST_F(CanvasCaptureHandlerTest, CheckNeedsNewFrame) {
  InSequence s;
  VideoCapturerSource* source = GetVideoCapturerSource(
      static_cast<blink::MediaStreamVideoCapturerSource*>(
          component_->Source()->GetPlatformSource()));
  EXPECT_TRUE(source);
  EXPECT_TRUE(canvas_capture_handler_->NeedsNewFrame());
  source->StopCapture();
  EXPECT_FALSE(canvas_capture_handler_->NeedsNewFrame());
}

class AutoCanvasDrawListenerRateLimitingTest : public Test {
 public:
  AutoCanvasDrawListenerRateLimitingTest()
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

 protected:
  void SetUp() override {
    MediaStreamComponent* component = nullptr;
    canvas_capture_handler_ = CanvasCaptureHandler::CreateCanvasCaptureHandler(
        /*LocalFrame =*/nullptr,
        gfx::Size(kTestCanvasCaptureWidth, kTestCanvasCaptureHeight),
        kTestCanvasCaptureFramesPerSecond,
        scheduler::GetSingleThreadTaskRunnerForTesting(),
        scheduler::GetSingleThreadTaskRunnerForTesting(), &component);
    component_ = component;
  }

  void TearDown() override {
    component_ = nullptr;
    blink::WebHeap::CollectAllGarbageForTesting();
    canvas_capture_handler_.reset();
    task_environment_.FastForwardUntilNoTasksRemain();
  }

  test::TaskEnvironment task_environment_;
  Persistent<MediaStreamComponent> component_;
  std::unique_ptr<CanvasCaptureHandler> canvas_capture_handler_;
  ScopedTestingPlatformSupport<IOTaskRunnerTestingPlatformSupport> platform_;
};

TEST_F(AutoCanvasDrawListenerRateLimitingTest, RateLimiting) {
  MediaStreamSource* const media_stream_source = component_->Source();
  blink::MediaStreamVideoCapturerSource* const ms_source =
      static_cast<blink::MediaStreamVideoCapturerSource*>(
          media_stream_source->GetPlatformSource());
  VideoCapturerSource* source = ms_source->GetSourceForTesting();

  media::VideoCaptureFormats formats = source->GetPreferredFormats();
  media::VideoCaptureParams params;
  params.requested_format = formats[0];

  VideoCaptureCallbacks video_capture_callbacks;
  video_capture_callbacks.deliver_frame_cb = base::DoNothing();
  video_capture_callbacks.frame_dropped_cb = base::DoNothing();
  video_capture_callbacks.capture_version_cb = base::DoNothing();

  source->StartCapture(params, std::move(video_capture_callbacks),
                       base::DoNothing());

  auto* listener = MakeGarbageCollected<AutoCanvasDrawListener>(
      std::move(canvas_capture_handler_));

  // First check, should need new frame.
  EXPECT_TRUE(listener->NeedsNewFrame());

  // Get callback, this should update last_frame_time_ to current mock time (0).
  listener->GetNewFrameCallback();

  // Immediate second check should fail because min interval has not passed.
  EXPECT_FALSE(listener->NeedsNewFrame());

  base::TimeDelta interval =
      base::Seconds(1.0 / media::limits::kMaxFramesPerSecond);

  // Fast forward half interval, still should not need new frame.
  task_environment_.FastForwardBy(interval / 2);
  EXPECT_FALSE(listener->NeedsNewFrame());

  // Fast forward another half interval (total 1 interval), now it should need
  // new frame.
  task_environment_.FastForwardBy(interval / 2);
  EXPECT_TRUE(listener->NeedsNewFrame());

  // Get callback again, updates last_frame_time_.
  listener->GetNewFrameCallback();
  EXPECT_FALSE(listener->NeedsNewFrame());

  // Fast forward 1 interval, should need new frame again.
  task_environment_.FastForwardBy(interval);
  EXPECT_TRUE(listener->NeedsNewFrame());

  source->StopCapture();
}

using TimedCanvasDrawListenerTest = AutoCanvasDrawListenerRateLimitingTest;

TEST_F(TimedCanvasDrawListenerTest, PostsNoTasks) {
  task_environment_.FastForwardUntilNoTasksRemain();

  // CanvasCaptureMediaStream-creation.html passes this rate. A repeating timer
  // would fire every 15 us.
  auto* listener = MakeGarbageCollected<TimedCanvasDrawListener>(
      std::move(canvas_capture_handler_), 65438);
  EXPECT_EQ(task_environment_.GetPendingMainThreadTaskCount(), 0u);
  ASSERT_TRUE(listener->NeedsNewFrame());

  listener->GetNewFrameCallback();
  EXPECT_EQ(task_environment_.GetPendingMainThreadTaskCount(), 0u);
}

TEST_F(TimedCanvasDrawListenerTest, PacesOnCreationGrid) {
  auto* listener = MakeGarbageCollected<TimedCanvasDrawListener>(
      std::move(canvas_capture_handler_), 30);

  // Capture a first draw at 5 ms; the next tick stays anchored at 33.3 ms.
  task_environment_.FastForwardBy(base::Milliseconds(5));
  ASSERT_TRUE(listener->NeedsNewFrame());
  listener->GetNewFrameCallback();

  task_environment_.FastForwardBy(base::Milliseconds(20));
  EXPECT_FALSE(listener->NeedsNewFrame());

  // A slightly late draw at 36 ms still anchors the next tick to 66.7 ms, so a
  // draw 31 ms later (at 67 ms) is captured on cadence.
  task_environment_.FastForwardBy(base::Milliseconds(11));
  ASSERT_TRUE(listener->NeedsNewFrame());
  listener->GetNewFrameCallback();

  task_environment_.FastForwardBy(base::Milliseconds(31));
  EXPECT_TRUE(listener->NeedsNewFrame());
}

TEST_F(TimedCanvasDrawListenerTest, SkipsMissedTicksAfterLongGap) {
  auto* listener = MakeGarbageCollected<TimedCanvasDrawListener>(
      std::move(canvas_capture_handler_), 10);

  ASSERT_TRUE(listener->NeedsNewFrame());
  listener->GetNewFrameCallback();

  // A long gap without draws, such as a system suspend where TimeTicks keeps
  // advancing, captures a single frame afterwards.
  task_environment_.FastForwardBy(base::Hours(8) + base::Milliseconds(30));
  ASSERT_TRUE(listener->NeedsNewFrame());
  listener->GetNewFrameCallback();

  // The next tick is still on the creation grid, 70 ms later.
  task_environment_.FastForwardBy(base::Milliseconds(70) -
                                  base::Microseconds(1));
  EXPECT_FALSE(listener->NeedsNewFrame());
  task_environment_.FastForwardBy(base::Microseconds(1));
  EXPECT_TRUE(listener->NeedsNewFrame());
}

TEST_F(TimedCanvasDrawListenerTest, RequestFrameCapturesMidInterval) {
  auto* listener = MakeGarbageCollected<TimedCanvasDrawListener>(
      std::move(canvas_capture_handler_), 30);

  ASSERT_TRUE(listener->NeedsNewFrame());
  listener->GetNewFrameCallback();

  const base::TimeDelta min_interval =
      base::Hertz(media::limits::kMaxFramesPerSecond);
  task_environment_.FastForwardBy(min_interval);
  EXPECT_FALSE(listener->NeedsNewFrame());

  listener->RequestFrame();
  ASSERT_TRUE(listener->NeedsNewFrame());
  listener->GetNewFrameCallback();

  // The explicit requestFrame() does not shift the regular 30 fps tick.
  task_environment_.FastForwardBy(base::Hertz(30) - min_interval -
                                  base::Microseconds(1));
  EXPECT_FALSE(listener->NeedsNewFrame());
  task_environment_.FastForwardBy(base::Microseconds(1));
  EXPECT_TRUE(listener->NeedsNewFrame());
}

TEST_F(TimedCanvasDrawListenerTest, HandlesTinyFrameRate) {
  // Tiny positive rates saturate base::Hertz() to TimeDelta::Max().
  auto* listener = MakeGarbageCollected<TimedCanvasDrawListener>(
      std::move(canvas_capture_handler_), 1e-20);

  ASSERT_TRUE(listener->NeedsNewFrame());
  listener->GetNewFrameCallback();

  task_environment_.FastForwardBy(base::Days(1));
  EXPECT_FALSE(listener->NeedsNewFrame());

  listener->RequestFrame();
  EXPECT_TRUE(listener->NeedsNewFrame());
}

INSTANTIATE_TEST_SUITE_P(
    All,
    CanvasCaptureHandlerTest,
    ::testing::Combine(::testing::Bool(),
                       ::testing::Values(kTestCanvasCaptureFrameEvenSize,
                                         kTestCanvasCaptureFrameOddSize),
                       ::testing::Values(kTestCanvasCaptureFrameEvenSize,
                                         kTestCanvasCaptureFrameOddSize)));

}  // namespace blink
