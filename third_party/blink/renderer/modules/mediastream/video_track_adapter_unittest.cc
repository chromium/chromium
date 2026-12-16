// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/mediastream/video_track_adapter.h"

#include <limits>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/numerics/ranges.h"
#include "base/run_loop.h"
#include "base/synchronization/waitable_event.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/threading/thread.h"
#include "base/time/time.h"
#include "gpu/command_buffer/client/test_shared_image_interface.h"
#include "media/base/limits.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/web/web_heap.h"
#include "third_party/blink/renderer/modules/mediastream/mock_encoded_video_frame.h"
#include "third_party/blink/renderer/modules/mediastream/mock_media_stream_video_source.h"
#include "third_party/blink/renderer/modules/mediastream/video_track_adapter_settings.h"
#include "third_party/blink/renderer/platform/scheduler/public/post_cross_thread_task.h"
#include "third_party/blink/renderer/platform/testing/io_task_runner_testing_platform_support.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/video_frame_utils.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/webrtc_overrides/low_precision_timer.h"
#include "third_party/webrtc_overrides/metronome_source.h"

namespace blink {

using ::testing::_;
using ::testing::AnyNumber;
using ::testing::NiceMock;
using ::testing::Pointee;
using ::testing::Property;

// Most VideoTrackAdapter functionality is tested in MediaStreamVideoSourceTest.
// These tests focus on the computation of cropped frame sizes in edge cases
// that cannot be easily reproduced by a mocked video source, such as tests
// involving frames of zero size.
// Such frames can be produced by sources in the wild (e.g., element capture).

// Test that cropped sizes with zero-area input frames are correctly computed.
// Aspect ratio limits should be ignored.
TEST(VideoTrackAdapterTest, ZeroInputArea) {
  test::TaskEnvironment task_environment;
  const int kMaxWidth = 640;
  const int kMaxHeight = 480;
  const int kSmallDimension = 300;
  const int kLargeDimension = 1000;
  static_assert(kSmallDimension < kMaxWidth && kSmallDimension < kMaxHeight,
                "kSmallDimension must be less than kMaxWidth and kMaxHeight");
  static_assert(
      kLargeDimension > kMaxWidth && kLargeDimension > kMaxHeight,
      "kLargeDimension must be greater than kMaxWidth and kMaxHeight");
  const VideoTrackAdapterSettings kVideoTrackAdapterSettings(
      gfx::Size(kMaxWidth, kMaxHeight), 0.1 /* min_aspect_ratio */,
      2.0 /* max_aspect_ratio */, 0.0 /* max_frame_rate */);
  const bool kIsRotatedValues[] = {true, false};

  for (bool is_rotated : kIsRotatedValues) {
    gfx::Size desired_size;

    VideoTrackAdapter::CalculateDesiredSize(
        is_rotated, gfx::Size(0, 0), kVideoTrackAdapterSettings, &desired_size);
    EXPECT_EQ(desired_size.width(), 0);
    EXPECT_EQ(desired_size.height(), 0);

    // Zero width.
    VideoTrackAdapter::CalculateDesiredSize(
        is_rotated, gfx::Size(0, kSmallDimension), kVideoTrackAdapterSettings,
        &desired_size);
    EXPECT_EQ(desired_size.width(), 0);
    EXPECT_EQ(desired_size.height(), kSmallDimension);

    // Zero height.
    VideoTrackAdapter::CalculateDesiredSize(
        is_rotated, gfx::Size(kSmallDimension, 0), kVideoTrackAdapterSettings,
        &desired_size);
    EXPECT_EQ(desired_size.width(), kSmallDimension);
    EXPECT_EQ(desired_size.height(), 0);

    // Requires "cropping" of height.
    VideoTrackAdapter::CalculateDesiredSize(
        is_rotated, gfx::Size(0, kLargeDimension), kVideoTrackAdapterSettings,
        &desired_size);
    EXPECT_EQ(desired_size.width(), 0);
    EXPECT_EQ(desired_size.height(), is_rotated ? kMaxWidth : kMaxHeight);

    // Requires "cropping" of width.
    VideoTrackAdapter::CalculateDesiredSize(
        is_rotated, gfx::Size(kLargeDimension, 0), kVideoTrackAdapterSettings,
        &desired_size);
    EXPECT_EQ(desired_size.width(), is_rotated ? kMaxHeight : kMaxWidth);
    EXPECT_EQ(desired_size.height(), 0);
  }
}

// Test that zero-size cropped areas are correctly computed. Aspect ratio
// limits should be ignored.
TEST(VideoTrackAdapterTest, ZeroOutputArea) {
  test::TaskEnvironment task_environment;
  const double kMinAspectRatio = 0.1;
  const double kMaxAspectRatio = 2.0;
  const int kInputWidth = 640;
  const int kInputHeight = 480;
  const int kSmallMaxDimension = 300;
  const int kLargeMaxDimension = 1000;
  static_assert(
      kSmallMaxDimension < kInputWidth && kSmallMaxDimension < kInputHeight,
      "kSmallMaxDimension must be less than kInputWidth and kInputHeight");
  static_assert(
      kLargeMaxDimension > kInputWidth && kLargeMaxDimension > kInputHeight,
      "kLargeMaxDimension must be greater than kInputWidth and kInputHeight");

  gfx::Size desired_size;

  VideoTrackAdapter::CalculateDesiredSize(
      false /* is_rotated */, gfx::Size(kInputWidth, kInputHeight),
      VideoTrackAdapterSettings(gfx::Size(0, 0), kMinAspectRatio,
                                kMaxAspectRatio, 0.0 /* max_frame_rate */),
      &desired_size);
  EXPECT_EQ(desired_size.width(), 0);
  EXPECT_EQ(desired_size.height(), 0);

  // Width is cropped to zero.
  VideoTrackAdapter::CalculateDesiredSize(
      false /* is_rotated */, gfx::Size(kInputWidth, kInputHeight),
      VideoTrackAdapterSettings(gfx::Size(0, kLargeMaxDimension), 0.0,
                                HUGE_VAL,  // kMinAspectRatio, kMaxAspectRatio,
                                0.0 /* max_frame_rate */),
      &desired_size);
  EXPECT_EQ(desired_size.width(), 0);
  EXPECT_EQ(desired_size.height(), kInputHeight);

  // Requires "cropping" of width and height.
  VideoTrackAdapter::CalculateDesiredSize(
      false /* is_rotated */, gfx::Size(kInputWidth, kInputHeight),
      VideoTrackAdapterSettings(gfx::Size(0, kSmallMaxDimension),
                                kMinAspectRatio, kMaxAspectRatio,
                                0.0 /* max_frame_rate */),
      &desired_size);
  EXPECT_EQ(desired_size.width(), 0);
  EXPECT_EQ(desired_size.height(), kSmallMaxDimension);

  // Height is cropped to zero.
  VideoTrackAdapter::CalculateDesiredSize(
      false /* is_rotated */, gfx::Size(kInputWidth, kInputHeight),
      VideoTrackAdapterSettings(gfx::Size(kLargeMaxDimension, 0),
                                kMinAspectRatio, kMaxAspectRatio,
                                0.0 /* max_frame_rate */),
      &desired_size);
  EXPECT_EQ(desired_size.width(), kInputWidth);
  EXPECT_EQ(desired_size.height(), 0);

  // Requires "cropping" of width and height.
  VideoTrackAdapter::CalculateDesiredSize(
      false /* is_rotated */, gfx::Size(kInputWidth, kInputHeight),
      VideoTrackAdapterSettings(
          gfx::Size(kSmallMaxDimension /* max_width */, 0 /* max_height */),
          kMinAspectRatio, kMaxAspectRatio, 0.0 /* max_frame_rate */),
      &desired_size);
  EXPECT_EQ(desired_size.width(), kSmallMaxDimension);
  EXPECT_EQ(desired_size.height(), 0);
}

// Test that large frames are handled correctly.
TEST(VideoTrackAdapterTest, LargeFrames) {
  test::TaskEnvironment task_environment;
  const int kInputWidth = std::numeric_limits<int>::max();
  const int kInputHeight = std::numeric_limits<int>::max();
  const int kMaxWidth = std::numeric_limits<int>::max();
  const int kMaxHeight = std::numeric_limits<int>::max();

  gfx::Size desired_size;

  // If a target size is provided in VideoTrackAdapterSettings, rescaling is
  // allowed and frames must be clamped to the maximum allowed size, even if the
  // target exceeds the system maximum.
  bool success = VideoTrackAdapter::CalculateDesiredSize(
      false /* is_rotated */, gfx::Size(kInputWidth, kInputHeight),
      VideoTrackAdapterSettings(gfx::Size(kMaxWidth, kMaxHeight),
                                0.0 /* max_frame_rate */),
      &desired_size);
  EXPECT_TRUE(success);
  EXPECT_EQ(desired_size.width(), media::limits::kMaxDimension);
  EXPECT_EQ(desired_size.height(), media::limits::kMaxDimension);

  // If no target size is provided in VideoTrackAdapterSettings, rescaling is
  // disabled and |desired_size| is left unmodified.
  desired_size.set_width(0);
  desired_size.set_height(0);
  success = VideoTrackAdapter::CalculateDesiredSize(
      false /* is_rotated */, gfx::Size(kInputWidth, kInputHeight),
      VideoTrackAdapterSettings(), &desired_size);
  EXPECT_FALSE(success);
  EXPECT_EQ(desired_size.width(), 0);
  EXPECT_EQ(desired_size.height(), 0);
}

// Test that regular frames are not rescaled if settings do not specify a target
// resolution.
TEST(VideoTrackAdapterTest, NoRescaling) {
  test::TaskEnvironment task_environment;
  const int kInputWidth = 640;
  const int kInputHeight = 480;

  // No target size,
  gfx::Size desired_size;
  bool success = VideoTrackAdapter::CalculateDesiredSize(
      false /* is_rotated */, gfx::Size(kInputWidth, kInputHeight),
      VideoTrackAdapterSettings(), &desired_size);
  EXPECT_TRUE(success);
  EXPECT_EQ(desired_size.width(), kInputWidth);
  EXPECT_EQ(desired_size.height(), kInputHeight);
}

class VideoTrackAdapterFixtureTest : public ::testing::Test {
 public:
  VideoTrackAdapterFixtureTest()
      : testing_render_thread_("TestingRenderThread"),
        frame_processed_(base::WaitableEvent::ResetPolicy::MANUAL,
                         base::WaitableEvent::InitialState::NOT_SIGNALED),
        test_sii_(base::MakeRefCounted<gpu::TestSharedImageInterface>()) {
  }
  ~VideoTrackAdapterFixtureTest() override = default;

 protected:
  void SetUp() override { testing_render_thread_.Start(); }

  void TearDown() override {
    if (track_added_) {
      PostCrossThreadTask(*testing_render_thread_.task_runner(), FROM_HERE,
                          CrossThreadBindOnce(&VideoTrackAdapter::RemoveTrack,
                                              adapter_, track_id_));
    }
    base::WaitableEvent source_deleted;
    testing_render_thread_.task_runner()->PostTask(
        FROM_HERE, base::BindLambdaForTesting([&]() {
          source_deleted.Signal();
        }));
    source_deleted.Wait();
    testing_render_thread_.Stop();
  }

  void CreateAdapter(media::VideoCaptureFormat capture_format,
                     bool is_display_capture = false) {
    // Create the MockMediaStreamVideoSource and VideoTrackAdapter instances on
    // |testing_render_thread_|.
    base::WaitableEvent adapter_created(
        base::WaitableEvent::ResetPolicy::MANUAL,
        base::WaitableEvent::InitialState::NOT_SIGNALED);
    testing_render_thread_.task_runner()->PostTask(
        FROM_HERE, base::BindLambdaForTesting([&]() {
          adapter_ = base::MakeRefCounted<VideoTrackAdapter>(
              platform_support_->GetIOTaskRunner(), is_display_capture);
          adapter_created.Signal();
        }));
    adapter_created.Wait();
  }

  // Create or re-configure the dummy |track_id_| with the given
  // |adapter_settings|.
  void ConfigureTrack(const VideoTrackAdapterSettings& adapter_settings) {
    if (!track_added_) {
      AddTrackInternal(track_id_, adapter_settings);
      track_added_ = true;
    } else {
      PostCrossThreadTask(
          *testing_render_thread_.task_runner(), FROM_HERE,
          CrossThreadBindOnce(&VideoTrackAdapter::ReconfigureTrack, adapter_,
                              track_id_, adapter_settings));
    }
  }

  void AddTrackInternal(MediaStreamVideoTrack::Id track_id,
                        const VideoTrackAdapterSettings& adapter_settings) {
    MediaStreamVideoSourceCallbacks video_stream_fallbacks;
    video_stream_fallbacks.deliver_frame_cb =
        base::BindRepeating(&VideoTrackAdapterFixtureTest::OnFrameDelivered,
                            base::Unretained(this));
    video_stream_fallbacks.frame_dropped_cb = base::BindRepeating(
        &VideoTrackAdapterFixtureTest::OnFrameDropped, base::Unretained(this));
    video_stream_fallbacks.encoded_frame_cb = base::BindRepeating(
        &VideoTrackAdapterFixtureTest::OnEncodedVideoFrameDelivered,
        base::Unretained(this));
    video_stream_fallbacks.settings_cb = base::BindRepeating(
        &VideoTrackAdapterFixtureTest::OnFrameSettings, base::Unretained(this));
    video_stream_fallbacks.capture_version_cb = base::DoNothing();
    video_stream_fallbacks.format_cb = base::DoNothing();
    PostCrossThreadTask(
        *testing_render_thread_.task_runner(), FROM_HERE,
        CrossThreadBindOnce(&VideoTrackAdapter::AddTrack, adapter_, track_id,
                            std::move(video_stream_fallbacks),
                            adapter_settings));
  }

  void SetFrameValidationCallback(VideoCaptureDeliverFrameCB callback) {
    frame_validation_callback_ = std::move(callback);
  }

  void SetFrameDroppedCallback(VideoCaptureNotifyFrameDroppedCB callback) {
    frame_dropped_callback_ = std::move(callback);
  }

  void SetFrameSettingsCallback(VideoTrackSettingsCallback callback) {
    frame_settings_callback_ = std::move(callback);
  }

  // Deliver |frame| to |adapter_| and wait until OnFrameDelivered signals that
  // it receives the processed frame.
  void DeliverAndValidateFrame(scoped_refptr<media::VideoFrame> frame,
                               base::TimeTicks estimated_capture_time) {
    auto deliver_frame = [&]() {
      PostCrossThreadTask(
          *platform_support_->GetIOTaskRunner(), FROM_HERE,
          CrossThreadBindOnce(&VideoTrackAdapter::DeliverFrameOnVideoTaskRunner,
                              adapter_, frame, estimated_capture_time));
    };

    frame_processed_.Reset();
    // Bounce the call to DeliverFrameOnVideoTaskRunner off
    // |testing_render_thread_| to synchronize with the
    // AddTrackOnVideoTaskRunner / ReconfigureTrackOnVideoTaskRunner that would
    // be invoked through ConfigureTrack.
    testing_render_thread_.task_runner()->PostTask(
        FROM_HERE, base::BindLambdaForTesting(deliver_frame));
    frame_processed_.Wait();
  }

  // Ask |adapter_| to synthesize and deliver a black frame, and wait until
  // either OnFrameDelivered or OnFrameDropped has observed the outcome.
  void DeliverBlackFrameAndValidate(const gfx::Size& size,
                                    media::CaptureVersion capture_version,
                                    base::TimeTicks estimated_capture_time) {
    // |adapter_| is constructed with the IO task runner as its video task
    // runner (see CreateAdapter), mirroring production, so the delivery is
    // posted there.
    auto deliver_frame = [&]() {
      PostCrossThreadTask(
          *platform_support_->GetIOTaskRunner(), FROM_HERE,
          CrossThreadBindOnce(
              &VideoTrackAdapter::DeliverBlackFrameOnVideoTaskRunner, adapter_,
              size, capture_version, estimated_capture_time));
    };

    frame_processed_.Reset();
    // Bounce off |testing_render_thread_| to synchronize with the
    // AddTrackOnVideoTaskRunner / ReconfigureTrackOnVideoTaskRunner that would
    // be invoked through ConfigureTrack, as DeliverAndValidateFrame does.
    testing_render_thread_.task_runner()->PostTask(
        FROM_HERE, base::BindLambdaForTesting(deliver_frame));
    frame_processed_.Wait();
  }

  void OnFrameDelivered(
      scoped_refptr<media::VideoFrame> frame,
      base::TimeTicks estimated_capture_time) {
    if (frame_validation_callback_) {
      frame_validation_callback_.Run(frame, estimated_capture_time);
      frame_processed_.Signal();
    }
  }

  void OnFrameDropped(media::VideoCaptureFrameDropReason reason) {
    if (frame_dropped_callback_) {
      frame_dropped_callback_.Run(reason);
      frame_processed_.Signal();
    }
  }

  void OnFrameSettings(gfx::Size frame_size,
                       double frame_rate,
                       std::optional<gfx::Size> metadata_source_size,
                       std::optional<float> device_scale_factor) {
    if (frame_settings_callback_) {
      frame_settings_callback_.Run(frame_size, frame_rate, metadata_source_size,
                                   device_scale_factor);
      frame_processed_.Signal();
    }
  }

  // Configures a track and an adapter with the given target frame rate,
  // generates `num_frames` frames with 10x10 resolution. The timestamps are
  // generated by calling the lambda function `index_to_timestamp` for each
  // frame. Returns the number of delivered and dropped frames.
  std::tuple<int, int> GenerateAndCountFrames(
      int num_frames,
      std::optional<double> target_frame_rate,
      base::RepeatingCallback<base::TimeDelta(int)> index_to_timestamp) {
    const gfx::Size resolution(10, 10);
    // Any capture format will work. Frames will generated at the
    // `actual_input_frame_rate`.
    const media::VideoCaptureFormat stream_format(
        resolution, /*frame_rate=*/10.0, media::PIXEL_FORMAT_I420);
    CreateAdapter(stream_format);

    VideoTrackAdapterSettings adapter_settings(
        /*target_size=*/std::nullopt,
        /*min_aspect_ratio=*/0.0000,
        /*max_aspect_ratio=*/resolution.width(), target_frame_rate);
    ConfigureTrack(adapter_settings);
    base::WaitableEvent did_process_all_frames;
    int num_delivered = 0;
    int num_dropped = 0;

    SetFrameValidationCallback(base::BindLambdaForTesting(
        [&](scoped_refptr<media::VideoFrame> frame,
            base::TimeTicks estimated_capture_time) {
          num_delivered++;
          if (num_delivered + num_dropped == num_frames) {
            did_process_all_frames.Signal();
          }
        }));
    SetFrameDroppedCallback(
        base::BindLambdaForTesting([&](media::VideoCaptureFrameDropReason) {
          num_dropped++;
          if (num_delivered + num_dropped == num_frames) {
            did_process_all_frames.Signal();
          }
        }));

    for (int i = 0; i < num_frames; ++i) {
      auto frame = CreateTestFrame(
          /*coded_size=*/resolution,
          /*visible_rect=*/
          gfx::Rect(0, 0, resolution.width(), resolution.height()),
          /*natural_size*/ resolution,
          /*storage_type=*/media::VideoFrame::STORAGE_OWNED_MEMORY,
          media::PIXEL_FORMAT_I420,
          /*timestamp=*/index_to_timestamp.Run(i), test_sii_.get());
      DeliverAndValidateFrame(std::move(frame), base::TimeTicks());
    }

    did_process_all_frames.Wait();
    return {num_delivered, num_dropped};
  }

  // Configures a track and an adapter with the given target frame rate,
  // generates `num_frames` frames with 10x10 resolution at the given
  // `actual_input_frame_rate` and returns the number of delivered and dropped
  // frames.
  std::tuple<int, int> GenerateAndCountFrames(
      int num_frames,
      std::optional<double> target_frame_rate,
      double actual_input_frame_rate) {
    auto index_to_timestamp =
        base::BindLambdaForTesting([actual_input_frame_rate](int i) {
          return i * base::Seconds(1.0 / actual_input_frame_rate);
        });
    return GenerateAndCountFrames(num_frames, target_frame_rate,
                                  index_to_timestamp);
  }

  void TestDeliversFrameWithVisibleRectWithEvenOriginAndSize(
      scoped_refptr<media::VideoFrame> frame,
      media::VideoPixelFormat pixel_format,
      gfx::Size desired_size) {
    const gfx::Size coded_size = frame->coded_size();
    const double kFrameRate = 30.0;
    const media::VideoCaptureFormat stream_format(coded_size, kFrameRate,
                                                  pixel_format);
    CreateAdapter(stream_format);

    VideoTrackAdapterSettings cropped_settings(desired_size, kFrameRate);
    ConfigureTrack(cropped_settings);
    auto check_settings =
        [&](scoped_refptr<media::VideoFrame> frame,
            base::TimeTicks estimated_capture_time) {
          EXPECT_FALSE(frame->visible_rect().x() & 1);
          EXPECT_FALSE(frame->visible_rect().y() & 1);
        };
    SetFrameValidationCallback(base::BindLambdaForTesting(check_settings));
    DeliverAndValidateFrame(frame, base::TimeTicks());
  }

  MOCK_METHOD2(OnEncodedVideoFrameDelivered,
               void(scoped_refptr<EncodedVideoFrame>,
                    base::TimeTicks estimated_capture_time));

  ScopedTestingPlatformSupport<IOTaskRunnerTestingPlatformSupport>
      platform_support_;
  test::TaskEnvironment task_environment_;
  base::Thread testing_render_thread_;
  scoped_refptr<VideoTrackAdapter> adapter_;

  base::test::ScopedFeatureList feature_list;
  base::WaitableEvent frame_processed_;
  VideoCaptureDeliverFrameCB frame_validation_callback_;
  VideoCaptureNotifyFrameDroppedCB frame_dropped_callback_;
  VideoTrackSettingsCallback frame_settings_callback_;

  const MediaStreamVideoTrack::Id track_id_ =
      MediaStreamVideoTrack::GenerateId();
  bool track_added_ = false;
  scoped_refptr<gpu::TestSharedImageInterface> test_sii_;
};

TEST_F(VideoTrackAdapterFixtureTest, DeliverFrame_MappableSI) {
  // Attributes for the original input frame.
  const gfx::Size kCodedSize(1280, 960);
  const gfx::Rect kVisibleRect(0, 120, 1280, 720);
  const gfx::Size kNaturalSize(1280, 720);
  const double kFrameRate = 30.0;
  auto mappable_si_frame = CreateTestFrame(
      kCodedSize, kVisibleRect, kNaturalSize,
      media::VideoFrame::STORAGE_MAPPABLE_SHARED_IMAGE, test_sii_.get());

  // Initialize the VideoTrackAdapter to handle MappableSI. NV12 is the
  // only pixel format supported at the moment.
  const media::VideoCaptureFormat stream_format(kCodedSize, kFrameRate,
                                                media::PIXEL_FORMAT_NV12);
  CreateAdapter(stream_format);

  // Keep the desired size the same as the natural size of the original frame.
  VideoTrackAdapterSettings settings_nonscaled(kNaturalSize, kFrameRate);
  ConfigureTrack(settings_nonscaled);
  auto check_nonscaled =
      [&](scoped_refptr<media::VideoFrame> frame,
          base::TimeTicks estimated_capture_time) {
        // We should get the original frame as-is here.
        EXPECT_EQ(frame->storage_type(),
                  media::VideoFrame::STORAGE_MAPPABLE_SHARED_IMAGE);
        EXPECT_EQ(frame->shared_image(), mappable_si_frame->shared_image());
        EXPECT_EQ(frame->coded_size(), kCodedSize);
        EXPECT_EQ(frame->visible_rect(), kVisibleRect);
        EXPECT_EQ(frame->natural_size(), kNaturalSize);
      };
  SetFrameValidationCallback(base::BindLambdaForTesting(check_nonscaled));
  DeliverAndValidateFrame(mappable_si_frame, base::TimeTicks());

  // Scale the original frame by a factor of 0.5x.
  const gfx::Size kDesiredSize(640, 360);
  VideoTrackAdapterSettings settings_scaled(kDesiredSize, kFrameRate);
  ConfigureTrack(settings_scaled);
  auto check_scaled =
      [&](scoped_refptr<media::VideoFrame> frame,
          base::TimeTicks estimated_capture_time) {
        // The original frame should be wrapped in a new frame, with
        // |kDesiredSize| exposed as natural size of the wrapped frame.
        EXPECT_EQ(frame->storage_type(),
                  media::VideoFrame::STORAGE_MAPPABLE_SHARED_IMAGE);
        EXPECT_EQ(frame->shared_image(), mappable_si_frame->shared_image());
        EXPECT_EQ(frame->coded_size(), kCodedSize);
        EXPECT_EQ(frame->visible_rect(), kVisibleRect);
        EXPECT_EQ(frame->natural_size(), kDesiredSize);
      };
  SetFrameValidationCallback(base::BindLambdaForTesting(check_scaled));
  DeliverAndValidateFrame(mappable_si_frame, base::TimeTicks());
}

TEST_F(VideoTrackAdapterFixtureTest,
       DeliverScaledFrameFromDisplayCaptureDevice) {
  // Attributes for the original input frame.
  const gfx::Size kCodedSize(1280, 960);
  const gfx::Rect kVisibleRect(0, 120, 1280, 720);
  const gfx::Size kNaturalSize(1280, 720);
  const double kFrameRate = 30.0;
  auto mappable_si_frame = CreateTestFrame(
      kCodedSize, kVisibleRect, kNaturalSize,
      media::VideoFrame::STORAGE_MAPPABLE_SHARED_IMAGE, test_sii_.get());

  // Create an adapter that has a display capture device as its source.
  const media::VideoCaptureFormat stream_format(kCodedSize, kFrameRate,
                                                media::PIXEL_FORMAT_NV12);
  CreateAdapter(stream_format, /*is_display_capture=*/true);

  // Keep the desired size the same as the natural size of the original frame.
  VideoTrackAdapterSettings settings_nonscaled(kNaturalSize, kFrameRate);
  ConfigureTrack(settings_nonscaled);
  auto check_nonscaled = [&](scoped_refptr<media::VideoFrame> frame,
                             base::TimeTicks estimated_capture_time) {
    // We should get the original frame as-is here.
    EXPECT_EQ(frame->storage_type(),
              media::VideoFrame::STORAGE_MAPPABLE_SHARED_IMAGE);
    EXPECT_EQ(frame->shared_image(), mappable_si_frame->shared_image());
    EXPECT_EQ(frame->coded_size(), kCodedSize);
    EXPECT_EQ(frame->visible_rect(), kVisibleRect);
    EXPECT_EQ(frame->natural_size(), kNaturalSize);
  };
  SetFrameValidationCallback(base::BindLambdaForTesting(check_nonscaled));
  DeliverAndValidateFrame(mappable_si_frame, base::TimeTicks());

  // Scale the original frame by a factor of 0.5x.
  const gfx::Size kDesiredSize(640, 360);
  VideoTrackAdapterSettings settings_scaled(kDesiredSize, kFrameRate);
  ConfigureTrack(settings_scaled);
  auto check_scaled = [&](scoped_refptr<media::VideoFrame> frame,
                          base::TimeTicks estimated_capture_time) {
    // The original frame should be converted and scaled intp a new frame, with
    // |kDesiredSize| being the natural size of this cpnverted frame.
    EXPECT_EQ(frame->storage_type(), media::VideoFrame::STORAGE_OWNED_MEMORY);
    EXPECT_EQ(frame->coded_size(), kDesiredSize);
    EXPECT_EQ(frame->visible_rect().size(), kDesiredSize);
    EXPECT_EQ(frame->natural_size(), kDesiredSize);
  };
  SetFrameValidationCallback(base::BindLambdaForTesting(check_scaled));
  DeliverAndValidateFrame(mappable_si_frame, base::TimeTicks());
}

TEST_F(
    VideoTrackAdapterFixtureTest,
    DeliverScaledFrameFromDisplayCaptureDeviceWithFeatureDisabledCropsFrame) {
  feature_list.InitAndDisableFeature(kScaleFrameForGetDisplayMedia);
  // Attributes for the original input frame.
  const gfx::Size kCodedSize(1280, 960);
  const gfx::Rect kVisibleRect(0, 120, 1280, 720);
  const gfx::Size kNaturalSize(1280, 720);
  const double kFrameRate = 30.0;
  auto mappable_si_frame = CreateTestFrame(
      kCodedSize, kVisibleRect, kNaturalSize,
      media::VideoFrame::STORAGE_MAPPABLE_SHARED_IMAGE, test_sii_.get());

  // Create an adapter that has a display capture device as its source.
  const media::VideoCaptureFormat stream_format(kCodedSize, kFrameRate,
                                                media::PIXEL_FORMAT_NV12);
  CreateAdapter(stream_format, /*is_display_capture=*/true);

  // Keep the desired size the same as the natural size of the original frame.
  VideoTrackAdapterSettings settings_nonscaled(kNaturalSize, kFrameRate);
  ConfigureTrack(settings_nonscaled);
  auto check_nonscaled = [&](scoped_refptr<media::VideoFrame> frame,
                             base::TimeTicks estimated_capture_time) {
    // We should get the original frame as-is here.
    EXPECT_EQ(frame->storage_type(),
              media::VideoFrame::STORAGE_MAPPABLE_SHARED_IMAGE);
    EXPECT_EQ(frame->shared_image(), mappable_si_frame->shared_image());
    EXPECT_EQ(frame->coded_size(), kCodedSize);
    EXPECT_EQ(frame->visible_rect(), kVisibleRect);
    EXPECT_EQ(frame->natural_size(), kNaturalSize);
  };
  SetFrameValidationCallback(base::BindLambdaForTesting(check_nonscaled));
  DeliverAndValidateFrame(mappable_si_frame, base::TimeTicks());

  // Scale the original frame by a factor of 0.5x.
  const gfx::Size kDesiredSize(640, 360);
  VideoTrackAdapterSettings settings_scaled(kDesiredSize, kFrameRate);
  ConfigureTrack(settings_scaled);
  auto check_scaled = [&](scoped_refptr<media::VideoFrame> frame,
                          base::TimeTicks estimated_capture_time) {
    // We should get the original frame as-is here.
    EXPECT_EQ(frame->storage_type(),
              media::VideoFrame::STORAGE_MAPPABLE_SHARED_IMAGE);
    EXPECT_EQ(frame->shared_image(), mappable_si_frame->shared_image());
    EXPECT_EQ(frame->coded_size(), kCodedSize);
    EXPECT_EQ(frame->visible_rect(), kVisibleRect);
    EXPECT_EQ(frame->natural_size(), kDesiredSize);
  };
  SetFrameValidationCallback(base::BindLambdaForTesting(check_scaled));
  DeliverAndValidateFrame(mappable_si_frame, base::TimeTicks());
}

TEST_F(VideoTrackAdapterFixtureTest,
       DeliversHWFrameVisibleRectWithEvenOriginAndWidth) {
  const gfx::Size kCodedSize(1280, 720);
  const gfx::Rect kVisibleRect(0, 0, 1280, 720);
  const gfx::Size kDesiredSize(1277, 720);
  const gfx::Size kNaturalSize(1280, 720);
  TestDeliversFrameWithVisibleRectWithEvenOriginAndSize(
      CreateTestFrame(kCodedSize, kVisibleRect, kNaturalSize,
                      media::VideoFrame::STORAGE_MAPPABLE_SHARED_IMAGE,
                      test_sii_.get()),
      media::PIXEL_FORMAT_NV12, kDesiredSize);
}

TEST_F(VideoTrackAdapterFixtureTest,
       DeliversSWFrameVisibleRectWithEvenOriginAndWidth) {
  const gfx::Size kCodedSize(1280, 720);
  const gfx::Rect kVisibleRect(0, 0, 1280, 720);
  const gfx::Size kDesiredSize(1277, 720);
  const gfx::Size kNaturalSize(1280, 720);
  TestDeliversFrameWithVisibleRectWithEvenOriginAndSize(
      CreateTestFrame(kCodedSize, kVisibleRect, kNaturalSize,
                      media::VideoFrame::STORAGE_OWNED_MEMORY, test_sii_.get()),
      media::PIXEL_FORMAT_I420, kDesiredSize);
}

TEST_F(VideoTrackAdapterFixtureTest,
       DeliversHWFrameVisibleRectWithEvenOriginAndHeight) {
  const gfx::Size kCodedSize(1280, 720);
  const gfx::Rect kVisibleRect(0, 0, 1280, 720);
  const gfx::Size kDesiredSize(1280, 718);
  const gfx::Size kNaturalSize(1280, 720);
  TestDeliversFrameWithVisibleRectWithEvenOriginAndSize(
      CreateTestFrame(kCodedSize, kVisibleRect, kNaturalSize,
                      media::VideoFrame::STORAGE_MAPPABLE_SHARED_IMAGE,
                      test_sii_.get()),
      media::PIXEL_FORMAT_NV12, kDesiredSize);
}

TEST_F(VideoTrackAdapterFixtureTest,
       DeliversSWFrameVisibleRectWithEvenOriginAndHeight) {
  const gfx::Size kCodedSize(1280, 720);
  const gfx::Rect kVisibleRect(0, 0, 1280, 720);
  const gfx::Size kDesiredSize(1280, 718);
  const gfx::Size kNaturalSize(1280, 720);
  TestDeliversFrameWithVisibleRectWithEvenOriginAndSize(
      CreateTestFrame(kCodedSize, kVisibleRect, kNaturalSize,
                      media::VideoFrame::STORAGE_OWNED_MEMORY, test_sii_.get()),
      media::PIXEL_FORMAT_I420, kDesiredSize);
}

TEST_F(VideoTrackAdapterFixtureTest,
       DeliversSWFrameOddVisibleRectWithEvenOriginAndHeight) {
  const gfx::Size kCodedSize(1280, 720);
  const gfx::Rect kVisibleRect(0, 0, 1279, 719);
  const gfx::Size kDesiredSize(1024, 600);
  const gfx::Size kNaturalSize(1280, 720);
  TestDeliversFrameWithVisibleRectWithEvenOriginAndSize(
      CreateTestFrame(kCodedSize, kVisibleRect, kNaturalSize,
                      media::VideoFrame::STORAGE_OWNED_MEMORY, test_sii_.get()),
      media::PIXEL_FORMAT_I420, kDesiredSize);
}

// Tests that we run the |settings_callback| for any additional tracks that
// share a VideoFrameResolutionAdapter with an existing track. This ensures that
// the additional track's default frame_size and frame_rate are updated to match
// incoming frames.
TEST_F(VideoTrackAdapterFixtureTest,
       DeliverPortraitFrame_RunSettingsCallbackForSecondTrack) {
  // Attributes for initial track's incoming frame.
  const gfx::Size kCodedSize(480, 640);
  const gfx::Rect kVisibleRect(0, 0, 480, 640);
  const gfx::Size kNaturalSize(480, 640);
  const double kFrameRate = 30.0;
  auto test_frame =
      CreateTestFrame(kCodedSize, kVisibleRect, kNaturalSize,
                      /*storage_type=*/media::VideoFrame::STORAGE_OWNED_MEMORY,
                      test_sii_.get());

  const media::VideoCaptureFormat stream_format(kCodedSize, kFrameRate,
                                                media::PIXEL_FORMAT_I420);
  CreateAdapter(stream_format);

  // We don't provide a target size for the initial track.
  VideoTrackAdapterSettings adapter_settings(
      /*target_size=*/std::nullopt,
      /*min_aspect_ratio=*/0.0000,
      /*max_aspect_ratio=*/640.0000, kFrameRate);
  ConfigureTrack(adapter_settings);
  // The delivered frame for the first track should have a portrait orientation.
  auto check_portrait =
      [&](scoped_refptr<media::VideoFrame> frame,
          base::TimeTicks estimated_capture_time) {
        // We should get the original frame as-is here.
        EXPECT_EQ(frame->storage_type(),
                  media::VideoFrame::STORAGE_OWNED_MEMORY);
        EXPECT_EQ(frame->coded_size(), kCodedSize);
        EXPECT_EQ(frame->visible_rect(), kVisibleRect);
        EXPECT_EQ(frame->natural_size(), kNaturalSize);
      };
  SetFrameValidationCallback(base::BindLambdaForTesting(check_portrait));
  DeliverAndValidateFrame(test_frame, base::TimeTicks());

  base::WaitableEvent settings_callback_run_;
  // This lambda callback method validates that the |settings_callback|
  // (MediaStreamVideoTrack::SetVideoFrameSettings) is run with the
  // frame_size & frame_rate stored in the adapter's |track_settings_|. These
  // values should have been set when we delivered a frame for the first
  // track.
  auto check_dimensions = [&](gfx::Size frame_size, double frame_rate,
                              std::optional<gfx::Size> metadata_source_size,
                              std::optional<float> device_scale_factor) {
    EXPECT_EQ(frame_size, kNaturalSize);
    EXPECT_EQ(frame_rate, kFrameRate);
    EXPECT_EQ(metadata_source_size, std::nullopt);
    EXPECT_EQ(device_scale_factor, std::nullopt);
    settings_callback_run_.Signal();
  };

  // Add an additional track with the same |adapter_settings| as the first
  // track. Because of this it should share a VideoFrameResolutionAdapter with
  // the first track. The lambda callback method should run as part of the
  // VideoTrackAdapter::AddTrack logic.
  const MediaStreamVideoTrack::Id second_track_id =
      MediaStreamVideoTrack::GenerateId();
  MediaStreamVideoSourceCallbacks video_stream_fallbacks;
  video_stream_fallbacks.deliver_frame_cb = base::DoNothing();
  video_stream_fallbacks.frame_dropped_cb = base::DoNothing();
  video_stream_fallbacks.encoded_frame_cb = base::DoNothing();
  video_stream_fallbacks.settings_cb =
      base::BindLambdaForTesting(check_dimensions);
  video_stream_fallbacks.capture_version_cb = base::DoNothing();
  video_stream_fallbacks.format_cb = base::DoNothing();
  PostCrossThreadTask(
      *testing_render_thread_.task_runner(), FROM_HERE,
      CrossThreadBindOnce(&VideoTrackAdapter::AddTrack, adapter_,
                          second_track_id, std::move(video_stream_fallbacks),
                          adapter_settings));
  settings_callback_run_.Wait();
  PostCrossThreadTask(*testing_render_thread_.task_runner(), FROM_HERE,
                      CrossThreadBindOnce(&VideoTrackAdapter::RemoveTrack,
                                          adapter_, second_track_id));
}

// Tests that we run the |settings_callback| for a track.
TEST_F(VideoTrackAdapterFixtureTest, SettingsCallback) {
  // Attributes for initial track's incoming frame.
  const gfx::Size kCodedSize(480, 640);
  const gfx::Rect kVisibleRect(0, 0, 480, 640);
  const double kFrameRate = 30.0;
  auto test_frame =
      CreateTestFrame(kCodedSize, kVisibleRect, kCodedSize,
                      /*storage_type=*/media::VideoFrame::STORAGE_OWNED_MEMORY,
                      test_sii_.get());
  media::VideoFrameMetadata metadata;
  metadata.capture.source_size = kCodedSize;
  metadata.device_scale_factor = 2.0f;
  test_frame->set_metadata(metadata);
  const media::VideoCaptureFormat stream_format(kCodedSize, kFrameRate,
                                                media::PIXEL_FORMAT_I420);
  CreateAdapter(stream_format);

  // We don't provide a target size for the initial track.
  VideoTrackAdapterSettings adapter_settings(
      /*target_size=*/std::nullopt,
      /*min_aspect_ratio=*/0.0000,
      /*max_aspect_ratio=*/640.0000, kFrameRate);
  ConfigureTrack(adapter_settings);

  auto check_dimensions = [&](gfx::Size frame_size, double frame_rate,
                              std::optional<gfx::Size> metadata_source_size,
                              std::optional<float> device_scale_factor) {
    EXPECT_EQ(frame_size, kCodedSize);
    EXPECT_EQ(frame_rate, kFrameRate);
    EXPECT_EQ(metadata_source_size, kCodedSize);
    EXPECT_EQ(device_scale_factor, 2.0f);
  };
  SetFrameSettingsCallback(base::BindLambdaForTesting(check_dimensions));
  DeliverAndValidateFrame(test_frame, base::TimeTicks());
}

TEST_F(VideoTrackAdapterFixtureTest, FrameRateReduction) {
  const double kInputFrameRate = 30.0;
  const double kTargetFrameRate = 10.0;
  const int kNumFrames = 1000;

  auto [num_delivered, num_dropped] =
      GenerateAndCountFrames(kNumFrames, kTargetFrameRate, kInputFrameRate);
  EXPECT_EQ(num_delivered + num_dropped, kNumFrames);
  EXPECT_TRUE(base::IsApproximatelyEqual(
      static_cast<double>(num_delivered) / kNumFrames,
      kTargetFrameRate / kInputFrameRate, /*tolerance=*/0.05));
}

TEST_F(VideoTrackAdapterFixtureTest, ArbitraryFrameRateReduction) {
  const double kInputFrameRate = 22.0;
  const double kTargetFrameRate = 10.0;
  const int kNumFrames = 1000;

  auto [num_delivered, num_dropped] =
      GenerateAndCountFrames(kNumFrames, kTargetFrameRate, kInputFrameRate);
  EXPECT_EQ(num_delivered + num_dropped, kNumFrames);
  EXPECT_NEAR(static_cast<double>(num_delivered) / kNumFrames * kInputFrameRate,
              kTargetFrameRate, /*abs_error=*/0.5);
}

TEST_F(VideoTrackAdapterFixtureTest, StreamWithJitterFrameRateReduction) {
  const double kInputFrameRate = 10.0;
  const double kTargetFrameRate = 5.0;
  const int kNumFrames = 1000;

  // Creates a 10 fps timestamp series: 0, 10 ms, 200 ms, 210 ms, ...
  auto index_to_timestamp =
      base::BindLambdaForTesting([kTargetFrameRate](int i) {
        return (i / 2) * base::Seconds(1.0 / kTargetFrameRate) +
               (i % 2) * base::Seconds(0.05 / kTargetFrameRate);
      });
  auto [num_delivered, num_dropped] =
      GenerateAndCountFrames(kNumFrames, kTargetFrameRate, index_to_timestamp);

  EXPECT_EQ(num_delivered + num_dropped, kNumFrames);
  EXPECT_NEAR(static_cast<double>(num_delivered) / kNumFrames * kInputFrameRate,
              kTargetFrameRate, /*abs_error=*/0.5);
}

TEST_F(VideoTrackAdapterFixtureTest, DoNotDropFramesIfFrameRatesMatch) {
  const int kNumFrames = 1000;
  auto [num_delivered, num_dropped] = GenerateAndCountFrames(
      kNumFrames, /*target_frame_rate=*/5.0, /*actual_input_frame_rate=*/5.0);
  EXPECT_EQ(num_delivered, kNumFrames);
  EXPECT_EQ(num_dropped, 0);
}

TEST_F(VideoTrackAdapterFixtureTest, FrameRateReductionSlightMismatch) {
  const double kInputFrameRate = 10.4;
  const double kTargetFrameRate = 10.0;
  const int kNumFrames = 1000;
  auto [num_delivered, num_dropped] =
      GenerateAndCountFrames(kNumFrames, kInputFrameRate, kTargetFrameRate);
  EXPECT_EQ(num_delivered + num_dropped, kNumFrames);
  EXPECT_NEAR(static_cast<double>(num_delivered) / kNumFrames * kInputFrameRate,
              kTargetFrameRate, /*abs_error=*/0.5);
}

TEST_F(VideoTrackAdapterFixtureTest, DoNotDropFramesIfNoTargetFrameRate) {
  const int kNumFrames = 100;
  auto [num_delivered, num_dropped] =
      GenerateAndCountFrames(kNumFrames, /*target_frame_rate=*/std::nullopt,
                             /*actual_input_frame_rate=*/10.0);
  EXPECT_EQ(num_delivered, kNumFrames);
  EXPECT_EQ(num_dropped, 0);
}

TEST_F(VideoTrackAdapterFixtureTest, DropFramesIfTargetFrameRateIsInfinite) {
  const int kNumFrames = 100;
  auto [num_delivered, num_dropped] = GenerateAndCountFrames(
      kNumFrames, /*target_frame_rate=*/std::numeric_limits<double>::infinity(),
      /*actual_input_frame_rate=*/10.0);
  EXPECT_EQ(num_delivered, kNumFrames);
  EXPECT_EQ(num_dropped, 0);
}

TEST_F(VideoTrackAdapterFixtureTest,
       DoNotDropFramesIfTimeBetweenFramesIsNegative) {
  const int kNumFrames = 100;
  auto [num_delivered, num_dropped] =
      GenerateAndCountFrames(kNumFrames, /*target_frame_rate=*/10.0,
                             /*actual_input_frame_rate=*/-10.0);
  EXPECT_EQ(num_delivered, kNumFrames);
  EXPECT_EQ(num_dropped, 0);
}

TEST_F(VideoTrackAdapterFixtureTest,
       DoNotDropFramesIfTimeBetweenFramesIsTooLong) {
  const int kNumFrames = 100;
  auto [num_delivered, num_dropped] =
      GenerateAndCountFrames(kNumFrames, /*target_frame_rate=*/10.0,
                             /*actual_input_frame_rate=*/0.0000001);
  EXPECT_EQ(num_delivered, kNumFrames);
  EXPECT_EQ(num_dropped, 0);
}

TEST_F(VideoTrackAdapterFixtureTest, DropFramesIfTimeBetweenFramesIsTooShort) {
  const int kNumFrames = 100;
  auto [num_delivered, num_dropped] =
      GenerateAndCountFrames(kNumFrames, /*target_frame_rate=*/10.0,
                             /*actual_input_frame_rate=*/10000000.0);
  EXPECT_EQ(num_delivered, 1);
  EXPECT_EQ(num_dropped, kNumFrames - 1);
}

TEST_F(VideoTrackAdapterFixtureTest, DropFramesIfTimeBetweenFramesIsZero) {
  const int kNumFrames = 100;
  auto [num_delivered, num_dropped] = GenerateAndCountFrames(
      kNumFrames, /*target_frame_rate=*/10.0,
      /*actual_input_frame_rate=*/std::numeric_limits<double>::infinity());
  EXPECT_EQ(num_delivered, 1);
  EXPECT_EQ(num_dropped, kNumFrames - 1);
}

// A black frame synthesized when capture is paused must reach the track even
// though a real frame was just delivered and the source has a max frame rate.
// It is a security control rather than a content update, so it must not be
// rate limited, and it must not appear to travel backwards in time.
TEST_F(VideoTrackAdapterFixtureTest, BlackFrameIsDeliveredAndStamped) {
  const gfx::Size kSize(640, 480);
  const double kFrameRate = 30.0;
  CreateAdapter(
      media::VideoCaptureFormat(kSize, kFrameRate, media::PIXEL_FORMAT_I420));
  ConfigureTrack(VideoTrackAdapterSettings(/*target_size=*/std::nullopt,
                                           /*min_aspect_ratio=*/0.0,
                                           /*max_aspect_ratio=*/640.0,
                                           kFrameRate));

  // Deliver a real frame first. This arms the frame rate limiter and
  // establishes the timeline that the black frame has to continue.
  const base::TimeDelta kRealFrameTimestamp = base::Seconds(1);
  auto real_frame =
      CreateTestFrame(kSize, gfx::Rect(kSize), kSize,
                      /*storage_type=*/media::VideoFrame::STORAGE_OWNED_MEMORY,
                      test_sii_.get());
  real_frame->set_timestamp(kRealFrameTimestamp);
  SetFrameValidationCallback(base::BindLambdaForTesting(
      [](scoped_refptr<media::VideoFrame> frame, base::TimeTicks) {}));
  DeliverAndValidateFrame(real_frame, base::TimeTicks());

  // The black frame follows immediately afterwards. A real frame arriving this
  // soon would be discarded as
  // kResolutionAdapterFrameRateIsHigherThanRequested.
  const media::CaptureVersion kCaptureVersion(1, 0);
  scoped_refptr<media::VideoFrame> delivered_frame;
  SetFrameValidationCallback(base::BindLambdaForTesting(
      [&](scoped_refptr<media::VideoFrame> frame, base::TimeTicks) {
        delivered_frame = std::move(frame);
      }));
  SetFrameDroppedCallback(
      base::BindLambdaForTesting([](media::VideoCaptureFrameDropReason reason) {
        ADD_FAILURE() << "Black frame was dropped, reason "
                      << static_cast<int>(reason);
      }));
  DeliverBlackFrameAndValidate(kSize, kCaptureVersion, base::TimeTicks::Now());

  ASSERT_TRUE(delivered_frame);
  EXPECT_EQ(delivered_frame->natural_size(), kSize);
  // Carries the source's capture version, so MediaStreamVideoTrack does not
  // discard it as kOldCaptureVersion.
  EXPECT_EQ(delivered_frame->metadata().capture.version, kCaptureVersion);
  // Continues the timeline rather than restarting at zero.
  EXPECT_GT(delivered_frame->timestamp(), kRealFrameTimestamp);
}

class VideoTrackAdapterEncodedTest : public ::testing::Test {
 public:
  VideoTrackAdapterEncodedTest()
      : render_thread_("VideoTrackAdapterEncodedTest_RenderThread") {
    render_thread_.Start();
    auto source = std::make_unique<MockMediaStreamVideoSource>(
        media::VideoCaptureFormat(), false);
    mock_source_ = source.get();
    web_source_.Initialize(
        blink::WebString::FromAscii("source_id"),
        blink::WebMediaStreamSource::kTypeVideo,
        blink::WebString::FromAscii("DeliverEncodedVideoFrameSource"),
        false /* remote */, std::move(source));
    RunSyncOnRenderThread([&] {
      adapter_ = base::MakeRefCounted<VideoTrackAdapter>(
          platform_support_->GetIOTaskRunner(),
          /*is_video_desktop_capture_type=*/false);
    });
  }

  ~VideoTrackAdapterEncodedTest() override {
    web_source_.Reset();
    WebHeap::CollectAllGarbageForTesting();
  }

  std::unique_ptr<MediaStreamVideoTrack> AddTrack(
      VideoTrackSettingsCallback settings_cb = base::DoNothing(),
      VideoTrackFormatCallback format_cb = base::DoNothing(),
      VideoTrackAdapterSettings adapter_settings =
          VideoTrackAdapterSettings()) {
    auto track = std::make_unique<MediaStreamVideoTrack>(
        mock_source_, WebPlatformMediaStreamSource::ConstraintsOnceCallback(),
        true);

    MediaStreamVideoSourceCallbacks video_stream_fallbacks;
    video_stream_fallbacks.deliver_frame_cb =
        base::BindRepeating(&VideoTrackAdapterEncodedTest::OnFrameDelivered,
                            base::Unretained(this));
    video_stream_fallbacks.frame_dropped_cb = base::DoNothing();
    video_stream_fallbacks.encoded_frame_cb = base::BindRepeating(
        &VideoTrackAdapterEncodedTest::OnEncodedVideoFrameDelivered,
        base::Unretained(this));
    video_stream_fallbacks.settings_cb = std::move(settings_cb);
    video_stream_fallbacks.capture_version_cb = base::DoNothing();
    video_stream_fallbacks.format_cb = std::move(format_cb);
    RunSyncOnRenderThread([&] {
      adapter_->AddTrack(track->id(), std::move(video_stream_fallbacks),
                         adapter_settings);
    });
    return track;
  }

  std::unique_ptr<MediaStreamVideoTrack> AddTrackWithCallbacks(
      MediaStreamVideoSourceCallbacks video_stream_fallbacks,
      VideoTrackAdapterSettings adapter_settings =
          VideoTrackAdapterSettings()) {
    auto track = std::make_unique<MediaStreamVideoTrack>(
        mock_source_, WebPlatformMediaStreamSource::ConstraintsOnceCallback(),
        true);
    RunSyncOnRenderThread([&] {
      adapter_->AddTrack(track->id(), std::move(video_stream_fallbacks),
                         adapter_settings);
    });
    return track;
  }

  template <class Function>
  void RunSyncOnRenderThread(Function function) {
    base::RunLoop run_loop;
    base::OnceClosure quit_closure = run_loop.QuitClosure();
    render_thread_.task_runner()->PostTask(
        FROM_HERE, base::BindLambdaForTesting([&] {
          std::move(function)();
          platform_support_->GetIOTaskRunner()->PostTask(
              FROM_HERE, std::move(quit_closure));
        }));
    run_loop.Run();
  }

  // Delivers `frame` to the adapter on the IO task runner and blocks until it
  // has been fanned out to the tracks, so that the caller can assert on the
  // results immediately afterwards.
  void DeliverFrameAndWait(scoped_refptr<media::VideoFrame> frame) {
    base::RunLoop run_loop;
    base::OnceClosure quit_closure = run_loop.QuitClosure();
    platform_support_->GetIOTaskRunner()->PostTask(
        FROM_HERE, base::BindLambdaForTesting([&]() {
          adapter_->DeliverFrameOnVideoTaskRunner(frame, base::TimeTicks());
          std::move(quit_closure).Run();
        }));
    run_loop.Run();
  }

  MOCK_METHOD2(OnFrameDelivered,
               void(scoped_refptr<media::VideoFrame> frame,
                    base::TimeTicks estimated_capture_time));
  MOCK_METHOD2(OnEncodedVideoFrameDelivered,
               void(scoped_refptr<EncodedVideoFrame>,
                    base::TimeTicks estimated_capture_time));

  // Expects exactly one frame delivery per entry in `expected_rects`, matched
  // on the delivered frame's visible rect. A delivery whose rect is not listed
  // -- including a second copy of one that is -- fails as an unexpected call,
  // and a listed rect that never arrives fails as an unsatisfied expectation.
  //
  // Frames are identified by rect rather than by track because the adapter
  // fans a single input frame out to every track, and the delivery callback
  // does not say which track a frame belongs to. The rects therefore have to
  // be distinct for a test to pin down per-track behaviour.
  void ExpectFramesMatching(const std::vector<gfx::Rect>& expected_rects) {
    for (const gfx::Rect& rect : expected_rects) {
      EXPECT_CALL(*this,
                  OnFrameDelivered(
                      Pointee(Property("visible_rect",
                                       &media::VideoFrame::visible_rect, rect)),
                      _))
          .Times(1);
    }
  }

 protected:
  ScopedTestingPlatformSupport<IOTaskRunnerTestingPlatformSupport>
      platform_support_;
  test::TaskEnvironment task_environment_;
  base::Thread render_thread_;
  WebMediaStreamSource web_source_;
  raw_ptr<MockMediaStreamVideoSource, DanglingUntriaged> mock_source_;
  scoped_refptr<VideoTrackAdapter> adapter_;
};

TEST_F(VideoTrackAdapterEncodedTest, DeliverEncodedVideoFrame) {
  auto track1 = AddTrack();
  auto track2 = AddTrack();
  EXPECT_CALL(*this, OnEncodedVideoFrameDelivered).Times(2);

  base::RunLoop run_loop;
  base::OnceClosure quit_closure = run_loop.QuitClosure();
  platform_support_->GetIOTaskRunner()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        adapter_->DeliverEncodedVideoFrameOnVideoTaskRunner(
            base::MakeRefCounted<MockEncodedVideoFrame>(), base::TimeTicks());
        std::move(quit_closure).Run();
      }));
  run_loop.Run();
  RunSyncOnRenderThread([&] {
    adapter_->RemoveTrack(track1->id());
    adapter_->RemoveTrack(track2->id());
  });
}

TEST_F(VideoTrackAdapterEncodedTest,
       FormatCallbackNotTriggeredOnEveryFrameWhenScaling) {
  const gfx::Size kSourceSize(1280, 720);
  const gfx::Size kTargetSize(640, 360);
  int format_callback_calls = 0;

  auto format_cb =
      base::BindLambdaForTesting([&](const media::VideoCaptureFormat& format) {
        EXPECT_EQ(format.frame_size, kSourceSize);
        format_callback_calls++;
      });

  VideoTrackAdapterSettings adapter_settings(
      kTargetSize, /*min_aspect_ratio=*/0.0, /*max_aspect_ratio=*/640.0,
      /*max_frame_rate=*/std::nullopt);
  auto track = AddTrack(base::DoNothing(), format_cb, adapter_settings);
  EXPECT_CALL(*this, OnFrameDelivered).Times(4);

  for (int i = 0; i < 4; ++i) {
    scoped_refptr<media::VideoFrame> frame =
        media::VideoFrame::CreateZeroInitializedFrame(
            media::PIXEL_FORMAT_I420, kSourceSize, gfx::Rect(kSourceSize),
            kSourceSize, base::Milliseconds(i * 33));
    DeliverFrameAndWait(frame);
  }

  // Flush the render thread where format_cb is posted.
  RunSyncOnRenderThread([&] {});

  // Source resolution did not change across frames, so format_cb must only be
  // invoked once despite the track scaling frames down to 640x360.
  EXPECT_EQ(format_callback_calls, 1);

  RunSyncOnRenderThread([&] { adapter_->RemoveTrack(track->id()); });
}

TEST_F(VideoTrackAdapterEncodedTest, MultiTrackFrameRateCalculation) {
  const gfx::Size kFrameSize(640, 480);
  double track1_fps = 0.0;
  double track2_fps = 0.0;

  auto settings_cb1 = base::BindLambdaForTesting(
      [&](gfx::Size, double frame_rate, std::optional<gfx::Size>,
          std::optional<float>) { track1_fps = frame_rate; });
  auto settings_cb2 = base::BindLambdaForTesting(
      [&](gfx::Size, double frame_rate, std::optional<gfx::Size>,
          std::optional<float>) { track2_fps = frame_rate; });

  auto track1 = AddTrack(settings_cb1);
  auto track2 = AddTrack(settings_cb2);
  EXPECT_CALL(*this, OnFrameDelivered).Times(10);

  for (int i = 0; i < 5; ++i) {
    scoped_refptr<media::VideoFrame> frame =
        media::VideoFrame::CreateZeroInitializedFrame(
            media::PIXEL_FORMAT_I420, kFrameSize, gfx::Rect(kFrameSize),
            kFrameSize, base::Milliseconds(i * 33));
    DeliverFrameAndWait(frame);
  }

  // Flush the render thread where settings_cb is posted.
  RunSyncOnRenderThread([&] {});

  EXPECT_GT(track1_fps, 0.0);
  EXPECT_GT(track2_fps, 0.0);
  EXPECT_NEAR(track1_fps, track2_fps, 0.1);

  RunSyncOnRenderThread([&] {
    adapter_->RemoveTrack(track1->id());
    adapter_->RemoveTrack(track2->id());
  });
}

TEST_F(VideoTrackAdapterEncodedTest, DeliverFrameWithRegionCaptureBounds) {
  auto track1 = AddTrack();
  auto track2 = AddTrack();
  auto track3 = AddTrack();

  const base::Token token1(0x11111111, 0x22222222);
  const base::Token token2(0x33333333, 0x44444444);

  RunSyncOnRenderThread([&] {
    adapter_->SetTrackSubCaptureTarget(track1->id(), token1);
    adapter_->SetTrackSubCaptureTarget(track2->id(), token2);
  });

  ExpectFramesMatching({
      // track1's bounds are (11, 21, 101, 201); I420 chroma subsampling snaps
      // them to even origin and size.
      gfx::Rect(12, 22, 100, 200),
      gfx::Rect(50, 60, 200, 150),  // track2, already even.
      gfx::Rect(0, 0, 1920, 1080),  // track3, uncropped.
  });

  const gfx::Size kFrameSize(1920, 1080);
  scoped_refptr<media::VideoFrame> input_frame =
      media::VideoFrame::CreateZeroInitializedFrame(
          media::PIXEL_FORMAT_I420, kFrameSize, gfx::Rect(kFrameSize),
          kFrameSize, base::Milliseconds(10));

  base::flat_map<base::Token, gfx::Rect> bounds;
  bounds[token1] = gfx::Rect(11, 21, 101, 201);
  bounds[token2] = gfx::Rect(50, 60, 200, 150);
  input_frame->metadata().capture.region_capture_bounds = bounds;

  DeliverFrameAndWait(input_frame);

  RunSyncOnRenderThread([&] {
    adapter_->RemoveTrack(track1->id());
    adapter_->RemoveTrack(track2->id());
    adapter_->RemoveTrack(track3->id());
  });
}

TEST_F(VideoTrackAdapterEncodedTest,
       DeliverFrameWithRegionCaptureBoundsRgbExactAlignment) {
  auto track1 = AddTrack();
  auto track2 = AddTrack();

  const base::Token token1(0x11111111, 0x22222222);

  RunSyncOnRenderThread(
      [&] { adapter_->SetTrackSubCaptureTarget(track1->id(), token1); });

  ExpectFramesMatching({
      // ARGB preserves exact odd coordinates and dimensions without 2-pixel
      // rounding, so track1 sees the bounds rect unmodified.
      gfx::Rect(11, 21, 101, 201),
      gfx::Rect(0, 0, 1920, 1080),  // track2, uncropped.
  });

  const gfx::Size kFrameSize(1920, 1080);
  scoped_refptr<media::VideoFrame> input_frame =
      media::VideoFrame::CreateZeroInitializedFrame(
          media::PIXEL_FORMAT_ARGB, kFrameSize, gfx::Rect(kFrameSize),
          kFrameSize, base::Milliseconds(10));

  base::flat_map<base::Token, gfx::Rect> bounds;
  bounds[token1] = gfx::Rect(11, 21, 101, 201);
  input_frame->metadata().capture.region_capture_bounds = bounds;

  DeliverFrameAndWait(input_frame);

  RunSyncOnRenderThread([&] {
    adapter_->RemoveTrack(track1->id());
    adapter_->RemoveTrack(track2->id());
  });
}

TEST_F(VideoTrackAdapterEncodedTest,
       DeliverFrameWithEmptyOrOffscreenRegionCaptureBounds) {
  auto track1 = AddTrack();
  auto track2 = AddTrack();
  auto track3 = AddTrack();

  const base::Token token1(0x11111111, 0x22222222);
  const base::Token token2(0x33333333, 0x44444444);

  RunSyncOnRenderThread([&] {
    adapter_->SetTrackSubCaptureTarget(track1->id(), token1);
    adapter_->SetTrackSubCaptureTarget(track2->id(), token2);
  });

  // token1 is NOT present in bounds (simulating offscreen / 0px), so track1
  // must not be delivered to at all; a frame for it would show up here as an
  // unexpected call.
  ExpectFramesMatching({
      gfx::Rect(50, 60, 200, 150),  // track2, cropped to token2.
      gfx::Rect(0, 0, 1920, 1080),  // track3, uncropped.
  });

  const gfx::Size kFrameSize(1920, 1080);
  scoped_refptr<media::VideoFrame> input_frame =
      media::VideoFrame::CreateZeroInitializedFrame(
          media::PIXEL_FORMAT_I420, kFrameSize, gfx::Rect(kFrameSize),
          kFrameSize, base::Milliseconds(10));

  base::flat_map<base::Token, gfx::Rect> bounds;
  // token1 is omitted
  bounds[token2] = gfx::Rect(50, 60, 200, 150);
  input_frame->metadata().capture.region_capture_bounds = bounds;

  DeliverFrameAndWait(input_frame);

  RunSyncOnRenderThread([&] {
    adapter_->RemoveTrack(track1->id());
    adapter_->RemoveTrack(track2->id());
    adapter_->RemoveTrack(track3->id());
  });
}

TEST_F(VideoTrackAdapterEncodedTest,
       DeliverFrameWithRegionCaptureBoundsSettingsCallbackOnlyOncePerSize) {
  int track1_settings_calls = 0;
  gfx::Size track1_last_size;
  auto track1_settings_cb = base::BindLambdaForTesting(
      [&](gfx::Size frame_size, double frame_rate,
          std::optional<gfx::Size> metadata_source_size,
          std::optional<float> device_scale_factor) {
        track1_settings_calls++;
        track1_last_size = frame_size;
      });

  int track2_settings_calls = 0;
  gfx::Size track2_last_size;
  auto track2_settings_cb = base::BindLambdaForTesting(
      [&](gfx::Size frame_size, double frame_rate,
          std::optional<gfx::Size> metadata_source_size,
          std::optional<float> device_scale_factor) {
        track2_settings_calls++;
        track2_last_size = frame_size;
      });

  auto track1 = AddTrack(track1_settings_cb);
  auto track2 = AddTrack(track2_settings_cb);

  const base::Token token1(0x11111111, 0x22222222);
  const base::Token token2(0x33333333, 0x44444444);

  RunSyncOnRenderThread([&] {
    adapter_->SetTrackSubCaptureTarget(track1->id(), token1);
    adapter_->SetTrackSubCaptureTarget(track2->id(), token2);
  });

  EXPECT_CALL(*this, OnFrameDelivered).Times(testing::AnyNumber());

  const gfx::Size kFrameSize(1920, 1080);
  base::flat_map<base::Token, gfx::Rect> bounds;
  bounds[token1] = gfx::Rect(10, 20, 100, 200);
  bounds[token2] = gfx::Rect(50, 60, 300, 400);

  auto deliver_frame = [&](base::TimeDelta timestamp) {
    scoped_refptr<media::VideoFrame> frame =
        media::VideoFrame::CreateZeroInitializedFrame(
            media::PIXEL_FORMAT_I420, kFrameSize, gfx::Rect(kFrameSize),
            kFrameSize, timestamp);
    frame->metadata().capture.region_capture_bounds = bounds;
    DeliverFrameAndWait(frame);
  };

  // Deliver frame 1. Both tracks should receive an initial settings callback.
  deliver_frame(base::Milliseconds(33));
  EXPECT_EQ(track1_settings_calls, 1);
  EXPECT_EQ(track1_last_size, gfx::Size(100, 200));
  EXPECT_EQ(track2_settings_calls, 1);
  EXPECT_EQ(track2_last_size, gfx::Size(300, 400));

  // Deliver subsequent frames with the same dimensions. Settings callbacks
  // must NOT be invoked again (no thrashing between tracks).
  deliver_frame(base::Milliseconds(66));
  deliver_frame(base::Milliseconds(99));
  EXPECT_EQ(track1_settings_calls, 1);
  EXPECT_EQ(track2_settings_calls, 1);

  // Now change bounds for track1 only.
  bounds[token1] = gfx::Rect(10, 20, 160, 240);
  deliver_frame(base::Milliseconds(132));
  EXPECT_EQ(track1_settings_calls, 2);
  EXPECT_EQ(track1_last_size, gfx::Size(160, 240));
  EXPECT_EQ(track2_settings_calls, 1);

  RunSyncOnRenderThread([&] {
    adapter_->RemoveTrack(track1->id());
    adapter_->RemoveTrack(track2->id());
  });
}

TEST_F(VideoTrackAdapterEncodedTest,
       SetTrackSubCaptureTargetInheritsSettingsImmediately) {
  int track1_settings_calls = 0;
  gfx::Size track1_last_size;
  auto track1_settings_cb = base::BindLambdaForTesting(
      [&](gfx::Size frame_size, double frame_rate,
          std::optional<gfx::Size> metadata_source_size,
          std::optional<float> device_scale_factor) {
        track1_settings_calls++;
        track1_last_size = frame_size;
      });

  int track2_settings_calls = 0;
  gfx::Size track2_last_size;
  auto track2_settings_cb = base::BindLambdaForTesting(
      [&](gfx::Size frame_size, double frame_rate,
          std::optional<gfx::Size> metadata_source_size,
          std::optional<float> device_scale_factor) {
        track2_settings_calls++;
        track2_last_size = frame_size;
      });

  auto track1 = AddTrack(track1_settings_cb);
  auto track2 = AddTrack(track2_settings_cb);

  const base::Token token1(0x11111111, 0x22222222);

  RunSyncOnRenderThread(
      [&] { adapter_->SetTrackSubCaptureTarget(track1->id(), token1); });

  EXPECT_CALL(*this, OnFrameDelivered).Times(testing::AnyNumber());

  const gfx::Size kFrameSize(1920, 1080);
  base::flat_map<base::Token, gfx::Rect> bounds;
  bounds[token1] = gfx::Rect(10, 20, 100, 200);

  scoped_refptr<media::VideoFrame> frame =
      media::VideoFrame::CreateZeroInitializedFrame(
          media::PIXEL_FORMAT_I420, kFrameSize, gfx::Rect(kFrameSize),
          kFrameSize, base::Milliseconds(33));
  frame->metadata().capture.region_capture_bounds = bounds;

  DeliverFrameAndWait(frame);

  EXPECT_EQ(track1_settings_calls, 1);
  EXPECT_EQ(track1_last_size, gfx::Size(100, 200));
  EXPECT_EQ(track2_settings_calls, 1);
  EXPECT_EQ(track2_last_size, gfx::Size(1920, 1080));

  // Now track2 changes target to token1. It should immediately inherit
  // track1's settings (100, 200) without waiting for a new frame.
  RunSyncOnRenderThread(
      [&] { adapter_->SetTrackSubCaptureTarget(track2->id(), token1); });

  EXPECT_EQ(track2_settings_calls, 2);
  EXPECT_EQ(track2_last_size, gfx::Size(100, 200));

  RunSyncOnRenderThread([&] {
    adapter_->RemoveTrack(track1->id());
    adapter_->RemoveTrack(track2->id());
  });
}

TEST_F(VideoTrackAdapterEncodedTest,
       DeliverFrameDefensiveCheckWhenRegionCaptureBoundsMissing) {
  int track1_deliveries = 0;
  int track2_deliveries = 0;

  MediaStreamVideoSourceCallbacks cb1;
  cb1.deliver_frame_cb =
      base::BindLambdaForTesting([&](scoped_refptr<media::VideoFrame>,
                                     base::TimeTicks) { track1_deliveries++; });
  cb1.frame_dropped_cb = base::DoNothing();
  cb1.encoded_frame_cb = base::DoNothing();
  cb1.settings_cb = base::DoNothing();
  cb1.capture_version_cb = base::DoNothing();
  cb1.format_cb = base::DoNothing();

  MediaStreamVideoSourceCallbacks cb2;
  cb2.deliver_frame_cb =
      base::BindLambdaForTesting([&](scoped_refptr<media::VideoFrame>,
                                     base::TimeTicks) { track2_deliveries++; });
  cb2.frame_dropped_cb = base::DoNothing();
  cb2.encoded_frame_cb = base::DoNothing();
  cb2.settings_cb = base::DoNothing();
  cb2.capture_version_cb = base::DoNothing();
  cb2.format_cb = base::DoNothing();

  auto track1 = AddTrackWithCallbacks(std::move(cb1));
  auto track2 = AddTrackWithCallbacks(std::move(cb2));

  const base::Token token1(0x11111111, 0x22222222);

  RunSyncOnRenderThread([&] {
    // track1 is cropped, track2 is uncropped
    adapter_->SetTrackSubCaptureTarget(track1->id(), token1);
  });

  const gfx::Size kFrameSize(1920, 1080);

  // Deliver a frame WITHOUT capture.region_capture_bounds and WITHOUT
  // capture.region_capture_rect. track1 (cropped) must NOT receive it; track2
  // (uncropped) MUST receive it.
  {
    scoped_refptr<media::VideoFrame> frame =
        media::VideoFrame::CreateZeroInitializedFrame(
            media::PIXEL_FORMAT_I420, kFrameSize, gfx::Rect(kFrameSize),
            kFrameSize, base::Milliseconds(33));
    DeliverFrameAndWait(frame);
  }

  EXPECT_EQ(track1_deliveries, 0);
  EXPECT_EQ(track2_deliveries, 1);

  // Deliver a frame WITH capture.region_capture_rect cropped to a DIFFERENT
  // target (token2). Neither track1 (cropped to token1) nor track2 (uncropped)
  // may receive it.
  const base::Token token2(0x33333333, 0x44444444);
  {
    scoped_refptr<media::VideoFrame> frame =
        media::VideoFrame::CreateZeroInitializedFrame(
            media::PIXEL_FORMAT_I420, gfx::Size(200, 100), gfx::Rect(200, 100),
            gfx::Size(200, 100), base::Milliseconds(66));
    frame->metadata().capture.region_capture_rect = gfx::Rect(0, 0, 200, 100);
    frame->metadata().capture.region_capture_bounds = {
        {token2, gfx::Rect(0, 0, 200, 100)}};
    DeliverFrameAndWait(frame);
  }

  EXPECT_EQ(track1_deliveries, 0);
  EXPECT_EQ(track2_deliveries, 1);

  // Deliver a frame WITH capture.region_capture_rect cropped to token1
  // (simulating GPU single-target crop to token1). track1 (cropped to token1)
  // MUST receive it; track2 (uncropped) must NOT receive it.
  {
    scoped_refptr<media::VideoFrame> frame =
        media::VideoFrame::CreateZeroInitializedFrame(
            media::PIXEL_FORMAT_I420, gfx::Size(200, 100), gfx::Rect(200, 100),
            gfx::Size(200, 100), base::Milliseconds(99));
    frame->metadata().capture.region_capture_rect = gfx::Rect(0, 0, 200, 100);
    frame->metadata().capture.region_capture_bounds = {
        {token1, gfx::Rect(0, 0, 200, 100)}};
    DeliverFrameAndWait(frame);
  }

  EXPECT_EQ(track1_deliveries, 1);
  EXPECT_EQ(track2_deliveries, 1);

  RunSyncOnRenderThread([&] {
    adapter_->RemoveTrack(track1->id());
    adapter_->RemoveTrack(track2->id());
  });
}

// With kRegionCaptureOfClonedTracks disabled, all tracks of a source share a
// single sub-capture target, which is applied on the GPU by Viz. The adapter
// must therefore pass frames through unmodified and never CPU-crop or drop
// them based on a track's own target. Each frame below is one that would be
// CPU-cropped or dropped for some track if the feature were enabled. The test
// delivers full frames so that any such crop shows up as a visible_rect
// smaller than the full frame, and any drop as a missing delivery.
TEST_F(VideoTrackAdapterEncodedTest,
       DeliverFrameUncroppedWhenRegionCaptureOfClonedTracksDisabled) {
  // Must be disabled before tracks are added, since the per-settings adapters
  // cache the feature state on creation.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kRegionCaptureOfClonedTracks);

  std::vector<gfx::Rect> track1_rects;
  int track2_deliveries = 0;

  MediaStreamVideoSourceCallbacks cb1;
  cb1.deliver_frame_cb = base::BindLambdaForTesting(
      [&](scoped_refptr<media::VideoFrame> frame, base::TimeTicks) {
        track1_rects.push_back(frame->visible_rect());
      });
  cb1.frame_dropped_cb = base::DoNothing();
  cb1.encoded_frame_cb = base::DoNothing();
  cb1.settings_cb = base::DoNothing();
  cb1.capture_version_cb = base::DoNothing();
  cb1.format_cb = base::DoNothing();

  MediaStreamVideoSourceCallbacks cb2;
  cb2.deliver_frame_cb =
      base::BindLambdaForTesting([&](scoped_refptr<media::VideoFrame>,
                                     base::TimeTicks) { track2_deliveries++; });
  cb2.frame_dropped_cb = base::DoNothing();
  cb2.encoded_frame_cb = base::DoNothing();
  cb2.settings_cb = base::DoNothing();
  cb2.capture_version_cb = base::DoNothing();
  cb2.format_cb = base::DoNothing();

  auto track1 = AddTrackWithCallbacks(std::move(cb1));
  auto track2 = AddTrackWithCallbacks(std::move(cb2));

  // Give track1 its own target while track2 has none. This divergence is what
  // would trigger per-track CPU cropping and dropping if the feature were
  // enabled; with it disabled, the adapter must ignore it.
  const base::Token token1(0x11111111, 0x22222222);
  RunSyncOnRenderThread(
      [&] { adapter_->SetTrackSubCaptureTarget(track1->id(), token1); });

  const gfx::Size kFrameSize(1920, 1080);

  // Frame 1: full frame with bounds for token1. If enabled, track1 would
  // receive a CPU crop to (10, 20, 100, 200). Here it must be passed through.
  {
    scoped_refptr<media::VideoFrame> frame =
        media::VideoFrame::CreateZeroInitializedFrame(
            media::PIXEL_FORMAT_I420, kFrameSize, gfx::Rect(kFrameSize),
            kFrameSize, base::Milliseconds(33));
    frame->metadata().capture.region_capture_bounds = {
        {token1, gfx::Rect(10, 20, 100, 200)}};
    DeliverFrameAndWait(frame);
  }

  // Frame 2: full frame without bounds for token1. If enabled, track1 would
  // drop it since its target cannot be located. Here it must be delivered.
  {
    scoped_refptr<media::VideoFrame> frame =
        media::VideoFrame::CreateZeroInitializedFrame(
            media::PIXEL_FORMAT_I420, kFrameSize, gfx::Rect(kFrameSize),
            kFrameSize, base::Milliseconds(66));
    DeliverFrameAndWait(frame);
  }

  // Frame 3: frame marked as GPU-cropped via `capture.region_capture_rect`. If
  // enabled, it would be dropped for both tracks: for track2 because it wants
  // uncropped content, and for track1 because its bounds are missing. Here it
  // must be delivered to both. `capture.region_capture_rect` is only metadata,
  // so `visible_rect` stays full and track1 still observes the full frame.
  {
    scoped_refptr<media::VideoFrame> frame =
        media::VideoFrame::CreateZeroInitializedFrame(
            media::PIXEL_FORMAT_I420, kFrameSize, gfx::Rect(kFrameSize),
            kFrameSize, base::Milliseconds(99));
    frame->metadata().capture.region_capture_rect = gfx::Rect(0, 0, 200, 100);
    DeliverFrameAndWait(frame);
  }

  EXPECT_THAT(track1_rects,
              testing::ElementsAre(gfx::Rect(kFrameSize), gfx::Rect(kFrameSize),
                                   gfx::Rect(kFrameSize)));
  EXPECT_EQ(track2_deliveries, 3);

  RunSyncOnRenderThread([&] {
    adapter_->RemoveTrack(track1->id());
    adapter_->RemoveTrack(track2->id());
  });
}

}  // namespace blink
