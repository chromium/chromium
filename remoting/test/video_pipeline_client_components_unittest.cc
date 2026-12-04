// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/test/video_pipeline_client_components.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "remoting/protocol/frame_stats.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/webrtc/api/video/encoded_image.h"
#include "third_party/webrtc/api/video/video_frame.h"
#include "third_party/webrtc/api/video_codecs/sdp_video_format.h"
#include "third_party/webrtc/api/video_codecs/video_decoder.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_frame.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"
#include "third_party/webrtc/modules/video_coding/include/video_error_codes.h"

namespace remoting::test {

namespace {

class RecordingDecodedImageCallback : public webrtc::DecodedImageCallback {
 public:
  int32_t Decoded(webrtc::VideoFrame& decoded_image) override {
    last_width_ = decoded_image.width();
    last_height_ = decoded_image.height();
    last_rtp_timestamp_ = decoded_image.rtp_timestamp();
    decoded_count_++;
    return 0;
  }

  void Decoded(webrtc::VideoFrame& decoded_image,
               std::optional<int32_t> /*decode_time_ms*/,
               std::optional<uint8_t> /*qp*/) override {
    Decoded(decoded_image);
  }

  int decoded_count() const { return decoded_count_; }
  int last_width() const { return last_width_; }
  int last_height() const { return last_height_; }
  uint32_t last_rtp_timestamp() const { return last_rtp_timestamp_; }

 private:
  int decoded_count_ = 0;
  int last_width_ = 0;
  int last_height_ = 0;
  uint32_t last_rtp_timestamp_ = 0;
};

}  // namespace

TEST(FastSinkVideoDecoderTest, EmitsTwoByTwoFramePreservingRtpTimestamp) {
  FastSinkVideoDecoder decoder;
  RecordingDecodedImageCallback callback;
  ASSERT_EQ(decoder.RegisterDecodeCompleteCallback(&callback),
            WEBRTC_VIDEO_CODEC_OK);

  webrtc::EncodedImage encoded;
  encoded.SetRtpTimestamp(424242u);
  EXPECT_EQ(decoder.Decode(encoded, /*render_time_ms=*/0),
            WEBRTC_VIDEO_CODEC_OK);
  EXPECT_EQ(callback.decoded_count(), 1);
  EXPECT_EQ(callback.last_width(), 2);
  EXPECT_EQ(callback.last_height(), 2);
  EXPECT_EQ(callback.last_rtp_timestamp(), 424242u);
}

TEST(FastSinkVideoDecoderTest, DecodeFailsWithoutRegisteredCallback) {
  FastSinkVideoDecoder decoder;
  webrtc::EncodedImage encoded;
  EXPECT_EQ(decoder.Decode(encoded, /*render_time_ms=*/0),
            WEBRTC_VIDEO_CODEC_UNINITIALIZED);

  RecordingDecodedImageCallback callback;
  ASSERT_EQ(decoder.RegisterDecodeCompleteCallback(&callback),
            WEBRTC_VIDEO_CODEC_OK);
  EXPECT_EQ(decoder.Release(), WEBRTC_VIDEO_CODEC_OK);
  EXPECT_EQ(decoder.Decode(encoded, /*render_time_ms=*/0),
            WEBRTC_VIDEO_CODEC_UNINITIALIZED);
  EXPECT_EQ(callback.decoded_count(), 0);
}

TEST(FastSinkVideoDecoderFactoryTest, AdvertisesAllHostNegotiableCodecs) {
  FastSinkVideoDecoderFactory factory;
  const std::vector<webrtc::SdpVideoFormat> formats =
      factory.GetSupportedFormats();
  EXPECT_TRUE(webrtc::SdpVideoFormat::VP8().IsCodecInList(formats));
  EXPECT_TRUE(webrtc::SdpVideoFormat::VP9Profile0().IsCodecInList(formats));
  EXPECT_TRUE(webrtc::SdpVideoFormat::VP9Profile1().IsCodecInList(formats));
  EXPECT_TRUE(webrtc::SdpVideoFormat::AV1Profile0().IsCodecInList(formats));
  EXPECT_TRUE(webrtc::SdpVideoFormat::AV1Profile1().IsCodecInList(formats));
  EXPECT_TRUE(webrtc::SdpVideoFormat::H264().IsCodecInList(formats));
}

TEST(PipelineVideoRendererTest, RecyclesSameSizeDesktopFrames) {
  PipelineVideoRenderer renderer;
  const webrtc::DesktopSize kSize(64, 64);

  std::unique_ptr<webrtc::DesktopFrame> first = renderer.AllocateFrame(kSize);
  ASSERT_TRUE(first);
  // BasicDesktopFrame zero-initializes its buffer; writing a sentinel proves
  // the buffer was recycled rather than freshly allocated at the same address.
  ASSERT_EQ(*first->data(), 0u);
  *first->data() = 0xAB;
  const webrtc::DesktopFrame* first_ptr = first.get();

  bool done_called = false;
  renderer.DrawFrame(std::move(first),
                     base::BindLambdaForTesting([&]() { done_called = true; }));
  EXPECT_TRUE(done_called);
  EXPECT_TRUE(renderer.last_rendered_frame_size().equals(kSize));

  std::unique_ptr<webrtc::DesktopFrame> second = renderer.AllocateFrame(kSize);
  ASSERT_TRUE(second);
  EXPECT_EQ(second.get(), first_ptr);
  EXPECT_EQ(*second->data(), 0xAB);
}

TEST(PipelineVideoRendererTest, DoesNotRecycleMismatchedSizeFrames) {
  PipelineVideoRenderer renderer;
  const webrtc::DesktopSize kSmall(32, 32);
  const webrtc::DesktopSize kLarge(64, 64);

  std::unique_ptr<webrtc::DesktopFrame> small_frame =
      renderer.AllocateFrame(kSmall);
  ASSERT_TRUE(small_frame);
  *small_frame->data() = 0xAB;
  renderer.DrawFrame(std::move(small_frame), base::DoNothing());

  std::unique_ptr<webrtc::DesktopFrame> large_frame =
      renderer.AllocateFrame(kLarge);
  ASSERT_TRUE(large_frame);
  EXPECT_TRUE(large_frame->size().equals(kLarge));
  EXPECT_EQ(*large_frame->data(), 0u);
}

TEST(PipelineVideoRendererTest, FiresWarmupThenRecordsSamples) {
  PipelineVideoRenderer renderer;
  bool warmup_fired = false;
  renderer.SetWarmupCompleteCallback(
      base::BindLambdaForTesting([&]() { warmup_fired = true; }));
  renderer.StartRecording(4);

  protocol::FrameStats warmup_stats;
  warmup_stats.host_stats.frame_size = 100;
  renderer.OnVideoFrameStats(warmup_stats);
  EXPECT_TRUE(warmup_fired);

  protocol::FrameStats recorded_stats;
  recorded_stats.host_stats.frame_size = 512;
  renderer.OnVideoFrameStats(recorded_stats);

  renderer.StopRecording();
  protocol::FrameStats post_stop_stats;
  post_stop_stats.host_stats.frame_size = 900;
  renderer.OnVideoFrameStats(post_stop_stats);

  std::vector<VideoPipelineFrameSample> samples = renderer.TakeSamples();
  ASSERT_EQ(samples.size(), 1u);
  EXPECT_EQ(samples[0].frame_size_bytes, 512u);
}

}  // namespace remoting::test
