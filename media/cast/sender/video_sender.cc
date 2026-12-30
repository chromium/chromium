// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/cast/sender/video_sender.h"

#include <stdint.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/numerics/safe_conversions.h"
#include "base/trace_event/trace_event.h"
#include "media/base/media_switches.h"
#include "media/base/video_encoder_metrics_provider.h"
#include "media/cast/common/openscreen_conversion_helpers.h"
#include "media/cast/common/rtp_time.h"
#include "media/cast/common/sender_encoded_frame.h"
#include "media/cast/encoding/video_encoder.h"
#include "media/cast/sender/openscreen_frame_sender.h"
#include "media/cast/sender/performance_metrics_overlay.h"
#include "third_party/openscreen/src/cast/streaming/public/encoded_frame.h"
#include "third_party/openscreen/src/cast/streaming/public/sender.h"
#include "third_party/perfetto/include/perfetto/tracing/track.h"

namespace media::cast {

namespace {

perfetto::NamedTrack GetTracingTrack(const media::VideoFrame* frame) {
  return perfetto::NamedTrack::FromPointer("media::cast::VideoSender", frame);
}

// The following two constants are used to adjust the target
// playout delay (when allowed). They were calculated using
// a combination of cast_benchmark runs and manual testing.
//
// This is how many round trips we think we need on the network.
constexpr int kRoundTripsNeeded = 4;

// This is an estimate of all the the constant time needed independent of
// network quality (e.g., additional time that accounts for encode and decode
// time).
constexpr int kConstantTimeMs = 75;

// The target maximum utilization of the encoder and network resources.  This is
// used to attenuate the actual measured utilization values in order to provide
// "breathing room" (i.e., to ensure there will be sufficient CPU and bandwidth
// available to handle the occasional more-complex frames).
constexpr int kTargetUtilizationPercentage = 75;

// The raw (pre-attenuation) utilization reported when the encoder drops a
// frame. A drop means the encoder could not fit the frame in its budget, so it
// is treated as full utilization.
constexpr double kEncoderDroppedFrameUtilization = 1.0;

// This is the minimum duration that the sender sends key frame to the encoder
// on receiving Pli messages. This is used to prevent sending multiple requests
// while the sender is waiting for an encoded key frame or receiving multiple
// Pli messages in a short period.
constexpr base::TimeDelta kMinKeyFrameRequestInterval = base::Milliseconds(500);

// This is the minimum amount of frames between issuing key frame requests.
constexpr int kMinKeyFrameRequestFrameInterval = 6;

// UMA histogram name for video bitrate setting.
constexpr char kHistogramBitrate[] = "CastStreaming.Sender.Video.Bitrate2";

// UMA histogram for the percentage of dropped video frames.
constexpr char kHistogramDroppedFrames[] =
    "CastStreaming.Sender.Video.PercentDroppedFrames";

// UMA histogram for recording when a frame is dropped.
constexpr char kHistogramFrameDropped[] =
    "CastStreaming.Sender.Video.FrameDropped";

// UMA histograms for the session-average encoder utilization, as a percentage.
// Values above 100 indicate the encoder could not keep up.
constexpr char kHistogramAverageEncoderUtilizationHardware[] =
    "CastStreaming.Sender.Video.AverageEncoderUtilization.Hardware";
constexpr char kHistogramAverageEncoderUtilizationSoftware[] =
    "CastStreaming.Sender.Video.AverageEncoderUtilization.Software";

// UMA histograms for the percentage of encoded frames whose encoder utilization
// was above 100%, i.e. frames encoded while the encoder could not keep up. This
// catches sustained overload that a session average below 100% would hide.
constexpr char kHistogramPercentFramesEncoderOverutilizedHardware[] =
    "CastStreaming.Sender.Video.PercentFramesEncoderOverutilized.Hardware";
constexpr char kHistogramPercentFramesEncoderOverutilizedSoftware[] =
    "CastStreaming.Sender.Video.PercentFramesEncoderOverutilized.Software";

// UMA histogram for the session-average lossiness of encoded frames, multiplied
// by 100. Lossiness is clamped to [0.0, 5.0], so the recorded value is in
// [0, 500].
constexpr char kHistogramAverageLossiness[] =
    "CastStreaming.Sender.Video.AverageLossiness";
constexpr int kMaxScaledLossiness = 500;

// UMA histogram for the time-weighted average target bitrate over a session.
constexpr char kHistogramAverageTargetBitrate[] =
    "CastStreaming.Sender.Video.AverageTargetBitrate";

// UMA histogram for the percentage of a session's time spent at the maximum
// target bitrate.
constexpr char kHistogramPercentTimeAtMaxBitrate[] =
    "CastStreaming.Sender.Video.PercentTimeAtMaxBitrate";

// Extract capture begin/end timestamps from |video_frame|'s metadata and log
// it.
void LogVideoCaptureTimestamps(CastEnvironment* cast_environment,
                               const media::VideoFrame& video_frame,
                               RtpTimeTicks rtp_timestamp) {
  std::unique_ptr<FrameEvent> capture_begin_event(new FrameEvent());
  capture_begin_event->type = FRAME_CAPTURE_BEGIN;
  capture_begin_event->media_type = VIDEO_EVENT;
  capture_begin_event->rtp_timestamp = rtp_timestamp;

  std::unique_ptr<FrameEvent> capture_end_event(new FrameEvent());
  capture_end_event->type = FRAME_CAPTURE_END;
  capture_end_event->media_type = VIDEO_EVENT;
  capture_end_event->rtp_timestamp = rtp_timestamp;
  capture_end_event->width = video_frame.visible_rect().width();
  capture_end_event->height = video_frame.visible_rect().height();

  if (video_frame.metadata().capture_begin_time.has_value() &&
      video_frame.metadata().capture_end_time.has_value()) {
    capture_begin_event->timestamp = *video_frame.metadata().capture_begin_time;
    capture_end_event->timestamp = *video_frame.metadata().capture_end_time;
  } else {
    // The frame capture timestamps were not provided by the video capture
    // source.  Simply log the events as happening right now.
    capture_begin_event->timestamp = capture_end_event->timestamp =
        cast_environment->NowTicks();
  }

  cast_environment->logger().DispatchFrameEvent(std::move(capture_begin_event));
  cast_environment->logger().DispatchFrameEvent(std::move(capture_end_event));
}

}  // namespace

VideoSender::VideoSender(
    std::unique_ptr<VideoEncoder> video_encoder,
    scoped_refptr<CastEnvironment> cast_environment,
    const FrameSenderConfig& video_config,
    std::unique_ptr<openscreen::cast::Sender> sender,
    VideoSender::PlayoutDelayChangeCB playout_delay_change_cb,
    media::VideoCaptureFeedbackCB feedback_cb,
    GetVideoNetworkBandwidthCB get_bandwidth_cb)
    : frame_sender_(FrameSender::Create(cast_environment,
                                        video_config,
                                        std::move(sender),
                                        *this)),
      video_encoder_(std::move(video_encoder)),
      cast_environment_(cast_environment),
      get_bandwidth_cb_(std::move(get_bandwidth_cb)),
      min_bitrate_(video_config.min_bitrate),
      max_bitrate_(video_config.max_bitrate),
      min_playout_delay_(video_config.min_playout_delay),
      max_playout_delay_(video_config.max_playout_delay),
      playout_delay_change_cb_(std::move(playout_delay_change_cb)),
      feedback_cb_(feedback_cb),
      video_codec_(video_config.video_codec()),
      is_hardware_encoder_(video_config.use_hardware_encoder) {
  CHECK(video_encoder_);
  CHECK_GE(max_bitrate_, min_bitrate_);
  if (base::FeatureList::IsEnabled(media::kCastStreamingPerformanceOverlay)) {
    performance_overlay_.emplace();
  }
}

VideoSender::~VideoSender() {
  RecordSessionMetrics();
}

VideoSender::SessionMetrics VideoSender::ComputeSessionMetrics() {
  SessionMetrics metrics;
  metrics.percent_dropped_frames =
      (GetFramesDropped() * 100) / std::max(1, number_of_frames_inserted_);
  metrics.is_hardware_encoder = is_hardware_encoder_;

  if (encoder_utilization_samples_ > 0) {
    const int average_utilization_percent = base::ClampRound(
        encoder_utilization_sum_ * 100 / encoder_utilization_samples_);
    metrics.average_encoder_utilization_percent =
        std::min(average_utilization_percent, kMaxEncoderUtilizationPercent);
  }

  // The bitrate is first set when a frame is sent to the encoder, so this is
  // null if no frame was ever sent to the encoder.
  if (!last_bitrate_change_time_.is_null()) {
    AccumulateBitrateTime();
    if (time_with_bitrate_.is_positive()) {
      const double seconds = time_with_bitrate_.InSecondsF();
      metrics.average_target_bitrate_kbps =
          base::ClampRound(bitrate_seconds_sum_ / seconds / 1000);
    }
  }

  return metrics;
}

void VideoSender::RecordSessionMetrics() {
  const SessionMetrics metrics = ComputeSessionMetrics();

  // Record the number of frames dropped during this session.
  base::UmaHistogramPercentage(kHistogramDroppedFrames,
                               metrics.percent_dropped_frames);

  // Record the encoder utilization during this session. Only frames that were
  // actually encoded have a utilization value, so frames dropped before
  // encoding are not included here; they are covered by the dropped frame
  // histograms above.
  if (metrics.average_encoder_utilization_percent) {
    base::UmaHistogramExactLinear(
        is_hardware_encoder_ ? kHistogramAverageEncoderUtilizationHardware
                             : kHistogramAverageEncoderUtilizationSoftware,
        *metrics.average_encoder_utilization_percent,
        kMaxEncoderUtilizationPercent + 1);
    base::UmaHistogramPercentage(
        is_hardware_encoder_
            ? kHistogramPercentFramesEncoderOverutilizedHardware
            : kHistogramPercentFramesEncoderOverutilizedSoftware,
        (encoder_overutilized_frames_ * 100) / encoder_utilization_samples_);
  }

  if (lossiness_samples_ > 0) {
    const int average_lossiness =
        base::ClampRound(lossiness_sum_ * 100 / lossiness_samples_);
    base::UmaHistogramCustomCounts(
        kHistogramAverageLossiness,
        std::min(average_lossiness, kMaxScaledLossiness), 1,
        kMaxScaledLossiness, 50);
  }

  if (metrics.average_target_bitrate_kbps) {
    base::UmaHistogramCounts100000(kHistogramAverageTargetBitrate,
                                   *metrics.average_target_bitrate_kbps);
    base::UmaHistogramPercentage(
        kHistogramPercentTimeAtMaxBitrate,
        base::ClampRound(time_at_max_bitrate_ / time_with_bitrate_ * 100));
  }
}

void VideoSender::AccumulateBitrateTime() {
  // The target bitrate is only updated when it changes by more than 5% (see
  // `InsertRawVideoFrame()`), so a bitrate within 5% of the maximum counts as
  // being at the maximum.
  constexpr double kAtMaxBitrateThreshold = 0.95;

  const base::TimeTicks now = cast_environment_->NowTicks();
  if (!last_bitrate_change_time_.is_null()) {
    const base::TimeDelta elapsed = now - last_bitrate_change_time_;
    bitrate_seconds_sum_ += last_bitrate_ * elapsed.InSecondsF();
    time_with_bitrate_ += elapsed;
    if (last_bitrate_ >= max_bitrate_ * kAtMaxBitrateThreshold) {
      time_at_max_bitrate_ += elapsed;
    }
  }
  last_bitrate_change_time_ = now;
}

void VideoSender::InsertRawVideoFrame(
    scoped_refptr<media::VideoFrame> video_frame,
    base::TimeTicks reference_time) {
  CHECK(cast_environment_->CurrentlyOn(CastEnvironment::ThreadId::kMain));
  CHECK(video_encoder_);

  const RtpTimeTicks rtp_timestamp =
      ToRtpTimeTicks(video_frame->timestamp(), kVideoFrequency);
  LogVideoCaptureTimestamps(cast_environment_.get(), *video_frame,
                            rtp_timestamp);

  {
    const bool new_low_latency_mode =
        video_frame->metadata().interactive_content;
    if (new_low_latency_mode && !low_latency_mode_) {
      VLOG(1) << "Interactive mode playout time " << min_playout_delay_;
      playout_delay_change_cb_.Run(min_playout_delay_);
    }
    low_latency_mode_ = new_low_latency_mode;
  }

  // Drop the frame if either its RTP or reference timestamp is not an increase
  // over the last frame's.  This protects: 1) the duration calculations that
  // assume timestamps are monotonically non-decreasing, and 2) assumptions made
  // deeper in the implementation where each frame's RTP timestamp needs to be
  // unique.
  if (!last_enqueued_frame_reference_time_.is_null() &&
      (rtp_timestamp <= last_enqueued_frame_rtp_timestamp_ ||
       reference_time <= last_enqueued_frame_reference_time_)) {
    VLOG(1) << "Dropping video frame: RTP or reference time did not increase.";
    TRACE_EVENT_INSTANT("cast.stream", "Video Frame Drop", "rtp_timestamp",
                        rtp_timestamp.lower_32_bits(), "reason",
                        "time did not increase");
    return;
  }

  // Request a key frame when a Pli message was received, and it has been passed
  // long enough from the last time sending key frame request on receiving a Pli
  // message.
  if (frame_sender_->NeedsKeyFrame()) {
    const base::TimeDelta min_attempt_interval = std::max(
        kMinKeyFrameRequestInterval,
        kMinKeyFrameRequestFrameInterval * frame_sender_->TargetPlayoutDelay());

    if (last_time_attempted_to_resolve_pli_.is_null() ||
        ((reference_time - last_time_attempted_to_resolve_pli_) >
         min_attempt_interval)) {
      video_encoder_->GenerateKeyFrame();
      last_time_attempted_to_resolve_pli_ = reference_time;
    }
  }

  // Two video frames are needed to compute the exact media duration added by
  // the next frame.  If there are no frames in the encoder, compute a guess
  // based on the configured max frame rate.  Any error introduced by this
  // guess will be eliminated when |duration_in_encoder_| is updated in
  // OnEncodedVideoFrame().  Cap the duration at the inverse of the max frame
  // rate so that idle gaps during static screen capture do not inflate the
  // estimated in-flight media duration and cause spurious frame drops.
  const base::TimeDelta max_frame_duration =
      base::Seconds(1.0 / frame_sender_->MaxFrameRate());
  const base::TimeDelta duration_added_by_next_frame =
      frames_in_encoder_ > 0
          ? std::min(reference_time - last_enqueued_frame_reference_time_,
                     max_frame_duration)
          : max_frame_duration;

  number_of_frames_inserted_++;
  const CastStreamingFrameDropReason reason =
      frame_sender_->ShouldDropNextFrame(duration_added_by_next_frame,
                                         rtp_timestamp);
  const bool should_drop_frame =
      reason != CastStreamingFrameDropReason::kNotDropped;
  if (should_drop_frame) {
    base::TimeDelta new_target_delay =
        std::min(frame_sender_->CurrentRoundTripTime() * kRoundTripsNeeded +
                     base::Milliseconds(kConstantTimeMs),
                 max_playout_delay_);
    // In case of low latency mode, we prefer frame drops over increasing
    // playout time.
    if (!low_latency_mode_ &&
        new_target_delay > frame_sender_->TargetPlayoutDelay()) {
      // In case we detect user is no longer in a low latency mode and there is
      // a need to drop a frame, we ensure the playout delay is at-least the
      // the starting value for playing animated content.
      // This is intended to minimize freeze when moving from an interactive
      // session to watching animating content while being limited by end-to-end
      // delay.
      VLOG(1) << "Ensure playout time is at least " << min_playout_delay_;
      if (new_target_delay < min_playout_delay_) {
        new_target_delay = min_playout_delay_;
      }
      VLOG(1) << "New target delay: " << new_target_delay.InMilliseconds();
      playout_delay_change_cb_.Run(new_target_delay);
    }

    number_of_frames_dropped_before_encoding_++;
    base::UmaHistogramEnumeration(kHistogramFrameDropped, reason);
    TRACE_EVENT_INSTANT("cast.stream", "Video Frame Drop (raw frame)",
                        "duration", duration_added_by_next_frame, "reason",
                        reason);
    return;
  }

  if (video_frame->visible_rect().IsEmpty()) {
    VLOG(1) << "Rejecting empty video frame.";
    return;
  }

  const uint32_t estimated_bandwidth = get_bandwidth_cb_.Run();
  const uint32_t suggested_bitrate =
      std::clamp(estimated_bandwidth, min_bitrate_, max_bitrate_);

  // To avoid thrashing the encoder, which can cause dropped frames, only update
  // the encoder if the suggested bitrate has changed by a significant amount.
  // We use 5% as the threshold for this "bitrate hysteresis".
  constexpr double kBitrateThreshold = 0.05;
  const bool should_update_bitrate =
      last_bitrate_ == 0 || std::abs(static_cast<int64_t>(suggested_bitrate) -
                                     static_cast<int64_t>(last_bitrate_)) >
                                (last_bitrate_ * kBitrateThreshold);

  if (should_update_bitrate) {
    video_encoder_->SetBitRate(suggested_bitrate);
    AccumulateBitrateTime();
    last_bitrate_ = suggested_bitrate;
  }

  // Report the bitrate every 500 frames.
  constexpr int kSampleInterval = 500;
  frames_since_bitrate_reported_ =
      ++frames_since_bitrate_reported_ % kSampleInterval;
  if (frames_since_bitrate_reported_ == 0) {
    base::UmaHistogramCounts100000(kHistogramBitrate, suggested_bitrate / 1000);
  }

  TRACE_COUNTER_ID1("cast.stream", "Video Target Bitrate", this,
                    suggested_bitrate);

  if (performance_overlay_.has_value()) {
    video_frame = performance_overlay_->Render(
        cast_environment_->NowTicks(),
        {
            .video_codec = video_codec_,
            .is_hardware_encoder = is_hardware_encoder_,
            .in_low_latency_mode = low_latency_mode_,
            .target_bitrate_bps = base::saturated_cast<int>(suggested_bitrate),
            .estimated_bandwidth_bps =
                base::saturated_cast<int>(estimated_bandwidth),
            .rtt = frame_sender_->CurrentRoundTripTime(),
            .target_playout_delay = frame_sender_->GetTargetPlayoutDelay(),
            .in_flight_frames = frame_sender_->GetUnacknowledgedFrameCount(),
            .frames_in_encoder = frames_in_encoder_,
            .dropped_frames = GetFramesDropped() + GetFramesDroppedByEncoder(),
            .encoder_utilization = last_reported_encoder_utilization_,
            .lossiness = last_reported_lossiness_,
        },
        std::move(video_frame));
  }

  const base::TimeTicks encode_start_time = cast_environment_->NowTicks();
  if (video_encoder_->EncodeVideoFrame(
          video_frame, reference_time,
          base::BindOnce(&VideoSender::OnEncodedVideoFrame, AsWeakPtr(),
                         video_frame, reference_time, encode_start_time))) {
    TRACE_EVENT_BEGIN("cast.stream", "Video Encode",
                      GetTracingTrack(video_frame.get()), "rtp_timestamp",
                      rtp_timestamp.lower_32_bits());
    frames_in_encoder_++;
    duration_in_encoder_ += duration_added_by_next_frame;
    last_enqueued_frame_rtp_timestamp_ = rtp_timestamp;
    last_enqueued_frame_reference_time_ = reference_time;
  } else {
    VLOG(1) << "Encoder rejected a frame.  Skipping...";
    TRACE_EVENT_INSTANT("cast.stream", "Video Encode Reject", "rtp_timestamp",
                        rtp_timestamp.lower_32_bits());
  }
}

void VideoSender::SetTargetPlayoutDelay(
    base::TimeDelta new_target_playout_delay) {
  frame_sender_->SetTargetPlayoutDelay(new_target_playout_delay);
}

base::TimeDelta VideoSender::GetTargetPlayoutDelay() const {
  return frame_sender_->GetTargetPlayoutDelay();
}

void VideoSender::SetMaxFrameRate(double max_frame_rate) {
  CHECK(cast_environment_->CurrentlyOn(CastEnvironment::ThreadId::kMain));
  CHECK_GT(max_frame_rate, 0.0);
  frame_sender_->SetMaxFrameRate(max_frame_rate);
  video_encoder_->SetMaxFrameRate(max_frame_rate);
}

double VideoSender::GetMaxFrameRate() const {
  return frame_sender_->MaxFrameRate();
}

uint32_t VideoSender::GetEncoderBitrate() const {
  return last_bitrate_;
}

double VideoSender::GetEncoderUtilization() const {
  return last_reported_encoder_utilization_;
}

double VideoSender::GetLossiness() const {
  return last_reported_lossiness_.value_or(-1.0);
}

int VideoSender::GetFramesInserted() const {
  return number_of_frames_inserted_;
}

int VideoSender::GetFramesDropped() const {
  return GetFramesDroppedBeforeEncoding() + GetFramesDroppedAfterEncoding();
}

int VideoSender::GetFramesDroppedBeforeEncoding() const {
  return number_of_frames_dropped_before_encoding_;
}

int VideoSender::GetFramesDroppedAfterEncoding() const {
  return number_of_frames_dropped_after_encoding_;
}

int VideoSender::GetFramesDroppedByEncoder() const {
  return number_of_frames_dropped_by_encoder_;
}

base::WeakPtr<VideoSender> VideoSender::AsWeakPtr() {
  return weak_factory_.GetWeakPtr();
}

VideoSender::VideoSender() = default;

int VideoSender::GetNumberOfFramesInEncoder() const {
  return frames_in_encoder_;
}

base::TimeDelta VideoSender::GetEncoderBacklogDuration() const {
  return duration_in_encoder_;
}

void VideoSender::OnEncodedVideoFrame(
    scoped_refptr<media::VideoFrame> video_frame,
    const base::TimeTicks reference_time,
    const base::TimeTicks encode_start_time,
    std::unique_ptr<SenderEncodedFrame> encoded_frame) {
  CHECK(cast_environment_->CurrentlyOn(CastEnvironment::ThreadId::kMain));

  frames_in_encoder_--;
  CHECK_GE(frames_in_encoder_, 0);

  // Update |duration_in_encoder_| so that |frame_sender_| doesn't regard the
  // encoder as really slow, capping per-frame duration so static screen gaps
  // between queued frames do not inflate the encoder backlog.
  const base::TimeDelta max_backlog_duration =
      frames_in_encoder_ * base::Seconds(1.0 / frame_sender_->MaxFrameRate());
  duration_in_encoder_ =
      std::min(last_enqueued_frame_reference_time_ - reference_time,
               max_backlog_duration);

  if (encoded_frame) {
    last_reported_encoder_utilization_ = encoded_frame->encoder_utilization;
    if (!encoded_frame->data.empty()) {
      last_reported_lossiness_ = encoded_frame->lossiness;
    }
  }
  TRACE_EVENT_END("cast.stream", GetTracingTrack(video_frame.get()),
                  "encoder_utilization", last_reported_encoder_utilization_,
                  "lossiness", last_reported_lossiness_.value_or(-1.0));
  // The encode failed.
  if (!encoded_frame) {
    DVLOG(3) << "Encode failed";
    return;
  }

  // The encoder dropped the frame, typically due to rate control.
  if (encoded_frame->data.empty()) {
    OnFrameDroppedByEncoder(*encoded_frame);
    return;
  }

  if (last_reported_encoder_utilization_ >= 0.0) {
    encoder_utilization_sum_ += last_reported_encoder_utilization_;
    ++encoder_utilization_samples_;
    if (last_reported_encoder_utilization_ > 1.0) {
      ++encoder_overutilized_frames_;
    }
  }

  if (last_reported_lossiness_.has_value()) {
    lossiness_sum_ += *last_reported_lossiness_;
    ++lossiness_samples_;
  }

  // Report the resource utilization for processing this frame.
  ReportResourceUtilization(std::max(last_reported_encoder_utilization_,
                                     last_reported_lossiness_.value_or(-1.0)),
                            encoded_frame->is_key_frame);

  if (performance_overlay_.has_value()) {
    performance_overlay_->OnFrameEncoded(
        cast_environment_->NowTicks(), encode_start_time,
        encoded_frame->encode_completion_time,
        base::saturated_cast<int>(encoded_frame->data.size()));
  }

  const RtpTimeTicks rtp_timestamp = encoded_frame->rtp_timestamp;
  const CastStreamingFrameDropReason reason =
      frame_sender_->EnqueueFrame(std::move(encoded_frame));
  if (reason != CastStreamingFrameDropReason::kNotDropped) {
    number_of_frames_dropped_after_encoding_++;
    video_encoder_->GenerateKeyFrame();

    base::UmaHistogramEnumeration(kHistogramFrameDropped, reason);
    TRACE_EVENT_INSTANT("cast.stream", "Video Frame Drop (already encoded)",
                        "rtp_timestamp", rtp_timestamp.lower_32_bits(),
                        "reason", reason);
  }
}

void VideoSender::OnFrameDroppedByEncoder(
    const SenderEncodedFrame& encoded_frame) {
  DVLOG(3) << "Frame dropped by encoder";
  // Counted separately from GetFramesDropped(), which tracks sender-side
  // (network or receiver) drops and is used to gate bandwidth reductions in
  // the session.
  number_of_frames_dropped_by_encoder_++;
  frame_sender_->ReportFrameDroppedByEncoder(encoded_frame.rtp_timestamp);
  base::UmaHistogramEnumeration(
      kHistogramFrameDropped, CastStreamingFrameDropReason::kDroppedByEncoder);
  TRACE_EVENT_INSTANT("cast.stream", "Video Frame Drop (encoder)",
                      "rtp_timestamp",
                      encoded_frame.rtp_timestamp.lower_32_bits());

  // The encoder utilization is still measured for dropped frames, but
  // lossiness is not meaningful for an empty output.
  last_reported_encoder_utilization_ = encoded_frame.encoder_utilization;
  ReportResourceUtilization(std::max({last_reported_encoder_utilization_,
                                      last_reported_lossiness_.value_or(-1.0),
                                      kEncoderDroppedFrameUtilization}),
                            /*is_key_frame=*/false);
}

void VideoSender::ReportResourceUtilization(double utilization,
                                            bool is_key_frame) {
  // Attenuate the utilization such that the target utilization is reported as
  // the maximum sustainable amount.
  const double attenuated_utilization =
      utilization / (kTargetUtilizationPercentage / 100.0);
  if (attenuated_utilization < 0.0) {
    return;
  }

  // Key frames are artificially capped to 1.0 because their actual
  // utilization is atypical compared to the other frames in the stream, and
  // this can misguide the producer of the input video frames.
  VideoCaptureFeedback feedback;
  feedback.resource_utilization = is_key_frame
                                      ? std::min(1.0, attenuated_utilization)
                                      : attenuated_utilization;
  if (feedback_cb_) {
    feedback_cb_.Run(feedback);
  }
}

}  // namespace media::cast
