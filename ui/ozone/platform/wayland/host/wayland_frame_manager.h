// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_OZONE_PLATFORM_WAYLAND_HOST_WAYLAND_FRAME_MANAGER_H_
#define UI_OZONE_PLATFORM_WAYLAND_HOST_WAYLAND_FRAME_MANAGER_H_

#include <cstdint>
#include <memory>
#include <vector>

#include "base/containers/circular_deque.h"
#include "base/containers/flat_map.h"
#include "base/files/scoped_file.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "ui/gfx/frame_data.h"
#include "ui/gfx/gpu_fence_handle.h"
#include "ui/gfx/presentation_feedback.h"
#include "ui/ozone/platform/wayland/common/wayland_object.h"
#include "ui/ozone/platform/wayland/common/wayland_overlay_config.h"
#include "ui/ozone/platform/wayland/common/wayland_presentation_info.h"

namespace ui {

class BeginFrameSourceWayland;
class WaylandBufferHandle;
class WaylandConnection;
class WaylandWindow;
class WaylandSurface;
class WaylandSubsurface;

// Representation of a graphical frame update (DrawingFrame), stores the
// configuration information required to present this frame across Wayland. It
// also has information about when/whether resources of the frame has been
// presented and released.
struct WaylandFrame {
 public:
  // A frame originated from gpu process, and hence, requires acknowledgements.
  WaylandFrame(uint32_t frame_id,
               const gfx::FrameData& data,
               WaylandSurface* root_surface,
               wl::WaylandOverlayConfig root_config,
               base::circular_deque<
                   std::pair<WaylandSubsurface*, wl::WaylandOverlayConfig>>
                   subsurfaces_to_overlays = {});

  // A frame that does not require acknowledgements.
  WaylandFrame(WaylandSurface* root_surface,
               wl::WaylandOverlayConfig root_config,
               base::circular_deque<
                   std::pair<WaylandSubsurface*, wl::WaylandOverlayConfig>>
                   subsurfaces_to_overlays = {});

  WaylandFrame() = delete;
  WaylandFrame(const WaylandFrame&) = delete;
  WaylandFrame& operator=(const WaylandFrame&) = delete;
  ~WaylandFrame();

 private:
  friend class WaylandFrameManager;
  friend class WaylandFrameManagerTest;

  uint32_t frame_id;
  raw_ptr<WaylandSurface> root_surface;
  wl::WaylandOverlayConfig root_config;
  base::circular_deque<std::pair<WaylandSubsurface*, wl::WaylandOverlayConfig>>
      subsurfaces_to_overlays;

  base::flat_map<WaylandSurface*, raw_ptr<WaylandBufferHandle>>
      submitted_buffers;

  // An indicator that there are buffers destrotyed before frame playback. This
  // frame should be skipped.
  bool buffer_lost = false;

  // Merged release fence fd. This is taken as the union of all release fences
  // for this frame.
  base::ScopedFD merged_release_fence_fd;
  // Whether this frame has had OnSubmission sent for it.
  bool submission_acked;
  // Whether OnSubmission for this frame should be sent with
  // SWAP_NAK_RECREATE_BUFFERS. This is used if there was a failure in
  // submitting this frame which shouldn't result in a GPU process restart.
  bool swap_result_recreate_buffers = false;

  // The wayland object identifying this feedback.
  wl::Object<struct wp_presentation_feedback> pending_feedback;
  // The actual presentation feedback. May be missing if the callback from the
  // Wayland server has not arrived yet.
  std::optional<gfx::PresentationFeedback> feedback = std::nullopt;
  // Whether this frame has had OnPresentation sent for it.
  bool presentation_acked;

  // The sequence ID for this frame. This is used to know when the proper
  // buffers associated with a configure arrive.
  [[maybe_unused]] int64_t seq = -1;

  // Trace ID for tracking submission of the current frame.
  int64_t trace_id = -1;
};

// This is the frame update manager that configures graphical window/surface
// state and submits buffer swaps to a window. Meanwhile it keeps track of the
// pending/submitted swaps in order to send the acknowledgements back to gpu
// process.
class WaylandFrameManager {
 public:
  WaylandFrameManager(WaylandWindow* window, WaylandConnection* connection);
  WaylandFrameManager(const WaylandFrameManager&) = delete;
  WaylandFrameManager& operator=(const WaylandFrameManager&) = delete;
  ~WaylandFrameManager();

  // WaylandWindow::CommitOverlays() calls this to put a pending frame in,
  // without making any actual Wayland protocol requests to the compositor that
  // will change the visual properties of the window.
  // A pending frame will be played back in PlayBackFrame() if the requirements
  // for submitting it are met.
  void RecordFrame(std::unique_ptr<WaylandFrame> frame);

  // Verifies if the first pending_frame can be played back. Requirements are:
  //   1) Previous frame's wl_frame_callback must be ack'ed;
  //   2) Window has been configured (unless acking swaps without commit);
  //   3) All required wl_buffers are ready.
  // Does the playback if all requirements are met.
  void MaybeProcessPendingFrame();

  // Clears the state of the |frame_manager_| when the GPU channel is destroyed.
  void ClearStates();

  // Similar to ClearStates(), but does not clear submitted frames.
  void Hide();

  void SetVideoCapture();
  void ReleaseVideoCapture();

  void OnWindowSuspensionChanged();

  bool is_frame_callback_occluded() const { return frame_callback_occluded_; }

  void FrameCallbackTimeout();

  static base::TimeDelta GetPresentationFlushTimerDurationForTesting();
  static base::TimeDelta GetFrameCallbackOcclusionTimeoutForTesting();

  // Whether a frame is waiting to be committed, typically for the previous
  // frame's wl_frame_callback.
  bool HasFrameWaitingToCommit() const;

  // Root surface identifier, used for tracing in the begin frame source.
  uint32_t GetRootSurfaceId() const;

 private:
  friend class WaylandFrameManagerTest;
  friend class BeginFrameSourceWaylandTest;

  void CreateBeginFrameSource();

  void PlayBackFrame(std::unique_ptr<WaylandFrame> frame);
  void DiscardFrame(std::unique_ptr<WaylandFrame> frame);

  void OnVideoCaptureUpdate();

  // Returns whether ACKs for swaps should be sent immediately instead of
  // sending frames to wayland. This is true when the window is SUSPENDED during
  // video capture, when a visible window is SUSPENDED with
  // --disable-backgrounding-occluded-windows, or when a hidden window has no
  // shell role (so no configure event can arrive), to ensure rendering
  // continues when compositors throttle occluded windows or the surface can
  // never commit.
  bool ShouldAckSwapWithoutCommit() const;

  // Updates `should_ack_swap_without_commit_` from
  // ShouldAckSwapWithoutCommit(), updates the begin frame source, and
  // reprocesses frames on a false -> true transition.
  void EvaluateShouldAckSwapWithoutCommit();

  // Checks if frames should be sent without setting frame callbacks. This is
  // done when frame callbacks freeze during video capture or with
  // --disable-backgrounding-occluded-windows as a fallback in case the
  // compositor stops sending frame callbacks and doesn't support SUSPENDED
  // state yet or SUSPENDED state is sent after a delay [1].
  // [1] https://gitlab.gnome.org/GNOME/mutter/-/issues/3663
  void EvaluateShouldSkipFrameCallbacks();

  // Returns whether presentation feedback should be synthesized while frame
  // callbacks are frozen under --disable-backgrounding-occluded-windows.
  // Surfaces that never receive xdg_toplevel::suspended (e.g. wl_subsurface
  // bubbles, xdg_popups, or windows on xdg_wm_base < v6) otherwise stall
  // wp_presentation_feedback indefinitely while occluded.
  bool ShouldFakePresentationOnFrameCallbackFreeze() const;

  // Configures |surface| but does not commit wl_surface states yet.
  // Returns whether or not changes require a commit to the wl_surface, or
  // std::nullopt if there was a failure in configuring the surface.
  std::optional<bool> ApplySurfaceConfigure(WaylandFrame* frame,
                                            WaylandSurface* surface,
                                            wl::WaylandOverlayConfig& config,
                                            bool needs_opaque_region);

  void MaybeProcessSubmittedFrames();
  void SetFakeFeedback(WaylandFrame* frame, base::TimeDelta interval);
  void ProcessOldSubmittedFrame(WaylandFrame* frame);

  // Returns the refresh interval of the window's wl_output mode, or zero if
  // unknown. Used when wp_presentation is unavailable or reports no refresh
  // interval (e.g. with variable refresh rate).
  base::TimeDelta GetOutputRefreshInterval() const;

  // Gets presentation feedback information ready to be sent for submitted
  // frames. Also updates `presentation_acked` of corresponding frames to true.
  std::vector<wl::WaylandPresentationInfo> GetReadyPresentations();
  bool HaveReadyPresentations() const;

  // Clears submitted frames that are fully released and have already sent
  // presentation feedback info.
  void ClearProcessedSubmittedFrames();

  // TODO(crbug.com/422765424): These 2 functions can be merged into one.
  void OnExplicitBufferRelease(WaylandSurface* surface,
                               wl_buffer* wl_buffer,
                               base::ScopedFD fence);
  void OnWlBufferRelease(WaylandSurface* surface,
                         wl_buffer* wl_buffer,
                         bool is_destruct);

  // wl_callback_listener callbacks:
  static void OnFrameDone(void* data, wl_callback* callback, uint32_t time);

  void HandleFrameCallback(wl_callback* callback);
  // Drops the in-flight frame callback and clears the occlusion state.
  void ResetFrameCallback();
  bool UseFrameCallbackOcclusionFallback() const;
  void FrameCallbackOcclusionTimeout();
  void SetFrameCallbackOccluded(bool occluded);

  // wp_presentation_feedback_listener callbacks:
  static void OnSyncOutput(
      void* data,
      struct wp_presentation_feedback* presentation_feedback,
      wl_output* output);
  static void OnPresented(
      void* data,
      struct wp_presentation_feedback* presentation_feedback,
      uint32_t tv_sec_hi,
      uint32_t tv_sec_lo,
      uint32_t tv_nsec,
      uint32_t refresh,
      uint32_t seq_hi,
      uint32_t seq_lo,
      uint32_t flags);
  static void OnDiscarded(
      void* data,
      struct wp_presentation_feedback* presentation_feedback);

  void HandlePresentationFeedback(
      struct wp_presentation_feedback* presentation_feedback,
      const gfx::PresentationFeedback& feedback,
      bool discarded = false);

  // Verifies the number of submitted frames and discards pending presentation
  // feedbacks if the number is too big.
  void VerifyNumberOfSubmittedFrames();

  // Verifies wl_buffers for the given |frame| exist. If they do not yet exist,
  // a callback to |MaybeProcessPendingFrame| is set and false is returned.
  // If the frame contains a buffer id for an invalid WaylandBufferHandle, the
  // |frame::buffer_lost| is set and false is returned. That means that the
  // frame must not be used for the further submission.
  bool EnsureWlBuffersExist(WaylandFrame& frame);

  // Verifies the image descriptions (color space and HDR metadata) of the
  // given |frame|'s surfaces exist, so they are set in the same commit as the
  // buffers. Otherwise, starts creating them, arranges for
  // |MaybeProcessPendingFrame| to be called once they are created and returns
  // true.
  bool EnsureImageDescriptionsExist(WaylandFrame& frame);

  // Immediately clears submitted_buffers in the 1st in-flight submitted_frame.
  // This unblocks the pipeline.
  // TODO(crbug.com/40237160): Remove related workaround once CrOS side fix
  // stablizes.
  void FreezeTimeout();

  void UpdatePresentationFlushTimer();
  void OnPresentationFlushTimerFired();

  const raw_ptr<WaylandWindow> window_;

  // When RecordFrame() is called, a Frame is pushed to |pending_frames_|. See
  // RecordFrame().
  base::circular_deque<std::unique_ptr<WaylandFrame>> pending_frames_;

  // After PlayBackFrame() is called, a Frame is pushed to |submitted_frames_|.
  // See MaybeProcessPendingFrame().
  base::circular_deque<std::unique_ptr<WaylandFrame>> submitted_frames_;

  // Non-owned pointer to the main connection.
  const raw_ptr<WaylandConnection> connection_;

  // Set when invalid frame data is sent and the gpu process must be terminated.
  std::string fatal_error_message_;

  base::OneShotTimer presentation_flush_timer_;

  // Pending Wayland callback triggered once the compositor is ready for a new
  // drawing operation. At most one callback is kept in flight across frames so
  // skipping frame callbacks on an occluded captured window does not accumulate
  // unbounded callbacks in the compositor.
  wl::Object<wl_callback> wl_frame_callback_;
  uint32_t frame_callback_surface_id_ = 0;
  uint32_t frame_callback_frame_id_ = 0;

  // Two-stage timeout for `wl_frame_callback_`: first fires
  // FrameCallbackTimeout() after 50 ms for tab-capture freeze detection, then
  // re-arms for the remaining time to kFrameCallbackOcclusionTimeout when
  // xdg_wm_base < v6.
  base::OneShotTimer frame_callback_timer_;
  // True once the in-flight frame callback went unanswered for
  // kFrameCallbackOcclusionTimeout. Cleared with the callback.
  bool frame_callback_occluded_ = false;

  int video_capture_count_ = 0;

  // Indicates that a graphics freeze was detected from the compositor no longer
  // sending frame callbacks, which is the case in mutter before before it sends
  // the suspended state. If this occurs during tab capture, the captured
  // content would look frozen until the suspended state is received.
  // This is set when that is detected and a fallback rendering can be used
  // during tab capture without relying on frame callbacks. See
  // |should_skip_frame_callbacks_| below.
  bool frame_callback_freeze_detected_ = false;

  // Indicates if fallback rendering should be used by not relying on frame
  // callbacks to drive playback when |frame_callback_freeze_detected_| is true
  // and |video_capture_count_| is more than 0. A single pending frame callback
  // is kept in flight to get notified once the compositor starts sending frame
  // callbacks again so that they can be used for playback again.
  bool should_skip_frame_callbacks_ = false;

  // Indicates if rendering should continue in the background without sending
  // surface commits to wayland. This is used to ensure video capture works when
  // the window is suspended or hidden (unmapped) and can simply bypass wayland
  // in this case. For occluded visible windows, this optimized rendering path
  // can only be used after we are notified of suspended state which may be sent
  // a few seconds after the window gets occluded, as is the case in mutter.
  bool should_ack_swap_without_commit_ = false;

  std::unique_ptr<BeginFrameSourceWayland> begin_frame_source_;

  base::WeakPtrFactory<WaylandFrameManager> weak_factory_;
};

}  // namespace ui

#endif  // UI_OZONE_PLATFORM_WAYLAND_HOST_WAYLAND_FRAME_MANAGER_H_
