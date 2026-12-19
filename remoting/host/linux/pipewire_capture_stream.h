// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_HOST_LINUX_PIPEWIRE_CAPTURE_STREAM_H_
#define REMOTING_HOST_LINUX_PIPEWIRE_CAPTURE_STREAM_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/sequence_checker.h"
#include "base/synchronization/lock.h"
#include "base/task/sequenced_task_runner.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "remoting/host/linux/capture_stream.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_capture_types.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_capturer.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_frame.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"
#include "third_party/webrtc/modules/desktop_capture/linux/wayland/shared_screencast_stream.h"
#include "third_party/webrtc/modules/desktop_capture/mouse_cursor.h"
#include "third_party/webrtc/modules/portal/pipewire_utils.h"

namespace remoting {

// Wraps a PipeWire capture stream representing a logical monitor, such as may
// be provided by the GNOME, Portal, and similar remote desktop APIs.
class PipewireCaptureStream : public CaptureStream {
 public:
  // Thin virtual seam around `webrtc::SharedScreenCastStream` so unit tests can
  // exercise PipewireCaptureStream without a live PipeWire daemon.
  class ScreenCastStream {
   public:
    ScreenCastStream(const ScreenCastStream&) = delete;
    ScreenCastStream& operator=(const ScreenCastStream&) = delete;
    virtual ~ScreenCastStream();

    // Starts the underlying PipeWire stream. `callback` must be non-null and
    // outlive active capture (until `StopScreenCastStream()` or destruction).
    virtual bool StartScreenCastStream(
        uint32_t stream_node_id,
        int fd,
        uint32_t width,
        uint32_t height,
        bool is_cursor_embedded,
        webrtc::DesktopCapturer::Callback* callback) = 0;
    virtual void StopScreenCastStream() = 0;
    virtual void UpdateScreenCastStreamResolution(uint32_t width,
                                                  uint32_t height) = 0;
    virtual void UpdateScreenCastStreamFrameRate(uint32_t frame_rate) = 0;
    virtual void SetUseDamageRegion(bool use_damage_region) = 0;
    // Retains `observer` for subsequent cursor/format notifications until
    // replaced or cleared; pass `nullptr` to clear during teardown.
    virtual void SetObserver(
        webrtc::SharedScreenCastStream::Observer* observer) = 0;
    virtual void SetSharedMemoryFactory(
        std::unique_ptr<webrtc::SharedMemoryFactory> shared_memory_factory) = 0;
    virtual std::unique_ptr<webrtc::DesktopFrame> CaptureFrame() = 0;
    virtual std::unique_ptr<webrtc::MouseCursor> CaptureCursor() = 0;
    virtual std::optional<webrtc::DesktopVector> CaptureCursorPosition() = 0;

   protected:
    ScreenCastStream();
  };

  // Controls how dynamic frame-rate updates are applied to the PipeWire stream.
  enum class FrameRateUpdateMode {
    // Forward frame-rate updates directly to PipeWire.
    kInPlace,
    // Briefly adjust the stream width by 2px so GNOME Mutter recreates the
    // virtual monitor CRTC mode with the updated refresh rate.
    kResolutionBounce,
  };

  // Invoked immediately before PipeWire frame-rate renegotiation so the desktop
  // resizer can snapshot scale and layout before GNOME Mutter switches modes.
  // `expected_resolution` is set to the target resolution whenever capture
  // restarts with a changed frame rate or performs a temporary resolution
  // bounce; it is nullopt for active in-place updates.
  using FrameRateChangeCallback = base::RepeatingCallback<void(
      webrtc::ScreenId screen_id,
      std::optional<webrtc::DesktopSize> expected_resolution)>;

  // Inherit overloads from the base class.
  using CaptureStream::SetPipeWireStream;

  static std::unique_ptr<PipewireCaptureStream> CreateForTesting(
      std::unique_ptr<ScreenCastStream> stream,
      FrameRateUpdateMode frame_rate_update_mode =
          FrameRateUpdateMode::kInPlace,
      FrameRateChangeCallback on_frame_rate_change = base::NullCallback());

  explicit PipewireCaptureStream(
      FrameRateUpdateMode frame_rate_update_mode =
          FrameRateUpdateMode::kInPlace,
      FrameRateChangeCallback on_frame_rate_change = base::NullCallback());
  PipewireCaptureStream(const PipewireCaptureStream&) = delete;
  PipewireCaptureStream& operator=(const PipewireCaptureStream&) = delete;
  ~PipewireCaptureStream() override;

  // CaptureStream implementation:
  void SetPipeWireStream(std::uint32_t pipewire_node,
                         const webrtc::DesktopSize& initial_resolution,
                         std::string_view mapping_id,
                         int pipewire_fd) override;
  void StartVideoCapture() override;
  void StopVideoCapture() override;
  void SetCallback(
      base::WeakPtr<webrtc::DesktopCapturer::Callback> callback) override;
  void SetUseDamageRegion(bool use_damage_region) override;
  void SetResolution(const webrtc::DesktopSize& new_resolution) override;
  void SetMaxFrameRate(std::uint32_t frame_rate) override;
  void SetSharedMemoryFactory(std::unique_ptr<webrtc::SharedMemoryFactory>
                                  shared_memory_factory) override;
  std::unique_ptr<webrtc::MouseCursor> CaptureCursor() override;
  std::optional<webrtc::DesktopVector> CaptureCursorPosition() override;
  CursorObserver::Subscription AddCursorObserver(
      CursorObserver* observer) override;
  std::string_view mapping_id() const override;

  const webrtc::DesktopSize& resolution() const override;

  void set_screen_id(webrtc::ScreenId screen_id) override;

  webrtc::ScreenId screen_id() const override;

  // Obtains a weak pointer to this.
  base::WeakPtr<CaptureStream> GetWeakPtr() override;

 private:
  class CallbackProxy;

  struct CompositorMode {
    webrtc::DesktopSize resolution;
    std::uint32_t frame_rate = 0;
  };

  // Matches `webrtc::SharedScreenCastStream`'s initial 60 FPS default.
  static constexpr std::uint32_t kDefaultFrameRate = 60;

  PipewireCaptureStream(FrameRateUpdateMode frame_rate_update_mode,
                        std::unique_ptr<ScreenCastStream> stream,
                        FrameRateChangeCallback on_frame_rate_change);
  // Recaptures (i.e. invokes `callback_` again with) the latest available frame
  // in the current call stack, with the entire frame marked as dirty, if video
  // capture is started, `callback_` is set, and no frame is currently being
  // captured. If video capture is started and capturing is in progress, a flag
  // will be set to mark the next captured frame as dirty. No-op while video
  // capture is stopped or `callback_` is null.
  // This is useful to supply the first frame when `callback_` is set, or when
  // the `use_damage_region` flag has changed.
  // Note: Do not access class members after this method is called, since `this`
  // may potentially be deleted at that point.
  void RecaptureLatestFrameAsDirty();
  void RemoveCursorObserver(CursorObserver* observer);
  void OnIdleFrameTimer();
  bool ShouldBounceResolutionForFrameRate() const;
  void NotifyFrameRateChange(
      std::optional<webrtc::DesktopSize> expected_resolution);
  void BeginResolutionBounce();
  void CancelResolutionBounce(bool clear_bounce_resolution = true);
  void StartResolutionRestoreTimer();
  void RestoreResolutionAfterFrameRateChange(bool bounce_confirmed);
  // Returns true if `frame` matches `bounce_resolution_` and should be dropped.
  // If bounce-sized frames continue past the post-restore deadline, logs,
  // clears the bounce filter (and zeroes `compositor_mode_->frame_rate` if the
  // restored format was not confirmed, preserving `compositor_mode_`
  // resolution), marks the current frame dirty, and returns false so video
  // resumes.
  bool ShouldDropBounceFrame(const webrtc::DesktopFrame& frame);

  // Called by the callback proxy.
  void OnFrameCaptureStart(int capture_session_token,
                           int callback_session_token);
  void OnCaptureResult(int capture_session_token,
                       int callback_session_token,
                       webrtc::DesktopCapturer::Result result,
                       std::unique_ptr<webrtc::DesktopFrame> frame);
  void OnCursorPositionChanged(int capture_session_token);
  void OnCursorShapeChanged(int capture_session_token);
  void OnStreamFormatChanged(int capture_session_token,
                             const webrtc::DesktopSize& size,
                             std::optional<std::uint32_t> max_frame_rate);

  const FrameRateUpdateMode frame_rate_update_mode_;
  FrameRateChangeCallback on_frame_rate_change_
      GUARDED_BY_CONTEXT(sequence_checker_);

  int pipewire_fd_ GUARDED_BY_CONTEXT(sequence_checker_) =
      webrtc::kInvalidPipeWireFd;
  std::uint32_t pipewire_node_ GUARDED_BY_CONTEXT(sequence_checker_) = 0;

  webrtc::DesktopSize resolution_ GUARDED_BY_CONTEXT(sequence_checker_);
  std::uint32_t max_frame_rate_ GUARDED_BY_CONTEXT(sequence_checker_) =
      kDefaultFrameRate;
  // Workaround state for forcing GNOME Mutter to apply dynamic maxFramerate
  // changes on virtual monitors via a temporary resolution bounce.
  std::optional<CompositorMode> compositor_mode_
      GUARDED_BY_CONTEXT(sequence_checker_);
  std::optional<webrtc::DesktopSize> bounce_resolution_
      GUARDED_BY_CONTEXT(sequence_checker_);
  bool bounce_format_observed_ GUARDED_BY_CONTEXT(sequence_checker_) = false;
  // Set once PipeWire confirms the restored target format; cleared on the first
  // subsequent non-bounce frame so cached bounce frames cannot leak beforehand.
  bool restored_format_observed_ GUARDED_BY_CONTEXT(sequence_checker_) = false;
  bool pending_resolution_restore_ GUARDED_BY_CONTEXT(sequence_checker_) =
      false;
  // Timestamp when target resolution restore (or mid-bounce resize) was
  // requested; null when no post-restore recovery deadline is armed, and
  // ignored while `pending_resolution_restore_` is true.
  base::TimeTicks bounce_restore_requested_time_
      GUARDED_BY_CONTEXT(sequence_checker_);
  base::OneShotTimer resolution_restore_timer_
      GUARDED_BY_CONTEXT(sequence_checker_);
  bool video_capture_started_ GUARDED_BY_CONTEXT(sequence_checker_) = false;

  // Emits periodic empty frames when no frames are received from PipeWire (e.g.
  // on a static desktop).
  //
  // Why this is done in the capturer instead of the encoder-wrapper:
  // Synthesizing keep-alive frames downstream in the video encoder wrapper
  // bypasses WebRTC's input pipeline. When the desktop is static, WebRTC's
  // pending key-frame requests (PLIs) are never passed to the encoder, causing
  // the client decoder to fail to recover if a key frame was lost or dropped.
  // Pushing idle frames through the capturer ensures they flow through WebRTC's
  // normal pipeline so pending key-frame requests are properly consumed and
  // encoded as key frames.
  //
  // Why we do not use WebRTC's ZeroHertz mode (allow_zero_hertz_video):
  // WebRTC's ZeroHertzAdapterMode buffers and delays every captured frame by 1
  // frame interval (1/max_fps, ~16-33 ms), to pace frames evenly at max_fps.
  // Emitting periodic idle frames directly from the capturer preserves 0 ms
  // passthrough latency on all active frames.
  base::RetainingOneShotTimer idle_frame_timer_
      GUARDED_BY_CONTEXT(sequence_checker_);

  // Tracks the current active video capture session. Incremented on capture
  // start, stop, and start failure so stale, in-flight callbacks already
  // posted to the `callback_sequence_` task runner are discarded when a stream
  // stops, fails to start, or restarts (e.g. after resizing or memory factory
  // reconfiguration).
  int capture_session_token_ GUARDED_BY_CONTEXT(sequence_checker_) = 0;

  // Tracks the active frame callback attachment. Incremented on every
  // SetCallback() call so stale, in-flight frame callbacks already posted to
  // `callback_sequence_` are discarded across callback detach/reattach cycles
  // without invalidating stream-level observer notifications.
  int callback_session_token_ GUARDED_BY_CONTEXT(sequence_checker_) = 0;

  std::string mapping_id_ GUARDED_BY_CONTEXT(sequence_checker_);
  webrtc::ScreenId screen_id_ GUARDED_BY_CONTEXT(sequence_checker_) = -1;
  base::WeakPtr<webrtc::DesktopCapturer::Callback> callback_
      GUARDED_BY_CONTEXT(sequence_checker_);
  std::unique_ptr<CallbackProxy> callback_proxy_
      GUARDED_BY_CONTEXT(sequence_checker_);
  std::unique_ptr<ScreenCastStream> stream_
      GUARDED_BY_CONTEXT(sequence_checker_);
  base::ObserverList<CaptureStream::CursorObserver> cursor_observers_
      GUARDED_BY_CONTEXT(sequence_checker_);
  bool is_capturing_frame_ GUARDED_BY_CONTEXT(sequence_checker_) = false;
  bool should_mark_current_frame_dirty_ GUARDED_BY_CONTEXT(sequence_checker_) =
      false;

  SEQUENCE_CHECKER(sequence_checker_);

  base::WeakPtrFactory<PipewireCaptureStream> weak_ptr_factory_{this};
};

}  // namespace remoting

#endif  // REMOTING_HOST_LINUX_PIPEWIRE_CAPTURE_STREAM_H_
