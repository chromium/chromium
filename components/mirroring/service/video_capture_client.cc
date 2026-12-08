// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/mirroring/service/video_capture_client.h"

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/read_only_shared_memory_region.h"
#include "base/notimplemented.h"
#include "base/task/bind_post_task.h"
#include "build/build_config.h"
#include "components/mirroring/service/mirroring_features.h"
#include "media/base/video_frame.h"
#include "media/base/video_frame_pool.h"
#include "media/capture/mojom/video_capture_buffer.mojom.h"
#include "media/capture/mojom/video_capture_types.mojom.h"

namespace mirroring {

namespace {

// Required by mojom::VideoCaptureHost interface. Can be any nonzero value.
const base::UnguessableToken& DeviceId() {
  // TODO(crbug.com/40252974): Investigate whether there's a better way
  // to accomplish this (without using UnguessableToken::Deserialize).
  static const base::UnguessableToken device_id(
      base::UnguessableToken::Deserialize(1, 1).value());
  return device_id;
}

// Required by mojom::VideoCaptureHost interface. Can be any nonzero value.
const base::UnguessableToken& SessionId() {
  // TODO(crbug.com/40252974): Investigate whether there's a better way
  // to accomplish this (without using UnguessableToken::Deserialize).
  static const base::UnguessableToken session_id(
      base::UnguessableToken::Deserialize(1, 1).value());
  return session_id;
}

}  // namespace

VideoCaptureClient::VideoCaptureClient(
    const media::VideoCaptureParams& params,
    mojo::PendingRemote<media::mojom::VideoCaptureHost> host)
    : params_(params), video_capture_host_(std::move(host)) {
  DCHECK(video_capture_host_);
}

VideoCaptureClient::~VideoCaptureClient() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  Stop();
}

void VideoCaptureClient::Start(FrameDeliverCallback deliver_callback,
                               base::OnceClosure error_callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DVLOG(1) << __func__;
  CHECK(!deliver_callback.is_null());
  stop_requested_ = false;
  switching_video_capture_host_ = false;
  restarting_with_params_ = false;
  pending_deliver_callback_.Reset();
  frame_deliver_callback_ = std::move(deliver_callback);
  error_callback_ = std::move(error_callback);

  video_capture_host_->Start(DeviceId(), SessionId(), params_,
                             receiver_.BindNewPipeAndPassRemote());
  // If the host goes away without reporting ENDED (e.g. the browser revokes
  // it before it processes Start()), treat that as ENDED so capture can
  // restart on the next host instead of stalling.
  receiver_.set_disconnect_handler(base::BindOnce(
      &VideoCaptureClient::OnObserverDisconnected, base::Unretained(this)));
}

void VideoCaptureClient::OnObserverDisconnected() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DVLOG(1) << __func__;
  OnStateChanged(media::mojom::VideoCaptureResult::NewState(
      media::mojom::VideoCaptureState::ENDED));
}

void VideoCaptureClient::Stop() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DVLOG(1) << __func__;
  stop_requested_ = true;
  video_capture_host_->Stop(DeviceId());
}

void VideoCaptureClient::Pause() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DVLOG(2) << __func__;
  pending_deliver_callback_.Reset();
  restarting_with_params_ = false;
  if (frame_deliver_callback_.is_null()) {
    return;
  }
  frame_deliver_callback_.Reset();
  if (!switching_video_capture_host_) {
    video_capture_host_->Pause(DeviceId());
  }
}

void VideoCaptureClient::Resume(FrameDeliverCallback deliver_callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DVLOG(2) << __func__;
  CHECK(!deliver_callback.is_null());
  if (!frame_deliver_callback_.is_null() || !CanResume()) {
    return;
  }
  frame_deliver_callback_ = std::move(deliver_callback);
  video_capture_host_->Resume(DeviceId(), SessionId(), params_);
}

void VideoCaptureClient::RequestRefreshFrame() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (frame_deliver_callback_.is_null()) {
    return;
  }
  video_capture_host_->RequestRefreshFrame(DeviceId());
}

void VideoCaptureClient::SwitchVideoCaptureHost(
    mojo::PendingRemote<media::mojom::VideoCaptureHost> host) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DVLOG(2) << __func__;
  video_capture_host_.reset();
  video_capture_host_.Bind(std::move(host));
  CHECK(video_capture_host_);

  if (receiver_.is_bound()) {
    // Capture restarts on the new host once the old host reports
    // STOPPED/ENDED, which it does when its connection is closed above.
    switching_video_capture_host_ = true;
    return;
  }

  // The old host already ended capture, e.g. because the browser revoked it
  // before this switch arrived. Restart now if capture was active.
  switching_video_capture_host_ = false;
  if (!stop_requested_ && !pending_deliver_callback_.is_null()) {
    RestartCapture(std::move(pending_deliver_callback_));
  }
}

void VideoCaptureClient::RestartCapture(FrameDeliverCallback deliver_callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  first_frame_ref_time_ = base::TimeTicks();
  // Advance past `last_timestamp_` so restarted capturers that reset frame
  // timestamps to zero do not collide with the last enqueued RTP timestamp.
  accumulated_time_ = last_timestamp_ + base::Milliseconds(1);
  Start(std::move(deliver_callback), std::move(error_callback_));
}

void VideoCaptureClient::RestartWithParams(
    const media::VideoCaptureParams& params,
    FrameDeliverCallback deliver_callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!deliver_callback.is_null());
  if (params_ == params) {
    return;
  }
  params_ = params;
  // Drop any in-flight frames captured with the old params until the host
  // confirms it has stopped and restarts with `params_`.
  frame_deliver_callback_.Reset();
  pending_deliver_callback_ = std::move(deliver_callback);
  if (receiver_.is_bound()) {
    restarting_with_params_ = true;
    if (!switching_video_capture_host_ && !stop_requested_) {
      Stop();
    }
  } else if (video_capture_host_.is_connected()) {
    first_frame_ref_time_ = base::TimeTicks();
    accumulated_time_ = last_timestamp_ + base::Milliseconds(1);
    Start(std::move(pending_deliver_callback_), std::move(error_callback_));
  }
  // Otherwise the host is gone (e.g. revoked by the browser), and capture
  // restarts with `pending_deliver_callback_` once SwitchVideoCaptureHost()
  // provides a new host.
}

bool VideoCaptureClient::CanResume() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return receiver_.is_bound() && !stop_requested_ &&
         !switching_video_capture_host_ && !restarting_with_params_;
}

void VideoCaptureClient::OnStateChanged(
    media::mojom::VideoCaptureResultPtr result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (result->which() == media::mojom::VideoCaptureResult::Tag::kState) {
    media::mojom::VideoCaptureState state = result->get_state();
    DVLOG(2) << __func__ << " state: " << state;
    switch (state) {
      case media::mojom::VideoCaptureState::STARTED:
        RequestRefreshFrame();
        break;
      case media::mojom::VideoCaptureState::PAUSED:
      case media::mojom::VideoCaptureState::RESUMED:
        break;
      case media::mojom::VideoCaptureState::STOPPED:
      case media::mojom::VideoCaptureState::ENDED:
        client_buffers_.clear();
        weak_factory_.InvalidateWeakPtrs();
        receiver_.reset();
        const bool should_restart =
            switching_video_capture_host_ || restarting_with_params_;
        switching_video_capture_host_ = false;
        restarting_with_params_ = false;
        FrameDeliverCallback deliver_cb =
            pending_deliver_callback_ ? std::move(pending_deliver_callback_)
                                      : std::move(frame_deliver_callback_);
        pending_deliver_callback_.Reset();
        frame_deliver_callback_.Reset();
        if (should_restart && !deliver_cb.is_null()) {
          RestartCapture(std::move(deliver_cb));
        } else if (!should_restart && !stop_requested_ &&
                   !deliver_cb.is_null()) {
          // The host ended capture without being asked to. The browser does
          // this when it revokes capture of the old source ahead of a source
          // switch, and the SwitchVideoCaptureHost() call may arrive after
          // this. Keep the callbacks so capture can restart on the new host.
          pending_deliver_callback_ = std::move(deliver_cb);
        } else {
          error_callback_.Reset();
        }
        break;
    }
  } else {
    DVLOG(2) << __func__ << " Failed with an error.";
    if (!error_callback_.is_null()) {
      std::move(error_callback_).Run();
    }
  }
}

void VideoCaptureClient::OnNewBuffer(
    int32_t buffer_id,
    media::mojom::VideoBufferHandlePtr buffer_handle) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DVLOG(3) << __func__ << ": buffer_id=" << buffer_id;

  if (!buffer_handle->is_read_only_shmem_region() &&
      !buffer_handle->is_unsafe_shmem_region()) {
#if BUILDFLAG(IS_MAC)
    if (!buffer_handle->is_gpu_memory_buffer_handle()) {
      NOTIMPLEMENTED();
      return;
    }
#else
    NOTIMPLEMENTED();
    return;
#endif
  }
  const auto insert_result =
      client_buffers_.insert({buffer_id, std::move(buffer_handle)});
  DCHECK(insert_result.second);
}

void VideoCaptureClient::OnBufferReady(media::mojom::ReadyBufferPtr buffer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DVLOG(3) << __func__ << ": buffer_id=" << buffer->buffer_id;

  bool consume_buffer = !frame_deliver_callback_.is_null();
  if (buffer->info->pixel_format != media::PIXEL_FORMAT_NV12 &&
      buffer->info->pixel_format != media::PIXEL_FORMAT_I420 &&
      buffer->info->pixel_format != media::PIXEL_FORMAT_Y16) {
    consume_buffer = false;
    LOG(DFATAL) << "Wrong pixel format, got pixel format:"
                << VideoPixelFormatToString(buffer->info->pixel_format);
  }
  if (!consume_buffer) {
    video_capture_host_->ReleaseBuffer(DeviceId(), buffer->buffer_id,
                                       media::VideoCaptureFeedback());
    return;
  }

  base::TimeTicks reference_time = *buffer->info->metadata.reference_time;

  if (first_frame_ref_time_.is_null()) {
    first_frame_ref_time_ = reference_time;
  }

  // If the timestamp is not prepared, we use reference time to make a rough
  // estimate. e.g. ThreadSafeCaptureOracle::DidCaptureFrame().
  // TODO(crbug.com/40472286): Fix upstream capturers to always set timestamp
  // and reference time.
  if (buffer->info->timestamp.is_zero()) {
    buffer->info->timestamp = reference_time - first_frame_ref_time_;
  }

  const auto& buffer_iter = client_buffers_.find(buffer->buffer_id);
  if (buffer_iter == client_buffers_.end()) {
    LOG(DFATAL) << "Ignoring OnBufferReady() for unknown buffer.";
    return;
  }
  scoped_refptr<media::VideoFrame> frame;
  BufferFinishedCallback buffer_finished_callback;
  if (buffer_iter->second->is_gpu_memory_buffer_handle()) {
#if BUILDFLAG(IS_MAC)
    frame = media::VideoFrame::WrapUnacceleratedIOSurface(
        buffer_iter->second->get_gpu_memory_buffer_handle().Clone(),
        buffer->info->visible_rect, buffer->info->visible_rect.size(),
        buffer->info->timestamp);
    buffer_finished_callback =
        base::BindPostTaskToCurrentDefault(base::BindOnce(
            &VideoCaptureClient::OnClientBufferFinished,
            weak_factory_.GetWeakPtr(), buffer->buffer_id, MappingKeepAlive()));
#else
    NOTREACHED();
#endif
  } else if (buffer_iter->second->is_unsafe_shmem_region()) {
    base::WritableSharedMemoryMapping mapping =
        buffer_iter->second->get_unsafe_shmem_region().Map();
    const size_t frame_allocation_size = media::VideoFrame::AllocationSize(
        buffer->info->pixel_format, buffer->info->coded_size);
    if (mapping.IsValid() && mapping.size() >= frame_allocation_size) {
      frame = media::VideoFrame::WrapExternalData(
          buffer->info->pixel_format, buffer->info->coded_size,
          buffer->info->visible_rect, buffer->info->visible_rect.size(),
          mapping, buffer->info->timestamp);
    }
    buffer_finished_callback =
        base::BindPostTaskToCurrentDefault(base::BindOnce(
            &VideoCaptureClient::OnClientBufferFinished,
            weak_factory_.GetWeakPtr(), buffer->buffer_id, std::move(mapping)));
  } else {
    // Duplicate base::ReadOnlySharedMemoryRegion here because there is no
    // guarantee on lifetime between |client_buffers_| and |frame|.
    base::ReadOnlySharedMemoryRegion shm_region =
        buffer_iter->second->get_read_only_shmem_region().Duplicate();
    base::ReadOnlySharedMemoryMapping mapping = shm_region.Map();
    const size_t frame_allocation_size = media::VideoFrame::AllocationSize(
        buffer->info->pixel_format, buffer->info->coded_size);
    if (mapping.IsValid() && mapping.size() >= frame_allocation_size) {
      frame = media::VideoFrame::WrapExternalData(
          buffer->info->pixel_format, buffer->info->coded_size,
          buffer->info->visible_rect, buffer->info->visible_rect.size(),
          mapping, buffer->info->timestamp);
      if (frame) {
        frame->BackWithOwnedSharedMemory(std::move(shm_region),
                                         std::move(mapping));
      }
    }
    buffer_finished_callback = base::BindPostTaskToCurrentDefault(
        base::BindOnce(&VideoCaptureClient::OnClientBufferFinished,
                       weak_factory_.GetWeakPtr(), buffer->buffer_id,
                       base::ReadOnlySharedMemoryMapping()));
  }

  if (!frame) {
    LOG(DFATAL) << "Unable to wrap shared memory mapping.";
    video_capture_host_->ReleaseBuffer(DeviceId(), buffer->buffer_id,
                                       media::VideoCaptureFeedback());

    OnStateChanged(media::mojom::VideoCaptureResult::NewErrorCode(
        media::VideoCaptureError::kDeviceClientTooManyFramesDroppedY16));
    return;
  }
  frame->AddDestructionObserver(
      base::BindOnce(&VideoCaptureClient::DidFinishConsumingFrame,
                     std::move(buffer_finished_callback)));

  // Historically, we have been forced to convert NV12 frames to I420.
  // TODO(crbug.com/321259270): remove conversion logic once the native NV12
  // feature is tested and stable.
  if (frame->format() == media::PIXEL_FORMAT_NV12 &&
      !base::FeatureList::IsEnabled(features::kCastMirroringNativeNV12)) {
    scoped_refptr<media::VideoFrame> new_frame = ConvertNv12FrameToI420(*frame);
    if (!new_frame) {
      return;
    }
    frame = new_frame;
  }

  frame->set_metadata(buffer->info->metadata);
  frame->set_color_space(buffer->info->color_space);

  frame->set_timestamp(frame->timestamp() + accumulated_time_);
  last_timestamp_ = frame->timestamp();

  frame_deliver_callback_.Run(frame);
}

void VideoCaptureClient::OnBufferDestroyed(int32_t buffer_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DVLOG(3) << __func__ << ": buffer_id=" << buffer_id;

  const auto& buffer_iter = client_buffers_.find(buffer_id);
  if (buffer_iter != client_buffers_.end()) {
    client_buffers_.erase(buffer_iter);
  }
}

void VideoCaptureClient::OnFrameDropped(
    media::VideoCaptureFrameDropReason reason) {}

void VideoCaptureClient::OnNewCaptureVersion(
    const media::CaptureVersion& capture_version) {}

void VideoCaptureClient::OnClientBufferFinished(int buffer_id,
                                                MappingKeepAlive mapping) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DVLOG(3) << __func__ << ": buffer_id=" << buffer_id;

  // Buffer was already destroyed.
  if (client_buffers_.find(buffer_id) == client_buffers_.end()) {
    return;
  }

  video_capture_host_->ReleaseBuffer(DeviceId(), buffer_id, feedback_);
  feedback_ = media::VideoCaptureFeedback();
}

scoped_refptr<media::VideoFrame> VideoCaptureClient::ConvertNv12FrameToI420(
    const media::VideoFrame& frame) {
  if (!nv12_to_i420_pool_) {
    nv12_to_i420_pool_ = std::make_unique<media::VideoFramePool>();
  }
  if (!frame_converter_) {
    frame_converter_ = std::make_unique<media::VideoFrameConverter>();
  }
  scoped_refptr<media::VideoFrame> new_frame = nv12_to_i420_pool_->CreateFrame(
      media::PIXEL_FORMAT_I420, frame.coded_size(), frame.visible_rect(),
      frame.natural_size(), frame.timestamp());
  media::EncoderStatus status =
      frame_converter_->ConvertAndScale(frame, *new_frame);
  if (!status.is_ok()) {
    LOG(DFATAL) << "Unable to convert frame to I420.";
    OnStateChanged(media::mojom::VideoCaptureResult::NewErrorCode(
        media::VideoCaptureError::kDeviceClientTooManyFramesDroppedY16));
    return nullptr;
  }

  return new_frame;
}

// static
void VideoCaptureClient::DidFinishConsumingFrame(
    BufferFinishedCallback callback) {
  // Note: This function may be called on any thread by the VideoFrame
  // destructor.
  DCHECK(!callback.is_null());
  std::move(callback).Run();
}

void VideoCaptureClient::ProcessFeedback(
    const media::VideoCaptureFeedback& feedback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  feedback_ = feedback;
}

}  // namespace mirroring
