// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/linux/pipewire_capture_stream.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/synchronization/lock.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "remoting/base/logging.h"
#include "third_party/webrtc/api/scoped_refptr.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_capturer.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_region.h"
#include "third_party/webrtc/modules/desktop_capture/mouse_cursor.h"

namespace remoting {

namespace {

constexpr base::TimeDelta kIdleFrameInterval = base::Seconds(1);
// Fallback delay for restoring the target resolution if PipeWire does not
// confirm the intermediate bounce format after a frame-rate-triggered
// resolution bounce.
constexpr base::TimeDelta kResolutionRestoreFallbackDelay =
    base::Milliseconds(500);
// Maximum time after requesting target resolution restore (4x the 500 ms
// fallback delay) to keep dropping bounce-sized frames before clearing the
// bounce filter so a dropped or rejected restore cannot stall video silently.
constexpr base::TimeDelta kBounceFilterMaxDuration = base::Seconds(2);
// Width delta used for the temporary resolution bounce that forces GNOME Mutter
// to recreate the virtual monitor CRTC mode with the updated refresh rate.
// Uses 2px rather than 1px to preserve width parity for GPU/DMA-BUF/YUV buffer
// alignment and 2x HiDPI scale divisibility.
constexpr int kBounceWidthDelta = 2;

webrtc::DesktopSize ComputeBounceResolution(
    const webrtc::DesktopSize& resolution) {
  int temp_width = resolution.width() > kBounceWidthDelta
                       ? resolution.width() - kBounceWidthDelta
                       : resolution.width() + kBounceWidthDelta;
  return webrtc::DesktopSize(temp_width, resolution.height());
}

class DefaultScreenCastStream final
    : public PipewireCaptureStream::ScreenCastStream {
 public:
  DefaultScreenCastStream()
      : stream_(webrtc::SharedScreenCastStream::CreateDefault()) {}
  ~DefaultScreenCastStream() override = default;

  // PipewireCaptureStream::ScreenCastStream:
  bool StartScreenCastStream(
      uint32_t stream_node_id,
      int fd,
      uint32_t width,
      uint32_t height,
      bool is_cursor_embedded,
      webrtc::DesktopCapturer::Callback* callback) override {
    return stream_->StartScreenCastStream(stream_node_id, fd, width, height,
                                          is_cursor_embedded, callback);
  }

  void StopScreenCastStream() override { stream_->StopScreenCastStream(); }

  void UpdateScreenCastStreamResolution(uint32_t width,
                                        uint32_t height) override {
    stream_->UpdateScreenCastStreamResolution(width, height);
  }

  void UpdateScreenCastStreamFrameRate(uint32_t frame_rate) override {
    stream_->UpdateScreenCastStreamFrameRate(frame_rate);
  }

  void SetUseDamageRegion(bool use_damage_region) override {
    stream_->SetUseDamageRegion(use_damage_region);
  }

  void SetObserver(
      webrtc::SharedScreenCastStream::Observer* observer) override {
    stream_->SetObserver(observer);
  }

  void SetSharedMemoryFactory(std::unique_ptr<webrtc::SharedMemoryFactory>
                                  shared_memory_factory) override {
    stream_->SetSharedMemoryFactory(std::move(shared_memory_factory));
  }

  std::unique_ptr<webrtc::DesktopFrame> CaptureFrame() override {
    return stream_->CaptureFrame();
  }

  std::unique_ptr<webrtc::MouseCursor> CaptureCursor() override {
    return stream_->CaptureCursor();
  }

  std::optional<webrtc::DesktopVector> CaptureCursorPosition() override {
    return stream_->CaptureCursorPosition();
  }

 private:
  webrtc::scoped_refptr<webrtc::SharedScreenCastStream> stream_;
};

}  // namespace

PipewireCaptureStream::ScreenCastStream::ScreenCastStream() = default;
PipewireCaptureStream::ScreenCastStream::~ScreenCastStream() = default;

// SharedScreenCastStream runs the pipewire loop, and invokes frame callbacks,
// on a separate thread. This class is responsible for bouncing them back to
// the corresponding methods of `parent_` on `callback_sequence`.
//
// Lifecycle of the pipewire stream and its virtual monitor:
//
// 1. Call the org_gnome_Mutter_ScreenCast_Stream::Start API, which creates the
//    pipewire stream but doesn't actually create the virtual monitor.
// 2. Call stream_->StartScreenCastStream(), which creates the virtual monitor.
// 3. Call stream_->StopScreenCastStream(), which stops the stream but
//    doesn't destroy the virtual monitor. Video capturing can be resumed by
//    calling stream_->StartScreenCastStream().
// 4. Call the org_gnome_Mutter_ScreenCast_Stream::Stop API, which actually
//    destroys the virtual monitor.
class PipewireCaptureStream::CallbackProxy
    : public webrtc::DesktopCapturer::Callback,
      public webrtc::SharedScreenCastStream::Observer {
 public:
  explicit CallbackProxy(base::WeakPtr<PipewireCaptureStream> parent);
  ~CallbackProxy() override;

  void StartStream(int capture_session_token);
  void StopStream();
  void SetCallbacksEnabled(bool enabled, int callback_session_token);

  // Callback interface
  void OnFrameCaptureStart() override;
  void OnCaptureResult(webrtc::DesktopCapturer::Result result,
                       std::unique_ptr<webrtc::DesktopFrame> frame) override;

  // webrtc::SharedScreenCastStream::Observer implementation.
  void OnCursorPositionChanged() override;
  void OnCursorShapeChanged() override;
  void OnDesktopFrameChanged() override;
  void OnFailedToProcessBuffer() override;
  void OnBufferCorruptedMetadata() override;
  void OnBufferCorruptedData() override;
  void OnEmptyBuffer() override;
  void OnStreamConfigured() override;
  void OnFrameRateChanged(uint32_t frame_rate) override;
  void OnFormatChanged(uint32_t format,
                       uint32_t width,
                       uint32_t height,
                       uint32_t frame_rate,
                       uint64_t modifier) override;

 private:
  // Lock is needed since lifecycle methods and the PipeWire callback methods
  // are called from different threads. It also ensures that the initial frame
  // is delivered before any frames received from the SharedScreenCastStream.
  base::Lock lock_;
  bool stream_active_ GUARDED_BY(lock_) = false;
  bool callbacks_enabled_ GUARDED_BY(lock_) = false;
  int capture_session_token_ GUARDED_BY(lock_) = 0;
  int callback_session_token_ GUARDED_BY(lock_) = 0;
  std::optional<std::uint32_t> negotiated_frame_rate_ GUARDED_BY(lock_);
  scoped_refptr<base::SequencedTaskRunner> callback_sequence_ =
      base::SequencedTaskRunner::GetCurrentDefault();
  base::WeakPtr<PipewireCaptureStream> parent_;
};

PipewireCaptureStream::CallbackProxy::CallbackProxy(
    base::WeakPtr<PipewireCaptureStream> parent)
    : parent_(parent) {}

PipewireCaptureStream::CallbackProxy::~CallbackProxy() = default;

void PipewireCaptureStream::CallbackProxy::StartStream(
    int capture_session_token) {
  base::AutoLock lock(lock_);
  stream_active_ = true;
  capture_session_token_ = capture_session_token;
  negotiated_frame_rate_.reset();
}

void PipewireCaptureStream::CallbackProxy::StopStream() {
  base::AutoLock lock(lock_);
  stream_active_ = false;
  negotiated_frame_rate_.reset();
}

void PipewireCaptureStream::CallbackProxy::SetCallbacksEnabled(
    bool enabled,
    int callback_session_token) {
  base::AutoLock lock(lock_);
  callbacks_enabled_ = enabled;
  callback_session_token_ = callback_session_token;
}

void PipewireCaptureStream::CallbackProxy::OnFrameCaptureStart() {
  base::AutoLock lock(lock_);
  if (!stream_active_ || !callbacks_enabled_) {
    return;
  }
  callback_sequence_->PostTask(
      FROM_HERE,
      base::BindOnce(&PipewireCaptureStream::OnFrameCaptureStart, parent_,
                     capture_session_token_, callback_session_token_));
}

void PipewireCaptureStream::CallbackProxy::OnCaptureResult(
    webrtc::DesktopCapturer::Result result,
    std::unique_ptr<webrtc::DesktopFrame> frame) {
  base::AutoLock lock(lock_);
  if (!stream_active_ || !callbacks_enabled_) {
    return;
  }
  callback_sequence_->PostTask(
      FROM_HERE,
      base::BindOnce(&PipewireCaptureStream::OnCaptureResult, parent_,
                     capture_session_token_, callback_session_token_, result,
                     std::move(frame)));
}

void PipewireCaptureStream::CallbackProxy::OnCursorPositionChanged() {
  base::AutoLock lock(lock_);
  if (!stream_active_) {
    return;
  }
  callback_sequence_->PostTask(
      FROM_HERE, base::BindOnce(&PipewireCaptureStream::OnCursorPositionChanged,
                                parent_, capture_session_token_));
}

void PipewireCaptureStream::CallbackProxy::OnCursorShapeChanged() {
  base::AutoLock lock(lock_);
  if (!stream_active_) {
    return;
  }
  callback_sequence_->PostTask(
      FROM_HERE, base::BindOnce(&PipewireCaptureStream::OnCursorShapeChanged,
                                parent_, capture_session_token_));
}

void PipewireCaptureStream::CallbackProxy::OnDesktopFrameChanged() {}
void PipewireCaptureStream::CallbackProxy::OnFailedToProcessBuffer() {}
void PipewireCaptureStream::CallbackProxy::OnBufferCorruptedMetadata() {}
void PipewireCaptureStream::CallbackProxy::OnBufferCorruptedData() {}
void PipewireCaptureStream::CallbackProxy::OnEmptyBuffer() {}
void PipewireCaptureStream::CallbackProxy::OnStreamConfigured() {}
void PipewireCaptureStream::CallbackProxy::OnFrameRateChanged(
    uint32_t frame_rate) {
  base::AutoLock lock(lock_);
  if (!stream_active_) {
    return;
  }
  if (frame_rate > 0) {
    negotiated_frame_rate_ = frame_rate;
  } else {
    negotiated_frame_rate_.reset();
  }
}

void PipewireCaptureStream::CallbackProxy::OnFormatChanged(uint32_t format,
                                                           uint32_t width,
                                                           uint32_t height,
                                                           uint32_t frame_rate,
                                                           uint64_t modifier) {
  base::AutoLock lock(lock_);
  if (!stream_active_) {
    return;
  }
  std::optional<std::uint32_t> effective_frame_rate =
      std::exchange(negotiated_frame_rate_, std::nullopt);
  if (!effective_frame_rate.has_value() && frame_rate > 0) {
    effective_frame_rate = frame_rate;
  }
  callback_sequence_->PostTask(
      FROM_HERE,
      base::BindOnce(&PipewireCaptureStream::OnStreamFormatChanged, parent_,
                     capture_session_token_,
                     webrtc::DesktopSize(static_cast<std::int32_t>(width),
                                         static_cast<std::int32_t>(height)),
                     effective_frame_rate));
}

// static
std::unique_ptr<PipewireCaptureStream> PipewireCaptureStream::CreateForTesting(
    std::unique_ptr<ScreenCastStream> stream,
    FrameRateUpdateMode frame_rate_update_mode,
    FrameRateChangeCallback on_frame_rate_change) {
  return base::WrapUnique(
      new PipewireCaptureStream(frame_rate_update_mode, std::move(stream),
                                std::move(on_frame_rate_change)));
}

PipewireCaptureStream::PipewireCaptureStream(
    FrameRateUpdateMode frame_rate_update_mode,
    FrameRateChangeCallback on_frame_rate_change)
    : PipewireCaptureStream(frame_rate_update_mode,
                            std::make_unique<DefaultScreenCastStream>(),
                            std::move(on_frame_rate_change)) {}

PipewireCaptureStream::PipewireCaptureStream(
    FrameRateUpdateMode frame_rate_update_mode,
    std::unique_ptr<ScreenCastStream> stream,
    FrameRateChangeCallback on_frame_rate_change)
    : frame_rate_update_mode_(frame_rate_update_mode),
      on_frame_rate_change_(std::move(on_frame_rate_change)),
      stream_(std::move(stream)) {
  CHECK(stream_);
  callback_proxy_ =
      std::make_unique<CallbackProxy>(weak_ptr_factory_.GetWeakPtr());
  stream_->SetObserver(callback_proxy_.get());
}

PipewireCaptureStream::~PipewireCaptureStream() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // StopScreenCastStream() joins the PipeWire thread, and SetObserver(null)
  // clears the dangling Observer* before `callback_proxy_` is destroyed.
  StopVideoCapture();
  stream_->SetObserver(nullptr);
}

void PipewireCaptureStream::SetPipeWireStream(
    std::uint32_t pipewire_node,
    const webrtc::DesktopSize& initial_resolution,
    std::string_view mapping_id,
    int pipewire_fd) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CancelResolutionBounce();
  compositor_mode_.reset();
  pipewire_node_ = pipewire_node;
  resolution_ = initial_resolution;
  mapping_id_ = mapping_id;
  pipewire_fd_ = pipewire_fd;
}

void PipewireCaptureStream::StartVideoCapture() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (video_capture_started_) {
    return;
  }
  capture_session_token_++;
  callback_proxy_->StartStream(capture_session_token_);
  bool should_bounce = ShouldBounceResolutionForFrameRate();
  bool rate_changed_since_last_start =
      compositor_mode_.has_value() &&
      compositor_mode_->frame_rate != max_frame_rate_;
  webrtc::DesktopSize initial_size =
      should_bounce ? ComputeBounceResolution(resolution_) : resolution_;
  if (rate_changed_since_last_start) {
    NotifyFrameRateChange(resolution_.is_empty()
                              ? std::nullopt
                              : std::make_optional(resolution_));
  }
  bool started = stream_->StartScreenCastStream(
      pipewire_node_, pipewire_fd_, initial_size.width(), initial_size.height(),
      false, callback_proxy_.get());
  if (!started) {
    LOG(ERROR) << "Failed to start PipeWire screencast stream.";
    capture_session_token_++;
    callback_proxy_->StopStream();
    stream_->StopScreenCastStream();
    return;
  }
  video_capture_started_ = true;
  should_mark_current_frame_dirty_ = true;
  if (should_bounce) {
    bounce_resolution_ = initial_size;
    bounce_format_observed_ = false;
    pending_resolution_restore_ = true;
    StartResolutionRestoreTimer();
  } else {
    compositor_mode_ = CompositorMode{resolution_, max_frame_rate_};
  }
  idle_frame_timer_.Start(FROM_HERE, kIdleFrameInterval, this,
                          &PipewireCaptureStream::OnIdleFrameTimer);
}

void PipewireCaptureStream::StopVideoCapture() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!video_capture_started_) {
    return;
  }
  idle_frame_timer_.Stop();
  CancelResolutionBounce();
  capture_session_token_++;
  callback_proxy_->StopStream();
  stream_->StopScreenCastStream();
  is_capturing_frame_ = false;
  video_capture_started_ = false;
}

void PipewireCaptureStream::SetCallback(
    base::WeakPtr<webrtc::DesktopCapturer::Callback> callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  callback_ = callback;
  callback_session_token_++;
  is_capturing_frame_ = false;
  callback_proxy_->SetCallbacksEnabled(false, callback_session_token_);
  if (!callback_) {
    idle_frame_timer_.Stop();
    return;
  }

  auto self = weak_ptr_factory_.GetWeakPtr();
  // RecaptureLatestFrameAsDirty() must be called before enabling PipeWire
  // callbacks on `callback_proxy_`, since enabling them will immediately start
  // pumping frames to `PipewireCaptureStream` and can potentially cause race
  // conditions (an old frame is delivered after the current frame).
  RecaptureLatestFrameAsDirty();
  // While unlikely, RecaptureLatestFrameAsDirty() runs `callback_` in the
  // current stack frame and could delete `this`, destroy `callback_`, or call
  // SetCallback(nullptr) re-entrantly; only re-enable callbacks if both remain
  // valid.
  if (self && callback_) {
    if (video_capture_started_) {
      idle_frame_timer_.Reset();
    }
    callback_proxy_->SetCallbacksEnabled(true, callback_session_token_);
  }
}

void PipewireCaptureStream::SetUseDamageRegion(bool use_damage_region) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  stream_->SetUseDamageRegion(use_damage_region);
  RecaptureLatestFrameAsDirty();
}

void PipewireCaptureStream::SetResolution(
    const webrtc::DesktopSize& new_resolution) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (resolution_.equals(new_resolution)) {
    return;
  }
  CancelResolutionBounce(
      /*clear_bounce_resolution=*/bounce_resolution_.has_value() &&
      bounce_resolution_->equals(new_resolution));
  resolution_ = new_resolution;
  if (video_capture_started_) {
    stream_->UpdateScreenCastStreamResolution(resolution_.width(),
                                              resolution_.height());
    compositor_mode_ = CompositorMode{resolution_, max_frame_rate_};
  }
}

void PipewireCaptureStream::SetMaxFrameRate(std::uint32_t frame_rate) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // GNOME Mutter advertises a minimum frame rate of 1 FPS; negotiating 0 FPS
  // fails PipeWire format filtering. Detach the callback via
  // SetCallback(nullptr) to pause frame delivery instead.
  frame_rate = std::max<uint32_t>(1u, frame_rate);
  if (max_frame_rate_ == frame_rate) {
    return;
  }
  max_frame_rate_ = frame_rate;
  if (video_capture_started_) {
    bool will_bounce =
        pending_resolution_restore_ || ShouldBounceResolutionForFrameRate();
    NotifyFrameRateChange(will_bounce ? std::make_optional(resolution_)
                                      : std::nullopt);
  }
  // SharedScreenCastStream caches the frame rate while stopped and preserves it
  // across restarts, so forwarding even while stopped lets the next
  // StartScreenCastStream() connect directly at the updated rate.
  stream_->UpdateScreenCastStreamFrameRate(frame_rate);
  if (!video_capture_started_) {
    return;
  }

  if (pending_resolution_restore_) {
    // A bounce is already in progress at `bounce_resolution_`; restart the
    // fallback timer so Mutter has time to process the updated frame rate
    // before restoring `resolution_`.
    StartResolutionRestoreTimer();
    return;
  }

  // Workaround for GNOME Mutter's `ensure_virtual_monitor()` returning early
  // when `(width, height)` is unchanged (observed in Mutter 47-51+), which
  // otherwise skips updating the virtual monitor's CRTC mode and
  // ClutterFrameClock refresh rate.
  if (ShouldBounceResolutionForFrameRate()) {
    BeginResolutionBounce();
  } else {
    compositor_mode_ = CompositorMode{resolution_, max_frame_rate_};
  }
}

void PipewireCaptureStream::SetSharedMemoryFactory(
    std::unique_ptr<webrtc::SharedMemoryFactory> shared_memory_factory) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  bool was_started = video_capture_started_;
  if (was_started) {
    // Stop and restart the video capture stream to flush and recreate the
    // PipeWire stream buffers using the new shared memory factory, preventing
    // memory region mismatches.
    StopVideoCapture();
  }
  stream_->SetSharedMemoryFactory(std::move(shared_memory_factory));
  if (was_started) {
    HOST_LOG << "Video capture restarted due to shared memory factory change.";
    StartVideoCapture();
  }
}

std::unique_ptr<webrtc::MouseCursor> PipewireCaptureStream::CaptureCursor() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return stream_->CaptureCursor();
}

std::optional<webrtc::DesktopVector>
PipewireCaptureStream::CaptureCursorPosition() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return stream_->CaptureCursorPosition();
}

CaptureStream::CursorObserver::Subscription
PipewireCaptureStream::AddCursorObserver(CursorObserver* observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  cursor_observers_.AddObserver(observer);
  return base::ScopedClosureRunner(
      base::BindOnce(&PipewireCaptureStream::RemoveCursorObserver,
                     weak_ptr_factory_.GetWeakPtr(), observer));
}

std::string_view PipewireCaptureStream::mapping_id() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return mapping_id_;
}

const webrtc::DesktopSize& PipewireCaptureStream::resolution() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return resolution_;
}

void PipewireCaptureStream::set_screen_id(webrtc::ScreenId screen_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  screen_id_ = screen_id;
}

webrtc::ScreenId PipewireCaptureStream::screen_id() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return screen_id_;
}

base::WeakPtr<CaptureStream> PipewireCaptureStream::GetWeakPtr() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return weak_ptr_factory_.GetWeakPtr();
}

void PipewireCaptureStream::RecaptureLatestFrameAsDirty() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!video_capture_started_ || !callback_) {
    return;
  }
  if (is_capturing_frame_) {
    should_mark_current_frame_dirty_ = true;
    return;
  }
  const int stream_token = capture_session_token_;
  const int callback_token = callback_session_token_;
  auto self = weak_ptr_factory_.GetWeakPtr();
  OnFrameCaptureStart(stream_token, callback_token);
  // While unlikely, OnFrameCaptureStart() runs `callback_` in the current stack
  // frame and could delete `this`, stop capture, or change `callback_`; only
  // continue if the stream and callback session remain unchanged.
  if (!self || stream_token != capture_session_token_ ||
      callback_token != callback_session_token_) {
    return;
  }
  // Note: CaptureFrame() does not really capture a new frame. It just returns
  // the latest available frame, or null if it's unavailable.
  auto frame = stream_->CaptureFrame();
  if (frame) {
    // Mark the entire frame as dirty.
    frame->mutable_updated_region()->SetRect(
        webrtc::DesktopRect::MakeSize(frame->size()));
    OnCaptureResult(stream_token, callback_token,
                    webrtc::DesktopCapturer::Result::SUCCESS, std::move(frame));
  } else {
    OnCaptureResult(stream_token, callback_token,
                    webrtc::DesktopCapturer::Result::ERROR_TEMPORARY, nullptr);
  }
}

void PipewireCaptureStream::RemoveCursorObserver(CursorObserver* observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  cursor_observers_.RemoveObserver(observer);
}

void PipewireCaptureStream::OnFrameCaptureStart(int capture_session_token,
                                                int callback_session_token) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (capture_session_token != capture_session_token_ ||
      callback_session_token != callback_session_token_) {
    return;
  }
  is_capturing_frame_ = true;
  if (callback_) {
    callback_->OnFrameCaptureStart();
  }
}

void PipewireCaptureStream::OnCaptureResult(
    int capture_session_token,
    int callback_session_token,
    webrtc::DesktopCapturer::Result result,
    std::unique_ptr<webrtc::DesktopFrame> frame) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (capture_session_token != capture_session_token_ ||
      callback_session_token != callback_session_token_) {
    return;
  }

  is_capturing_frame_ = false;

  if (frame && ShouldDropBounceFrame(*frame)) {
    // The dropped frame's damage is lost; make the next delivered frame fully
    // dirty. Do not trigger resolution restore from frames here: an in-flight
    // bounce-sized frame from an earlier rate change could otherwise restore a
    // newer bounce prematurely. Restore is driven by OnStreamFormatChanged()
    // (with `resolution_restore_timer_` as fallback).
    should_mark_current_frame_dirty_ = true;
    result = webrtc::DesktopCapturer::Result::ERROR_TEMPORARY;
    frame.reset();
  } else if (frame && restored_format_observed_) {
    // First non-bounce frame since the restored format was confirmed, so the
    // frame cached by SharedScreenCastStream is no longer bounce-sized.
    CancelResolutionBounce(/*clear_bounce_resolution=*/true);
  }

  if (frame) {
    if (!should_mark_current_frame_dirty_) {
      // Check to see if the updated region is invalid, which may happen if the
      // frame with an invalid updated region is received before
      // SetUseDamageRegion(false) is called. If this happens, we mark the
      // entire frame dirty. Note that the updated region could still be invalid
      // even if the check passes, e.g., the monitor offset changes slightly so
      // the updated rectangles still remain in the desktop rectangle.
      // SetUseDamageRegion() will call RecaptureLatestFrameAsDirty() to cover
      // that.
      auto updated_region_it =
          webrtc::DesktopRegion::Iterator(frame->updated_region());
      while (!updated_region_it.IsAtEnd()) {
        if (updated_region_it.rect().left() < 0 ||
            updated_region_it.rect().top() < 0 ||
            updated_region_it.rect().right() > frame->size().width() ||
            updated_region_it.rect().bottom() > frame->size().height()) {
          should_mark_current_frame_dirty_ = true;
          break;
        }
        updated_region_it.Advance();
      }
    }
    if (should_mark_current_frame_dirty_) {
      frame->mutable_updated_region()->SetRect(
          webrtc::DesktopRect::MakeSize(frame->size()));
      should_mark_current_frame_dirty_ = false;
    }
  }

  if (video_capture_started_ && callback_) {
    idle_frame_timer_.Reset();
  }
  if (callback_) {
    callback_->OnCaptureResult(result, std::move(frame));
  }
}

void PipewireCaptureStream::OnIdleFrameTimer() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!video_capture_started_ || !callback_ || is_capturing_frame_) {
    return;
  }
  if (pending_resolution_restore_) {
    idle_frame_timer_.Reset();
    return;
  }
  auto frame = stream_->CaptureFrame();
  if (!frame) {
    return;
  }
  if (ShouldDropBounceFrame(*frame)) {
    idle_frame_timer_.Reset();
    return;
  }
  // An idle frame has an empty updated region to indicate that nothing on the
  // screen has changed.
  frame->mutable_updated_region()->Clear();
  const int stream_token = capture_session_token_;
  const int callback_token = callback_session_token_;
  auto self = weak_ptr_factory_.GetWeakPtr();
  OnFrameCaptureStart(stream_token, callback_token);
  if (!self || stream_token != capture_session_token_ ||
      callback_token != callback_session_token_) {
    return;
  }
  OnCaptureResult(stream_token, callback_token,
                  webrtc::DesktopCapturer::Result::SUCCESS, std::move(frame));
}

bool PipewireCaptureStream::ShouldBounceResolutionForFrameRate() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return frame_rate_update_mode_ == FrameRateUpdateMode::kResolutionBounce &&
         !resolution_.is_empty() && compositor_mode_.has_value() &&
         compositor_mode_->frame_rate != max_frame_rate_ &&
         compositor_mode_->resolution.equals(resolution_);
}

void PipewireCaptureStream::NotifyFrameRateChange(
    std::optional<webrtc::DesktopSize> expected_resolution) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (on_frame_rate_change_ && screen_id_ != webrtc::kInvalidScreenId &&
      screen_id_ != webrtc::kFullDesktopScreenId) {
    on_frame_rate_change_.Run(screen_id_, expected_resolution);
  }
}

void PipewireCaptureStream::BeginResolutionBounce() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  bounce_resolution_ = ComputeBounceResolution(resolution_);
  bounce_format_observed_ = false;
  restored_format_observed_ = false;
  pending_resolution_restore_ = true;
  stream_->UpdateScreenCastStreamResolution(bounce_resolution_->width(),
                                            bounce_resolution_->height());
  StartResolutionRestoreTimer();
}

void PipewireCaptureStream::CancelResolutionBounce(
    bool clear_bounce_resolution) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  resolution_restore_timer_.Stop();
  pending_resolution_restore_ = false;
  restored_format_observed_ = false;
  if (clear_bounce_resolution) {
    bounce_resolution_.reset();
    bounce_format_observed_ = false;
    bounce_restore_requested_time_ = base::TimeTicks();
  } else if (bounce_resolution_.has_value()) {
    bounce_restore_requested_time_ = base::TimeTicks::Now();
  }
}

void PipewireCaptureStream::StartResolutionRestoreTimer() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  resolution_restore_timer_.Start(
      FROM_HERE, kResolutionRestoreFallbackDelay,
      base::BindOnce(
          &PipewireCaptureStream::RestoreResolutionAfterFrameRateChange,
          base::Unretained(this), /*bounce_confirmed=*/false));
}

void PipewireCaptureStream::RestoreResolutionAfterFrameRateChange(
    bool bounce_confirmed) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  resolution_restore_timer_.Stop();
  if (!pending_resolution_restore_) {
    return;
  }
  pending_resolution_restore_ = false;
  if (video_capture_started_ && !resolution_.is_empty()) {
    bounce_restore_requested_time_ = base::TimeTicks::Now();
    stream_->UpdateScreenCastStreamResolution(resolution_.width(),
                                              resolution_.height());
    if (bounce_confirmed) {
      compositor_mode_ = CompositorMode{resolution_, max_frame_rate_};
    } else if (compositor_mode_.has_value()) {
      // Mutter may have capped or rounded the requested rate so the bounce
      // confirmation never matched `max_frame_rate_`. Mark the compositor's
      // refresh rate unknown (0, since requested rates clamp to >= 1) so
      // reverting to the prior rate still triggers a bounce.
      compositor_mode_->frame_rate = 0;
    }
  }
}

bool PipewireCaptureStream::ShouldDropBounceFrame(
    const webrtc::DesktopFrame& frame) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!bounce_resolution_.has_value() ||
      !frame.size().equals(*bounce_resolution_)) {
    return false;
  }
  if (!pending_resolution_restore_ &&
      !bounce_restore_requested_time_.is_null() &&
      base::TimeTicks::Now() - bounce_restore_requested_time_ >=
          kBounceFilterMaxDuration) {
    if (restored_format_observed_) {
      // The target format was confirmed; only the cached frame is stale, so
      // the compositor mode is still known.
      LOG(WARNING) << "No target-sized frame since the target format was "
                      "restored; clearing bounce filter.";
    } else {
      LOG(ERROR) << "PipeWire stream did not switch to target resolution; "
                    "clearing bounce filter to resume video.";
      if (compositor_mode_.has_value()) {
        compositor_mode_->frame_rate = 0;
      }
    }
    CancelResolutionBounce(/*clear_bounce_resolution=*/true);
    should_mark_current_frame_dirty_ = true;
    return false;
  }
  return true;
}

void PipewireCaptureStream::OnCursorPositionChanged(int capture_session_token) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (capture_session_token != capture_session_token_) {
    return;
  }
  cursor_observers_.Notify(&CursorObserver::OnCursorPositionChanged, this);
}

void PipewireCaptureStream::OnCursorShapeChanged(int capture_session_token) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (capture_session_token != capture_session_token_) {
    return;
  }
  cursor_observers_.Notify(&CursorObserver::OnCursorShapeChanged, this);
}

void PipewireCaptureStream::OnStreamFormatChanged(
    int capture_session_token,
    const webrtc::DesktopSize& size,
    std::optional<std::uint32_t> max_frame_rate) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!video_capture_started_ ||
      capture_session_token != capture_session_token_ ||
      !bounce_resolution_.has_value()) {
    return;
  }
  if (size.equals(*bounce_resolution_)) {
    bounce_format_observed_ = true;
    if (!max_frame_rate.has_value() || *max_frame_rate == max_frame_rate_) {
      if (pending_resolution_restore_) {
        RestoreResolutionAfterFrameRateChange(/*bounce_confirmed=*/true);
      } else if (!resolution_.is_empty()) {
        // Fallback already sent the restore request before PipeWire's bounce
        // format confirmation arrived; Mutter did negotiate
        // `bounce_resolution_` at `max_frame_rate_`, so the restore transitions
        // the compositor mode to `(resolution_, max_frame_rate_)`.
        compositor_mode_ = CompositorMode{resolution_, max_frame_rate_};
      }
    }
  } else if (!pending_resolution_restore_ && bounce_format_observed_ &&
             !resolution_.is_empty() && size.equals(resolution_)) {
    // PipeWire confirmed the restored target format after observing the bounce
    // format. Keep `bounce_resolution_` armed until the first non-bounce frame
    // arrives so `SharedScreenCastStream::CaptureFrame()` cannot serve a stale
    // cached bounce frame in the meantime. Requiring `bounce_format_observed_`
    // avoids setting `restored_format_observed_` on a stale pre-bounce target
    // format before PipeWire processes the bounce (if PipeWire coalesces the
    // bounce away, keeping `bounce_resolution_` set is safe because
    // `resolution_` never equals `*bounce_resolution_` — `SetResolution()`
    // clears it on match).
    restored_format_observed_ = true;
  }
}

}  // namespace remoting
