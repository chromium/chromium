// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/wayland/host/wayland_frame_manager.h"

#include <presentation-time-client-protocol.h>
#include <sync/sync.h>
#include <xdg-shell-client-protocol.h>

#include <cstdint>
#include <ranges>
#include <variant>

#include "base/command_line.h"
#include "base/containers/fixed_flat_set.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/time/time.h"
#include "base/trace_event/trace_event.h"
#include "base/trace_event/typed_macros.h"
#include "third_party/perfetto/include/perfetto/tracing/track.h"
#include "ui/base/ui_base_features.h"
#include "ui/base/ui_base_switches.h"
#include "ui/gfx/color_space.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/geometry/rrect_f.h"
#include "ui/gfx/geometry/size_conversions.h"
#include "ui/gfx/overlay_priority_hint.h"
#include "ui/gfx/swap_result.h"
#include "ui/ozone/common/features.h"
#include "ui/ozone/platform/wayland/host/begin_frame_source_wayland.h"
#include "ui/ozone/platform/wayland/host/wayland_buffer_factory.h"
#include "ui/ozone/platform/wayland/host/wayland_buffer_handle.h"
#include "ui/ozone/platform/wayland/host/wayland_buffer_manager_host.h"
#include "ui/ozone/platform/wayland/host/wayland_connection.h"
#include "ui/ozone/platform/wayland/host/wayland_output.h"
#include "ui/ozone/platform/wayland/host/wayland_output_manager.h"
#include "ui/ozone/platform/wayland/host/wayland_subsurface.h"
#include "ui/ozone/platform/wayland/host/wayland_surface.h"
#include "ui/ozone/platform/wayland/host/wayland_window.h"

namespace ui {

namespace {

constexpr uint32_t kMaxNumberOfFrames = 20u;
constexpr uint32_t kMaxFramesInFlight = 3u;
// Using a smaller value may cause too many unwanted timeouts, so use a
// value that optimally identifies a freeze due to window occlusion so
// that it warrants ignoring frame callbacks during tab capture.
constexpr int kFrameCallbackTimeoutMs = 50;
// How long an in-flight wl_surface.frame callback may go unanswered before a
// window is reported as occluded on compositors advertising xdg_wm_base < v6
// (i.e. without xdg_toplevel::suspended, such as Weston and sway).
// wl_surface.frame says: "A server should avoid signaling the frame callbacks
// if the surface is not visible in any way, e.g. the surface is off-screen, or
// completely obscured by other opaque surfaces." Armed as a second stage of
// `frame_callback_timer_` after the 50 ms freeze timeout. The total 3 s delay
// matches Mutter's delay before sending suspended
// (https://gitlab.gnome.org/GNOME/mutter/-/merge_requests/3019).
constexpr base::TimeDelta kFrameCallbackOcclusionTimeout = base::Seconds(3);
static_assert(kFrameCallbackOcclusionTimeout >
              base::Milliseconds(kFrameCallbackTimeoutMs));

constexpr base::TimeDelta kPresentationFlushTimerDuration =
    base::Milliseconds(160);
constexpr base::TimeDelta kPresentationFlushTimerStopThreshold =
    kPresentationFlushTimerDuration / 10;

constexpr char kBoundsRectNanOrInf[] =
    "Overlay bounds_rect is invalid (NaN or infinity).";

bool IsBackgroundingOccludedWindowsDisabled() {
  return base::CommandLine::ForCurrentProcess()->HasSwitch(
      switches::kDisableBackgroundingOccludedWindowsForTesting);
}

bool ContainsVideo(const wl::WaylandOverlayConfig& config) {
  return config.priority_hint ==
             gfx::OverlayPriorityHint::kHardwareProtection ||
         config.priority_hint == gfx::OverlayPriorityHint::kVideo;
}

bool ValidateRect(const gfx::RectF& rect) {
  return !std::isnan(rect.x()) && !std::isnan(rect.y()) &&
         !std::isnan(rect.width()) && !std::isnan(rect.height()) &&
         !std::isinf(rect.x()) && !std::isinf(rect.y()) &&
         !std::isinf(rect.width()) && !std::isinf(rect.height());
}

uint32_t GetPresentationKindFlags(uint32_t flags) {
  // Wayland spec has different meaning of VSync. In Chromium, VSync means to
  // update the begin frame vsync timing based on presentation feedback.
  uint32_t presentation_flags = gfx::PresentationFeedback::kVSync;

  if (flags & WP_PRESENTATION_FEEDBACK_KIND_HW_CLOCK)
    presentation_flags |= gfx::PresentationFeedback::kHWClock;
  if (flags & WP_PRESENTATION_FEEDBACK_KIND_HW_COMPLETION)
    presentation_flags |= gfx::PresentationFeedback::kHWCompletion;
  if (flags & WP_PRESENTATION_FEEDBACK_KIND_ZERO_COPY)
    presentation_flags |= gfx::PresentationFeedback::kZeroCopy;

  return presentation_flags;
}

}  // namespace

WaylandFrame::WaylandFrame(
    uint32_t frame_id,
    const gfx::FrameData& data,
    WaylandSurface* root_surface,
    wl::WaylandOverlayConfig root_config,
    base::circular_deque<
        std::pair<WaylandSubsurface*, wl::WaylandOverlayConfig>>
        subsurfaces_to_overlays)
    : frame_id(frame_id),
      root_surface(root_surface),
      root_config(std::move(root_config)),
      subsurfaces_to_overlays(std::move(subsurfaces_to_overlays)),
      submission_acked(false),
      presentation_acked(false),
      seq(data.seq),
      trace_id(data.swap_trace_id) {}

WaylandFrame::WaylandFrame(
    WaylandSurface* root_surface,
    wl::WaylandOverlayConfig root_config,
    base::circular_deque<
        std::pair<WaylandSubsurface*, wl::WaylandOverlayConfig>>
        subsurfaces_to_overlays)
    : root_surface(root_surface),
      root_config(std::move(root_config)),
      subsurfaces_to_overlays(std::move(subsurfaces_to_overlays)),
      submission_acked(true),
      presentation_acked(true) {}

WaylandFrame::~WaylandFrame() = default;

WaylandFrameManager::WaylandFrameManager(WaylandWindow* window,
                                         WaylandConnection* connection)
    : window_(window), connection_(connection), weak_factory_(this) {
  // The begin frame source paces off wp_presentation feedback, so
  // older compositors fall back to the delay-based timer.
  auto* presentation = connection_->presentation();
  const bool has_presentation_timing =
      presentation && wp_presentation_get_version(presentation) >= 2;
  if (has_presentation_timing &&
      base::FeatureList::IsEnabled(
          features::kWaylandExternalBeginFrameSource)) {
    CreateBeginFrameSource();
  }
}

WaylandFrameManager::~WaylandFrameManager() {
  ClearStates();
}

void WaylandFrameManager::RecordFrame(std::unique_ptr<WaylandFrame> frame) {
  CHECK_LE(pending_frames_.size(), 6u, base::NotFatalUntil::M163);
  TRACE_EVENT(
      "viz,benchmark,graphics.pipeline", "Graphics.Pipeline",
      perfetto::Flow::Global(frame->trace_id),
      [swap_trace_id = frame->trace_id,
       frame_id = frame->frame_id](perfetto::EventContext ctx) {
        auto* event = ctx.event<perfetto::protos::pbzero::ChromeTrackEvent>();
        auto* data = event->set_chrome_graphics_pipeline();
        data->set_step(perfetto::protos::pbzero::ChromeGraphicsPipeline::
                           StepName::STEP_BACKEND_SEND_BUFFER_SWAP);
        data->set_display_trace_id(swap_trace_id),
            data->set_backend_frame_id(frame_id);
      });

  bool buffer_pending_creation = false;
  // The |frame| may have buffers to be sent for submission, which might not
  // have been created yet. This must be done now if they cannot be created
  // immediately. Thus, dispatch this request so that buffers are created by the
  // time this frame is played back if |pending_frames_| is not empty.
  // Otherwise, there is no point to ensure wl_buffers exist as
  // MaybeProcessPendingFrame will do that as well.
  if (!connection_->buffer_factory()->CanCreateDmabufImmed() &&
      !pending_frames_.empty()) {
    buffer_pending_creation =
        EnsureWlBuffersExist(*frame) && !frame->buffer_lost;
  }

  pending_frames_.push_back(std::move(frame));
  // There are wl_buffers missing, need to wait. MaybeProcessPendingFrame will
  // be called as soon as buffers are created.
  if (!buffer_pending_creation)
    MaybeProcessPendingFrame();
}

void WaylandFrameManager::MaybeProcessPendingFrame() {
  const bool should_ack = ShouldAckSwapWithoutCommit();
  if (should_ack != should_ack_swap_without_commit_) {
    EvaluateShouldAckSwapWithoutCommit();
    if (should_ack) {
      // EvaluateShouldAckSwapWithoutCommit() already re-entered
      // MaybeProcessPendingFrame() on the false -> true transition.
      return;
    }
  }

  if (pending_frames_.empty())
    return;

  auto* frame = pending_frames_.front().get();
  DCHECK(frame) << "This WaylandFrame is already in playback.";
  if (!frame)
    return;

  // Frame callback hasn't been acked, need to wait, unless frame callbacks are
  // explicitly skipped due to a frame callback freeze during tab capture.
  if (!should_skip_frame_callbacks_ && wl_frame_callback_) {
    TRACE_EVENT_INSTANT("wayland", "WaitForFrameCallback", "cb_owner_frame_id",
                        frame_callback_frame_id_);
    return;
  }

  // Window is still neither configured nor has pending configure bounds, need
  // to wait. Probably happens only in early stages of window initialization.
  // When acking swaps without commit (e.g. a hidden captured window with no
  // shell role), no configure event will arrive and no surface commit is made.
  if (!should_ack_swap_without_commit_ &&
      !window_->received_configure_event()) {
    return;
  }

  // Ensure wl_buffer existence. This is called for the first time in the
  // following cases:
  // 1) if it is possible to create buffers immediately to ensure
  // WaylandBufferHandles are not lost and to create wl_buffers if they have not
  // existed yet (a new buffer is submitted).
  // 2) or |pending_frames| was empty when RecordFrame for this |frame| was
  // called regardless whether it is possible to create wl_buffers immediately
  // or not.
  const bool has_buffer_pending_creation = EnsureWlBuffersExist(*frame);
  // There are wl_buffers missing, need to wait.
  if (has_buffer_pending_creation && !frame->buffer_lost) {
    DLOG_IF(FATAL, has_buffer_pending_creation &&
                       connection_->buffer_factory()->CanCreateDmabufImmed())
        << "Buffers should have been created immediately.";
    return;
  }

  // The image descriptions are double-buffered surface state. If one isn't
  // ready yet, setting it later would leave the frame's buffers described
  // with the previous image description until the next commit, which might
  // never come for static content (https://crbug.com/471769943).
  if (!frame->buffer_lost && !should_ack_swap_without_commit_ &&
      EnsureImageDescriptionsExist(*frame)) {
    return;
  }

  // If processing a valid frame, update window's visual size, which may result
  // in surface configuration being done, i.e: xdg_surface set_window_geometry +
  // ack_configure requests being issued.
  const wl::WaylandOverlayConfig& config = frame->root_config;
  if (should_ack_swap_without_commit_ ||
      (!frame->buffer_lost && !!config.buffer_id)) {
    if (!ValidateRect(config.bounds_rect)) {
      fatal_error_message_ = kBoundsRectNanOrInf;
    } else {
      auto weak_this = weak_factory_.GetWeakPtr();
      window_->OnSequencePoint(frame->seq);
      if (!weak_this) {
        return;
      }
      // During a tab dragging session, OnSequencePoint() can implicitly invoke
      // Hide(). |pending_frames_| will be cleared and we should return
      // directly.
      if (pending_frames_.empty())
        return;
    }
  }

  // Skip this frame if:
  // 1. It can't be submitted due to lost buffers.
  // 2. Even after updating visual size above, |window_| is still not fully
  //    configured, which might mean that the current frame sent by the gpu
  //    is still out-of-sync with the pending configure sequences received from
  //    the Wayland compositor. This avoids protocol errors as observed in
  //    https://crbug.com/1313023.
  // 3. A fatal error message has been set.
  if (!fatal_error_message_.empty() || frame->buffer_lost ||
      (!should_ack_swap_without_commit_ && !window_->IsSurfaceConfigured())) {
    DiscardFrame(std::move(pending_frames_.front()));
  } else {
    PlayBackFrame(std::move(pending_frames_.front()));
  }

  pending_frames_.pop_front();

  if (!fatal_error_message_.empty()) {
    connection_->buffer_manager_host()->OnCommitOverlayError(
        fatal_error_message_);
    return;
  }

  // wl_frame_callback drives the continuous playback of frames, if the frame we
  // just played-back did not set up a wl_frame_callback or we are not relying
  // on frame callbacks to drive frame playback during tab capture, we should
  // playback another frame.
  if (!submitted_frames_.empty() &&
      (should_skip_frame_callbacks_ || !wl_frame_callback_)) {
    auto weak_this = weak_factory_.GetWeakPtr();
    MaybeProcessPendingFrame();
    if (!weak_this) {
      return;
    }
  }

  // The tail call may have set up a new frame callback
  // so re-run the check before notifying the begin frame source
  // that a callback will not be delivered.
  //
  // TODO(crbug.com/537421794): OnFrameCallbackUnavailable() can be called
  // multiple times back-to-back due to the extra calls to
  // MaybeProcessPendingFrame(), e.g. if a frame is discarded. While these calls
  // are idempotent, we can replace the tail call with a loop and track early
  // exit conditions to avoid this.
  if (begin_frame_source_ && !submitted_frames_.empty() &&
      (should_skip_frame_callbacks_ || !wl_frame_callback_)) {
    begin_frame_source_->OnFrameCallbackUnavailable();
  }
}

void WaylandFrameManager::PlayBackFrame(std::unique_ptr<WaylandFrame> frame) {
  CHECK(!frame->buffer_lost, base::NotFatalUntil::M163);

  TRACE_EVENT(
      "viz,benchmark,graphics.pipeline", "Graphics.Pipeline",
      perfetto::Flow::Global(frame->trace_id),
      [swap_trace_id = frame->trace_id,
       frame_id = frame->frame_id](perfetto::EventContext ctx) {
        auto* event = ctx.event<perfetto::protos::pbzero::ChromeTrackEvent>();
        auto* data = event->set_chrome_graphics_pipeline();
        data->set_step(perfetto::protos::pbzero::ChromeGraphicsPipeline::
                           StepName::STEP_BACKEND_SEND_BUFFER_POST_SUBMIT);
        data->set_display_trace_id(swap_trace_id),
            data->set_backend_frame_id(frame_id);
      });

  if (should_ack_swap_without_commit_) {
    SetFakeFeedback(frame.get(), base::TimeDelta());
    submitted_frames_.push_back(std::move(frame));

    VerifyNumberOfSubmittedFrames();

    MaybeProcessSubmittedFrames();

    return;
  }

  CHECK(window_->IsSurfaceConfigured(), base::NotFatalUntil::M163);

  auto* root_surface = frame->root_surface.get();
  auto& root_config = frame->root_config;
  bool empty_frame = !root_config.buffer_id;

  if (wl_frame_callback_ &&
      frame_callback_surface_id_ != root_surface->get_surface_id()) {
    for (const auto& [subsurface, config] : frame->subsurfaces_to_overlays) {
      if (subsurface &&
          subsurface->wayland_surface()->get_surface_id() ==
              frame_callback_surface_id_ &&
          (empty_frame || !config.buffer_id ||
           wl_fixed_from_double(config.opacity) == 0)) {
        // The subsurface owning the pending frame callback is being hidden and
        // will not be presented, so allow this frame to request a replacement
        // callback on a visible surface.
        ResetFrameCallback();
        break;
      }
    }
  }

  const bool had_frame_callback = !!wl_frame_callback_;

  // Configure the root surface first so it gets the presentation_feedback and
  // frame_callback listeners attached if possible. This can reduce the overall
  // number of commits required.
  if (empty_frame) {
    // GPU channel has been destroyed. Do nothing for empty frames except that
    // the frame should be marked as failed if it hasn't been presented yet.
    if (!frame->presentation_acked) {
      frame->feedback = gfx::PresentationFeedback::Failure();
    }
  } else {
    // Opaque region is set during OnSequencePoint() no need to set it again.
    auto result =
        ApplySurfaceConfigure(frame.get(), root_surface, root_config, false);
    if (!result.has_value()) {
      // Configuring the surface failed. Discard this frame and continue showing
      // the previous frame. Unblock the last submitted frame as well because
      // its buffer may not be released if no subsequent buffers are sent,
      // causing a graphics freeze.
      ResetFrameCallback();
      if (!submitted_frames_.empty()) {
        submitted_frames_.back()->feedback =
            gfx::PresentationFeedback::Failure();
        submitted_frames_.back()->submitted_buffers.clear();
      }

      frame->swap_result_recreate_buffers = true;
      DiscardFrame(std::move(frame));
      return;
    }
    // A fatal error happened. Must stop the playback and terminate the gpu
    // process as it might have been compromised.
    if (!fatal_error_message_.empty()) {
      return;
    }
  }

  // Configure subsurfaces. Traverse the deque backwards s.t. we can set
  // frame_callback and presentation_feedback on the top-most possible surface.
  WaylandSubsurface* reference_above = nullptr;
  for (auto& [subsurface, config] :
       std::views::reverse(frame->subsurfaces_to_overlays)) {
    CHECK(subsurface, base::NotFatalUntil::M163);
    auto* surface = subsurface->wayland_surface();
    if (empty_frame || !config.buffer_id ||
        wl_fixed_from_double(config.opacity) == 0) {
      // If the subsurface has already been hidden, there is not point to
      // hide that again and traverse through submitted_buffers.
      if (!subsurface->IsVisible())
        continue;

      subsurface->Hide();
      // Mutter sometimes does not call buffer.release if wl_surface role is
      // destroyed, causing graphics freeze. Manually release buffer from the
      // last frame and trigger OnSubmission callbacks.
      if (!submitted_frames_.empty()) {
        auto result = submitted_frames_.back()->submitted_buffers.find(surface);
        if (result != submitted_frames_.back()->submitted_buffers.end()) {
          submitted_frames_.back()->submitted_buffers.erase(result);
          surface->AttachBuffer(nullptr);
          surface->ApplyPendingState();
          surface->Commit(false);
        }
      }
    } else {
      bool needs_commit = subsurface->ConfigureAndShowSurface(
          config.bounds_rect, root_config.bounds_rect,
          root_config.surface_scale_factor, nullptr, reference_above);
      auto result = ApplySurfaceConfigure(frame.get(), surface, config, true);
      // A fatal error happened. Must stop the playback and terminate the gpu
      // process as it might have been compromised.
      if (!result.has_value() || !fatal_error_message_.empty()) {
        if (!had_frame_callback) {
          ResetFrameCallback();
        }
        return;
      }
      needs_commit |= result.value();
      reference_above = subsurface;

      if (needs_commit) {
        surface->Commit(false);
      }
    }
  }

  CHECK(fatal_error_message_.empty(), base::NotFatalUntil::M163);

  if (!empty_frame && ShouldFakePresentationOnFrameCallbackFreeze() &&
      !frame->feedback.has_value()) {
    SetFakeFeedback(frame.get(), base::TimeDelta());
  }

  CHECK(empty_frame || !connection_->presentation() ||
            frame->pending_feedback || frame->feedback.has_value(),
        base::NotFatalUntil::M163);
  TRACE_EVENT_BEGIN("wayland", "WaylandFrameManager.PlaybackFrame",
                    perfetto::Track(frame->frame_id));
  root_surface->Commit(true);
  window_->OnFrameCommitted(frame->seq);

  frame->root_config = wl::WaylandOverlayConfig();
  frame->subsurfaces_to_overlays.clear();

  // Empty frames do not expect feedbacks so don't push to |submitted_frames_|.
  if (!empty_frame) {
    submitted_frames_.push_back(std::move(frame));
  }

  VerifyNumberOfSubmittedFrames();

  MaybeProcessSubmittedFrames();
}

void WaylandFrameManager::DiscardFrame(std::unique_ptr<WaylandFrame> frame) {
  DVLOG(2) << "discarding frame id=" << frame->frame_id;
  frame->feedback = gfx::PresentationFeedback::Failure();
  submitted_frames_.push_back(std::move(frame));
  VerifyNumberOfSubmittedFrames();
  MaybeProcessSubmittedFrames();
}

std::optional<bool> WaylandFrameManager::ApplySurfaceConfigure(
    WaylandFrame* frame,
    WaylandSurface* surface,
    wl::WaylandOverlayConfig& config,
    bool set_opaque_region) {
  CHECK(surface, base::NotFatalUntil::M163);
  if (!config.buffer_id)
    return true;

  if (!ValidateRect(config.bounds_rect)) {
    CHECK(fatal_error_message_.empty(), base::NotFatalUntil::M163);
    // A fatal error must be set here and handled outside the Playback method as
    // terminating the gpu during the playback is illegal - a pending frame will
    // DCHECK in ::ClearStates.
    fatal_error_message_ = kBoundsRectNanOrInf;
    return true;
  }

  // Besides the actual wayland surface scale, `config.surface_scale_factor`
  // also contains chromium's ui scale, which is irrelevant to the wayland
  // compositor, thus it must be factored out here. This assumes that:
  // - window's ui_scale will always be set to 1 when per-surface scaling is not
  //   enabled.
  // - frame's window state has already been latched, which is usually done in
  // `MaybeProcessSubmittedFrames`, before calling into this function.
  const float surface_buffer_scale =
      config.surface_scale_factor / window_->latched_state().ui_scale;

  surface->set_buffer_transform(
      std::holds_alternative<gfx::OverlayTransform>(config.transform)
          ? std::get<gfx::OverlayTransform>(config.transform)
          : gfx::OverlayTransform::OVERLAY_TRANSFORM_NONE);
  surface->set_surface_buffer_scale(surface_buffer_scale);
  surface->set_buffer_crop(config.crop_rect);
  surface->set_viewport_destination(config.bounds_rect.size());
  surface->set_opacity(config.opacity);
  surface->set_blending(config.enable_blend);
  surface->set_overlay_priority(config.priority_hint);
  surface->set_contains_video(ContainsVideo(config));
  surface->SetImageDescription(
      config.color_space.value_or(gfx::ColorSpace::CreateSRGB()),
      config.hdr_metadata);
  if (set_opaque_region) {
    auto region_px =
        config.enable_blend
            ? std::nullopt
            : std::optional<std::vector<gfx::Rect>>({gfx::Rect(
                  gfx::ToEnclosingRectIgnoringError(config.bounds_rect)
                      .size())});
    surface->set_opaque_region(region_px);
  }

  WaylandBufferHandle* buffer_handle =
      connection_->buffer_manager_host()->GetBufferHandle(surface,
                                                          config.buffer_id);
  CHECK(buffer_handle, base::NotFatalUntil::M163);
  bool will_attach = surface->AttachBuffer(buffer_handle);
  // If we don't attach a released buffer, graphics freeze will occur.
  CHECK(will_attach || !buffer_handle->released(surface),
        base::NotFatalUntil::M163);

  // `damage_region` is specified in the root surface coordinates space, the
  // same as `bounds_rect`. To get these rect values in local surface space we
  // need to offset the origin by the root surface's position.
  //
  // Note: The damage may be enlarged if bounds_rect is sub-pixel positioned
  // because `damage_region` is a Rect, and `bounds_rect` is a RectF.
  //
  // Note: There is no rotation nor scale of the coordinates compared to the
  // root window coordinates, and also, we assume that the surface is a direct
  // children of the root surface, so we can adjust the position by
  // `bounds_rect` origin.
  gfx::RectF surface_damage = gfx::RectF(config.damage_region);
  surface_damage -= config.bounds_rect.OffsetFromOrigin();
  surface->UpdateBufferDamageRegion(
      gfx::ToEnclosingRectIgnoringError(surface_damage));

  if (!config.access_fence_handle.is_null())
    surface->set_acquire_fence(std::move(config.access_fence_handle));

  bool needs_commit = false;
  bool created_frame_callback = false;

  if (will_attach) {
    // Setup frame callback if wayland_surface will commit this buffer.
    // On Mutter, frame.callback acks are not received if a new wl_buffer is
    // not attached, which leads to graphics freeze. Keep at most one callback
    // in flight so that skipping frame callbacks during background video
    // capture does not accumulate unbounded callbacks in the compositor.
    if (!wl_frame_callback_) {
      static constexpr wl_callback_listener kFrameCallbackListener = {
          .done = &OnFrameDone};
      TRACE_EVENT_INSTANT("wayland", "CreateFrameCallback", "cb_owner_frame_id",
                          frame->frame_id);
      wl_frame_callback_.reset(wl_surface_frame(surface->surface()));
      frame_callback_surface_id_ = surface->get_surface_id();
      frame_callback_frame_id_ = frame->frame_id;
      created_frame_callback = true;
      CHECK(!frame_callback_timer_.IsRunning());
      CHECK(!frame_callback_occluded_);
      frame_callback_timer_.Start(
          FROM_HERE, base::Milliseconds(kFrameCallbackTimeoutMs), this,
          &WaylandFrameManager::FrameCallbackTimeout);
      wl_callback_add_listener(wl_frame_callback_.get(),
                               &kFrameCallbackListener, this);
      needs_commit = true;
    }

    switch (buffer_handle->sync_method()) {
      case WaylandBufferHandle::SyncMethod::kNone:
        break;
      case WaylandBufferHandle::SyncMethod::kSyncobj:
        surface->RequestExplicitRelease(
            base::BindOnce(&WaylandFrameManager::OnExplicitBufferRelease,
                           weak_factory_.GetWeakPtr(), surface));
        [[fallthrough]];
      case WaylandBufferHandle::SyncMethod::kDMAFence:
        [[fallthrough]];
      case WaylandBufferHandle::SyncMethod::kImplicit:
        buffer_handle->set_buffer_released_callback(
            base::BindOnce(&WaylandFrameManager::OnWlBufferRelease,
                           weak_factory_.GetWeakPtr(), surface),
            surface);
        break;
      default:
        NOTREACHED();
    }
  }

  if (connection_->presentation() && !frame->pending_feedback &&
      !ShouldFakePresentationOnFrameCallbackFreeze()) {
    static constexpr wp_presentation_feedback_listener
        kPresentationFeedbackListener = {.sync_output = &OnSyncOutput,
                                         .presented = &OnPresented,
                                         .discarded = &OnDiscarded};
    frame->pending_feedback.reset(wp_presentation_feedback(
        connection_->presentation(), surface->surface()));
    wp_presentation_feedback_add_listener(frame->pending_feedback.get(),
                                          &kPresentationFeedbackListener, this);
    needs_commit = true;
  }

  if (buffer_handle->sync_method() != WaylandBufferHandle::SyncMethod::kNone) {
    // If we have submitted this buffer in a previous frame and it is not
    // released yet, submitting the buffer again will not make wayland
    // compositor to release it twice. Remove it from the previous frame.
    for (auto& submitted_frames : submitted_frames_) {
      auto result = submitted_frames->submitted_buffers.find(surface);
      if (result != submitted_frames->submitted_buffers.end() &&
          result->second->buffer() == buffer_handle->buffer()) {
        submitted_frames->submitted_buffers.erase(result);
        break;
      }
    }

    frame->submitted_buffers.emplace(surface, buffer_handle);
  }

  // Send instructions across wayland protocol, but do not commit yet, let the
  // caller decide whether the commit should flush.
  auto result = surface->ApplyPendingState();
  if (!result.has_value()) {
    // Applying pending state failed. Reset this frame so that it can be
    // discarded by the caller.
    if (created_frame_callback) {
      ResetFrameCallback();
    }
    frame->pending_feedback.reset();
    frame->submitted_buffers.clear();
    return std::nullopt;
  }
  needs_commit |= result.value();
  return needs_commit;
}

// static
void WaylandFrameManager::OnFrameDone(void* data,
                                      wl_callback* callback,
                                      uint32_t time) {
  auto* self = static_cast<WaylandFrameManager*>(data);
  CHECK(self, base::NotFatalUntil::M163);
  self->HandleFrameCallback(callback);
}

void WaylandFrameManager::HandleFrameCallback(wl_callback* callback) {
  // TODO(crbug.com/583272114): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK(wl_frame_callback_.get() == callback);
  TRACE_EVENT("wayland", "HandleFrameCallback", "cb_owner_frame_id",
              frame_callback_frame_id_);
  ResetFrameCallback();
  DVLOG_IF(1, frame_callback_freeze_detected_)
      << "surface=" << window_->root_surface()->get_surface_id()
      << " recovered from frame callback freeze";
  frame_callback_freeze_detected_ = false;
  EvaluateShouldSkipFrameCallbacks();

  auto time = base::TimeTicks::Now();
  if (begin_frame_source_) {
    begin_frame_source_->OnFrameCallback(time);
  }

  MaybeProcessPendingFrame();
}

void WaylandFrameManager::ResetFrameCallback() {
  wl_frame_callback_.reset();
  frame_callback_surface_id_ = 0;
  frame_callback_frame_id_ = 0;
  frame_callback_timer_.Stop();
  SetFrameCallbackOccluded(false);
}

bool WaylandFrameManager::UseFrameCallbackOcclusionFallback() const {
  return IsWaylandWindowOcclusionEnabled() &&
         wl::get_version_of_object(connection_->shell()) <
             XDG_TOPLEVEL_STATE_SUSPENDED_SINCE_VERSION;
}

void WaylandFrameManager::FrameCallbackOcclusionTimeout() {
  CHECK(wl_frame_callback_);
  DVLOG(1) << "surface=" << window_->root_surface()->get_surface_id()
           << " marked occluded after frame callback timeout";
  SetFrameCallbackOccluded(true);
}

void WaylandFrameManager::SetFrameCallbackOccluded(bool occluded) {
  if (frame_callback_occluded_ == occluded) {
    return;
  }
  frame_callback_occluded_ = occluded;
  window_->OnFrameCallbackOcclusionChanged();
}

// static
void WaylandFrameManager::OnSyncOutput(
    void* data,
    struct wp_presentation_feedback* presentation_feedback,
    wl_output* output) {}

// static
void WaylandFrameManager::OnPresented(
    void* data,
    struct wp_presentation_feedback* presentation_feedback,
    uint32_t tv_sec_hi,
    uint32_t tv_sec_lo,
    uint32_t tv_nsec,
    uint32_t refresh,
    uint32_t seq_hi,
    uint32_t seq_lo,
    uint32_t flags) {
  auto* self = static_cast<WaylandFrameManager*>(data);
  CHECK(self, base::NotFatalUntil::M163);
  // `refresh` is 0 when the compositor can't predict the next refresh, e.g.
  // with variable refresh rate or a wlroots headless output. Fall back to the
  // output's mode instead of letting consumers assume 60Hz.
  const base::TimeDelta interval =
      refresh ? base::Nanoseconds(refresh) : self->GetOutputRefreshInterval();
  self->HandlePresentationFeedback(
      presentation_feedback,
      gfx::PresentationFeedback(self->connection_->ConvertPresentationTime(
                                    tv_sec_hi, tv_sec_lo, tv_nsec),
                                interval, GetPresentationKindFlags(flags)));
}

// static
void WaylandFrameManager::OnDiscarded(
    void* data,
    struct wp_presentation_feedback* presentation_feedback) {
  auto* self = static_cast<WaylandFrameManager*>(data);
  CHECK(self, base::NotFatalUntil::M163);
  self->HandlePresentationFeedback(presentation_feedback,
                                   gfx::PresentationFeedback::Failure(),
                                   true /* discarded */);
}

void WaylandFrameManager::HandlePresentationFeedback(
    struct wp_presentation_feedback* presentation_feedback,
    const gfx::PresentationFeedback& feedback,
    bool discarded) {
  TRACE_EVENT("wayland", "WaylandFrameManager::HandleFeedback", "discarded",
              discarded);
  for (auto& frame : submitted_frames_) {
    if (frame->pending_feedback.get() == presentation_feedback) {
      TRACE_EVENT_INSTANT("wayland", "StoreFeedback", "frame_id",
                          frame->frame_id, "feedback_flags", feedback.flags);
      frame->feedback = feedback;
      break;
    } else if (!frame->feedback.has_value() && !discarded) {
      // Feedback must come in order. However, if one of the feedbacks was
      // discarded and the previous feedbacks haven't been received yet, don't
      // mark previous feedbacks as failed as they will come later. For
      // example, imagine you are waiting for f[0], f[1] and f[2]. f[2] gets
      // discarded, previous ones mustn't be marked as failed as they will
      // come later.
      // TODO(fangzhoug): Exo seems to deliver presentation_feedbacks out of
      // order occasionally, causing us to mark a valid feedback as failed.
      // Investigate the issue with surface sync.
      frame->feedback = gfx::PresentationFeedback::Failure();
    }
    CHECK_NE(frame.get(), submitted_frames_.back().get());
  }

  if (begin_frame_source_) {
    begin_frame_source_->OnPresentationFeedback(feedback);
  }

  MaybeProcessSubmittedFrames();
}

void WaylandFrameManager::VerifyNumberOfSubmittedFrames() {
  // This queue should be small - if not it's likely a bug.
  //
  // Ideally this should be a DCHECK, but if the feedbacks are never sent (a bug
  // in the server, everything crashes).
  if (submitted_frames_.size() >= kMaxNumberOfFrames) {
    LOG(ERROR)
        << "The server has buggy presentation feedback. Discarding all "
           "presentation feedback requests in all frames except the last "
        << kMaxFramesInFlight << ".";
    // Leave three last frames in case if the server restores its behavior
    // (unlikely).
    for (auto it = submitted_frames_.begin();
         it < (submitted_frames_.end() - kMaxFramesInFlight); it++) {
      if (!(*it)->submission_acked || !(*it)->pending_feedback)
        break;
      // The frame may already have a result while its feedback request is
      // still outstanding, e.g. if Hide() or a failed surface configure marked
      // it as failed, or if the feedback for a later frame arrived first. Keep
      // that result and only drop the request.
      if (!(*it)->feedback.has_value()) {
        (*it)->feedback = gfx::PresentationFeedback::Failure();
      }
      (*it)->pending_feedback.reset();
    }
  }
}

bool WaylandFrameManager::EnsureWlBuffersExist(WaylandFrame& frame) {
  WaylandBufferHandle* handle_pending_creation = nullptr;
  for (auto& subsurface_to_overlay : frame.subsurfaces_to_overlays) {
    if (subsurface_to_overlay.second.buffer_id) {
      auto* handle = connection_->buffer_manager_host()->EnsureBufferHandle(
          subsurface_to_overlay.first->wayland_surface(),
          subsurface_to_overlay.second.buffer_id);
      // Buffer is gone while this frame is pending, remove this config.
      if (!handle) {
        frame.buffer_lost = true;
        subsurface_to_overlay.second = wl::WaylandOverlayConfig();
      } else if (!handle->buffer() && !handle_pending_creation) {
        // Found the first not-ready buffer, let handle invoke
        // MaybeProcessPendingFrame() when wl_buffer is created.
        handle_pending_creation = handle;
      }
    }
  }
  if (frame.root_config.buffer_id) {
    auto* handle = connection_->buffer_manager_host()->EnsureBufferHandle(
        frame.root_surface, frame.root_config.buffer_id);
    if (!handle) {
      frame.buffer_lost = true;
      frame.root_config = wl::WaylandOverlayConfig();
    } else if (!handle->buffer() && !handle_pending_creation) {
      handle_pending_creation = handle;
    }
  }

  // Some buffers might have been lost. No need to wait.
  if (frame.buffer_lost)
    handle_pending_creation = nullptr;

  // There are wl_buffers missing, schedule MaybeProcessPendingFrame so that
  // it's called when buffers are created.
  if (handle_pending_creation) {
    handle_pending_creation->set_buffer_created_callback(
        base::BindOnce(&WaylandFrameManager::MaybeProcessPendingFrame,
                       weak_factory_.GetWeakPtr()));
  }
  return !!handle_pending_creation;
}

bool WaylandFrameManager::EnsureImageDescriptionsExist(WaylandFrame& frame) {
  bool has_description_pending_creation = false;
  auto ensure = [&](WaylandSurface* surface,
                    const wl::WaylandOverlayConfig& config) {
    if (!config.buffer_id) {
      return;
    }
    if (!surface->EnsureImageDescription(
            config.color_space.value_or(gfx::ColorSpace::CreateSRGB()),
            config.hdr_metadata, ContainsVideo(config),
            base::BindOnce(&WaylandFrameManager::MaybeProcessPendingFrame,
                           weak_factory_.GetWeakPtr()))) {
      has_description_pending_creation = true;
    }
  };
  for (auto& [subsurface, config] : frame.subsurfaces_to_overlays) {
    ensure(subsurface->wayland_surface(), config);
  }
  ensure(frame.root_surface, frame.root_config);
  if (has_description_pending_creation) {
    connection_->Flush();
  }
  return has_description_pending_creation;
}

void WaylandFrameManager::OnExplicitBufferRelease(WaylandSurface* surface,
                                                  wl_buffer* buffer,
                                                  base::ScopedFD fence) {
  CHECK(buffer, base::NotFatalUntil::M163);

  // Releases may not necessarily come in order, so search the submitted
  // buffers.
  for (const auto& frame : submitted_frames_) {
    auto result = frame->submitted_buffers.find(surface);
    if (result != frame->submitted_buffers.end() &&
        result->second->buffer() == buffer) {
      // Explicitly make this buffer released when
      // linux_explicit_synchronization is used.
      result->second->OnExplicitRelease(surface);

      if (fence.is_valid()) {
        if (frame->merged_release_fence_fd.is_valid()) {
          frame->merged_release_fence_fd.reset(sync_merge(
              "", frame->merged_release_fence_fd.get(), fence.get()));
        } else {
          frame->merged_release_fence_fd = std::move(fence);
        }
        CHECK(frame->merged_release_fence_fd.is_valid(),
              base::NotFatalUntil::M163);
      }

      TRACE_EVENT_INSTANT("wayland", "OnExplicitBufferRelease", "frame_id",
                          frame->frame_id, "buffer_id", result->second->id());
      frame->submitted_buffers.erase(result);
      break;
    }
  }

  // A release means we may be able to send OnSubmission for previously
  // submitted buffers.
  MaybeProcessSubmittedFrames();
}

void WaylandFrameManager::OnWlBufferRelease(WaylandSurface* surface,
                                            wl_buffer* buffer,
                                            bool is_destruct) {
  CHECK(buffer, base::NotFatalUntil::M163);

  // Releases may not necessarily come in order, so search the submitted
  // buffers.
  for (const auto& frame : submitted_frames_) {
    auto result = frame->submitted_buffers.find(surface);
    if (result != frame->submitted_buffers.end() &&
        result->second->buffer() == buffer) {
      if (!is_destruct && result->second->sync_method() ==
                              WaylandBufferHandle::SyncMethod::kDMAFence) {
        base::ScopedFD fence =
            connection_->buffer_manager_host()->ExtractReleaseFence(
                result->second->id());

        if (fence.is_valid()) {
          if (frame->merged_release_fence_fd.is_valid()) {
            frame->merged_release_fence_fd.reset(sync_merge(
                "", frame->merged_release_fence_fd.get(), fence.get()));
          } else {
            frame->merged_release_fence_fd = std::move(fence);
          }
          CHECK(frame->merged_release_fence_fd.is_valid(),
                base::NotFatalUntil::M163);
        }
      }

      TRACE_EVENT_INSTANT("wayland", "OnWlBufferRelease", "frame_id",
                          frame->frame_id, "buffer_id", result->second->id());
      frame->submitted_buffers.erase(result);
      if (!is_destruct) {
        break;
      }
    }
  }

  // A release means we may be able to send OnSubmission for previously
  // submitted buffers.
  MaybeProcessSubmittedFrames();
}

void WaylandFrameManager::MaybeProcessSubmittedFrames() {
  if (submitted_frames_.empty())
    return;

  TRACE_EVENT0("wayland", "WaylandFrameManager::MaybeProcessSubmittedFrames");

  // Determine the range of frames in `submitted_frames_` that we want to send
  // OnSubmission. The range is specified by
  //   [`on_submission_begin`, `on_submission_begin` + `on_submission_count`).
  base::circular_deque<std::unique_ptr<WaylandFrame>>::iterator
      on_submission_begin;
  int32_t on_submission_count = 0;

  // We force an OnSubmission call for the very first buffer submitted,
  // otherwise buffers are not acked in a quiescent state. We keep track of
  // whether it has already been acked. A buffer may have already been acked
  // if it is the first buffer submitted and it is destroyed before being
  // explicitly released. In that case, don't send an OnSubmission.
  // Multiple unacked frames can also be present when Hide() moves pending
  // frames into an empty `submitted_frames_` queue before calling this method.
  if (!submitted_frames_.front()->submission_acked) {
    ProcessOldSubmittedFrame(submitted_frames_.front().get());
    on_submission_begin = submitted_frames_.begin();
    on_submission_count = 1;
  }

  // Buffers may be released out of order, but we need to provide the
  // guarantee that OnSubmission will be called in order of buffer submission.
  for (auto iter = submitted_frames_.begin();
       iter < submitted_frames_.end() - 1; ++iter) {
    // Treat a buffer as released if it has been explicitly released or
    // destroyed.
    bool all_buffers_released = (*iter)->submitted_buffers.empty();
    // We can send OnSubmission for the |iter + 1| if the buffers of |iter| are
    // all released.
    if (!all_buffers_released)
      break;

    // TODO(crbug.com/582622866): CHECK-exclusion: Convert to a CHECK once we
    // are confident it won't be triggered.
    DCHECK((*iter)->submission_acked);
    if ((*(iter + 1))->submission_acked)
      continue;

    // Prepare to call OnSubmission() for |iter + 1| since |iter| is fully
    // released.
    // We had to wait for this release because SwapCompletionCallback
    // indicates to the client that the buffers in previous frame is available
    // for reuse.
    ProcessOldSubmittedFrame((iter + 1)->get());
    if (on_submission_count == 0) {
      on_submission_begin = iter + 1;
    }
    on_submission_count++;
  }

  TRACE_EVENT_INSTANT("wayland", "Submission count", "count",
                      on_submission_count);

  if (on_submission_count > 0) {
    std::vector<wl::WaylandPresentationInfo> presentation_infos =
        GetReadyPresentations();

    for (int32_t i = 0; i < on_submission_count; ++i) {
      auto iter = on_submission_begin + i;

      gfx::GpuFenceHandle release_fence_handle;
      if (iter != submitted_frames_.begin()) {
        auto prev_iter = iter - 1;
        if ((*prev_iter)->merged_release_fence_fd.is_valid()) {
          release_fence_handle.Adopt(
              std::move((*prev_iter)->merged_release_fence_fd));
        }
      }

      TRACE_EVENT(
          "viz,benchmark,graphics.pipeline", "Graphics.Pipeline",
          perfetto::Flow::Global((*iter)->trace_id),
          [swap_trace_id = (*iter)->trace_id,
           frame_id = (*iter)->frame_id](perfetto::EventContext ctx) {
            auto* event =
                ctx.event<perfetto::protos::pbzero::ChromeTrackEvent>();
            auto* data = event->set_chrome_graphics_pipeline();
            data->set_step(perfetto::protos::pbzero::ChromeGraphicsPipeline::
                               StepName::STEP_BACKEND_FINISH_BUFFER_SWAP);
            data->set_display_trace_id(swap_trace_id),
                data->set_backend_frame_id(frame_id);
          });

      // The presentation info entries are sent with the last OnSubmission()
      // call.
      TRACE_EVENT_END("wayland", /*"WaylandFrameManager.PlaybackFrame"*/
                      perfetto::Track((*iter)->frame_id));
      auto swap_result = (*iter)->swap_result_recreate_buffers
                             ? gfx::SwapResult::SWAP_NAK_RECREATE_BUFFERS
                             : gfx::SwapResult::SWAP_ACK;
      connection_->buffer_manager_host()->OnSubmission(
          window_->GetWidget(), (*iter)->frame_id, swap_result,
          std::move(release_fence_handle),
          (i != on_submission_count - 1)
              ? std::vector<wl::WaylandPresentationInfo>()
              : presentation_infos);
    }
  }

  ClearProcessedSubmittedFrames();
  // TODO(crbug.com/582622866): CHECK-exclusion: Convert to a CHECK once we
  // are confident it won't be triggered.
  DCHECK_LE(submitted_frames_.size(), kMaxNumberOfFrames);

  UpdatePresentationFlushTimer();
}

void WaylandFrameManager::SetFakeFeedback(WaylandFrame* frame,
                                          base::TimeDelta interval) {
  CHECK(!frame->feedback.has_value() || frame->feedback->failed(),
        base::NotFatalUntil::M163);
  frame->feedback = frame->feedback.value_or(
      gfx::PresentationFeedback(base::TimeTicks::Now(), interval, 0));
}

base::TimeDelta WaylandFrameManager::GetOutputRefreshInterval() const {
  const auto* output_manager = connection_->wayland_output_manager();
  if (!output_manager) {
    return base::TimeDelta();
  }
  const auto output_id = window_->GetPreferredEnteredOutputId();
  const WaylandOutput* output = output_id
                                    ? output_manager->GetOutput(*output_id)
                                    : output_manager->GetPrimaryOutput();
  if (!output || output->GetMetrics().refresh_mhz <= 0) {
    return base::TimeDelta();
  }
  return base::Seconds(1000) / output->GetMetrics().refresh_mhz;
}

void WaylandFrameManager::ProcessOldSubmittedFrame(WaylandFrame* frame) {
  CHECK(!submitted_frames_.empty(), base::NotFatalUntil::M163);
  CHECK(!frame->submission_acked, base::NotFatalUntil::M163);
  CHECK(!frame->presentation_acked, base::NotFatalUntil::M163);
  CHECK(frame->pending_feedback || frame->feedback.has_value() ||
            !connection_->presentation(),
        base::NotFatalUntil::M163);
  frame->submission_acked = true;

  // If presentation feedback is not supported, use a fake feedback unless
  // feedback has already been set (e.g. when acking swaps without commit or
  // discarding a frame).
  if (!connection_->presentation() && !frame->feedback.has_value()) {
    SetFakeFeedback(frame, GetOutputRefreshInterval());
  }
}

std::vector<wl::WaylandPresentationInfo>
WaylandFrameManager::GetReadyPresentations() {
  std::vector<wl::WaylandPresentationInfo> results;
  for (auto& frame : submitted_frames_) {
    if (!frame->submission_acked || !frame->feedback.has_value()) {
      break;
    }
    if (frame->presentation_acked) {
      continue;
    }
    frame->presentation_acked = true;
    results.emplace_back(frame->frame_id, frame->feedback.value());
  }

  return results;
}

bool WaylandFrameManager::HaveReadyPresentations() const {
  for (auto& frame : submitted_frames_) {
    if (!frame->submission_acked || !frame->feedback.has_value()) {
      break;
    }
    if (frame->presentation_acked) {
      continue;
    }
    return true;
  }
  return false;
}

void WaylandFrameManager::ClearProcessedSubmittedFrames() {
  while (submitted_frames_.size() > 1 &&
         submitted_frames_.front()->submitted_buffers.empty() &&
         submitted_frames_.front()->presentation_acked) {
    CHECK(submitted_frames_.front()->submission_acked,
          base::NotFatalUntil::M163);
    submitted_frames_.pop_front();
  }
}

void WaylandFrameManager::FrameCallbackTimeout() {
  DVLOG(1) << "surface=" << window_->root_surface()->get_surface_id()
           << " frame callback timed out";
  frame_callback_freeze_detected_ = true;
  if (wl_frame_callback_ && !frame_callback_occluded_ &&
      UseFrameCallbackOcclusionFallback()) {
    frame_callback_timer_.Start(
        FROM_HERE,
        kFrameCallbackOcclusionTimeout -
            base::Milliseconds(kFrameCallbackTimeoutMs),
        this, &WaylandFrameManager::FrameCallbackOcclusionTimeout);
  }
  EvaluateShouldSkipFrameCallbacks();
}

void WaylandFrameManager::CreateBeginFrameSource() {
  CHECK(!begin_frame_source_, base::NotFatalUntil::M163);
  begin_frame_source_ =
      std::make_unique<BeginFrameSourceWayland>(window_, this);
}

uint32_t WaylandFrameManager::GetRootSurfaceId() const {
  auto* surface = window_->root_surface();
  return surface ? surface->get_surface_id() : 0u;
}

bool WaylandFrameManager::HasFrameWaitingToCommit() const {
  return !pending_frames_.empty();
}

void WaylandFrameManager::FreezeTimeout() {
  LOG(WARNING) << "Freeze detected, immediately release a frame";
  for (auto& frame : submitted_frames_) {
    if (frame->submitted_buffers.empty())
      continue;
    TRACE_EVENT_INSTANT("wayland", "FreezeTimeout", "frame_id",
                        frame->frame_id);
    frame->submitted_buffers.clear();
    MaybeProcessSubmittedFrames();
    return;
  }
  NOTREACHED();
}

void WaylandFrameManager::Hide() {
  if (wl_frame_callback_) {
    ResetFrameCallback();
  }

  // Some compositors keep buffers of an unmapped surface until the wl_surface
  // itself is destroyed (Mutter can skip buffer.release when the role is
  // destroyed, libweston keeps the last painted buffer when a newer one was
  // pending at the null commit). The root surface is reused after Show(), so
  // every buffer still held by a submitted frame must be released and its
  // OnSubmission fired, or OnSubmission for later frames never ships and the
  // window never reappears.
  for (auto& frame : submitted_frames_) {
    if (frame->submitted_buffers.empty()) {
      continue;
    }
    for (auto& submitted : frame->submitted_buffers) {
      submitted.second->OnExplicitRelease(submitted.first);
    }
    frame->submitted_buffers.clear();
    if (!frame->presentation_acked) {
      frame->feedback = gfx::PresentationFeedback::Failure();
    }
  }

  // Discard |pending_frames_| since they're not going to be used when hidden.
  for (auto& frame : pending_frames_) {
    DCHECK(frame) << "Can't perform Hide() during a frame playback.";
    frame->feedback = gfx::PresentationFeedback::Failure();
    submitted_frames_.push_back(std::move(frame));
  }
  pending_frames_.clear();

  if (begin_frame_source_) {
    begin_frame_source_->OnFrameCallbackUnavailable();
  }

  MaybeProcessSubmittedFrames();
  EvaluateShouldAckSwapWithoutCommit();
}

void WaylandFrameManager::SetVideoCapture() {
  ++video_capture_count_;
  OnVideoCaptureUpdate();
}

void WaylandFrameManager::ReleaseVideoCapture() {
  CHECK_GT(video_capture_count_, 0, base::NotFatalUntil::M163);
  --video_capture_count_;
  OnVideoCaptureUpdate();
}

void WaylandFrameManager::OnVideoCaptureUpdate() {
  DVLOG(1) << __func__
           << " surface=" << window_->root_surface()->get_surface_id()
           << " new capture count=" << video_capture_count_;
  auto weak_this = weak_factory_.GetWeakPtr();
  EvaluateShouldAckSwapWithoutCommit();
  if (!weak_this) {
    return;
  }
  if (!should_ack_swap_without_commit_) {
    // If we're not already ACK-ing swaps immediately, see if we should fallback
    // to not using frame callbacks when window is inactive during tab capture.
    EvaluateShouldSkipFrameCallbacks();
  }
}

void WaylandFrameManager::OnWindowSuspensionChanged() {
  DVLOG(1) << __func__
           << " surface=" << window_->root_surface()->get_surface_id()
           << " is_suspended=" << window_->IsSuspended();
  EvaluateShouldAckSwapWithoutCommit();
}

bool WaylandFrameManager::ShouldAckSwapWithoutCommit() const {
  const bool suspended = window_->IsSuspended();
  const bool hidden = !window_->IsVisible();
  // A hidden window has no shell role: Hide() unmaps it and clears
  // received_configure_event_, so no configure event and no frame callback
  // will arrive while it stays hidden. Holding its frames would stall the
  // swap ack forever and freeze frame production (viz treats an unacked swap
  // as a busy GPU), deadlocking embedders that wait for the first paint of a
  // hidden window before showing it and starving video capture. Ack those
  // swaps without committing so viz keeps advancing, matching X11 which acks
  // swaps while hidden. The configure check excludes a deferred hide, which
  // keeps the window mapped and committing until its activation token is used.
  const bool ack_for_no_shell_role =
      hidden && !window_->received_configure_event();
  // Video capture needs frames even while the compositor throttles a suspended
  // window.
  const bool ack_for_capture = video_capture_count_ > 0 && suspended;
  // --disable-backgrounding-occluded-windows only affects occluded windows,
  // not hidden ones, matching WebContentsImpl.
  const bool ack_for_occluded =
      suspended && !hidden && IsBackgroundingOccludedWindowsDisabled();
  return ack_for_no_shell_role || ack_for_capture || ack_for_occluded;
}

void WaylandFrameManager::EvaluateShouldAckSwapWithoutCommit() {
  bool prev_should_ack_swap_without_commit = should_ack_swap_without_commit_;
  should_ack_swap_without_commit_ = ShouldAckSwapWithoutCommit();
  if (begin_frame_source_) {
    // Frames acked without commit still feed the video capturer or an
    // unthrottled occluded window, so keep producing them while suspended.
    begin_frame_source_->SetProductionSuspended(
        window_->IsSuspended() && !should_ack_swap_without_commit_);
  }
  if (!prev_should_ack_swap_without_commit && should_ack_swap_without_commit_) {
    ResetFrameCallback();
    frame_callback_freeze_detected_ = false;
    should_skip_frame_callbacks_ = false;
    // Clear all submitted frames to be safe from blocked callbacks or buffers
    // for any of them.
    // For instance, even when kwin sends the suspended state it still blocks a
    // buffer from a submitted frame which is not guaranteed to be the last one.
    if (!submitted_frames_.empty()) {
      for (auto& frame : submitted_frames_) {
        frame->submitted_buffers.clear();
        if (!frame->feedback.has_value() || frame->feedback->failed()) {
          SetFakeFeedback(frame.get(), base::TimeDelta());
        }
      }
    }

    MaybeProcessSubmittedFrames();

    // Now we need to ensure pending frames are processed again.
    // It should be safe to do so as after this point frame callbacks will not
    // be used.
    auto weak_this = weak_factory_.GetWeakPtr();
    MaybeProcessPendingFrame();
    if (!weak_this) {
      return;
    }

    if (begin_frame_source_) {
      begin_frame_source_->OnFrameCallbackUnavailable();
    }
  }
}

void WaylandFrameManager::EvaluateShouldSkipFrameCallbacks() {
  bool prev_skip_frame_callbacks = should_skip_frame_callbacks_;
  // When video capture is active, the compositor can stop sending frame
  // callbacks [1]. Ideally an occlusion state is needed here in addition to the
  // video capture state. But wayland supports suspended state, which can be
  // sent with a delay after occlusion comes into effect, e.g. mutter sends
  // suspended state 3 seconds ater window is occluded [2] [3]. So as a
  // compromise fallback to not wait for frame callbacks to drive playback when
  // video capture is active if a frame callback is not received in a while.
  //
  // [1] https://wayland.app/protocols/wayland#wl_surface:request:frame
  // [2] https://gitlab.gnome.org/GNOME/mutter/-/issues/3663.
  // [3]
  // https://gitlab.gnome.org/GNOME/mutter/-/merge_requests/3019/diffs#0d2bb2c9a5b108a9e8d01556d3f3bf5d3e4ecca2_115_117
  should_skip_frame_callbacks_ =
      (video_capture_count_ > 0 || IsBackgroundingOccludedWindowsDisabled()) &&
      frame_callback_freeze_detected_;

  if (!prev_skip_frame_callbacks && should_skip_frame_callbacks_) {
    DVLOG(1) << "surface=" << window_->root_surface()->get_surface_id()
             << " will skip wait for frame callbacks";
    if (ShouldFakePresentationOnFrameCallbackFreeze()) {
      // Occluded surfaces that never receive xdg_toplevel::suspended (such as
      // wl_subsurface bubbles, xdg_popups, or windows on xdg_wm_base < v6) also
      // stop receiving wp_presentation_feedback. Leave pending_feedback intact
      // so real feedback still wins if it arrives before the flush timer fires.
      for (auto& frame : submitted_frames_) {
        if (!frame->feedback.has_value()) {
          SetFakeFeedback(frame.get(), base::TimeDelta());
        }
      }
      MaybeProcessSubmittedFrames();
    }
    // Now we need to ensure pending frames are processed again.
    // It should be safe to do so as after this point frame callbacks will no
    // longer be waited on.
    auto weak_this = weak_factory_.GetWeakPtr();
    MaybeProcessPendingFrame();
    if (!weak_this) {
      return;
    }

    if (begin_frame_source_) {
      begin_frame_source_->OnFrameCallbackUnavailable();
    }
  }
  DVLOG_IF(1, prev_skip_frame_callbacks && !should_skip_frame_callbacks_)
      << "surface=" << window_->root_surface()->get_surface_id()
      << " wait for frame callbacks again";
}

bool WaylandFrameManager::ShouldFakePresentationOnFrameCallbackFreeze() const {
  return connection_->presentation() && should_skip_frame_callbacks_ &&
         IsBackgroundingOccludedWindowsDisabled();
}

void WaylandFrameManager::ClearStates() {
  // Clear the previous fatal error message as it might have been set during
  // a playback.
  fatal_error_message_.clear();

  ResetFrameCallback();
  frame_callback_freeze_detected_ = false;
  should_skip_frame_callbacks_ = false;

  for (auto& frame : submitted_frames_) {
    for (auto& submitted : frame->submitted_buffers)
      submitted.second->OnExplicitRelease(submitted.first);
  }
  submitted_frames_.clear();

  for (auto& frame : pending_frames_) {
    DCHECK(frame)
        << "Can't perform OnChannelDestroyed() during a frame playback.";
  }
  pending_frames_.clear();

  presentation_flush_timer_.Stop();
}

// static
base::TimeDelta
WaylandFrameManager::GetPresentationFlushTimerDurationForTesting() {
  return kPresentationFlushTimerDuration;
}

// static
base::TimeDelta
WaylandFrameManager::GetFrameCallbackOcclusionTimeoutForTesting() {
  return kFrameCallbackOcclusionTimeout;
}

void WaylandFrameManager::UpdatePresentationFlushTimer() {
  if (HaveReadyPresentations()) {
    if (!presentation_flush_timer_.IsRunning()) {
      presentation_flush_timer_.Start(
          FROM_HERE, kPresentationFlushTimerDuration, this,
          &WaylandFrameManager::OnPresentationFlushTimerFired);
    }

    return;
  }

  if (presentation_flush_timer_.IsRunning()) {
    // There is no queued presentation. Decide whether to stop the presentation
    // flush timer.
    //
    // If we unconditionally stop the timer here, it is logically correct, but
    // often results in frequent timer starts and stops. Imagine we have
    // interleaved submissions and presentations:
    //   submission_1 - presentation_1 - submission_2 - presetnation_2 - ...
    // Then we will always start timer when we get presentation_i, and stop
    // timer when we get submission_(i+1), at which point we send an
    // OnSubmission IPC carrying both submission_(i+1) and presentation_i.
    //
    // In order to reduce timer starts/stops, here we choose not to stop the
    // timer, except for one case: when it gets close enough to the target time
    // of the timer. The reason is that if we don't stop the timer in this case,
    // it is likely to fire before the next submission, resulting in either
    //   (1) a no-op (if no presentation arrives before timer firing); or
    //   (2) an extra OnPresentation IPC (if a presentation arrives before timer
    //   firing), which could have been piggybacked by the next submission. This
    //   is an expensive case that we want to avoid.
    const base::TimeDelta remaining_delay =
        presentation_flush_timer_.desired_run_time() - base::TimeTicks::Now();
    if (remaining_delay <= kPresentationFlushTimerStopThreshold) {
      presentation_flush_timer_.Stop();
    }
  }
}

void WaylandFrameManager::OnPresentationFlushTimerFired() {
  std::vector<wl::WaylandPresentationInfo> presentation_infos =
      GetReadyPresentations();
  if (presentation_infos.empty()) {
    return;
  }
  connection_->buffer_manager_host()->OnPresentation(window_->GetWidget(),
                                                     presentation_infos);

  ClearProcessedSubmittedFrames();
}

}  // namespace ui
