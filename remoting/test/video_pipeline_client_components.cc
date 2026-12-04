// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/test/video_pipeline_client_components.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/sequence_checker.h"
#include "remoting/protocol/frame_consumer.h"
#include "remoting/protocol/frame_stats.h"
#include "remoting/test/video_pipeline_telemetry.h"
#include "third_party/webrtc/api/environment/environment.h"
#include "third_party/webrtc/api/video/encoded_image.h"
#include "third_party/webrtc/api/video/i420_buffer.h"
#include "third_party/webrtc/api/video/video_common.h"
#include "third_party/webrtc/api/video/video_frame.h"
#include "third_party/webrtc/api/video_codecs/builtin_video_decoder_factory.h"
#include "third_party/webrtc/api/video_codecs/sdp_video_format.h"
#include "third_party/webrtc/api/video_codecs/video_decoder.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_frame.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_region.h"
#include "third_party/webrtc/modules/video_coding/include/video_error_codes.h"

namespace remoting::test {

FastSinkVideoDecoder::FastSinkVideoDecoder() {
  placeholder_buffer_ = webrtc::I420Buffer::Create(2, 2);
  webrtc::I420Buffer::SetBlack(placeholder_buffer_.get());
}

FastSinkVideoDecoder::~FastSinkVideoDecoder() = default;

bool FastSinkVideoDecoder::Configure(const Settings& /*settings*/) {
  return true;
}

int32_t FastSinkVideoDecoder::Decode(const webrtc::EncodedImage& input_image,
                                     int64_t /*render_time_ms*/) {
  if (!callback_) {
    return WEBRTC_VIDEO_CODEC_UNINITIALIZED;
  }
  webrtc::VideoFrame decoded_frame =
      webrtc::VideoFrame::Builder()
          .set_video_frame_buffer(placeholder_buffer_)
          .set_rtp_timestamp(input_image.RtpTimestamp())
          .set_timestamp_us(0)
          .build();
  callback_->Decoded(decoded_frame, /*decode_time_ms=*/0, /*qp=*/std::nullopt);
  return WEBRTC_VIDEO_CODEC_OK;
}

int32_t FastSinkVideoDecoder::RegisterDecodeCompleteCallback(
    webrtc::DecodedImageCallback* callback) {
  callback_ = callback;
  return WEBRTC_VIDEO_CODEC_OK;
}

int32_t FastSinkVideoDecoder::Release() {
  callback_ = nullptr;
  return WEBRTC_VIDEO_CODEC_OK;
}

webrtc::VideoDecoder::DecoderInfo FastSinkVideoDecoder::GetDecoderInfo() const {
  DecoderInfo info;
  info.implementation_name = "RemotingFastSinkVideoDecoder";
  info.is_hardware_accelerated = false;
  return info;
}

FastSinkVideoDecoderFactory::FastSinkVideoDecoderFactory()
    : builtin_factory_(webrtc::CreateBuiltinVideoDecoderFactory()) {}

FastSinkVideoDecoderFactory::~FastSinkVideoDecoderFactory() = default;

std::vector<webrtc::SdpVideoFormat>
FastSinkVideoDecoderFactory::GetSupportedFormats() const {
  std::vector<webrtc::SdpVideoFormat> formats =
      builtin_factory_->GetSupportedFormats();
  const webrtc::SdpVideoFormat kRequiredFormats[] = {
      webrtc::SdpVideoFormat::VP8(),
      webrtc::SdpVideoFormat::VP9Profile0(),
      webrtc::SdpVideoFormat::VP9Profile1(),
      webrtc::SdpVideoFormat::AV1Profile0(),
      webrtc::SdpVideoFormat::AV1Profile1(),
      webrtc::SdpVideoFormat::H264(),
  };
  for (const auto& format : kRequiredFormats) {
    if (!format.IsCodecInList(formats)) {
      formats.push_back(format);
    }
  }
  return formats;
}

std::unique_ptr<webrtc::VideoDecoder> FastSinkVideoDecoderFactory::Create(
    const webrtc::Environment& /*env*/,
    const webrtc::SdpVideoFormat& /*format*/) {
  return std::make_unique<FastSinkVideoDecoder>();
}

PipelineVideoRenderer::PipelineVideoRenderer() = default;

PipelineVideoRenderer::~PipelineVideoRenderer() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void PipelineVideoRenderer::SetWarmupCompleteCallback(base::OnceClosure cb) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  on_warmup_frame_ = std::move(cb);
}

void PipelineVideoRenderer::SetOnSampleRecordedCallback(
    base::RepeatingCallback<void(size_t sample_count)> cb) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  on_sample_recorded_ = std::move(cb);
}

void PipelineVideoRenderer::StartRecording(size_t reserve_count) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  samples_.clear();
  samples_.reserve(reserve_count);
  recording_ = true;
}

void PipelineVideoRenderer::StopRecording() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  recording_ = false;
}

std::vector<VideoPipelineFrameSample> PipelineVideoRenderer::TakeSamples() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return std::exchange(samples_, {});
}

bool PipelineVideoRenderer::Initialize(
    const ClientContext& /*client_context*/,
    protocol::FrameStatsConsumer* /*stats_consumer*/) {
  return true;
}

protocol::VideoStub* PipelineVideoRenderer::GetVideoStub() {
  return nullptr;
}

protocol::FrameConsumer* PipelineVideoRenderer::GetFrameConsumer() {
  return this;
}

protocol::FrameStatsConsumer* PipelineVideoRenderer::GetFrameStatsConsumer() {
  return this;
}

std::unique_ptr<webrtc::DesktopFrame> PipelineVideoRenderer::AllocateFrame(
    const webrtc::DesktopSize& size) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  while (!frame_pool_.empty()) {
    std::unique_ptr<webrtc::DesktopFrame> candidate =
        std::move(frame_pool_.back());
    frame_pool_.pop_back();
    if (candidate->size().equals(size)) {
      candidate->mutable_updated_region()->Clear();
      return candidate;
    }
  }
  return std::make_unique<webrtc::BasicDesktopFrame>(size, webrtc::FOURCC_ARGB);
}

void PipelineVideoRenderer::DrawFrame(
    std::unique_ptr<webrtc::DesktopFrame> frame,
    base::OnceClosure done) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  constexpr size_t kMaxPooledFrames = 3;
  if (frame) {
    last_rendered_frame_size_ = frame->size();
    if (frame_pool_.size() < kMaxPooledFrames) {
      frame_pool_.push_back(std::move(frame));
    }
  }
  if (done) {
    std::move(done).Run();
  }
}

protocol::FrameConsumer::PixelFormat PipelineVideoRenderer::GetPixelFormat() {
  return FORMAT_BGRA;
}

void PipelineVideoRenderer::OnVideoFrameStats(
    const protocol::FrameStats& stats) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (on_warmup_frame_) {
    std::move(on_warmup_frame_).Run();
    return;
  }
  if (!recording_) {
    return;
  }

  samples_.push_back(VideoPipelineFrameSample::FromFrameStats(stats));
  if (on_sample_recorded_) {
    on_sample_recorded_.Run(samples_.size());
  }
}

}  // namespace remoting::test
