// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_CAST_SENDER_PERFORMANCE_METRICS_OVERLAY_H_
#define MEDIA_CAST_SENDER_PERFORMANCE_METRICS_OVERLAY_H_

#include <stdint.h>

#include <optional>
#include <vector>

#include "base/containers/circular_deque.h"
#include "base/memory/scoped_refptr.h"
#include "base/time/time.h"
#include "media/base/video_codecs.h"
#include "media/base/video_frame.h"

namespace media::cast {

// Diagnostic telemetry rendered by PerformanceMetricsOverlay onto outgoing
// Cast Streaming video frames when kCastStreamingPerformanceOverlay is enabled.
struct PerformanceOverlayMetrics {
  VideoCodec video_codec = VideoCodec::kUnknown;
  bool is_hardware_encoder = false;
  bool in_low_latency_mode = false;

  double fps = 0.0;
  base::TimeDelta stream_timecode;
  base::TimeDelta capture_duration;

  int target_bitrate_bps = 0;
  int estimated_bandwidth_bps = 0;
  base::TimeDelta rtt;
  base::TimeDelta target_playout_delay;

  int in_flight_frames = 0;
  int frames_in_encoder = 0;
  int dropped_frames = 0;

  base::TimeDelta encode_time;
  int encoded_frame_bytes = 0;

  // Negative / nullopt indicates the encoder did not report the metric.
  double encoder_utilization = -1.0;
  std::optional<double> lossiness;
};

// Pixel geometry of the overlay card for a given visible frame size. Exposed
// so tests can inspect overlay regions without duplicating layout constants.
struct PerformanceOverlayLayout {
  float font_size = 16.0f;
  int line_height = 0;

  // Anchored `margin` pixels from the top-left corner of the visible rect.
  int margin = 0;
  int padding = 0;
  int box_width = 0;
  int box_height = 0;

  int bar_width = 0;
  int bar_height = 0;
  int first_bar_y = 0;
  int bar_pitch = 0;
  int max_chars_per_line = 0;
};

// Smooths high-frequency per-frame overlay metrics over a rolling time window
// and holds the displayed snapshot steady between refresh intervals so live
// numbers and utilization bars remain readable during playback.
class PerformanceMetricsSmoother {
 public:
  struct Config {
    base::TimeDelta smoothing_window = base::Seconds(1);
    base::TimeDelta refresh_interval = base::Milliseconds(500);
  };

  PerformanceMetricsSmoother();
  explicit PerformanceMetricsSmoother(Config config);
  ~PerformanceMetricsSmoother();
  PerformanceMetricsSmoother(const PerformanceMetricsSmoother&) = delete;
  PerformanceMetricsSmoother& operator=(const PerformanceMetricsSmoother&) =
      delete;

  // Records `sample` at `now` and returns the smoothed metrics snapshot to
  // draw. The displayed snapshot updates immediately on the first call, on
  // structural stream changes (codec, HW/SW encoder, or low-latency mode), and
  // whenever `refresh_interval` has elapsed since the previous refresh.
  const PerformanceOverlayMetrics& Update(
      base::TimeTicks now,
      const PerformanceOverlayMetrics& sample);

  // Monotonically incremented whenever the displayed snapshot refreshes.
  uint64_t generation() const { return generation_; }

 private:
  struct TimedSample {
    base::TimeTicks timestamp;
    double fps = 0.0;
    base::TimeDelta capture_duration;
    base::TimeDelta rtt;
    int in_flight_frames = 0;
    int frames_in_encoder = 0;
    base::TimeDelta encode_time;
    int encoded_frame_bytes = 0;
    double encoder_utilization = -1.0;
    std::optional<double> lossiness;
  };

  void RefreshSnapshot(base::TimeTicks now,
                       const PerformanceOverlayMetrics& latest);

  const Config config_;
  base::circular_deque<TimedSample> samples_;
  std::optional<base::TimeTicks> last_refresh_time_;
  std::optional<PerformanceOverlayMetrics> displayed_;
  uint64_t generation_ = 0;
};

// Computes the pixel geometry of the overlay for a frame of the given visible
// dimensions.
PerformanceOverlayLayout ComputePerformanceOverlayLayout(int frame_width,
                                                         int frame_height);

// Tracks per-frame encode timing and rolling FPS, smooths telemetry samples,
// and renders the performance overlay onto outgoing video frames.
class PerformanceOverlay {
 public:
  PerformanceOverlay();
  ~PerformanceOverlay();
  PerformanceOverlay(const PerformanceOverlay&) = delete;
  PerformanceOverlay& operator=(const PerformanceOverlay&) = delete;

  // Records an encoded frame completion to update rolling FPS, encode time,
  // and encoded frame size.
  void OnFrameEncoded(base::TimeTicks now,
                      base::TimeTicks encode_start_time,
                      base::TimeTicks encode_completion_time,
                      int encoded_frame_bytes);

  // Populates tracked frame metrics (FPS, stream timecode, capture duration,
  // encode time, and encoded bytes) onto `metrics`, smooths the sample, and
  // renders the overlay onto a copy of `video_frame`.
  scoped_refptr<VideoFrame> Render(base::TimeTicks now,
                                   PerformanceOverlayMetrics metrics,
                                   scoped_refptr<VideoFrame> video_frame);

 private:
  struct CachedHud {
    CachedHud();
    ~CachedHud();

    uint64_t generation = 0;
    int frame_width = 0;
    int frame_height = 0;
    PerformanceOverlayLayout layout;
    std::vector<uint8_t> fg_luma;
    std::vector<uint8_t> fg_alpha;
  };

  void PruneEncodedFrameTimes(base::TimeTicks now);
  double ComputeFps(base::TimeTicks now, const VideoFrame& video_frame);

  PerformanceMetricsSmoother smoother_;
  base::circular_deque<base::TimeTicks> recent_encoded_frame_times_;
  bool has_encoded_frame_ = false;
  base::TimeDelta last_encode_time_;
  int last_encoded_frame_bytes_ = 0;
  CachedHud cached_hud_;
};

}  // namespace media::cast

#endif  // MEDIA_CAST_SENDER_PERFORMANCE_METRICS_OVERLAY_H_
