// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/linux/pipewire_desktop_capturer.h"

#include <cstdint>
#include <memory>
#include <utility>

#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/notimplemented.h"
#include "base/sequence_checker.h"
#include "base/trace_event/trace_event.h"
#include "remoting/base/perfetto_tracing.h"
#include "remoting/host/linux/pipewire_capture_stream.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_frame.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"

namespace remoting {

PipewireDesktopCapturer::PipewireDesktopCapturer(
    base::WeakPtr<CaptureStream> stream)
    : stream_(stream) {}

PipewireDesktopCapturer::~PipewireDesktopCapturer() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (stream_) {
    stream_->SetCallback(nullptr);
    stream_->StopVideoCapture();
    stream_->SetSharedMemoryFactory(nullptr);
  }
}

void PipewireDesktopCapturer::Start(Callback* callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  callback_ = callback;
  if (stream_) {
    if (!paused_) {
      stream_->SetCallback(weak_factory_.GetWeakPtr());
    }
    stream_->StartVideoCapture();
  }
}

void PipewireDesktopCapturer::SetMaxFrameRate(std::uint32_t max_frame_rate) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (stream_) {
    stream_->SetMaxFrameRate(max_frame_rate);
  }
}

void PipewireDesktopCapturer::SetSharedMemoryFactory(
    std::unique_ptr<webrtc::SharedMemoryFactory> shared_memory_factory) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (stream_) {
    stream_->SetSharedMemoryFactory(std::move(shared_memory_factory));
  }
}

void PipewireDesktopCapturer::Pause(bool pause) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (paused_ == pause) {
    return;
  }
  paused_ = pause;
  if (!stream_ || !callback_) {
    return;
  }
  if (paused_) {
    has_in_flight_trace_id_ = false;
    // Detach the frame callback rather than negotiating 0 FPS (which GNOME
    // Mutter rejects) or stopping the PipeWire stream, so virtual monitor
    // resizes and cursor metadata (for PipewireLocalInputMonitor) remain
    // active while video is paused.
    stream_->SetCallback(nullptr);
  } else {
    stream_->SetCallback(weak_factory_.GetWeakPtr());
  }
}

void PipewireDesktopCapturer::BoostCaptureRate(base::TimeDelta capture_interval,
                                               base::TimeDelta duration) {
  NOTIMPLEMENTED() << "Boosting frame rate is not supported for wayland";
}

uint64_t PipewireDesktopCapturer::GetLastFrameTraceId() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return last_frame_trace_id_;
}

void PipewireDesktopCapturer::OnFrameCaptureStart() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  last_frame_trace_id_ = NextPerfettoFrameTraceId();
  has_in_flight_trace_id_ = true;
  TRACE_EVENT_INSTANT("remoting.video",
                      "PipewireDesktopCapturer::OnFrameCaptureStart",
                      perfetto::Flow::Global(last_frame_trace_id_));
  callback_->OnFrameCaptureStart();
}

void PipewireDesktopCapturer::OnCaptureResult(
    webrtc::DesktopCapturer::Result result,
    std::unique_ptr<webrtc::DesktopFrame> frame) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Mint a fresh ID if OnCaptureResult() arrives without a preceding
  // OnFrameCaptureStart() (for example, when SetCallback() enables the proxy
  // mid-frame on an already-started stream), so this frame does not reuse the
  // previous frame's flow ID or emit 0. `has_in_flight_trace_id_` is tracked
  // separately so `last_frame_trace_id_` stays valid during and after the
  // callback without mutating `this` post-callback.
  if (!has_in_flight_trace_id_) {
    last_frame_trace_id_ = NextPerfettoFrameTraceId();
  }
  has_in_flight_trace_id_ = false;
  TRACE_EVENT("remoting.video", "PipewireDesktopCapturer::OnCaptureResult",
              perfetto::Flow::Global(last_frame_trace_id_), "result",
              static_cast<int>(result), "width",
              frame ? frame->size().width() : 0, "height",
              frame ? frame->size().height() : 0);

  callback_->OnCaptureResult(result, std::move(frame));
}

}  // namespace remoting
