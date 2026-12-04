// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Client-side components used by in-process video pipeline tests and
// benchmarks: a lightweight sink decoder/factory for transport-only runs
// (`FastSinkVideoDecoder`, `FastSinkVideoDecoderFactory`) and a headless,
// buffer-pooling `VideoRenderer` (`PipelineVideoRenderer`) that records paired
// per-frame telemetry. Session setup and runner orchestration live elsewhere
// (e.g., `VideoPipelineRunner`).

#ifndef REMOTING_TEST_VIDEO_PIPELINE_CLIENT_COMPONENTS_H_
#define REMOTING_TEST_VIDEO_PIPELINE_CLIENT_COMPONENTS_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/sequence_checker.h"
#include "base/thread_annotations.h"
#include "remoting/protocol/frame_consumer.h"
#include "remoting/protocol/frame_stats.h"
#include "remoting/protocol/video_renderer.h"
#include "remoting/test/video_pipeline_telemetry.h"
#include "third_party/webrtc/api/scoped_refptr.h"
#include "third_party/webrtc/api/video_codecs/sdp_video_format.h"
#include "third_party/webrtc/api/video_codecs/video_decoder.h"
#include "third_party/webrtc/api/video_codecs/video_decoder_factory.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"

namespace webrtc {
class DesktopFrame;
class EncodedImage;
class Environment;
class I420Buffer;
}  // namespace webrtc

namespace remoting::test {

// Lightweight sink decoder for transport-only pipeline runs: accepts real
// RTP-reassembled encoded frames and emits a cached 2x2 black I420 frame
// carrying the incoming `rtp_timestamp` so `WebrtcVideoRendererAdapter` and
// `ClientVideoStatsDispatcher` pair every frame's `HostFrameStats` without
// spending CPU on software video decoding or full-resolution YUV->RGB work.
class FastSinkVideoDecoder : public webrtc::VideoDecoder {
 public:
  FastSinkVideoDecoder();
  FastSinkVideoDecoder(const FastSinkVideoDecoder&) = delete;
  FastSinkVideoDecoder& operator=(const FastSinkVideoDecoder&) = delete;
  ~FastSinkVideoDecoder() override;

  // webrtc::VideoDecoder implementation.
  bool Configure(const Settings& settings) override;
  int32_t Decode(const webrtc::EncodedImage& input_image,
                 int64_t render_time_ms) override;
  int32_t RegisterDecodeCompleteCallback(
      webrtc::DecodedImageCallback* callback) override;
  int32_t Release() override;
  DecoderInfo GetDecoderInfo() const override;

 private:
  raw_ptr<webrtc::DecodedImageCallback> callback_ = nullptr;
  webrtc::scoped_refptr<webrtc::I420Buffer> placeholder_buffer_;
};

// Decoder factory that always instantiates `FastSinkVideoDecoder` while
// advertising all builtin WebRTC decoder formats plus any host-negotiable CRD
// codecs (such as H.264) that may lack a software decoder in the current build.
class FastSinkVideoDecoderFactory : public webrtc::VideoDecoderFactory {
 public:
  FastSinkVideoDecoderFactory();
  FastSinkVideoDecoderFactory(const FastSinkVideoDecoderFactory&) = delete;
  FastSinkVideoDecoderFactory& operator=(const FastSinkVideoDecoderFactory&) =
      delete;
  ~FastSinkVideoDecoderFactory() override;

  // webrtc::VideoDecoderFactory implementation.
  std::vector<webrtc::SdpVideoFormat> GetSupportedFormats() const override;
  std::unique_ptr<webrtc::VideoDecoder> Create(
      const webrtc::Environment& env,
      const webrtc::SdpVideoFormat& format) override;

 private:
  std::unique_ptr<webrtc::VideoDecoderFactory> builtin_factory_;
};

// Headless client `VideoRenderer` for pipeline benchmarks. Unlike
// `protocol::FakeVideoRenderer` (which allocates per frame and retains every
// frame in memory), this class recycles a small pool of `BasicDesktopFrame`
// buffers to avoid 4K page-fault churn and unbounded memory growth while
// collecting paired `FrameStats`. `DrawFrame()` invokes `done` inline without
// modeling OS presentation/compositor cost, so `client_render_ms` stays near
// zero by design.
//
// Sequence-affine: all methods and destruction must occur on the sequence on
// which the instance is constructed.
class PipelineVideoRenderer : public protocol::VideoRenderer,
                              public protocol::FrameConsumer,
                              public protocol::FrameStatsConsumer {
 public:
  PipelineVideoRenderer();
  PipelineVideoRenderer(const PipelineVideoRenderer&) = delete;
  PipelineVideoRenderer& operator=(const PipelineVideoRenderer&) = delete;
  ~PipelineVideoRenderer() override;

  // Sets a one-shot callback invoked on the first received frame stats; that
  // warm-up frame is consumed without being recorded as a sample.
  void SetWarmupCompleteCallback(base::OnceClosure cb);

  // Sets a callback invoked with the updated sample count after each recorded
  // frame sample.
  void SetOnSampleRecordedCallback(
      base::RepeatingCallback<void(size_t sample_count)> cb);

  // Clears any previously recorded samples, reserves capacity for
  // `reserve_count` entries, and enables sample recording.
  void StartRecording(size_t reserve_count);

  // Disables recording of subsequent frame stats without clearing already
  // collected samples.
  void StopRecording();

  // Moves and returns all recorded frame samples, leaving the internal buffer
  // empty.
  std::vector<VideoPipelineFrameSample> TakeSamples();

  // Returns the dimensions of the most recently drawn frame (or empty if no
  // frame has been drawn yet).
  const webrtc::DesktopSize& last_rendered_frame_size() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return last_rendered_frame_size_;
  }

  // protocol::VideoRenderer implementation.
  bool Initialize(const ClientContext& client_context,
                  protocol::FrameStatsConsumer* stats_consumer) override;
  protocol::VideoStub* GetVideoStub() override;
  protocol::FrameConsumer* GetFrameConsumer() override;
  protocol::FrameStatsConsumer* GetFrameStatsConsumer() override;

  // protocol::FrameConsumer implementation.
  std::unique_ptr<webrtc::DesktopFrame> AllocateFrame(
      const webrtc::DesktopSize& size) override;
  void DrawFrame(std::unique_ptr<webrtc::DesktopFrame> frame,
                 base::OnceClosure done) override;
  PixelFormat GetPixelFormat() override;

  // protocol::FrameStatsConsumer implementation.
  void OnVideoFrameStats(const protocol::FrameStats& stats) override;

 private:
  SEQUENCE_CHECKER(sequence_checker_);
  std::vector<std::unique_ptr<webrtc::DesktopFrame>> frame_pool_
      GUARDED_BY_CONTEXT(sequence_checker_);
  webrtc::DesktopSize last_rendered_frame_size_
      GUARDED_BY_CONTEXT(sequence_checker_);
  base::OnceClosure on_warmup_frame_ GUARDED_BY_CONTEXT(sequence_checker_);
  base::RepeatingCallback<void(size_t)> on_sample_recorded_
      GUARDED_BY_CONTEXT(sequence_checker_);
  bool recording_ GUARDED_BY_CONTEXT(sequence_checker_) = false;
  std::vector<VideoPipelineFrameSample> samples_
      GUARDED_BY_CONTEXT(sequence_checker_);
};

}  // namespace remoting::test

#endif  // REMOTING_TEST_VIDEO_PIPELINE_CLIENT_COMPONENTS_H_
