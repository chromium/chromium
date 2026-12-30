// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GPU_IPC_SERVICE_IMAGE_TRANSPORT_SURFACE_OVERLAY_MAC_H_
#define GPU_IPC_SERVICE_IMAGE_TRANSPORT_SURFACE_OVERLAY_MAC_H_

#include <vector>

#include "base/memory/weak_ptr.h"
#include "gpu/ipc/service/command_buffer_stub.h"
#include "gpu/ipc/service/image_transport_surface.h"
#include "ui/gfx/ca_layer_result.h"
#include "ui/gfx/presentation_feedback.h"
#include "ui/gl/gl_bindings.h"
#include "ui/gl/gl_surface.h"
#include "ui/gl/presenter.h"

// Put ui/display/mac/display_link_mac.h after ui/gl/gl_xxx.h. There is a
// conflict between macOS sdk gltypes.h and third_party/mesa_headers/GL/glext.h.
#if BUILDFLAG(IS_MAC)
#include "base/timer/timer.h"
#include "ui/display/mac/display_link_mac.h"
#include "ui/display/types/display_constants.h"
#endif

#if BUILDFLAG(IS_IOS) && !BUILDFLAG(IS_IOS_TVOS)
#include <BrowserEngineKit/BrowserEngineKit.h>
#endif

@class CAContext;
@class CALayer;

namespace ui {
class CALayerTreeCoordinator;
struct CARendererLayerParams;
}  // namespace ui

namespace gpu {

class ImageTransportSurfaceOverlayMacEGL : public gl::Presenter {
 public:
  ImageTransportSurfaceOverlayMacEGL(
      scoped_refptr<SharedContextState> context_state,
      SurfaceHandle surface_handle);

  // For testing
  ImageTransportSurfaceOverlayMacEGL(
      std::unique_ptr<ui::CALayerTreeCoordinator> ca_layer_tree_coordinator
#if BUILDFLAG(IS_MAC)
      ,
      std::unique_ptr<ui::VSyncCallbackMac> vsync_callback_mac
#endif
  );

  // Presenter implementation
  bool Resize(const gfx::Size& size,
              float scale_factor,
              const gfx::ColorSpace& color_space,
              bool has_alpha) override;

  void Present(SwapCompletionCallback completion_callback,
               PresentationCallback presentation_callback,
               gfx::FrameData data) override;

  bool ScheduleCALayer(
      const ui::CARendererLayerParams& params,
      std::vector<gfx::MTLSharedEventFence> backpressure_fences) override;

  void SetMaxPendingSwaps(int max_pending_swaps) override;

#if BUILDFLAG(IS_MAC)
  // gl::Presenter
  void SetVSyncDisplayID(int64_t display_id, bool force_update) override;
  void UpdateVSyncSubsamplingFactor(int vsync_subsampling_factor) override;

  void OnVSyncPresentation(ui::VSyncParamsMac params);

  int vsync_subsampling_factor_for_testing() const {
    return vsync_subsampling_factor_;
  }
  void EnableDelayedCommitForTesting() {
    supports_delayed_commit_ = true;
    supports_vsync_aligned_scrolling_ = false;
  }
#endif

 private:
  ~ImageTransportSurfaceOverlayMacEGL() override;

  gfx::SwapResult SwapBuffersInternal(
      gl::GLSurface::SwapCompletionCallback completion_callback,
      gl::GLSurface::PresentationCallback presentation_callback);

  void CommitPresentedFrameToCA();

  std::unique_ptr<ui::CALayerTreeCoordinator> ca_layer_tree_coordinator_;

#if BUILDFLAG(IS_MAC)
  // Commits the oldest pending frame to CoreAnimation when delayed commit is
  // disabled. When `supports_delayed_commit_` is true, drains pending frames
  // until the queue is empty or a commit falls within the post-VSync latch
  // window, scheduling `delayed_commit_timer_` to resume past the window.
  void CommitOrDelayPresentedFrameToCA();

  // The expected display time from the active DisplayLink for the frame being
  // committed.
  base::TimeTicks GetDisplaytime(base::TimeTicks latch_time) const;

  // CGDirectDisplayID of the current monitor used for Creating CVDisplayLink.
  int64_t display_id_ = display::kInvalidDisplayId;
  scoped_refptr<ui::DisplayLinkMac> display_link_mac_;
  std::unique_ptr<ui::VSyncCallbackMac> vsync_callback_mac_;

  // This is the number of vsync_callbacks running without populating CaLayer
  // parameters, used for detecting consecutive frames.
  int vsync_callback_mac_keep_alive_counter_ = 0;

  // Ensure vsync_callback_mac_ is still alive in the case of frame rate
  // throttling such as 30 fps video playback.
  // With a reduced frame rate from 60 fps to 30 fps, we skip every other
  // VSyncCallback. To prevent VSyncCallback from being turned on and off, this
  // keep_alive_counter is added.
  constexpr static int kMaxKeepAliveCounter = 16;

  // Timing parameters from the active DisplayLink callback.
  base::TimeTicks current_display_time_;
  base::TimeTicks next_display_time_;
  base::TimeTicks vsync_callback_time_;
  base::TimeDelta frame_interval_;

  // Timestamp recorded after the most recent CommitPresentedFrameToCA().
  base::TimeTicks last_commit_time_;

  // True when delayed commit is enabled for CADisplayLink.
  bool supports_delayed_commit_ = false;

  // Schedules a deferred CommitOrDelayPresentedFrameToCA() past the
  // post-VSync latch window.
  base::DeadlineTimer delayed_commit_timer_;

  // True when `frame_interval_` is below `kMinFrameIntervalForDelayedCommit`.
  bool frame_interval_too_short_for_delayed_commit_ = false;

  // True when scrolling frames wait for the next VSync callback before
  // committing (used with CVDisplayLink; disabled for CADisplayLink).
  bool supports_vsync_aligned_scrolling_ = false;

  // VSync subsampling factor from ExternalBeginFrameSourceMac (1 for full
  // display refresh rate, N > 1 for one BeginFrame every N VSyncs).
  int vsync_subsampling_factor_ = 1;
#endif

#if BUILDFLAG(IS_IOS) && !BUILDFLAG(IS_IOS_TVOS)
  BELayerHierarchy* __strong layer_hierarchy_;
#endif

  int cap_max_pending_swaps_ = 1;

  base::WeakPtrFactory<ImageTransportSurfaceOverlayMacEGL> weak_ptr_factory_;
};

}  // namespace gpu

#endif  // GPU_IPC_SERVICE_IMAGE_TRANSPORT_SURFACE_OVERLAY_MAC_H_
