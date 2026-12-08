// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/test/video_pipeline_runner.h"

#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/synchronization/lock.h"
#include "base/task/thread_pool.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "remoting/protocol/desktop_capturer.h"
#include "remoting/protocol/desktop_capturer_wrapper.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/webrtc/api/video/video_common.h"
#include "third_party/webrtc/api/video_codecs/sdp_video_format.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_capturer.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_frame.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"

namespace remoting::test {

namespace {

constexpr int kTestWidth = 128;
constexpr int kTestHeight = 128;

// Generates deterministic uniform solid-color frames whose pixel byte value
// changes every frame so every frame produces non-empty dirty regions and
// encoded RTP packets.
class AnimatedTestScreenCapturer : public webrtc::DesktopCapturer {
 public:
  explicit AnimatedTestScreenCapturer(
      base::RepeatingClosure on_frame_captured = {})
      : on_frame_captured_(std::move(on_frame_captured)) {}
  ~AnimatedTestScreenCapturer() override = default;

  void Start(Callback* callback) override { callback_ = callback; }

  void CaptureFrame() override {
    const webrtc::DesktopSize size(kTestWidth, kTestHeight);
    auto frame =
        std::make_unique<webrtc::BasicDesktopFrame>(size, webrtc::FOURCC_ARGB);
    std::vector<uint8_t> pixels(
        static_cast<size_t>(kTestWidth) * kTestHeight *
            webrtc::DesktopFrame::kBytesPerPixel,
        static_cast<uint8_t>((frame_index_ * 37) & 0xFF));
    frame->CopyPixelsFrom(pixels.data(),
                          kTestWidth * webrtc::DesktopFrame::kBytesPerPixel,
                          webrtc::DesktopRect::MakeSize(size));
    frame_index_++;
    frame->mutable_updated_region()->SetRect(
        webrtc::DesktopRect::MakeSize(size));
    frame->set_capture_time_ms(1);
    callback_->OnCaptureResult(Result::SUCCESS, std::move(frame));
    if (on_frame_captured_) {
      on_frame_captured_.Run();
    }
  }

  bool GetSourceList(SourceList* /*sources*/) override { return true; }
  bool SelectSource(SourceId /*id*/) override { return true; }

 private:
  base::RepeatingClosure on_frame_captured_;
  raw_ptr<Callback> callback_ = nullptr;
  int frame_index_ = 0;
};

// Thread-safe helper bridging the main thread (`StartWindow()`) and capture
// thread (`OnFrameCaptured()`). `window_started`, `post_window_captures`, and
// `stop_callback` are synchronized via `lock`; once `target_captures` frames
// arrive after the window starts, `stop_callback` is extracted under lock and
// posted to `base::ThreadPool`.
struct CrossThreadStopController
    : public base::RefCountedThreadSafe<CrossThreadStopController> {
  explicit CrossThreadStopController(int target_post_window_captures)
      : target_captures(target_post_window_captures) {}

  void StartWindow(VideoPipelineRunner::StopAndDrainCallback callback) {
    base::AutoLock auto_lock(lock);
    window_started = true;
    stop_callback = std::move(callback);
  }

  void OnFrameCaptured() {
    VideoPipelineRunner::StopAndDrainCallback callback_to_run;
    {
      base::AutoLock auto_lock(lock);
      if (!window_started || !stop_callback) {
        return;
      }
      if (++post_window_captures >= target_captures) {
        callback_to_run = std::move(stop_callback);
      }
    }
    if (callback_to_run) {
      base::ThreadPool::PostTask(
          FROM_HERE,
          base::BindOnce(std::move(callback_to_run), base::Milliseconds(500)));
    }
  }

  const int target_captures;
  base::Lock lock;
  bool window_started GUARDED_BY(lock) = false;
  int post_window_captures GUARDED_BY(lock) = 0;
  VideoPipelineRunner::StopAndDrainCallback stop_callback GUARDED_BY(lock);

 private:
  friend class base::RefCountedThreadSafe<CrossThreadStopController>;
  ~CrossThreadStopController() = default;
};

}  // namespace

class VideoPipelineRunnerTest : public testing::Test {
 protected:
  std::unique_ptr<DesktopCapturer> CreateAnimatedCapturer(
      base::RepeatingClosure on_frame_captured = {}) {
    return std::make_unique<DesktopCapturerWrapper>(
        std::make_unique<AnimatedTestScreenCapturer>(
            std::move(on_frame_captured)));
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::MainThreadType::IO};
};

TEST_F(VideoPipelineRunnerTest, TransportOnlyUsesSinkDecoderAndCollectsStats) {
  VideoPipelineRunOptions options;
  options.preferred_video_format = webrtc::SdpVideoFormat::VP9Profile0();
  options.client_mode = VideoPipelineClientMode::kTransportOnly;
  options.target_fps = 60;

  VideoPipelineRunner runner;
  VideoPipelineRunResult result = runner.RunUntilFramesDelivered(
      options, CreateAnimatedCapturer(), /*target_delivered_frames=*/3);

  EXPECT_FALSE(result.session_failed);
  EXPECT_GE(result.samples.size(), 3u);
  // WebrtcVideoEncoderWrapper can emit extrapolated top-off refinement frames
  // without additional captures, so delivered samples may exceed captures.
  EXPECT_GT(result.frames_captured, 0u);
  EXPECT_GT(result.total_encoded_bytes, 0u);
  EXPECT_GE(result.encode_latency.count, 3u);
  EXPECT_TRUE(
      result.last_rendered_frame_size.equals(webrtc::DesktopSize(2, 2)));
}

TEST_F(VideoPipelineRunnerTest,
       FullDecodeAndRenderProducesFullResolutionFrames) {
  VideoPipelineRunOptions options;
  options.preferred_video_format = webrtc::SdpVideoFormat::VP9Profile0();
  options.client_mode = VideoPipelineClientMode::kFullDecodeAndRender;
  options.target_fps = 60;

  VideoPipelineRunner runner;
  VideoPipelineRunResult result = runner.RunUntilFramesDelivered(
      options, CreateAnimatedCapturer(), /*target_delivered_frames=*/3);

  EXPECT_FALSE(result.session_failed);
  EXPECT_GE(result.samples.size(), 3u);
  // Extrapolated top-off refinement frames can be delivered without new
  // captures, so delivered samples may exceed captures.
  EXPECT_GT(result.frames_captured, 0u);
  EXPECT_GT(result.total_encoded_bytes, 0u);
  EXPECT_GE(result.client_yuv_to_rgb_latency.count, 3u);
  EXPECT_TRUE(result.last_rendered_frame_size.equals(
      webrtc::DesktopSize(kTestWidth, kTestHeight)));
}

TEST_F(VideoPipelineRunnerTest,
       RunSupportsTimedWindowCrossThreadStopAndBitrate) {
  VideoPipelineRunOptions options;
  options.preferred_video_format = webrtc::SdpVideoFormat::VP9Profile0();
  options.client_mode = VideoPipelineClientMode::kTransportOnly;
  options.target_fps = 60;
  options.bitrate_kbps = 2000;

  bool window_started = false;
  auto controller = base::MakeRefCounted<CrossThreadStopController>(
      /*target_post_window_captures=*/10);
  VideoPipelineRunner runner;
  VideoPipelineRunResult result = runner.Run(
      options,
      CreateAnimatedCapturer(base::BindRepeating(
          &CrossThreadStopController::OnFrameCaptured, controller)),
      base::BindLambdaForTesting(
          [&](VideoPipelineRunner::StopAndDrainCallback stop_and_drain) {
            window_started = true;
            controller->StartWindow(std::move(stop_and_drain));
          }));

  EXPECT_TRUE(window_started);
  EXPECT_FALSE(result.session_failed);
  EXPECT_GT(result.frames_captured, 0u);
  EXPECT_FALSE(result.samples.empty());
  EXPECT_GT(result.total_encoded_bytes, 0u);
  EXPECT_GT(result.stream_wall_ms, 0.0);
  EXPECT_GT(result.delivered_fps, 0.0);
}

TEST_F(VideoPipelineRunnerTest, RunReturnsIfStopCallbackIsDropped) {
  VideoPipelineRunOptions options;
  options.preferred_video_format = webrtc::SdpVideoFormat::VP9Profile0();
  options.client_mode = VideoPipelineClientMode::kTransportOnly;
  options.target_fps = 60;

  bool window_started = false;
  VideoPipelineRunner runner;
  VideoPipelineRunResult result = runner.Run(
      options, CreateAnimatedCapturer(),
      base::BindLambdaForTesting(
          [&](VideoPipelineRunner::StopAndDrainCallback /*stop_and_drain*/) {
            window_started = true;
          }));

  EXPECT_TRUE(window_started);
  EXPECT_FALSE(result.session_failed);
  EXPECT_GT(result.stream_wall_ms, 0.0);
}

}  // namespace remoting::test
