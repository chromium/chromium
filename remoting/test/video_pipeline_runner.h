// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_TEST_VIDEO_PIPELINE_RUNNER_H_
#define REMOTING_TEST_VIDEO_PIPELINE_RUNNER_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "base/functional/callback_forward.h"
#include "base/time/time.h"
#include "remoting/base/session_options.h"
#include "remoting/test/video_pipeline_telemetry.h"
#include "third_party/webrtc/api/video_codecs/sdp_video_format.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_capture_types.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"

namespace remoting {
class DesktopCapturer;
}  // namespace remoting

namespace remoting::test {

enum class VideoPipelineClientMode {
  // Terminates RTP/SRTP/UDP/RTCP/TWCC and pairs `FrameStats` via a lightweight
  // 2x2 black I420 sink decoder so client software pixel decoding does not
  // compete for host CPU.
  kTransportOnly,
  // Runs full built-in WebRTC software video decoding and parallel YUV-to-RGB
  // conversion in `WebrtcVideoRendererAdapter`.
  kFullDecodeAndRender,
};

struct VideoPipelineRunOptions {
  VideoPipelineRunOptions();
  VideoPipelineRunOptions(const VideoPipelineRunOptions&);
  VideoPipelineRunOptions& operator=(const VideoPipelineRunOptions&);
  ~VideoPipelineRunOptions();

  SessionOptions session_options;
  webrtc::SdpVideoFormat preferred_video_format =
      webrtc::SdpVideoFormat::VP9Profile0();
  VideoPipelineClientMode client_mode = VideoPipelineClientMode::kTransportOnly;
  // Non-negative screen ID exercises the production multi-stream
  // `"screen_stream_<id>"` path; pass `webrtc::kFullDesktopScreenId` for the
  // legacy single-stream label.
  webrtc::ScreenId screen_id = 0;
  int target_fps = 30;
  // Optional fixed target bitrate in kbps (`<= 0` leaves WebRTC BWE
  // unconstrained).
  int bitrate_kbps = 0;
  size_t reserve_samples = 256;
};

struct VideoPipelineRunResult {
  VideoPipelineRunResult();
  VideoPipelineRunResult(VideoPipelineRunResult&&) noexcept;
  VideoPipelineRunResult& operator=(VideoPipelineRunResult&&) noexcept;
  ~VideoPipelineRunResult();

  // Set to true if the session or transport closed or failed unexpectedly
  // before the run completed.
  bool session_failed = false;

  size_t frames_captured = 0;
  int64_t total_captured_pixels = 0;
  int64_t updated_captured_pixels = 0;
  double updated_area_percent = 0.0;
  double stream_wall_ms = 0.0;
  double delivered_fps = 0.0;
  double achieved_bitrate_kbps = 0.0;
  int webrtc_bwe_kbps = 0;
  size_t total_encoded_bytes = 0;
  size_t max_frame_bytes = 0;
  double mean_frame_quality = 0.0;
  webrtc::DesktopSize last_captured_frame_size;
  webrtc::DesktopSize last_rendered_frame_size;

  LatencyStats capture_latency;
  LatencyStats capture_overhead_latency;
  LatencyStats encode_pending_latency;
  LatencyStats encode_latency;
  LatencyStats host_pipeline_latency;
  LatencyStats client_yuv_to_rgb_latency;
  LatencyStats client_render_latency;

  std::vector<VideoPipelineFrameSample> samples;
};

// Runs an in-process CRD WebRTC video session (`WebrtcConnectionToClient` <->
// `FakeSession` <-> `WebrtcConnectionToHost`) over real loopback UDP sockets
// and collects per-frame host and client pipeline telemetry.
//
// Note: Temporarily overrides process-global `WebrtcTransport` test teardown
// polling state during a run; do not run multiple `VideoPipelineRunner`
// instances concurrently in the same process.
class VideoPipelineRunner {
 public:
  // Thread-safe callback invoked by `TimedWindowCallback` (or a background
  // capture thread) to stop capture recording immediately, stamp the end of the
  // timed stream window, wait `drain_delay` for in-flight encoded RTP/SCTP
  // frames to arrive at the client, and finish the run.
  using StopAndDrainCallback =
      base::OnceCallback<void(base::TimeDelta drain_delay)>;

  // Invoked on the main thread after 1 end-to-end warm-up frame has completed
  // SDP negotiation, DTLS/SRTP setup, encoder initialization, and SCTP
  // `video_stats` channel establishment.
  using TimedWindowCallback =
      base::OnceCallback<void(StopAndDrainCallback stop_and_drain)>;

  VideoPipelineRunner();
  VideoPipelineRunner(const VideoPipelineRunner&) = delete;
  VideoPipelineRunner& operator=(const VideoPipelineRunner&) = delete;
  ~VideoPipelineRunner();

  // Connects the loopback session, warms up the pipeline with 1 frame, starts
  // recording, invokes non-null `on_timed_window_started`, and runs until
  // `stop_and_drain` completes (or is dropped) or the session terminates.
  VideoPipelineRunResult Run(const VideoPipelineRunOptions& options,
                             std::unique_ptr<DesktopCapturer> desktop_capturer,
                             TimedWindowCallback on_timed_window_started);

  // Convenience overload for deterministic tests: warms up with 1 frame, then
  // records until `target_delivered_frames` `FrameStats` samples arrive.
  VideoPipelineRunResult RunUntilFramesDelivered(
      const VideoPipelineRunOptions& options,
      std::unique_ptr<DesktopCapturer> desktop_capturer,
      size_t target_delivered_frames);
};

}  // namespace remoting::test

#endif  // REMOTING_TEST_VIDEO_PIPELINE_RUNNER_H_
