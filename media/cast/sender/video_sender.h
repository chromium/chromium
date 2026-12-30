// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_CAST_SENDER_VIDEO_SENDER_H_
#define MEDIA_CAST_SENDER_VIDEO_SENDER_H_

#include <memory>
#include <optional>

#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/tick_clock.h"
#include "base/time/time.h"
#include "media/base/video_codecs.h"
#include "media/capture/video/video_capture_feedback.h"
#include "media/cast/cast_callbacks.h"
#include "media/cast/cast_config.h"
#include "media/cast/common/rtp_time.h"
#include "media/cast/sender/frame_sender.h"
#include "media/cast/sender/performance_metrics_overlay.h"

namespace openscreen::cast {
class Sender;
}

namespace media {
class VideoFrame;
}  // namespace media

namespace media::cast {

class VideoEncoder;

// Not thread safe. Only called from the main cast thread.
// This class owns all objects related to sending video, objects that create RTP
// packets, congestion control, video encoder, parsing and sending of
// RTCP packets.
// Additionally it posts a bunch of delayed tasks to the main thread for various
// timeouts.
class VideoSender : public FrameSender::Client {
 public:
  using PlayoutDelayChangeCB = base::RepeatingCallback<void(base::TimeDelta)>;
  using GetVideoNetworkBandwidthCB = base::RepeatingCallback<uint32_t()>;

  // Encoder utilization is clamped to [0.0, 2.0], i.e. [0, 200] percent.
  static constexpr int kMaxEncoderUtilizationPercent = 200;

  // Session-level summary metrics recorded when the sender stops.
  struct SessionMetrics {
    int percent_dropped_frames = 0;
    bool is_hardware_encoder = false;
    std::optional<int> average_encoder_utilization_percent;
    std::optional<int> average_target_bitrate_kbps;
  };

  // NOTE: Since the `Sender` instance is destroyed when renegotiation is
  // complete, `this` is also invalid and should be immediately torn down.
  VideoSender(std::unique_ptr<VideoEncoder> video_encoder,
              scoped_refptr<CastEnvironment> cast_environment,
              const FrameSenderConfig& video_config,
              std::unique_ptr<openscreen::cast::Sender> sender,
              VideoSender::PlayoutDelayChangeCB playout_delay_change_cb,
              media::VideoCaptureFeedbackCB feedback_cb,
              GetVideoNetworkBandwidthCB get_bandwidth_cb);

  VideoSender(const VideoSender&) = delete;
  VideoSender& operator=(const VideoSender&) = delete;

  ~VideoSender() override;

  // Note: It is not guaranteed that `video_frame` will actually be encoded and
  // sent, if VideoSender detects too many frames in flight.  Therefore, clients
  // should be careful about the rate at which this method is called.
  virtual void InsertRawVideoFrame(scoped_refptr<media::VideoFrame> video_frame,
                                   base::TimeTicks reference_time);

  void SetTargetPlayoutDelay(base::TimeDelta new_target_playout_delay);
  base::TimeDelta GetTargetPlayoutDelay() const;
  void SetMaxFrameRate(double max_frame_rate);
  double GetMaxFrameRate() const;
  virtual uint32_t GetEncoderBitrate() const;
  virtual double GetEncoderUtilization() const;
  virtual double GetLossiness() const;
  virtual int GetFramesInserted() const;
  // Frames dropped by the sender before or after encoding, e.g. due to network
  // or receiver backpressure. This is the sum of the two methods below.
  virtual int GetFramesDropped() const;
  // Frames dropped before encoding, because too many frames or too much media
  // duration would be in flight.
  virtual int GetFramesDroppedBeforeEncoding() const;
  // Encoded frames that the frame sender refused to enqueue.
  virtual int GetFramesDroppedAfterEncoding() const;
  // Frames dropped by the encoder itself, e.g. due to rate control.
  virtual int GetFramesDroppedByEncoder() const;

  // Computes session-level summary metrics for UMA reporting.
  virtual SessionMetrics ComputeSessionMetrics();

  base::WeakPtr<VideoSender> AsWeakPtr();

 protected:
  // For mocking in unit tests.
  VideoSender();

  // FrameSender::Client overrides.
  int GetNumberOfFramesInEncoder() const final;
  base::TimeDelta GetEncoderBacklogDuration() const final;

 private:
  // Called by the `video_encoder_` with the next EncodedFrame to send.
  void OnEncodedVideoFrame(scoped_refptr<media::VideoFrame> video_frame,
                           const base::TimeTicks reference_time,
                           const base::TimeTicks encode_start_time,
                           std::unique_ptr<SenderEncodedFrame> encoded_frame);

  // Handles a frame the encoder dropped (e.g., due to rate control), producing
  // an empty `encoded_frame`. Records the drop and reports the encoder as at
  // capacity to the capture pipeline, so that a sustained run of encoder drops
  // doesn't starve VideoCaptureOracle of feedback.
  void OnFrameDroppedByEncoder(const SenderEncodedFrame& encoded_frame);

  // Sends `utilization` (the greater of the encoder utilization and lossiness)
  // to the capture pipeline as VideoCaptureFeedback, after attenuating it
  // against the target utilization.
  void ReportResourceUtilization(double utilization, bool is_key_frame);

  // Adds the time since the last call, at `last_bitrate_`, to the
  // time-weighted bitrate metrics. Called whenever the target bitrate changes,
  // and when the sender is destroyed.
  void AccumulateBitrateTime();

  // Records the session-level UMA. Called once, from the destructor.
  void RecordSessionMetrics();

  // The backing frame sender implementation.
  std::unique_ptr<FrameSender> frame_sender_;

  // Encodes media::VideoFrame images into EncodedFrames.  Per configuration,
  // this will point to either the internal software-based encoder or a proxy to
  // a hardware-based encoder.
  std::unique_ptr<VideoEncoder> video_encoder_;

  scoped_refptr<CastEnvironment> cast_environment_;

  // The number of frames queued for encoding, but not yet sent.
  int frames_in_encoder_ = 0;

  // The duration of video queued for encoding, but not yet sent.
  base::TimeDelta duration_in_encoder_;

  // The timestamp of the frame that was last enqueued in `video_encoder_`.
  RtpTimeTicks last_enqueued_frame_rtp_timestamp_;
  base::TimeTicks last_enqueued_frame_reference_time_;

  // Remember what we set the bitrate to before, no need to set it again if
  // we get the same value.
  uint32_t last_bitrate_ = 0;

  // Callback that provides the current estimated network bandwidth available
  // for video.
  GetVideoNetworkBandwidthCB get_bandwidth_cb_;

  const uint32_t min_bitrate_ = 0;
  const uint32_t max_bitrate_ = 0;

  // The total amount of time between a frame's capture/recording on the sender
  // and its playback on the receiver (i.e., shown to a user).
  base::TimeDelta min_playout_delay_;
  base::TimeDelta max_playout_delay_;

  PlayoutDelayChangeCB playout_delay_change_cb_;

  media::VideoCaptureFeedbackCB feedback_cb_;

  // Indicates we are operating in a mode where the target playout latency is
  // low for best user experience. When operating in low latency mode, we
  // prefer dropping frames over increasing target playout time.
  bool low_latency_mode_ = false;

  // The video encoder's performance metrics as of the last call to
  // OnEncodedVideoFrame().  See header file comments for SenderEncodedFrame for
  // an explanation of these values.
  double last_reported_encoder_utilization_ = -1.0;
  std::optional<double> last_reported_lossiness_;

  // Used to calculate the percentage of lost frames. We currently report this
  // metric as the number of frames dropped in the entire session.
  int number_of_frames_inserted_ = 0;
  int number_of_frames_dropped_before_encoding_ = 0;
  int number_of_frames_dropped_after_encoding_ = 0;

  // Used to report the session-average encoder utilization and the percentage
  // of encoded frames with utilization above 100%. Hardware and software
  // utilization are modeled differently, so they are reported separately.
  VideoCodec video_codec_ = VideoCodec::kUnknown;
  bool is_hardware_encoder_ = false;
  double encoder_utilization_sum_ = 0.0;
  int encoder_utilization_samples_ = 0;
  int encoder_overutilized_frames_ = 0;

  // Tracks and renders per-frame telemetry when
  // kCastStreamingPerformanceOverlay is enabled.
  std::optional<PerformanceOverlay> performance_overlay_;

  // The number of frames dropped by the encoder itself (empty outputs).
  int number_of_frames_dropped_by_encoder_ = 0;

  // Used to report the session-average lossiness of encoded frames. Frames
  // whose lossiness was not computed are not included.
  double lossiness_sum_ = 0.0;
  int lossiness_samples_ = 0;

  // Used to report the time-weighted average target bitrate, and the
  // percentage of time spent at the maximum bitrate. These are weighted by
  // time rather than by frame, so that low frame rate periods, such as a static
  // screen, are not under-represented.
  base::TimeTicks last_bitrate_change_time_;
  double bitrate_seconds_sum_ = 0.0;
  base::TimeDelta time_with_bitrate_;
  base::TimeDelta time_at_max_bitrate_;

  // Used to throttle metrics reporting of the bitrate.
  int frames_since_bitrate_reported_ = 0;

  // This tracks the time when the request was sent to encoder to encode a key
  // frame on receiving a Pli message. It is used to limit the sender not
  // to duplicately respond to multiple Pli messages in a short period.
  base::TimeTicks last_time_attempted_to_resolve_pli_;

  // NOTE: Weak pointers must be invalidated before all other member variables.
  base::WeakPtrFactory<VideoSender> weak_factory_{this};
};

}  // namespace media::cast

#endif  // MEDIA_CAST_SENDER_VIDEO_SENDER_H_
