// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/mediastream/web_media_player_ms_compositor.h"

#include <stdint.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>

#include "base/feature_list.h"
#include "base/hash/hash.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/not_fatal_until.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/bind_post_task.h"
#include "base/task/common/task_annotator.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "cc/paint/skia_paint_canvas.h"
#include "media/base/media_switches.h"
#include "media/base/video_frame.h"
#include "media/base/video_util.h"
#include "media/renderers/paint_canvas_video_renderer.h"
#include "services/viz/public/cpp/gpu/context_provider_command_buffer.h"
#include "skia/ext/platform_canvas.h"
#include "third_party/blink/public/platform/platform.h"
#include "third_party/blink/public/platform/web_video_frame_submitter.h"
#include "third_party/blink/public/web/modules/mediastream/media_stream_video_source.h"
#include "third_party/blink/public/web/modules/mediastream/web_media_player_ms.h"
#include "third_party/blink/renderer/modules/mediastream/media_stream_video_track.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_component.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_descriptor.h"
#include "third_party/blink/renderer/platform/scheduler/public/post_cross_thread_task.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_copier_media.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/libyuv/include/libyuv/convert.h"
#include "third_party/libyuv/include/libyuv/planar_functions.h"
#include "third_party/libyuv/include/libyuv/video_common.h"
#include "third_party/skia/include/core/SkSurface.h"

namespace blink {

namespace {

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(ReasonToClearRenderBuffer)
enum class ReasonToClearRenderBuffer {
  kOutOfOrder = 0,
  kUpdateOverdue = 1,
  kMaxValue = kUpdateOverdue,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/media/enums.xml)

// This function copies |frame| to a new I420 or YV12A media::VideoFrame.
scoped_refptr<media::VideoFrame> CopyFrame(
    scoped_refptr<media::VideoFrame> frame) {
  scoped_refptr<media::VideoFrame> new_frame;
  if (frame->HasSharedImage()) {
    DCHECK(frame->format() == media::PIXEL_FORMAT_ARGB ||
           frame->format() == media::PIXEL_FORMAT_XRGB ||
           frame->format() == media::PIXEL_FORMAT_ABGR ||
           frame->format() == media::PIXEL_FORMAT_XBGR ||
           frame->format() == media::PIXEL_FORMAT_I420 ||
           frame->format() == media::PIXEL_FORMAT_NV12);
    auto provider = Platform::Current()->SharedMainThreadContextProvider();
    if (!provider) {
      // Return a black frame (yuv = {0, 0x80, 0x80}).
      return media::VideoFrame::CreateColorFrame(
          frame->visible_rect().size(), 0u, 0x80, 0x80, frame->timestamp());
    }

    SkBitmap bitmap;
    bitmap.allocPixels(SkImageInfo::MakeN32Premul(
        frame->visible_rect().width(), frame->visible_rect().height()));
    cc::SkiaPaintCanvas paint_canvas(bitmap);

    DCHECK(provider->RasterInterface());
    media::PaintCanvasVideoRenderer video_renderer;
    video_renderer.Copy(frame.get(), &paint_canvas, provider.get());

    bitmap.setImmutable();
    new_frame =
        media::CreateFromSkImage(bitmap.asImage(), frame->visible_rect(),
                                 frame->natural_size(), frame->timestamp());
    if (!new_frame) {
      return media::VideoFrame::CreateColorFrame(
          frame->visible_rect().size(), 0u, 0x80, 0x80, frame->timestamp());
    }
  } else {
    DCHECK(frame->HasDirectCpuAccess());
    if (frame->format() != media::PIXEL_FORMAT_I420A &&
        frame->format() != media::PIXEL_FORMAT_I420 &&
        frame->format() != media::PIXEL_FORMAT_NV12 &&
        frame->format() != media::PIXEL_FORMAT_ARGB) {
      DLOG(WARNING) << frame->format() << " is not supported.";
      return media::VideoFrame::CreateColorFrame(
          frame->visible_rect().size(), 0u, 0x80, 0x80, frame->timestamp());
    }

    const gfx::Size& coded_size = frame->coded_size();
    new_frame = media::VideoFrame::CreateFrame(
        frame->format(), coded_size, frame->visible_rect(),
        frame->natural_size(), frame->timestamp());
    if (!new_frame) {
      return media::VideoFrame::CreateColorFrame(
          frame->visible_rect().size(), 0u, 0x80, 0x80, frame->timestamp());
    }

    if (frame->format() == media::PIXEL_FORMAT_NV12) {
      libyuv::NV12Copy(frame->data(media::VideoFrame::Plane::kY),
                       frame->stride(media::VideoFrame::Plane::kY),
                       frame->data(media::VideoFrame::Plane::kUV),
                       frame->stride(media::VideoFrame::Plane::kUV),
                       new_frame->writable_data(media::VideoFrame::Plane::kY),
                       new_frame->stride(media::VideoFrame::Plane::kY),
                       new_frame->writable_data(media::VideoFrame::Plane::kUV),
                       new_frame->stride(media::VideoFrame::Plane::kUV),
                       coded_size.width(), coded_size.height());
    } else if (frame->format() == media::PIXEL_FORMAT_ARGB) {
      libyuv::ARGBCopy(
          frame->data(media::VideoFrame::Plane::kARGB),
          frame->stride(media::VideoFrame::Plane::kARGB),
          new_frame->writable_data(media::VideoFrame::Plane::kARGB),
          new_frame->stride(media::VideoFrame::Plane::kARGB),
          coded_size.width(), coded_size.height());
    } else {
      libyuv::I420Copy(frame->data(media::VideoFrame::Plane::kY),
                       frame->stride(media::VideoFrame::Plane::kY),
                       frame->data(media::VideoFrame::Plane::kU),
                       frame->stride(media::VideoFrame::Plane::kU),
                       frame->data(media::VideoFrame::Plane::kV),
                       frame->stride(media::VideoFrame::Plane::kV),
                       new_frame->writable_data(media::VideoFrame::Plane::kY),
                       new_frame->stride(media::VideoFrame::Plane::kY),
                       new_frame->writable_data(media::VideoFrame::Plane::kU),
                       new_frame->stride(media::VideoFrame::Plane::kU),
                       new_frame->writable_data(media::VideoFrame::Plane::kV),
                       new_frame->stride(media::VideoFrame::Plane::kV),
                       coded_size.width(), coded_size.height());
    }
    if (frame->format() == media::PIXEL_FORMAT_I420A) {
      libyuv::CopyPlane(frame->data(media::VideoFrame::Plane::kA),
                        frame->stride(media::VideoFrame::Plane::kA),
                        new_frame->writable_data(media::VideoFrame::Plane::kA),
                        new_frame->stride(media::VideoFrame::Plane::kA),
                        coded_size.width(), coded_size.height());
    }
  }

  // Transfer metadata keys.
  new_frame->metadata().MergeMetadataFrom(frame->metadata());
  return new_frame;
}

gfx::Size RotationAdjustedSize(media::VideoRotation rotation,
                               const gfx::Size& size) {
  if (rotation == media::VIDEO_ROTATION_90 ||
      rotation == media::VIDEO_ROTATION_270) {
    return gfx::Size(size.height(), size.width());
  }

  return size;
}

// Returns the UMA histogram prefix for the decoded frame metrics reported from
// the file.
std::string UmaPrefix() {
  return "Media.WebMediaPlayerCompositor";
}

// UpdateCurrentFrame() callbacks can stop when the tab is hidden or the page
// area containing the video frame is scrolled out of view. Maximum allowed
// delay in the callbacks which will drop all the pending decoder output frames
// and reset the frame queue.
constexpr base::TimeDelta kMaximumVsyncDelayForLowLatencyRenderer =
    base::Milliseconds(50);

const MediaStreamComponent* GetVideoComponent(
    MediaStreamDescriptor* media_stream_descriptor) {
  if (!media_stream_descriptor) {
    return nullptr;
  }
  const auto& video_components = media_stream_descriptor->VideoComponents();
  if (video_components.empty()) {
    return nullptr;
  }
  return video_components[0].Get();
}

MediaStreamVideoTrack* GetVideoTrack(
    MediaStreamDescriptor* media_stream_descriptor) {
  return MediaStreamVideoTrack::From(
      GetVideoComponent(media_stream_descriptor));
}

bool IsScreencastCapture(MediaStreamDescriptor* media_stream_descriptor) {
  const auto* track = GetVideoTrack(media_stream_descriptor);
  return track && track->is_screencast();
}

}  // anonymous namespace

WebMediaPlayerMSCompositor::WebMediaPlayerMSCompositor(
    scoped_refptr<base::SingleThreadTaskRunner>
        video_frame_compositor_task_runner,
    scoped_refptr<base::SequencedTaskRunner> video_task_runner,
    MediaStreamDescriptor* media_stream_descriptor,
    std::unique_ptr<WebVideoFrameSubmitter> submitter,
    bool use_surface_layer,
    const base::WeakPtr<WebMediaPlayerMS>& player)
    : video_frame_compositor_task_runner_(video_frame_compositor_task_runner),
      video_task_runner_(video_task_runner),
      main_task_runner_(base::SingleThreadTaskRunner::GetCurrentDefault()),
      player_(player),
      video_frame_provider_client_(nullptr),
      current_frame_rendered_(false),
      last_render_length_(base::Seconds(1.0 / 60.0)),
      total_frame_count_(0),
      dropped_frame_count_(0),
      is_screencast_(IsScreencastCapture(media_stream_descriptor)),
      stopped_(true),
      render_started_(!stopped_) {
  weak_this_ = weak_ptr_factory_.GetWeakPtr();
  if (use_surface_layer) {
    submitter_ = std::move(submitter);

    PostCrossThreadTask(
        *video_frame_compositor_task_runner_, FROM_HERE,
        CrossThreadBindOnce(&WebMediaPlayerMSCompositor::InitializeSubmitter,
                            weak_this_));
    update_submission_state_callback_ = base::BindPostTask(
        video_frame_compositor_task_runner_,
        ConvertToBaseRepeatingCallback(CrossThreadBindRepeating(
            &WebMediaPlayerMSCompositor::SetIsSurfaceVisible, weak_this_)));
  }

  auto* video_component = GetVideoComponent(media_stream_descriptor);
  const bool is_remote_video = video_component && video_component->Remote();

  if (is_remote_video && Platform::Current()->RTCSmoothnessAlgorithmEnabled()) {
    base::AutoLock auto_lock(current_frame_lock_);
    rendering_frame_buffer_ = std::make_unique<VideoRendererAlgorithmWrapper>(
        ConvertToBaseRepeatingCallback(CrossThreadBindRepeating(
            &WebMediaPlayerMSCompositor::MapTimestampsToRenderTimeTicks,
            CrossThreadUnretained(this))),
        &media_log_);
  }

  // Just for logging purpose.
  std::string stream_id = media_stream_descriptor
                              ? media_stream_descriptor->Id().Utf8()
                              : std::string();
  const uint32_t hash_value = base::Hash(stream_id);
  serial_ = (hash_value << 1) | (is_remote_video ? 1 : 0);

  // Setup screen cast detection callback in the video source. This only ever
  // fires for MediaStreamRemoteVideoSource.
  if (auto* track = GetVideoTrack(media_stream_descriptor)) {
    if (auto* source = track->source()) {
      source->SetHasSeenScreencastContentTypeCallback(base::BindPostTask(
          video_frame_compositor_task_runner_,
          ConvertToBaseOnceCallback(CrossThreadBindOnce(
              &WebMediaPlayerMSCompositor::OnHasSeenScreencastContentType,
              weak_this_))));
    }
  }
}

WebMediaPlayerMSCompositor::~WebMediaPlayerMSCompositor() {
  DCHECK(video_frame_compositor_task_runner_->BelongsToCurrentThread());
  if (video_frame_provider_client_) {
    video_frame_provider_client_->StopUsingProvider();
  }
  MaybeEmitHarmonicFramerateAndReproductionJitter();
}

void WebMediaPlayerMSCompositor::InitializeSubmitter() {
  DCHECK(video_frame_compositor_task_runner_->BelongsToCurrentThread());
  submitter_->Initialize(this, /*is_media_stream=*/true);
}

void WebMediaPlayerMSCompositor::SetIsSurfaceVisible(
    bool state,
    base::WaitableEvent* done_event) {
  DCHECK(video_frame_compositor_task_runner_->BelongsToCurrentThread());
  submitter_->SetIsSurfaceVisible(state);
  if (done_event)
    done_event->Signal();
}

// TODO(https://crbug/879424): Rename, since it really doesn't enable
// submission. Do this along with the VideoFrameSubmitter refactor.
void WebMediaPlayerMSCompositor::EnableSubmission(
    const viz::SurfaceId& id,
    media::VideoTransformation transformation,
    bool force_submit) {
  DCHECK(video_frame_compositor_task_runner_->BelongsToCurrentThread());

  // If we're switching to |submitter_| from some other client, then tell it.
  if (video_frame_provider_client_ &&
      video_frame_provider_client_ != submitter_.get()) {
    video_frame_provider_client_->StopUsingProvider();
  }

  submitter_->SetTransform(transformation);
  submitter_->SetForceSubmit(force_submit);
  submitter_->EnableSubmission(id);
  video_frame_provider_client_ = submitter_.get();

  if (!stopped_)
    video_frame_provider_client_->StartRendering();
}

void WebMediaPlayerMSCompositor::SetForceBeginFrames(bool enable) {
  if (!submitter_)
    return;

  if (!video_frame_compositor_task_runner_->BelongsToCurrentThread()) {
    PostCrossThreadTask(
        *video_frame_compositor_task_runner_, FROM_HERE,
        CrossThreadBindOnce(&WebMediaPlayerMSCompositor::SetForceBeginFrames,
                            weak_this_, enable));
    return;
  }

  submitter_->SetForceBeginFrames(enable);
}

WebMediaPlayerMSCompositor::Metadata WebMediaPlayerMSCompositor::GetMetadata() {
  base::AutoLock auto_lock(current_frame_lock_);
  return current_metadata_;
}

void WebMediaPlayerMSCompositor::SetForceSubmit(bool force_submit) {
  DCHECK(video_frame_compositor_task_runner_->BelongsToCurrentThread());
  submitter_->SetForceSubmit(force_submit);
}

void WebMediaPlayerMSCompositor::SetIsPageVisible(bool is_visible) {
  DCHECK(video_frame_compositor_task_runner_->BelongsToCurrentThread());
  if (submitter_)
    submitter_->SetIsPageVisible(is_visible);
}

size_t WebMediaPlayerMSCompositor::total_frame_count() {
  base::AutoLock auto_lock(current_frame_lock_);
  DVLOG(1) << __func__ << ", " << total_frame_count_;
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  return total_frame_count_;
}

size_t WebMediaPlayerMSCompositor::dropped_frame_count() {
  base::AutoLock auto_lock(current_frame_lock_);
  DVLOG(1) << __func__ << ", " << dropped_frame_count_;
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  return dropped_frame_count_;
}

void WebMediaPlayerMSCompositor::SetVideoFrameProviderClient(
    cc::VideoFrameProvider::Client* client) {
  DCHECK(video_frame_compositor_task_runner_->BelongsToCurrentThread());
  if (video_frame_provider_client_)
    video_frame_provider_client_->StopUsingProvider();

  video_frame_provider_client_ = client;
  if (video_frame_provider_client_ && !stopped_)
    video_frame_provider_client_->StartRendering();
}

void WebMediaPlayerMSCompositor::RecordFrameDecodedStats(
    std::optional<base::TimeTicks> frame_received_time,
    std::optional<base::TimeDelta> frame_processing_time,
    std::optional<uint32_t> frame_rtp_timestamp) {
  DCHECK(video_task_runner_->RunsTasksInCurrentSequence());
  if (frame_received_time && last_enqueued_frame_receive_time_) {
    base::TimeDelta frame_receive_time_delta =
        *frame_received_time - *last_enqueued_frame_receive_time_;
    LOCAL_HISTOGRAM_TIMES(UmaPrefix() + ".FrameReceivedTimeDelta",
                          frame_receive_time_delta);
  }
  last_enqueued_frame_receive_time_ = frame_received_time;

  auto now = base::TimeTicks::Now();
  if (last_enqueued_frame_decoded_time_) {
    base::TimeDelta frame_decoded_time_delta =
        now - *last_enqueued_frame_decoded_time_;
    LOCAL_HISTOGRAM_TIMES(UmaPrefix() + ".FrameDecodedTimeDelta",
                          frame_decoded_time_delta);
  }
  last_enqueued_frame_decoded_time_ = now;

  if (frame_processing_time) {
    LOCAL_HISTOGRAM_TIMES(UmaPrefix() + ".DecodeDuration",
                          frame_processing_time.value());
  }

  if (frame_rtp_timestamp && last_enqueued_frame_rtp_timestamp_) {
    LOCAL_HISTOGRAM_COUNTS_10000(
        UmaPrefix() + ".FrameDecodedRtpTimestampDelta",
        *frame_rtp_timestamp - *last_enqueued_frame_rtp_timestamp_);
  }
  last_enqueued_frame_rtp_timestamp_ = frame_rtp_timestamp;
}

void WebMediaPlayerMSCompositor::SetMetadata() {
  DCHECK(video_frame_compositor_task_runner_->BelongsToCurrentThread());
  current_frame_lock_.AssertAcquired();
  current_metadata_.natural_size = current_frame_->natural_size();
  current_metadata_.video_transform =
      current_frame_->metadata().transformation.value_or(
          media::kNoTransformation);
}

void WebMediaPlayerMSCompositor::EnqueueFrame(
    scoped_refptr<media::VideoFrame> frame,
    bool is_copy) {
  DCHECK(video_task_runner_->RunsTasksInCurrentSequence());
  base::AutoLock auto_lock(current_frame_lock_);
  TRACE_EVENT_INSTANT("media", "WebMediaPlayerMSCompositor::EnqueueFrame",
                      "Timestamp", frame->timestamp().InMicroseconds());
  ++total_frame_count_;
  ++frame_enqueued_since_last_vsync_;
  std::optional<uint32_t> enqueue_frame_rtp_timestamp;
  if (frame->metadata().rtp_timestamp) {
    enqueue_frame_rtp_timestamp =
        static_cast<uint32_t>(frame->metadata().rtp_timestamp.value());
  }
  RecordFrameDecodedStats(frame->metadata().receive_time,
                          frame->metadata().processing_time,
                          enqueue_frame_rtp_timestamp);

  // With algorithm off, just let |current_frame_| hold the incoming |frame|.
  if (!rendering_frame_buffer_) {
    RenderWithoutAlgorithm(std::move(frame), is_copy);
    return;
  }

  // This is a signal frame saying that the stream is stopped.
  if (frame->metadata().end_of_stream) {
    rendering_frame_buffer_.reset();
    RenderWithoutAlgorithm(std::move(frame), is_copy);
    return;
  }

  // If we detect a bad frame without |reference_time|, we switch off algorithm,
  // because without |reference_time|, algorithm cannot work.
  //
  // |reference_time| is not set for low-latency video streams and are therefore
  // rendered without algorithm, unless |maximum_composition_delay_in_frames| is
  // set in which case a dedicated low-latency algorithm is switched on. Please
  // note that this is an experimental feature that is only active if certain
  // experimental parameters are specified in WebRTC. See crbug.com/1138888 for
  // more information.
  if (!frame->metadata().reference_time.has_value() &&
      !frame->metadata().maximum_composition_delay_in_frames) {
    DLOG(WARNING) << "Incoming VideoFrames have no reference_time, "
                     "switching off super sophisticated rendering algorithm";
    rendering_frame_buffer_.reset();
    pending_frames_info_.clear();
    RenderWithoutAlgorithm(std::move(frame), is_copy);
    return;
  }
  base::TimeTicks render_time =
      frame->metadata().reference_time.value_or(base::TimeTicks());

  // WebRTC can sometimes submit frames with out-of-order timestamps. This
  // occurs because the mapping between RTP timestamps and presentation
  // timestamps might not have stabilized yet.
  // See https://issues.webrtc.org/370818168.
  const bool is_out_of_order =
      pending_frames_info_.empty()
          ? false
          : frame->timestamp() < pending_frames_info_.back().timestamp;

  const base::TimeTicks now = base::TimeTicks::Now();
  // |last_deadline_max_| is typically in the future in which case
  // |deadline_offset| is negative. If |deadline_offset| is positive, it means
  // that UpdateCurrentFrame() hasn't been called in a while. These callbacks
  // can stop when the tab is hidden or the page area containing the video frame
  // is scrolled out of view. Since some hardware decoders only have a limited
  // number of output frames, we must aggressively release frames in this case.
  const base::TimeDelta deadline_offset = now - last_deadline_max_;
  auto max_frame_delay = frame->metadata().maximum_composition_delay_in_frames
                             ? kMaximumVsyncDelayForLowLatencyRenderer
                             : base::TimeDelta();
  const bool is_update_overdue = deadline_offset > max_frame_delay;

  if (is_out_of_order || is_update_overdue) {
    base::UmaHistogramEnumeration(
        UmaPrefix() + ".ReasonToClearRenderBuffer",
        is_out_of_order ? ReasonToClearRenderBuffer::kOutOfOrder
                        : ReasonToClearRenderBuffer::kUpdateOverdue);
    // Note: the frame in |rendering_frame_buffer_| with lowest index is the
    // same as |current_frame_|. Function SetCurrentFrame() handles whether
    // to increase |dropped_frame_count_| for that frame, so here we should
    // increase |dropped_frame_count_| by the count of all other frames.
    //
    // Use std::max to prevent |dropped_frame_count_| from integer underflow
    // when frames_queued() is 0.
    if (base::FeatureList::IsEnabled(
            media::kMediaStreamAccurateDroppedFrameCount)) {
      dropped_frame_count_ +=
          std::max<size_t>(rendering_frame_buffer_->frames_queued(), 1u) - 1;
    } else {
      dropped_frame_count_ += rendering_frame_buffer_->frames_queued() - 1;
    }
    rendering_frame_buffer_->Reset();
    pending_frames_info_.clear();
    RenderWithoutAlgorithm(frame, is_copy);
  }

  pending_frames_info_.emplace_back(frame->unique_id(), frame->timestamp(),
                                    render_time, is_copy);
  rendering_frame_buffer_->EnqueueFrame(std::move(frame));

  // Note 2: `EnqueueFrame` may drop the frame instead of enqueuing it for many
  // reasons, so if this happens drop our info entry. These dropped frames will
  // be accounted for during the next Render() call.
  //
  // The LowLatencyVideoRendererAlgorithm algorithm does not drop frames during
  // EnqueueFrame. It drops them during Render. This algorithm is enabled if the
  // maximum_composition_delay_in_frames field is set in the video frame
  // metadata. See  VideoReceiveStream2::UpdatePlayoutDelays() for how this
  // value is computed.
  if (rendering_frame_buffer_->renderer_algorithm() !=
      VideoRendererAlgorithmWrapper::kLowLatency) {
    while (pending_frames_info_.size() >
           rendering_frame_buffer_->frames_queued()) {
      pending_frames_info_.pop_back();
    }
    DCHECK_EQ(pending_frames_info_.size(),
              rendering_frame_buffer_->frames_queued());
  }
}

bool WebMediaPlayerMSCompositor::UpdateCurrentFrame(
    base::TimeTicks deadline_min,
    base::TimeTicks deadline_max) {
  TRACE_EVENT("media", "UpdateCurrentFrame");
  DCHECK(video_frame_compositor_task_runner_->BelongsToCurrentThread());

  TRACE_EVENT_BEGIN2("media", "UpdateCurrentFrame", "Actual Render Begin",
                     deadline_min.ToInternalValue(), "Actual Render End",
                     deadline_max.ToInternalValue());
  if (stopped_)
    return false;

  base::AutoLock auto_lock(current_frame_lock_);

  last_deadline_max_ = deadline_max;
  last_deadline_min_ = deadline_min;
  last_render_length_ = deadline_max - deadline_min;

  if (rendering_frame_buffer_)
    RenderUsingAlgorithm(deadline_min, deadline_max);

  {
    bool tracing_or_dcheck_enabled = TRACE_EVENT_CATEGORY_ENABLED("media");
#if DCHECK_IS_ON()
    tracing_or_dcheck_enabled = true;
#endif  // DCHECK_IS_ON()
    if (tracing_or_dcheck_enabled && current_frame_) {
      base::TimeTicks render_time =
          current_frame_->metadata().reference_time.value_or(base::TimeTicks());
      DCHECK(current_frame_->metadata().reference_time.has_value() ||
             !rendering_frame_buffer_ ||
             (rendering_frame_buffer_ &&
              !rendering_frame_buffer_->NeedsReferenceTime()))
          << "VideoFrames need REFERENCE_TIME to use "
             "sophisticated video rendering algorithm.";
      TRACE_EVENT_END2("media", "UpdateCurrentFrame", "Ideal Render Instant",
                       render_time.ToInternalValue(), "Serial", serial_);
    }
  }

  return !current_frame_rendered_;
}

bool WebMediaPlayerMSCompositor::HasCurrentFrame() {
  base::AutoLock auto_lock(current_frame_lock_);
  return !!current_frame_;
}

scoped_refptr<media::VideoFrame> WebMediaPlayerMSCompositor::GetCurrentFrame() {
  DVLOG(3) << __func__;
  base::AutoLock auto_lock(current_frame_lock_);
  if (!current_frame_)
    return nullptr;

  TRACE_EVENT_INSTANT("media", "WebMediaPlayerMSCompositor::GetCurrentFrame",
                      "Timestamp",
                      current_frame_->timestamp().InMicroseconds());
  if (!render_started_)
    return nullptr;

  return current_frame_;
}

void WebMediaPlayerMSCompositor::RecordFrameDisplayedStats(
    base::TimeTicks frame_displayed_time) {
  DCHECK(video_frame_compositor_task_runner_->BelongsToCurrentThread());
  if (last_presented_frame_display_time_) {
    base::TimeDelta presentation_timestamp_delta =
        frame_displayed_time - *last_presented_frame_display_time_;
    LOCAL_HISTOGRAM_TIMES(UmaPrefix() + ".FramePresentationDelta",
                          presentation_timestamp_delta);
  }
  last_presented_frame_display_time_ = frame_displayed_time;

  if (current_frame_rtp_timestamp_ && last_presented_frame_rtp_timestamp_) {
    int32_t rtp_timestamp_delta =
        *current_frame_rtp_timestamp_ - *last_presented_frame_rtp_timestamp_;
    LOCAL_HISTOGRAM_COUNTS_10000(UmaPrefix() + ".MediaTimelineDelta",
                                 rtp_timestamp_delta);
  }
  last_presented_frame_rtp_timestamp_ = current_frame_rtp_timestamp_;

  if (current_frame_receive_time_) {
    base::TimeDelta frame_receive_to_display =
        frame_displayed_time - *current_frame_receive_time_;
    LOCAL_HISTOGRAM_TIMES(UmaPrefix() + ".FrameReceivedToDisplayedTime",
                          frame_receive_to_display);
  }
}

void WebMediaPlayerMSCompositor::PutCurrentFrame() {
  DVLOG(3) << __func__;
  TRACE_EVENT("media", "PutCurrentFrame");
  DCHECK(video_frame_compositor_task_runner_->BelongsToCurrentThread());
  current_frame_rendered_ = true;
  RecordFrameDisplayedStats(base::TimeTicks::Now());
}

base::TimeDelta WebMediaPlayerMSCompositor::GetPreferredRenderInterval() {
  DCHECK(video_frame_compositor_task_runner_->BelongsToCurrentThread());
  base::AutoLock auto_lock(current_frame_lock_);
  return GetPreferredRenderIntervalInternal();
}

base::TimeDelta
WebMediaPlayerMSCompositor::GetPreferredRenderIntervalInternal() {
  DCHECK(video_frame_compositor_task_runner_->BelongsToCurrentThread());
  current_frame_lock_.AssertAcquired();
  if (!rendering_frame_buffer_) {
    DCHECK_GE(last_render_length_, base::TimeDelta());
    return last_render_length_;
  }

  DCHECK_GE(rendering_frame_buffer_->average_frame_duration(),
            base::TimeDelta());
  return rendering_frame_buffer_->average_frame_duration();
}

void WebMediaPlayerMSCompositor::OnContextLost() {
  DCHECK(video_frame_compositor_task_runner_->BelongsToCurrentThread());
  // current_frame_'s resource in the context has been lost, so current_frame_
  // is not valid any more. current_frame_ should be reset. Now the compositor
  // has no concept of resetting current_frame_, so a black frame is set.
  base::AutoLock auto_lock(current_frame_lock_);
  if (!current_frame_ || (!current_frame_->HasSharedImage() &&
                          !current_frame_->HasMappableSharedImage())) {
    return;
  }
  scoped_refptr<media::VideoFrame> black_frame =
      media::VideoFrame::CreateBlackFrame(current_frame_->natural_size());
  SetCurrentFrame(std::move(black_frame), false, std::nullopt);
}

void WebMediaPlayerMSCompositor::StartRendering() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  {
    base::AutoLock auto_lock(current_frame_lock_);
    render_started_ = true;
  }
  PostCrossThreadTask(
      *video_frame_compositor_task_runner_, FROM_HERE,
      CrossThreadBindOnce(&WebMediaPlayerMSCompositor::StartRenderingInternal,
                          weak_this_));
}

void WebMediaPlayerMSCompositor::StopRendering() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  PostCrossThreadTask(
      *video_frame_compositor_task_runner_, FROM_HERE,
      CrossThreadBindOnce(&WebMediaPlayerMSCompositor::StopRenderingInternal,
                          weak_this_));
}

bool WebMediaPlayerMSCompositor::MapTimestampsToRenderTimeTicks(
    const std::vector<base::TimeDelta>& timestamps,
    std::vector<base::TimeTicks>* wall_clock_times) {
#if DCHECK_IS_ON()
  DCHECK(video_frame_compositor_task_runner_->BelongsToCurrentThread() ||
         thread_checker_.CalledOnValidThread() ||
         video_task_runner_->RunsTasksInCurrentSequence());
#endif
  // Note: The mapping code below is not ideal, but WebRTC doesn't expose the
  // audio clock in a way we can map timestamps continuously.
  for (const base::TimeDelta& timestamp : timestamps) {
    base::TimeTicks reference_time;
    base::TimeDelta min_delta = base::TimeDelta::Max();
    for (const auto& pf : pending_frames_info_) {
      if (pf.timestamp == timestamp) {
        reference_time = pf.reference_time;
        min_delta = base::TimeDelta();
        break;
      }
      auto delta = timestamp - pf.timestamp;
      if (delta.is_positive() && delta < min_delta) {
        min_delta = delta;
        reference_time = pf.reference_time;
      }
    }

    // If we don't have a reference time a different algorithm should have been
    // used by this point.
    DCHECK(!reference_time.is_null());

    // No exact reference time was found, so calculate an estimated one using
    // the nearest known timestamp.
    if (min_delta.is_positive()) {
      reference_time += min_delta;
    }

    wall_clock_times->push_back(reference_time);
  }
  return true;
}

void WebMediaPlayerMSCompositor::RenderUsingAlgorithm(
    base::TimeTicks deadline_min,
    base::TimeTicks deadline_max) {
  DCHECK(video_frame_compositor_task_runner_->BelongsToCurrentThread());
  current_frame_lock_.AssertAcquired();

  size_t frames_dropped = 0;
  scoped_refptr<media::VideoFrame> frame = rendering_frame_buffer_->Render(
      deadline_min, deadline_max, &frames_dropped);
  dropped_frame_count_ += frames_dropped;

  // There is a chance we get a null |frame| here:
  // When the player gets paused, we reset |rendering_frame_buffer_|;
  // When the player gets resumed, it is possible that render gets called before
  // we get a new frame. In that case continue to render the |current_frame_|.
  if (!frame || frame == current_frame_)
    return;

  // Walk |pending_frames_info_| to find |is_copy| value for the frame.
  bool is_copy = false;
  for (const auto& pf : pending_frames_info_) {
    if (pf.unique_id == frame->unique_id()) {
      is_copy = pf.is_copy;
      break;
    }
  }

  // Erase frames no longer held by the rendering buffer. Note: The algorithm
  // will continue to hold the current rendered frame until the next Render().
  while (pending_frames_info_.size() !=
         rendering_frame_buffer_->frames_queued()) {
    pending_frames_info_.pop_front();
  }

  const base::TimeTicks expected_display_time =
      submitter_ ? submitter_->GetExpectedDisplayTime().value_or(deadline_min)
                 : deadline_min;
  SetCurrentFrame(std::move(frame), is_copy, expected_display_time);
}

void WebMediaPlayerMSCompositor::RenderWithoutAlgorithm(
    scoped_refptr<media::VideoFrame> frame,
    bool is_copy) {
  DCHECK(video_task_runner_->RunsTasksInCurrentSequence());
  PostCrossThreadTask(
      *video_frame_compositor_task_runner_, FROM_HERE,
      CrossThreadBindOnce(
          &WebMediaPlayerMSCompositor::RenderWithoutAlgorithmOnCompositor,
          weak_this_, std::move(frame), is_copy));
}

void WebMediaPlayerMSCompositor::RenderWithoutAlgorithmOnCompositor(
    scoped_refptr<media::VideoFrame> frame,
    bool is_copy) {
  DCHECK(video_frame_compositor_task_runner_->BelongsToCurrentThread());
  {
    base::AutoLock auto_lock(current_frame_lock_);
    // Last timestamp in the stream might not have timestamp.
    if (current_frame_ && !frame->timestamp().is_zero() &&
        frame->timestamp() > current_frame_->timestamp()) {
      last_render_length_ = frame->timestamp() - current_frame_->timestamp();
    }

    // Trace events to help with debugging frame presentation times.
    const base::TimeTicks now = base::TimeTicks::Now();
    base::TimeDelta diff_from_deadline_min = now - last_deadline_min_;
    base::TimeDelta diff_from_deadline_max = now - last_deadline_max_;
    TRACE_EVENT_INSTANT("media",
                        "RenderWithoutAlgorithm Difference From Deadline",
                        "diff_from_deadline_min", diff_from_deadline_min,
                        "diff_from_deadline_max", diff_from_deadline_max);
    const base::TimeTicks expected_display_time =
        submitter_
            ? submitter_->GetExpectedDisplayTime().value_or(last_deadline_max_)
            : last_deadline_max_;
    SetCurrentFrame(std::move(frame), is_copy, expected_display_time);
  }
  if (video_frame_provider_client_)
    video_frame_provider_client_->DidReceiveFrame();
}

void WebMediaPlayerMSCompositor::OnFramePresented(
    base::TimeTicks display_time,
    std::optional<base::TimeTicks> capture_begin_time,
    std::optional<uint32_t> rtp_timestamp) {
  DCHECK(video_frame_compositor_task_runner_->BelongsToCurrentThread());
  TRACE_EVENT("media", "OnFramePresented");

  // The computations of sums below are defined on
  // https://github.com/w3c/media-playback-quality/issues/25
  // https://github.com/w3c/media-playback-quality/issues/26
  //
  // In addition, we want to avoid overindexing on large periods of inactivity,
  // so we forget the last presented timestamps if newer frames come in with
  // a large enough gap. The gap is designed to be larger than the largest
  // expected remote frame duration.
  //
  // One thing to note is that even for normal isochronous video, occlusion can
  // cause frame presentation callbacks to be omitted.

  // 90 kHz is the standard RTP clock frequency for all current codecs in
  // WebRTC.
  constexpr size_t kRtpFrequencyKilohertz = 90;

  // With zero-hertz screenshare, the maximum nominal gap between frames is 1
  // second. We use 2 seconds to be safe.
  constexpr base::TimeDelta kMaxGapToForget = base::Seconds(2);

  if (last_displayed_frame_timestamps_.has_value()) {
    base::TimeDelta displayed_diff =
        display_time - last_displayed_frame_timestamps_->display_time;
    if (displayed_diff >= kMaxGapToForget) {
      last_displayed_frame_timestamps_ = std::nullopt;
    } else if (displayed_diff.InMilliseconds() < 0) {
      // These frames do exist at least in tests and so we need to check
      // how common they are. See crbug.com/496714028.
      ++negative_display_duration_count_;
      return;
    } else {
      harmonic_framerate_estimator_.AddSample(displayed_diff);

      if (capture_begin_time.has_value() &&
          last_displayed_frame_timestamps_->capture_begin_time.has_value()) {
        // Since the capture times are optional, we need to store the display
        // time of the old frame containing the capture time. In theory, capture
        // times could be coming and going in a stream of frames.
        capture_reproduction_jitter_estimator_.AddSample(
            display_time - last_displayed_frame_timestamps_
                               ->capture_begin_time_display_time,
            *capture_begin_time -
                *last_displayed_frame_timestamps_->capture_begin_time);
      }

      if (rtp_timestamp.has_value() &&
          last_displayed_frame_timestamps_->rtp_timestamp.has_value()) {
        // Since the RTP timestamps are optional, we need to store the display
        // time of the old frame containing the RTP timestamp. In theory, RTP
        // timestamps could be coming and going in a stream of frames.
        displayed_diff =
            display_time -
            last_displayed_frame_timestamps_->rtp_timestamp_display_time;
        size_t rtp_diff =
            *rtp_timestamp -
            last_displayed_frame_timestamps_->rtp_timestamp.value();
        base::TimeDelta rtp_capture_diff =
            base::Microseconds(1000.0 * rtp_diff / kRtpFrequencyKilohertz);
        remote_reproduction_jitter_estimator_.AddSample(displayed_diff,
                                                        rtp_capture_diff);
      }
    }
  }
  if (!last_displayed_frame_timestamps_.has_value()) {
    last_displayed_frame_timestamps_.emplace();
  }
  last_displayed_frame_timestamps_->display_time = display_time;
  if (capture_begin_time.has_value()) {
    last_displayed_frame_timestamps_->capture_begin_time = capture_begin_time;
    last_displayed_frame_timestamps_->capture_begin_time_display_time =
        display_time;
  }
  if (rtp_timestamp.has_value()) {
    last_displayed_frame_timestamps_->rtp_timestamp = rtp_timestamp;
    last_displayed_frame_timestamps_->rtp_timestamp_display_time = display_time;
  }

  if (!metrics_timer_.IsRunning()) {
    metrics_timer_.Start(
        FROM_HERE, kMetricsTimerInterval,
        ConvertToBaseRepeatingCallback(CrossThreadBindRepeating(
            &WebMediaPlayerMSCompositor::
                MaybeEmitHarmonicFramerateAndReproductionJitter,
            weak_this_)));
  }
}

void WebMediaPlayerMSCompositor::
    MaybeEmitHarmonicFramerateAndReproductionJitter() {
  DCHECK(video_frame_compositor_task_runner_->BelongsToCurrentThread());

  if (negative_display_duration_count_ > 0) {
    base::UmaHistogramCounts100(
        "Media.WebMediaPlayerCompositor.NegativeDisplayDurationCount",
        negative_display_duration_count_);
    negative_display_duration_count_ = 0;
  }

  // Emit harmonic frame rate histogram. We omit this for screenshare since this
  // is often variable frame rate which makes the harmonic frame rate metric
  // meaningless.
  std::optional<double> harmonic_fps =
      harmonic_framerate_estimator_.TakeHarmonicFramerate();
  if (harmonic_fps.has_value() && !is_screencast_) {
    double harmonic_frame_rate_x10 = round(10 * harmonic_fps.value());
    base::UmaHistogramCounts1000(
        "Media.WebMediaPlayerCompositor.10xHarmonicFrameRate",
        harmonic_frame_rate_x10);
    TRACE_EVENT_INSTANT("media", "HarmonicFrameRate", "harmonic_frame_rate",
                        harmonic_frame_rate_x10 / 10);
  }

  // Emit reproduction jitter histograms, categorized by content type
  // (screencast vs. video) and timestamp source (RTP-based 'Remote' vs.
  // capture-time-based 'Capture'). RTP-based jitter is preferred for remote
  // frames as it avoids inaccuracies from estimating the remote capture time
  // inside WebRTC.
  std::optional<double> remote_reproduction_jitter =
      remote_reproduction_jitter_estimator_.TakeReproductionJitter();
  std::optional<double> capture_reproduction_jitter =
      capture_reproduction_jitter_estimator_.TakeReproductionJitter();
  if (remote_reproduction_jitter.has_value()) {
    double remote_reproduction_jitter_ms =
        round(1000 * remote_reproduction_jitter.value());
    TRACE_EVENT_INSTANT(
        "media", "ReproductionJitter", "remote_reproduction_jitter_ms",
        remote_reproduction_jitter_ms, "is_screencast", is_screencast_);
    if (is_screencast_) {
      base::UmaHistogramCounts1000(
          "Media.WebMediaPlayerCompositor.ReproductionJitter.Screencast.Remote",
          remote_reproduction_jitter_ms);
    } else {
      base::UmaHistogramCounts1000(
          "Media.WebMediaPlayerCompositor.ReproductionJitter.Unspecified."
          "Remote",
          remote_reproduction_jitter_ms);
    }
  } else if (capture_reproduction_jitter.has_value()) {
    double capture_reproduction_jitter_ms =
        round(1000 * capture_reproduction_jitter.value());
    TRACE_EVENT_INSTANT(
        "media", "ReproductionJitter", "capture_reproduction_jitter_ms",
        capture_reproduction_jitter_ms, "is_screencast", is_screencast_);
    if (is_screencast_) {
      base::UmaHistogramCounts1000(
          "Media.WebMediaPlayerCompositor.ReproductionJitter.Screencast."
          "Capture",
          capture_reproduction_jitter_ms);
    } else {
      base::UmaHistogramCounts1000(
          "Media.WebMediaPlayerCompositor.ReproductionJitter.Unspecified."
          "Capture",
          capture_reproduction_jitter_ms);
    }
  }
}

void WebMediaPlayerMSCompositor::SetCurrentFrame(
    scoped_refptr<media::VideoFrame> frame,
    bool is_copy,
    std::optional<base::TimeTicks> expected_display_time) {
  TRACE_EVENT("media", "SetCurrentFrame");
  DCHECK(video_frame_compositor_task_runner_->BelongsToCurrentThread());
  current_frame_lock_.AssertAcquired();
  TRACE_EVENT_INSTANT("media", "WebMediaPlayerMSCompositor::SetCurrentFrame",
                      "Timestamp", frame->timestamp().InMicroseconds());

  if (base::FeatureList::IsEnabled(
          media::kMediaStreamAccurateDroppedFrameCount)) {
    // Check if there was a previous frame that wasn't rendered
    if (current_frame_ && !current_frame_rendered_) {
      ++dropped_frame_count_;
    }
  } else {
    if (!current_frame_rendered_) {
      ++dropped_frame_count_;
    }
  }
  current_frame_rendered_ = false;

  // Compare current frame with |frame|. Initialize values as if there is no
  // current frame.
  bool is_first_frame = true;
  bool has_frame_size_changed = false;

  std::optional<media::VideoTransformation> new_transform =
      media::kNoTransformation;
  if (frame->metadata().transformation)
    new_transform = frame->metadata().transformation;

  std::optional<bool> new_opacity;
  new_opacity = media::IsOpaque(frame->format());

  if (current_frame_) {
    // We have a current frame, so determine what has changed.
    is_first_frame = false;

    auto current_video_transform =
        current_frame_->metadata().transformation.value_or(
            media::kNoTransformation);
    has_frame_size_changed =
        RotationAdjustedSize(new_transform->rotation, frame->natural_size()) !=
        RotationAdjustedSize(current_video_transform.rotation,
                             current_frame_->natural_size());

    if (current_video_transform == *new_transform)
      new_transform.reset();

    if (*new_opacity == media::IsOpaque(current_frame_->format()))
      new_opacity.reset();
  }

  current_frame_ = std::move(frame);
  current_frame_is_copy_ = is_copy;
  SetMetadata();

  current_frame_receive_time_ = current_frame_->metadata().receive_time;
  current_frame_rtp_timestamp_ = static_cast<uint32_t>(
      current_frame_->metadata().rtp_timestamp.value_or(0));
  LOCAL_HISTOGRAM_COUNTS_100(UmaPrefix() + ".DecoderThroughput",
                             frame_enqueued_since_last_vsync_);
  frame_enqueued_since_last_vsync_ = 0;

  // TODO(https://crbug.com/1050755): Improve the accuracy of these fields when
  // we only use RenderWithoutAlgorithm.
  base::TimeTicks now = base::TimeTicks::Now();
  last_presentation_time_ = now;
  last_expected_display_time_ =
      (expected_display_time.has_value() && !expected_display_time->is_null())
          ? *expected_display_time
          : now;
  last_preferred_render_interval_ = GetPreferredRenderIntervalInternal();
  ++presented_frames_;

  TRACE_EVENT_INSTANT("media", "SetCurrentFrame Timestamps",
                      "presentation_time", (last_presentation_time_),
                      "last_expected_display_time",
                      (last_expected_display_time_));

  OnNewFramePresentedCB presented_frame_cb;
  {
    base::AutoLock lock(new_frame_presented_cb_lock_);
    presented_frame_cb = std::move(new_frame_presented_cb_);
  }

  if (presented_frame_cb) {
    std::move(presented_frame_cb).Run();
  }

  // Complete the checks after |current_frame_| is accessible to avoid
  // deadlocks, see https://crbug.com/901744.
  PostCrossThreadTask(
      *video_frame_compositor_task_runner_, FROM_HERE,
      CrossThreadBindOnce(&WebMediaPlayerMSCompositor::CheckForFrameChanges,
                          weak_this_, is_first_frame, has_frame_size_changed,
                          std::move(new_transform), std::move(new_opacity)));
}

void WebMediaPlayerMSCompositor::CheckForFrameChanges(
    bool is_first_frame,
    bool has_frame_size_changed,
    std::optional<media::VideoTransformation> new_frame_transform,
    std::optional<bool> new_frame_opacity) {
  DCHECK(video_frame_compositor_task_runner_->BelongsToCurrentThread());

  if (is_first_frame) {
    PostCrossThreadTask(
        *main_task_runner_, FROM_HERE,
        CrossThreadBindOnce(&WebMediaPlayerMS::OnFirstFrameReceived, player_,
                            *new_frame_transform, *new_frame_opacity));
    return;
  }

  if (new_frame_transform.has_value()) {
    PostCrossThreadTask(
        *main_task_runner_, FROM_HERE,
        CrossThreadBindOnce(&WebMediaPlayerMS::OnTransformChanged, player_,
                            *new_frame_transform));
    if (submitter_)
      submitter_->SetTransform(*new_frame_transform);
  }
  if (new_frame_opacity.has_value()) {
    PostCrossThreadTask(*main_task_runner_, FROM_HERE,
                        CrossThreadBindOnce(&WebMediaPlayerMS::OnOpacityChanged,
                                            player_, *new_frame_opacity));
  }
  if (has_frame_size_changed) {
    PostCrossThreadTask(
        *main_task_runner_, FROM_HERE,
        CrossThreadBindOnce(&WebMediaPlayerMS::TriggerResize, player_));
    PostCrossThreadTask(
        *main_task_runner_, FROM_HERE,
        CrossThreadBindOnce(&WebMediaPlayerMS::ResetCanvasCache, player_));
  }
}

void WebMediaPlayerMSCompositor::StartRenderingInternal() {
  DCHECK(video_frame_compositor_task_runner_->BelongsToCurrentThread());
  stopped_ = false;

  if (video_frame_provider_client_)
    video_frame_provider_client_->StartRendering();
}

void WebMediaPlayerMSCompositor::StopRenderingInternal() {
  DCHECK(video_frame_compositor_task_runner_->BelongsToCurrentThread());
  stopped_ = true;

  // It is possible that the video gets paused and then resumed. We need to
  // reset VideoRendererAlgorithm, otherwise, VideoRendererAlgorithm will think
  // there is a very long frame in the queue and then make totally wrong
  // frame selection.
  {
    base::AutoLock auto_lock(current_frame_lock_);
    if (rendering_frame_buffer_)
      rendering_frame_buffer_->Reset();
  }

  if (video_frame_provider_client_)
    video_frame_provider_client_->StopRendering();
}

void WebMediaPlayerMSCompositor::ReplaceCurrentFrameWithACopy() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  scoped_refptr<media::VideoFrame> current_frame_ref;
  base::WeakPtr<WebMediaPlayerMS> player;
  {
    base::AutoLock auto_lock(current_frame_lock_);
    if (!current_frame_ || !player_ || current_frame_is_copy_)
      return;
    current_frame_ref = current_frame_;
    player = player_;
  }
  // Copy the frame so that rendering can show the last received frame.
  // The original frame must not be referenced when the player is paused since
  // there might be a finite number of available buffers. E.g, video that
  // originates from a video camera, HW decoded frames.
  scoped_refptr<media::VideoFrame> copied_frame = CopyFrame(current_frame_ref);
  if (!player || !copied_frame) {
    // Pending GPU channel callbacks flushed while `CopyFrame()` accesses the
    // context provider or copies the frame may trigger garbage collection and
    // run `WebMediaPlayerMS::Shutdown()`, which posts `this` for deletion on
    // another thread. Do not access any members of `this` when `player` has
    // been invalidated.
    return;
  }
  // Copying frame can take time, so only set the copied frame if
  // |current_frame_| hasn't been changed.
  {
    base::AutoLock auto_lock(current_frame_lock_);
    if (current_frame_ == current_frame_ref) {
      current_frame_ = std::move(copied_frame);
      current_frame_is_copy_ = true;
    }
  }
}

void WebMediaPlayerMSCompositor::SetAlgorithmEnabledForTesting(
    bool algorithm_enabled) {
  base::AutoLock auto_lock(current_frame_lock_);
  if (!algorithm_enabled) {
    rendering_frame_buffer_.reset();
    return;
  }

  if (!rendering_frame_buffer_) {
    rendering_frame_buffer_ = std::make_unique<VideoRendererAlgorithmWrapper>(
        ConvertToBaseRepeatingCallback(CrossThreadBindRepeating(
            &WebMediaPlayerMSCompositor::MapTimestampsToRenderTimeTicks,
            CrossThreadUnretained(this))),
        &media_log_);
  }
}

void WebMediaPlayerMSCompositor::SetOnFramePresentedCallback(
    OnNewFramePresentedCB presented_cb) {
  base::AutoLock lock(new_frame_presented_cb_lock_);
  new_frame_presented_cb_ = std::move(presented_cb);
}

std::unique_ptr<WebMediaPlayer::VideoFramePresentationMetadata>
WebMediaPlayerMSCompositor::GetLastPresentedFrameMetadata() {
  auto frame_metadata =
      std::make_unique<WebMediaPlayer::VideoFramePresentationMetadata>();

  scoped_refptr<media::VideoFrame> last_frame;
  {
    base::AutoLock lock(current_frame_lock_);
    last_frame = current_frame_;
    frame_metadata->presentation_time = last_presentation_time_;
    frame_metadata->expected_display_time = last_expected_display_time_;
    frame_metadata->presented_frames = static_cast<uint32_t>(presented_frames_);
    frame_metadata->average_frame_duration = last_preferred_render_interval_;
    frame_metadata->rendering_interval = last_render_length_;
  }

  if (last_frame) {
    frame_metadata->width = last_frame->visible_rect().width();
    frame_metadata->height = last_frame->visible_rect().height();
    frame_metadata->media_time = last_frame->timestamp();
    frame_metadata->metadata.MergeMetadataFrom(last_frame->metadata());
  }

  return frame_metadata;
}

void WebMediaPlayerMSCompositor::OnHasSeenScreencastContentType() {
  DCHECK(video_frame_compositor_task_runner_->BelongsToCurrentThread());
  is_screencast_ = true;
}

void WebMediaPlayerMSCompositor::HarmonicFramerateEstimator::AddSample(
    base::TimeDelta frame_duration) {
  double frame_duration_seconds = frame_duration.InSecondsF();
  duration_sum_ += frame_duration_seconds;
  duration_squared_sum_ += frame_duration_seconds * frame_duration_seconds;
}

std::optional<double> WebMediaPlayerMSCompositor::HarmonicFramerateEstimator::
    TakeHarmonicFramerate() {
  if (duration_squared_sum_ == 0) {
    return std::nullopt;
  }
  double harmonic_framerate = duration_sum_ / duration_squared_sum_;
  duration_sum_ = 0;
  duration_squared_sum_ = 0;
  return harmonic_framerate;
}

void WebMediaPlayerMSCompositor::ReproductionJitterEstimator::AddSample(
    base::TimeDelta display_duration,
    base::TimeDelta capture_duration) {
  sample_count_ += 1;
  double error = display_duration.InSecondsF() - capture_duration.InSecondsF();
  sum_of_squared_errors_ += error * error;
}

std::optional<double> WebMediaPlayerMSCompositor::ReproductionJitterEstimator::
    TakeReproductionJitter() {
  if (sample_count_ == 0) {
    return std::nullopt;
  }
  double jitter = std::sqrt(sum_of_squared_errors_ / sample_count_);
  sum_of_squared_errors_ = 0;
  sample_count_ = 0;
  return jitter;
}

}  // namespace blink
