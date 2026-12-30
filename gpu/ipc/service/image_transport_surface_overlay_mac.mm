// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/ipc/service/image_transport_surface_overlay_mac.h"

#include <dawn/native/MetalBackend.h>
#include <dawn/webgpu_cpp.h>

#include <algorithm>
#include <memory>
#include <sstream>
#include <utility>
#include <variant>

#include "base/check_op.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/histogram_macros.h"
#include "base/rand_util.h"
#include "base/time/time.h"
#include "base/trace_event/trace_event.h"
#include "components/viz/common/features.h"
#include "gpu/command_buffer/common/swap_buffers_complete_params.h"
#include "gpu/config/gpu_finch_features.h"
#include "gpu/ipc/service/gpu_channel_manager.h"
#include "gpu/ipc/service/gpu_channel_manager_delegate.h"
#include "ui/accelerated_widget_mac/ca_layer_tree_coordinator.h"
#include "ui/accelerated_widget_mac/ca_renderer_layer_tree.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/gpu_fence.h"
#include "ui/gfx/overlay_plane_data.h"
#include "ui/gfx/switches.h"
#include "ui/gl/ca_renderer_layer_params.h"

#if BUILDFLAG(IS_MAC)
#include "base/location.h"
#include "base/task/delay_policy.h"
#include "base/timer/timer.h"
#endif

#if BUILDFLAG(IS_IOS) && !BUILDFLAG(IS_IOS_TVOS)
#include "gpu/ipc/common/ios/be_layer_hierarchy_transport.h"
#endif

#if BUILDFLAG(SKIA_USE_DAWN)
#include "gpu/command_buffer/service/dawn_context_provider.h"
#endif

// From ANGLE's EGL/eglext_angle.h. This should be included instead of being
// redefined here.
#ifndef EGL_ANGLE_device_metal
#define EGL_ANGLE_device_metal 1
#define EGL_METAL_DEVICE_ANGLE 0x34A6
#endif /* EGL_ANGLE_device_metal */

namespace gpu {

namespace {
constexpr base::TimeDelta kHistogramMinTime = base::Microseconds(5);
constexpr base::TimeDelta kHistogramMaxTime = base::Milliseconds(16);
constexpr int kHistogramTimeBuckets = 50;

// Control use of AVFoundation to draw video content.
BASE_FEATURE(kAVFoundationOverlays,
             "avfoundation-overlays",
             base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_MAC)
// VSync-aligned scrolling presentation is only used with CVDisplayLink and
// disabled for CADisplayLink.
bool SupportsVSyncAlignedScrolling(bool supports_delayed_commit) {
  return !supports_delayed_commit &&
         base::FeatureList::IsEnabled(
             features::kVSyncAlignedPresentationForScrolling);
}

// Delays CoreAnimation commits within a short post-VSync window to avoid
// racing with CoreAnimation's presentation latch. This is only for
// CADisplayLink.
BASE_FEATURE(kCADisplayLinkDelayedCommit, base::FEATURE_ENABLED_BY_DEFAULT);

bool SupportsDelayedCommit(bool has_post_vsync_latch_window) {
  return has_post_vsync_latch_window &&
         base::FeatureList::IsEnabled(kCADisplayLinkDelayedCommit);
}

// Window after a VSync tick during which commits are delayed to avoid racing
// with CoreAnimation's presentation latch. Empirically chosen via local
// visual testing; keep it as small as possible so DisplayScheduler stays in
// BeginFrameDeadlineMode::kImmediate.
constexpr base::TimeDelta kPostVSyncLatchWindow = base::Milliseconds(2);

// Minimum frame interval required to delay commits. On shorter intervals,
// waiting past `kPostVSyncLatchWindow` can push a commit across the next
// VSync boundary and may not reduce judder.
// Reference intervals: 2.78 ms (360 Hz), 3.33 ms (300 Hz), 3.57 ms (280
// Hz), and 4.17 ms (240 Hz).
constexpr base::TimeDelta kMinFrameIntervalForDelayedCommit =
    base::Milliseconds(3);

// Record the delay from the system CVDisplayLink or CADisplaylink source to
// CrGpuMain OnVSyncPresentation().
void RecordVSyncCallbackDelay(base::TimeDelta delay) {
  UMA_HISTOGRAM_CUSTOM_MICROSECONDS_TIMES(
      "GPU.Presentation.VSyncCallbackDelay", delay,
      /*min=*/base::Microseconds(10),
      /*max=*/base::Milliseconds(33), /*bucket_count=*/50);
}
#endif  // BUILDFLAG(IS_MAC)

id<MTLDevice> GetMTLDevice(scoped_refptr<SharedContextState> context_state) {
#if BUILDFLAG(SKIA_USE_DAWN)
  if (context_state->IsGraphiteDawnMetal()) {
    CHECK(context_state->dawn_context_provider());
    return dawn::native::metal::GetMTLDevice(
        context_state->dawn_context_provider()->GetDevice().Get());
  }
#endif
  if (context_state->GrContextIsGL()) {
    EGLAttrib angle_device_attrib = 0;
    if (eglQueryDisplayAttribEXT(context_state->display()->GetDisplay(),
                                 EGL_DEVICE_EXT, &angle_device_attrib)) {
      EGLDeviceEXT angle_device =
          reinterpret_cast<EGLDeviceEXT>(angle_device_attrib);
      EGLAttrib metal_device_attrib = 0;
      if (eglQueryDeviceAttribEXT(angle_device, EGL_METAL_DEVICE_ANGLE,
                                  &metal_device_attrib)) {
        return (__bridge id)(void*)metal_device_attrib;
      }
    }
  }
  return nil;
}

void BufferPresented(base::WeakPtr<gpu::ImageTransportSurfaceOverlayMacEGL>
                         image_transfer_weak_ptr,
                     gl::GLSurface::PresentationCallback callback,
                     const gfx::PresentationFeedback& feedback) {
  if (!image_transfer_weak_ptr) {
    return;
  }

  DCHECK(!callback.is_null());
  std::move(callback).Run(feedback);
}

}  // namespace

ImageTransportSurfaceOverlayMacEGL::ImageTransportSurfaceOverlayMacEGL(
    scoped_refptr<SharedContextState> context_state,
    SurfaceHandle surface_handle)
    : weak_ptr_factory_(this) {
  static bool av_disabled_at_command_line =
      !base::FeatureList::IsEnabled(kAVFoundationOverlays);

  auto buffer_presented_callback =
      base::BindRepeating(&BufferPresented, weak_ptr_factory_.GetWeakPtr());

  auto gl_make_current_callback =
      base::BindRepeating(&SharedContextState::MakeCurrent, context_state,
                          /*surface=*/nullptr, /*needs_gl=*/true);

  ca_layer_tree_coordinator_ = std::make_unique<ui::CALayerTreeCoordinator>(
      !av_disabled_at_command_line, std::move(buffer_presented_callback),
      std::move(gl_make_current_callback), GetMTLDevice(context_state));

#if BUILDFLAG(IS_IOS) && !BUILDFLAG(IS_IOS_TVOS)
  // The BELayerHierarchy needs to be created on a thread that supports
  // libdispatch, so we proxy over to the main dispatch queue to do that.
  CALayer* root_ca_layer = ca_layer_tree_coordinator_->root_ca_layer();
  __block xpc_object_t ipc_representation;
  dispatch_sync(dispatch_get_main_queue(), ^{
    NSError* error = nullptr;
    layer_hierarchy_ = [BELayerHierarchy layerHierarchyWithError:&error];
    layer_hierarchy_.layer = root_ca_layer;
    ipc_representation = [layer_hierarchy_.handle createXPCRepresentation];
  });

  BELayerHierarchyTransport* transport =
      BELayerHierarchyTransport::GetInstance();
  CHECK(transport);
  transport->ForwardBELayerHierarchyToBrowser(surface_handle,
                                              ipc_representation);
#endif
}

// For testing
ImageTransportSurfaceOverlayMacEGL::ImageTransportSurfaceOverlayMacEGL(
    std::unique_ptr<ui::CALayerTreeCoordinator> ca_layer_tree_coordinator
#if BUILDFLAG(IS_MAC)
    ,
    std::unique_ptr<ui::VSyncCallbackMac> vsync_callback_mac
#endif
    )
    : ca_layer_tree_coordinator_(std::move(ca_layer_tree_coordinator)),
#if BUILDFLAG(IS_MAC)
      vsync_callback_mac_(std::move(vsync_callback_mac)),
      supports_vsync_aligned_scrolling_(
          SupportsVSyncAlignedScrolling(/*supports_delayed_commit=*/false)),
#endif
      weak_ptr_factory_(this) {
}

ImageTransportSurfaceOverlayMacEGL::~ImageTransportSurfaceOverlayMacEGL() {
  ca_layer_tree_coordinator_.reset();

#if BUILDFLAG(IS_IOS) && !BUILDFLAG(IS_IOS_TVOS)
  // Capture and retain the BELayerHierarchy in a local __block var before
  // dropping the member var ref. Do this before dispatch_async() to avoid a
  // dealloc race between the block and the member var releasing the last ref.
  __block BELayerHierarchy* layer_hierarchy =
      std::exchange(layer_hierarchy_, nil);
  dispatch_async(dispatch_get_main_queue(), ^{
    [layer_hierarchy invalidate];
    layer_hierarchy = nil;
  });
#endif
}

void ImageTransportSurfaceOverlayMacEGL::Present(
    SwapCompletionCallback completion_callback,
    PresentationCallback presentation_callback,
    gfx::FrameData data) {
  TRACE_EVENT0("gpu", "ImageTransportSurfaceOverlayMac::Present");
  ca_layer_tree_coordinator_->SetCALayerErrorCode(data.ca_layer_error_code);

  // Commit the first pending frame before adding one more in Present() if there
  // are more than supported .
  if (ca_layer_tree_coordinator_->NumPendingSwaps() >= cap_max_pending_swaps_) {
    TRACE_EVENT0("gpu", "Exceeds the max pending swaps. Commit now.");
    CommitPresentedFrameToCA();
  }

  // Set the display HDR headroom to be used for any tone mapping to be done
  // at the CoreAnimation level.
  ca_layer_tree_coordinator_->GetPendingCARendererLayerTree()
      ->SetDisplayHDRHeadroom(data.display_hdr_headroom);

  ca_layer_tree_coordinator_->Present(std::move(completion_callback),
                                      std::move(presentation_callback));

#if BUILDFLAG(IS_MAC)
  if (display_link_mac_ && !vsync_callback_mac_) {
    vsync_callback_mac_ =
        display_link_mac_->RegisterCallback(base::BindRepeating(
            &ImageTransportSurfaceOverlayMacEGL::OnVSyncPresentation,
            weak_ptr_factory_.GetWeakPtr()));
  }

  // Delay presentation until the next VSync when scrolling alignment is enabled
  // and either this frame handles interaction or a previous frame is already
  // queued (`NumPendingSwaps() > 1`, since `Present()` above just added the
  // current frame).
  const bool delay_presentation_until_next_vsync =
      supports_vsync_aligned_scrolling_ &&
      (data.is_handling_interaction ||
       ca_layer_tree_coordinator_->NumPendingSwaps() > 1);

  if (vsync_callback_mac_) {
    vsync_callback_mac_keep_alive_counter_ = kMaxKeepAliveCounter;
    if (delay_presentation_until_next_vsync) {
      // Delay CommitPresentedFrameToCA() until OnVSyncPresentation().
      return;
    }
  }

  CommitOrDelayPresentedFrameToCA();
#else
  CommitPresentedFrameToCA();
#endif
}

void ImageTransportSurfaceOverlayMacEGL::CommitPresentedFrameToCA() {
#if BUILDFLAG(IS_MAC)
  delayed_commit_timer_.Stop();
#endif
  DCHECK_GT(ca_layer_tree_coordinator_->NumPendingSwaps(), 0);

  // Do a GL fence for flush to apply back-pressure before drawing.
  const base::TimeTicks start_time = base::TimeTicks::Now();
  ca_layer_tree_coordinator_->ApplyBackpressure();
  const base::TimeTicks after_backpressure_time = base::TimeTicks::Now();
  UMA_HISTOGRAM_CUSTOM_MICROSECONDS_TIMES(
      "Gpu.Mac.BackpressureUs", after_backpressure_time - start_time,
      kHistogramMinTime, kHistogramMaxTime, kHistogramTimeBuckets);

  // Update the CALayer tree in the GPU process.
  {
    base::TimeTicks display_time;
    base::TimeDelta frame_interval;
    const ui::DisplayLinkMac* display_link_mac = nullptr;
#if BUILDFLAG(IS_MAC)
    display_time = GetDisplaytime(after_backpressure_time);
    frame_interval = frame_interval_;
    display_link_mac = display_link_mac_.get();
#endif
    TRACE_EVENT("gpu", "CommitPresentedFrameToCA");
    ca_layer_tree_coordinator_->CommitPresentedFrameToCA(
        frame_interval, display_time, display_link_mac);
  }
#if BUILDFLAG(IS_MAC)
  last_commit_time_ = base::TimeTicks::Now();
#endif
}

bool ImageTransportSurfaceOverlayMacEGL::ScheduleCALayer(
    const ui::CARendererLayerParams& params,
    std::vector<gfx::MTLSharedEventFence> backpressure_fences) {
  ca_layer_tree_coordinator_->EnqueueBackpressureFences(
      std::move(backpressure_fences));
  return ca_layer_tree_coordinator_->GetPendingCARendererLayerTree()
      ->ScheduleCALayer(params);
}

bool ImageTransportSurfaceOverlayMacEGL::Resize(
    const gfx::Size& pixel_size,
    float scale_factor,
    const gfx::ColorSpace& color_space,
    bool has_alpha) {
  ca_layer_tree_coordinator_->Resize(pixel_size, scale_factor);
  return true;
}

void ImageTransportSurfaceOverlayMacEGL::SetMaxPendingSwaps(
    int max_pending_swaps) {
#if BUILDFLAG(IS_MAC)
  cap_max_pending_swaps_ = max_pending_swaps;

  // MaxCALayerTrees is equal to the number of max_pending_swaps + one
  // that has been displayed.
  ca_layer_tree_coordinator_->SetMaxCALayerTrees(cap_max_pending_swaps_ + 1);
#endif
}

#if BUILDFLAG(IS_MAC)
void ImageTransportSurfaceOverlayMacEGL::SetVSyncDisplayID(int64_t display_id,
                                                           bool force_update) {
  if (base::FeatureList::IsEnabled(features::kForceMacVSyncTimerForDebugging) ||
      base::CommandLine::ForCurrentProcess()->HasSwitch(switches::kHeadless)) {
    return;
  }

  if (display_id_ == display_id && !force_update) {
    return;
  }

  vsync_callback_mac_ = nullptr;
  delayed_commit_timer_.Stop();

  // Commit all pending frames synchronously before switching to the new
  // monitor.
  while (ca_layer_tree_coordinator_->NumPendingSwaps()) {
    CommitPresentedFrameToCA();
  }

  // Reset parameters set by the previous DisplayLink.
  vsync_callback_mac_keep_alive_counter_ = kMaxKeepAliveCounter;
  frame_interval_ = base::TimeDelta();
  current_display_time_ = base::TimeTicks();
  next_display_time_ = base::TimeTicks();
  vsync_callback_time_ = base::TimeTicks();
  last_commit_time_ = base::TimeTicks();
  frame_interval_too_short_for_delayed_commit_ = false;

  display_link_mac_ = ui::DisplayLinkMac::GetForDisplay(display_id);

  display_id_ = display_id;

  const bool has_post_vsync_latch_window =
      display_link_mac_ && display_link_mac_->HasPostVSyncLatchWindow();

  supports_delayed_commit_ = SupportsDelayedCommit(has_post_vsync_latch_window);
  supports_vsync_aligned_scrolling_ =
      SupportsVSyncAlignedScrolling(supports_delayed_commit_);
}

void ImageTransportSurfaceOverlayMacEGL::UpdateVSyncSubsamplingFactor(
    int vsync_subsampling_factor) {
  vsync_subsampling_factor_ = std::max(1, vsync_subsampling_factor);
  TRACE_EVENT1(
      "gpu", "ImageTransportSurfaceOverlayMacEGL::UpdateVSyncSubsamplingFactor",
      "vsync_subsampling_factor", vsync_subsampling_factor_);
}

base::TimeTicks ImageTransportSurfaceOverlayMacEGL::GetDisplaytime(
    base::TimeTicks latch_time) const {
  if (!display_link_mac_) {
    return latch_time;
  }
  return display_link_mac_->ComputeDisplayTime(
      latch_time, current_display_time_, next_display_time_, frame_interval_);
}

// The CVDisplayLink callback on the GPU thread.
void ImageTransportSurfaceOverlayMacEGL::OnVSyncPresentation(
    ui::VSyncParamsMac params) {
  // Documentation for the CVDisplayLink display_time
  // https://developer.apple.com/documentation/corevideo/cvdisplaylinkoutputcallback

  base::TimeDelta callback_delay;
  base::TimeDelta callback_timebase_to_display;
  if (params.callback_times_valid) {
    callback_delay = base::TimeTicks::Now() - params.callback_timebase;
    vsync_callback_time_ = params.callback_timebase;
    if (params.display_times_valid) {
      callback_timebase_to_display =
          params.display_timebase - params.callback_timebase;
    }
  }
  TRACE_EVENT2("gpu", "OnVSyncPresentation", "callback_timebase_to_display",
               callback_timebase_to_display.InMicroseconds(), "callback_delay",
               callback_delay.InMicroseconds());

  current_display_time_ = next_display_time_;

  if (params.display_times_valid) {
    next_display_time_ = params.display_timebase;
    frame_interval_ = params.display_interval;
    frame_interval_too_short_for_delayed_commit_ =
        frame_interval_ < kMinFrameIntervalForDelayedCommit;
  }

  if (params.callback_times_valid &&
      base::ShouldRecordSubsampledMetric(0.001)) {
    RecordVSyncCallbackDelay(callback_delay);
  }

  if (ca_layer_tree_coordinator_->NumPendingSwaps()) {
    CommitOrDelayPresentedFrameToCA();
  }

  vsync_callback_mac_keep_alive_counter_--;

  if (vsync_callback_mac_keep_alive_counter_ <= 0) {
    // Keep the cached VSync timing parameters for the next frame even after
    // stopping callbacks. They may become stale if the display refresh rate
    // changes while idle, but clearing them would leave the next frame
    // without timing parameters for presentation feedback.
    vsync_callback_mac_ = nullptr;
    vsync_callback_time_ = base::TimeTicks();
  }
}

void ImageTransportSurfaceOverlayMacEGL::CommitOrDelayPresentedFrameToCA() {
  if (!supports_delayed_commit_) {
    CommitPresentedFrameToCA();
    return;
  }

  // A delayed commit is already scheduled for the current VSync interval.
  if (delayed_commit_timer_.IsRunning()) {
    return;
  }

  // Drain all queued frames that can safely commit now; stop as soon as a
  // delayed commit timer is running or the queue is empty.
  while (ca_layer_tree_coordinator_->NumPendingSwaps()) {
    // Commit immediately on the first frame, when VSync callbacks or timing
    // parameters are unavailable, or when the frame interval is too short for
    // delayed commits.
    if (!vsync_callback_mac_ || vsync_callback_time_.is_null() ||
        last_commit_time_.is_null() || !frame_interval_.is_positive() ||
        frame_interval_too_short_for_delayed_commit_) {
      CommitPresentedFrameToCA();
      continue;
    }

    const base::TimeTicks now = base::TimeTicks::Now();

    base::TimeTicks latest_vsync_time = vsync_callback_time_;
    // Extrapolate the most recent VSync tick at or before `now` in case VSync
    // callback delivery to CrGpuMain fell behind by one or more intervals.
    if (now >= (vsync_callback_time_ + frame_interval_)) {
      const base::TimeTicks next_vsync_time =
          now.SnappedToNextTick(vsync_callback_time_, frame_interval_);
      latest_vsync_time =
          (next_vsync_time == now) ? now : (next_vsync_time - frame_interval_);
    }

    // Commit immediately if the previous commit was more than one subsampled
    // frame interval ago (e.g., after an idle gap) to avoid unnecessary
    // latency. Scale `frame_interval_` by `vsync_subsampling_factor_` so
    // continuous throttled streams (such as 30 fps video) still avoid the
    // post-VSync latch window.
    if (last_commit_time_ <
        (latest_vsync_time - frame_interval_ * vsync_subsampling_factor_)) {
      CommitPresentedFrameToCA();
      continue;
    }

    const base::TimeTicks safe_commit_time =
        latest_vsync_time + kPostVSyncLatchWindow;
    if (now >= safe_commit_time) {
      CommitPresentedFrameToCA();
    } else {
      // Submitting within `kPostVSyncLatchWindow` after a VSync tick can race
      // with CoreAnimation's presentation latch. Delay the commit until
      // `safe_commit_time` so the frame reliably presents on the next VSync.
      delayed_commit_timer_.Start(
          FROM_HERE, safe_commit_time, this,
          &ImageTransportSurfaceOverlayMacEGL::CommitOrDelayPresentedFrameToCA,
          base::subtle::DelayPolicy::kPrecise);
      return;
    }
  }
}
#endif
}  // namespace gpu
