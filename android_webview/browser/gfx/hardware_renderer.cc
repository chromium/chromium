// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/gfx/hardware_renderer.h"

#include <algorithm>
#include <iterator>
#include <memory>
#include <optional>
#include <utility>
#include <variant>

#include "android_webview/browser/gfx/aw_gl_surface.h"
#include "android_webview/browser/gfx/aw_vulkan_context_provider.h"
#include "android_webview/browser/gfx/display_scheduler_webview.h"
#include "android_webview/browser/gfx/display_webview.h"
#include "android_webview/browser/gfx/gpu_service_webview.h"
#include "android_webview/browser/gfx/overlay_processor_webview.h"
#include "android_webview/browser/gfx/parent_compositor_draw_constraints.h"
#include "android_webview/browser/gfx/render_thread_manager.h"
#include "android_webview/browser/gfx/root_frame_sink.h"
#include "android_webview/browser/gfx/skia_output_surface_dependency_webview.h"
#include "android_webview/browser/gfx/task_queue_webview.h"
#include "android_webview/browser/gfx/viz_compositor_thread_runner_webview.h"
#include "android_webview/common/aw_features.h"
#include "android_webview/common/aw_switches.h"
#include "android_webview/common/crash_reporter/crash_keys.h"
#include "base/android/android_info.h"
#include "base/cancelable_callback.h"
#include "base/command_line.h"
#include "base/compiler_specific.h"
#include "base/containers/circular_deque.h"
#include "base/feature_list.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_macros.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "base/system/sys_info.h"
#include "base/task/bind_post_task.h"
#include "base/trace_event/trace_event.h"
#include "components/crash/core/common/crash_key.h"
#include "components/viz/common/display/renderer_settings.h"
#include "components/viz/common/features.h"
#include "components/viz/common/frame_sinks/begin_frame_source.h"
#include "components/viz/common/frame_sinks/copy_output_request.h"
#include "components/viz/common/frame_timing_details_map.h"
#include "components/viz/common/quads/compositor_frame.h"
#include "components/viz/common/quads/solid_color_draw_quad.h"
#include "components/viz/common/quads/surface_draw_quad.h"
#include "components/viz/common/surfaces/local_surface_id.h"
#include "components/viz/common/surfaces/parent_local_surface_id_allocator.h"
#include "components/viz/service/display/display_client.h"
#include "components/viz/service/display/display_scheduler.h"
#include "components/viz/service/display/frame_interval_decider.h"
#include "components/viz/service/display/overlay_processor_stub.h"
#include "components/viz/service/display_embedder/skia_output_surface_dependency.h"
#include "components/viz/service/display_embedder/skia_output_surface_impl.h"
#include "components/viz/service/frame_sinks/compositor_frame_sink_support.h"
#include "components/viz/service/frame_sinks/frame_sink_manager_impl.h"
#include "gpu/command_buffer/service/shared_context_state.h"
#include "gpu/config/gpu_finch_features.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/gpu/ganesh/GrDirectContext.h"
#include "third_party/skia/include/gpu/ganesh/GrTypes.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/transform.h"
#include "ui/gfx/gpu_fence.h"
#include "ui/gl/gl_bindings.h"
#include "ui/gl/gl_context.h"
#include "ui/gl/gl_display.h"
#include "ui/gl/gl_share_group.h"
#include "ui/gl/gl_surface.h"
#include "ui/gl/gl_surface_egl.h"
#include "ui/gl/init/gl_factory.h"

namespace android_webview {
namespace {

BASE_FEATURE(kDrawAndSwapInjectLatency, base::FEATURE_DISABLED_BY_DEFAULT);

class ScopedAcquireExternalContext {
 public:
  ScopedAcquireExternalContext(gpu::SharedContextState* state,
                               gl::GLSurface* surface,
                               bool is_angle)
      : state_(state), surface_(surface), is_angle_(is_angle) {
    // Avoid acquiring or making GL/ANGLE calls if the context was already
    // marked lost (e.g., by an earlier failure or another WebView sharing
    // `state_`).
    if (state_->context_lost()) {
      return;
    }

    if (is_angle_) {
      // When using ANGLE, need to make sure ANGLE's internals are in sync
      // with the external context.

      // If the context has changed, make sure it gets current now.
      if (!state_->context()->IsCurrent(surface_)) {
        if (!state_->MakeCurrent(surface_)) {
          return;
        }
      } else if (state_->CheckResetStatus(/*needs_gl=*/false)) {
        // Even if ANGLE considers `surface_` current, poll reset status so a
        // driver reset or GL_OUT_OF_MEMORY since the last draw is detected
        // before acquiring the external context.
        return;
      }

      eglAcquireExternalContextANGLE(state_->display()->GetDisplay(),
                                     surface_->GetHandle());
      acquired_ = true;
    } else {
      // When not using ANGLE, fake context and surface are used, so the
      // MakeCurrent calls are cheap.
      acquired_ = state_->MakeCurrent(surface_);
    }
  }
  ~ScopedAcquireExternalContext() {
    // Only release if context acquisition succeeded.
    if (!acquired_) {
      return;
    }
    if (is_angle_) {
      eglReleaseExternalContextANGLE(state_->display()->GetDisplay());
    } else {
      state_->ReleaseCurrent(surface_);
    }
  }

  // Returns true if the context is healthy and acquired; callers must check
  // this before dispatching GPU or Viz work.
  bool acquired() const { return acquired_; }

 private:
  const raw_ptr<gpu::SharedContextState> state_;
  raw_ptr<gl::GLSurface> surface_;
  const bool is_angle_;
  bool acquired_ = false;
};

void MoveCopyRequests(CopyOutputRequestQueue* from,
                      CopyOutputRequestQueue* to) {
  std::move(from->begin(), from->end(), std::back_inserter(*to));
  from->clear();
}

// Purges unlocked Skia GPU resources on non-final teardown when another WebView
// keeps `context_state` alive. WebView RenderThread has no
// SingleThreadTaskRunner for GrCacheController::PurgeGrCache(), so unlocked
// resources from a closed WebView would otherwise remain pinned in the shared
// cache. Uses checkAsyncWorkCompletion() + purgeUnlockedResources() rather than
// freeGpuResources() so active glyph atlases stay warm for surviving WebViews,
// and flushes GL afterward so mobile drivers (e.g. Mali) reclaim deleted
// allocations promptly even while surviving WebViews are idle.
void PurgeSharedContextCacheOnTeardown(gpu::SharedContextState& context_state,
                                       bool is_angle_over_gl) {
  if (context_state.HasOneRef() || context_state.context_lost() ||
      !context_state.gr_context()) {
    return;
  }
  auto purge_and_flush = [&context_state]() {
    context_state.gr_context()->checkAsyncWorkCompletion();
    context_state.gr_context()->purgeUnlockedResources(
        GrPurgeResourceOptions::kAllResources);
    if (context_state.GrContextIsGL() && gl::g_current_gl_context) {
      gl::g_current_gl_context->glFlushFn();
    }
  };
  if (is_angle_over_gl) {
    // On ANGLE, bracket GL work with external context acquire/release so ANGLE
    // syncs from and restores HWUI's native GL state.
    gl::GLSurface* surface =
        context_state.context() ? context_state.surface() : nullptr;
    if (surface && surface->GetHandle() && context_state.display() &&
        context_state.MakeCurrent(surface)) {
      eglAcquireExternalContextANGLE(context_state.display()->GetDisplay(),
                                     surface->GetHandle());
      purge_and_flush();
      eglReleaseExternalContextANGLE(context_state.display()->GetDisplay());
    }
  } else if (context_state.MakeCurrent(nullptr)) {
    purge_and_flush();
  }
}

viz::BeginFrameArgs NewerBeginFrameArgs(const viz::BeginFrameArgs& args1,
                                        const viz::BeginFrameArgs& args2) {
  return args1.frame_id.IsNextInSequenceTo(args2.frame_id) ? args1 : args2;
}

enum WebViewDrawAndSubmissionType : uint8_t {
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  kNoInvalidateNoSubmissionSameParams = 0,
  kNoInvalidateNoSubmissionDifferentParams = 1,
  kNoInvalidateSubmittedFrameSameParams = 2,
  kNoInvalidateSubmittedFrameDifferentParams = 3,
  kInvalidateNoSubmissionSameParams = 4,
  kInvalidateNoSubmissionDifferentParams = 5,
  kInvalidateSubmittedFrameSameParams = 6,
  kInvalidateSubmittedFrameDifferentParams = 7,
  kMaxValue = kInvalidateSubmittedFrameDifferentParams
};

WebViewDrawAndSubmissionType GetDrawAndSubmissionType(bool invalidated,
                                                      bool submitted_frame,
                                                      bool params_changed) {
  if (invalidated) {
    if (submitted_frame) {
      return params_changed ? kInvalidateSubmittedFrameDifferentParams
                            : kInvalidateSubmittedFrameSameParams;
    } else {
      return params_changed ? kInvalidateNoSubmissionDifferentParams
                            : kInvalidateNoSubmissionSameParams;
    }
  } else {
    if (submitted_frame) {
      return params_changed ? kNoInvalidateSubmittedFrameDifferentParams
                            : kNoInvalidateSubmittedFrameSameParams;
    } else {
      return params_changed ? kNoInvalidateNoSubmissionDifferentParams
                            : kNoInvalidateNoSubmissionSameParams;
    }
  }
}

}  // namespace

class HardwareRenderer::OnViz : public viz::DisplayClient {
 public:
  using PendingPresentation = base::RefCountedData<
      std::pair<gl::GLSurface::PresentationCallback,
                std::optional<gfx::SurfaceControl::TransactionStats>>>;

  static std::unique_ptr<OnViz> Create(
      OutputSurfaceProviderWebView* output_surface_provider,
      const scoped_refptr<RootFrameSink>& root_frame_sink,
      RenderThreadManager* render_thread_manager);

  OnViz(OutputSurfaceProviderWebView* output_surface_provider,
        const scoped_refptr<RootFrameSink>& root_frame_sink,
        RenderThreadManager* render_thread_manager,
        std::unique_ptr<viz::DisplayCompositorMemoryAndTaskController>
            display_controller,
        std::unique_ptr<viz::OutputSurface> output_surface);

  OnViz(const OnViz&) = delete;
  OnViz& operator=(const OnViz&) = delete;

  ~OnViz() override;

  void DrawAndSwapOnViz(const gfx::Size& viewport,
                        const gfx::Rect& clip,
                        const gfx::Transform& transform,
                        const viz::SurfaceId& child_id,
                        float device_scale_factor,
                        const gfx::ColorSpace& color_space,
                        bool overlays_enabled_by_hwui,
                        ChildFrame* child_frame);
  void PostDrawOnViz(viz::FrameTimingDetailsMap* timing_details,
                     std::vector<pid_t>* rendering_thread_ids,
                     base::TimeDelta* preferred_frame_interval);
  void RemoveOverlaysOnViz();
  void EnqueuePendingPresentationOnViz(
      scoped_refptr<PendingPresentation> pending) {
    DCHECK_CALLED_ON_VALID_THREAD(viz_thread_checker_);
    pending_presentations_.push_back(std::move(pending));
  }
  void OnPresentationCallbackOnViz(scoped_refptr<PendingPresentation> pending,
                                   gl::GLSurface::PresentationCallback cb) {
    DCHECK_CALLED_ON_VALID_THREAD(viz_thread_checker_);
    pending->data.first = std::move(cb);
    pending.reset();
    CheckPendingPresentationsOnViz();
  }
  void OnTransactionCompleteOnViz(scoped_refptr<PendingPresentation> pending,
                                  gfx::SurfaceControl::TransactionStats stats) {
    DCHECK_CALLED_ON_VALID_THREAD(viz_thread_checker_);
    pending->data.second = std::move(stats);
    pending.reset();
    CheckPendingPresentationsOnViz();
  }
  base::WeakPtr<OnViz> GetWeakPtr() const { return weak_ptr_; }

  OverlayProcessorWebView* overlay_processor() {
    return overlay_processor_webview_;
  }

  // viz::DisplayClient overrides.
  void DisplayOutputSurfaceLost() override {
    // Context loss is already handled deterministically on RenderThread via
    // HardwareRenderer::CrashOnContextLoss(). So there is no need to handle it
    // on Viz thread.
  }
  void DisplayWillDrawAndSwap(
      bool will_draw_and_swap,
      viz::AggregatedRenderPassList* render_passes) override;
  void DisplayDidDrawAndSwap() override {}
  void DisplayDidReceiveCALayerParams(
      gfx::CALayerParams ca_layer_params) override {}
  void DisplayDidCompleteSwapWithSize(const gfx::Size& pixel_size) override {}
  void DisplayAddChildWindowToBrowser(
      gpu::SurfaceHandle child_window) override {}
  void SetWideColorEnabled(bool enabled) override {}

 private:
  void CheckPendingPresentationsOnViz();
  void SendFrameTimingDetailsOnViz() {
    DCHECK_CALLED_ON_VALID_THREAD(viz_thread_checker_);
    render_thread_manager_->PostFrameTimingDetailsToChildCompositorOnViz(
        child_surface_id_.frame_sink_id(),
        without_gpu_->TakeChildFrameTimingDetailsMap());
  }
  viz::FrameSinkManagerImpl* GetFrameSinkManager();

  scoped_refptr<RootFrameSink> without_gpu_;
  const raw_ptr<RenderThreadManager> render_thread_manager_;

  const viz::FrameSinkId frame_sink_id_;
  viz::LocalSurfaceId root_local_surface_id_;
  std::unique_ptr<viz::BeginFrameSource> stub_begin_frame_source_;
  std::unique_ptr<DisplayWebView> display_;

  std::unique_ptr<viz::HitTestAggregator> hit_test_aggregator_;
  viz::SurfaceId child_surface_id_;
  const bool viz_frame_submission_;

  // Initialized in ctor and never changes, so it's safe to access from both
  // threads. Can be null, if overlays are disabled.
  raw_ptr<OverlayProcessorWebView> overlay_processor_webview_ = nullptr;

  base::PlatformThreadId browser_io_thread_id_ = base::kInvalidThreadId;

  base::TimeDelta preferred_frame_interval_;

  base::circular_deque<scoped_refptr<PendingPresentation>>
      pending_presentations_;
  base::CancelableOnceClosure check_pending_presentations_task_;

  // The color for the gutter that the app's top controls leave above the page:
  // the background of the last frame from the child compositor. White until
  // there is one, like the child Surface.
  SkColor4f top_controls_gutter_color_ = SkColors::kWhite;

  THREAD_CHECKER(viz_thread_checker_);
  base::WeakPtr<OnViz> weak_ptr_;
  base::WeakPtrFactory<OnViz> weak_factory_{this};
};

// static
std::unique_ptr<HardwareRenderer::OnViz> HardwareRenderer::OnViz::Create(
    OutputSurfaceProviderWebView* output_surface_provider,
    const scoped_refptr<RootFrameSink>& root_frame_sink,
    RenderThreadManager* render_thread_manager) {
  std::unique_ptr<viz::DisplayCompositorMemoryAndTaskController>
      display_controller = output_surface_provider->CreateDisplayController();
  std::unique_ptr<viz::OutputSurface> output_surface =
      output_surface_provider->CreateOutputSurface(display_controller.get());
  if (!output_surface) {
    LOG(ERROR) << "Failed to create SkiaOutputSurface.";
    return nullptr;
  }
  return std::make_unique<OnViz>(
      output_surface_provider, root_frame_sink, render_thread_manager,
      std::move(display_controller), std::move(output_surface));
}

HardwareRenderer::OnViz::OnViz(
    OutputSurfaceProviderWebView* output_surface_provider,
    const scoped_refptr<RootFrameSink>& root_frame_sink,
    RenderThreadManager* render_thread_manager,
    std::unique_ptr<viz::DisplayCompositorMemoryAndTaskController>
        display_controller,
    std::unique_ptr<viz::OutputSurface> output_surface)
    : without_gpu_(root_frame_sink),
      render_thread_manager_(render_thread_manager),
      frame_sink_id_(without_gpu_->root_frame_sink_id()),
      viz_frame_submission_(::features::IsUsingVizFrameSubmissionForWebView()) {
  DCHECK_CALLED_ON_VALID_THREAD(viz_thread_checker_);
  weak_ptr_ = weak_factory_.GetWeakPtr();

  stub_begin_frame_source_ = std::make_unique<viz::StubBeginFrameSource>();

  display_ = DisplayWebView::Create(
      output_surface_provider->renderer_settings(),
      output_surface_provider->debug_settings(), frame_sink_id_,
      std::move(display_controller), std::move(output_surface),
      GetFrameSinkManager(), without_gpu_.get());
  display_->Initialize(this, GetFrameSinkManager()->surface_manager());
  overlay_processor_webview_ = display_->overlay_processor();

  display_->SetVisible(true);
  display_->DisableGPUAccessByDefault();

  if (viz::FrameIntervalDecider* decider = display_->frame_interval_decider()) {
    viz::FrameIntervalDecider::Settings settings;
    std::vector<std::unique_ptr<viz::FrameIntervalMatcher>> matchers;
    matchers.push_back(std::make_unique<viz::InputBoostMatcher>());
    matchers.push_back(std::make_unique<viz::OnlyVideoMatcher>());
    matchers.push_back(std::make_unique<viz::OnlyAnimatingImageMatcher>());

    // Raw `self` pointer is safe because this owns viz::Display which owns
    // viz::FrameIntervalDecider. So this pointer is guaranteed to be valid for
    // the lifetime of viz::FrameIntervalDecider.
    settings.result_callback = base::BindRepeating(
        [](HardwareRenderer::OnViz* self,
           viz::FrameIntervalDecider::Result result,
           viz::FrameIntervalMatcherType matcher_type) {
          self->preferred_frame_interval_ = std::visit(
              absl::Overload(
                  [](viz::FrameIntervalDecider::FrameIntervalClass
                         frame_interval_class) {
                    // Zero currently is interpreted by WebView as no
                    // opinion, which allows system to use its
                    // default heuristics.
                    return base::Milliseconds(0);
                  },
                  [](viz::FrameIntervalDecider::ResultInterval interval) {
                    return interval.interval;
                  }),
              result);
        },
        this);
    decider->UpdateSettings(std::move(settings), std::move(matchers));
  }
}

HardwareRenderer::OnViz::~OnViz() {
  DCHECK_CALLED_ON_VALID_THREAD(viz_thread_checker_);
  if (child_surface_id_.is_valid()) {
    without_gpu_->EvictChildSurface(child_surface_id_);
  }

  if (root_local_surface_id_.is_valid()) {
    without_gpu_->EvictRootSurface(root_local_surface_id_);
  }

  GetFrameSinkManager()->surface_manager()->GarbageCollectSurfaces();
}

void HardwareRenderer::OnViz::DrawAndSwapOnViz(
    const gfx::Size& viewport,
    const gfx::Rect& clip,
    const gfx::Transform& transform,
    const viz::SurfaceId& child_id,
    float device_scale_factor,
    const gfx::ColorSpace& color_space,
    bool overlays_enabled_by_hwui,
    ChildFrame* child_frame) {
  TRACE_EVENT1("android_webview", "HardwareRenderer::DrawAndSwap", "child_id",
               child_id.ToString());
  DCHECK_CALLED_ON_VALID_THREAD(viz_thread_checker_);
  DCHECK(child_id.is_valid());
  DCHECK(child_frame);

  if (child_frame->frame) {
    DCHECK(!viz_frame_submission_);
    DCHECK(!child_frame->rendered);
    // Browser thread is trusted, and can be saved straight away.
    // Renderer threads are not trusted, and need to go through verification
    // in SubmitChildCompositorFrame before being reported to the ADPF session.
    browser_io_thread_id_ = child_frame->browser_io_thread_id;
    top_controls_gutter_color_ =
        child_frame->frame->metadata.root_background_color;
    without_gpu_->SubmitChildCompositorFrame(child_frame);
  }

  gfx::Size frame_size = without_gpu_->GetChildFrameSize();

  if (!child_frame->copy_requests.empty()) {
    viz::FrameSinkManagerImpl* manager = GetFrameSinkManager();
    CopyOutputRequestQueue requests;
    requests.swap(child_frame->copy_requests);
    for (auto& copy_request : requests) {
      manager->RequestCopyOfOutput(child_id, std::move(copy_request),
                                   /*capture_exact_surface_id=*/false,
                                   base::TimeDelta());
    }
  }

  if (overlay_processor_webview_) {
    overlay_processor_webview_->SetOverlaysEnabledByHWUI(
        overlays_enabled_by_hwui);
  }

  gfx::DisplayColorSpaces display_color_spaces(
      color_space.IsValid() ? color_space : gfx::ColorSpace::CreateSRGB());
  display_->SetDisplayColorSpaces(display_color_spaces);

  // Create a frame with a single SurfaceDrawQuad referencing the child
  // Surface and transformed using the given transform.
  auto render_pass = viz::CompositorRenderPass::Create();
  render_pass->SetNew(viz::CompositorRenderPassId{1}, gfx::Rect(viewport), clip,
                      gfx::Transform());
  render_pass->has_transparent_background = false;

  // Draw the child Surface below the visible part of the app's top controls.
  // The child frame stays as large as the view: its compositor shortens the
  // page's viewport inside the frame by the shown height, so the rows that
  // move past the bottom of the view are below that viewport.
  const int top_offset = std::clamp(child_frame->top_controls_visible_height, 0,
                                    frame_size.height());
  const gfx::Rect visible_rect(frame_size.width(),
                               frame_size.height() - top_offset);

  viz::SharedQuadState* quad_state =
      render_pass->CreateAndAppendSharedQuadState();
  quad_state->quad_to_target_transform = transform;
  // The offset is in the view's own space, so the view's transform applies to
  // it as well.
  quad_state->quad_to_target_transform.Translate(0, top_offset);
  quad_state->quad_layer_rect = gfx::Rect(frame_size);
  quad_state->visible_quad_layer_rect = visible_rect;
  quad_state->opacity = 1.f;

  viz::SurfaceDrawQuad* surface_quad =
      render_pass->CreateAndAppendDrawQuad<viz::SurfaceDrawQuad>();
  surface_quad->SetNew(quad_state, gfx::Rect(quad_state->quad_layer_rect),
                       visible_rect, viz::SurfaceRange(std::nullopt, child_id),
                       SkColors::kWhite,
                       /*stretch_content_to_fill_bounds=*/false);

  // Fill the gutter above the child Surface with the page's background, unless
  // that is fully transparent.
  if (top_offset > 0 && top_controls_gutter_color_.fA != 0.0f) {
    const gfx::Rect gutter_rect(frame_size.width(), top_offset);
    viz::SharedQuadState* gutter_state =
        render_pass->CreateAndAppendSharedQuadState();
    gutter_state->quad_to_target_transform = transform;
    gutter_state->quad_layer_rect = gutter_rect;
    gutter_state->visible_quad_layer_rect = gutter_rect;
    gutter_state->are_contents_opaque = top_controls_gutter_color_.isOpaque();
    gutter_state->opacity = 1.0f;
    render_pass->CreateAndAppendDrawQuad<viz::SolidColorDrawQuad>()->SetNew(
        gutter_state, gutter_rect, gutter_rect, top_controls_gutter_color_,
        /*anti_aliasing_off=*/false);
  }

  viz::CompositorFrame frame;
  // We draw synchronously, so acknowledge a manual BeginFrame.
  frame.metadata.begin_frame_ack =
      viz::BeginFrameAck::CreateManualAckWithDamage();
  frame.render_pass_list.push_back(std::move(render_pass));
  frame.metadata.device_scale_factor = device_scale_factor;

  if (child_surface_id_ != child_id) {
    if (child_surface_id_.frame_sink_id() != child_id.frame_sink_id()) {
      hit_test_aggregator_ = std::make_unique<viz::HitTestAggregator>(
          GetFrameSinkManager()->hit_test_manager(), GetFrameSinkManager(),
          display_.get(), child_id.frame_sink_id());
    }
    child_surface_id_ = child_id;
    GetFrameSinkManager()->surface_manager()->GarbageCollectSurfaces();
  }

  {
    std::vector<viz::SurfaceRange> child_ranges;
    child_ranges.emplace_back(child_surface_id_);
    frame.metadata.referenced_surfaces = std::move(child_ranges);
  }

  const auto& local_surface_id =
      without_gpu_->SubmitRootCompositorFrame(std::move(frame));

  auto root_surface_id =
      viz::SurfaceId(without_gpu_->root_frame_sink_id(), local_surface_id);

  const auto& current_frame_id = child_frame->begin_frame_args.frame_id;
  const auto& root_frame_sink_id = root_surface_id.frame_sink_id();
  const auto& child_frame_sink_id = child_surface_id_.frame_sink_id();

  // Each OnDraw on UI we get new ChildFrame. Without OnDraw we can't modify
  // contents of the webview or it will break HWUI damage tracking, so only
  // commit if the frame is new.
  const bool commit_child_frames = !child_frame->rendered;

  base::flat_set<viz::SurfaceId> manual_surfaces;
  auto commit_predicate = [&](const viz::SurfaceId& surface_id,
                              const viz::BeginFrameId& frame_id) {
    const bool is_root_surface =
        surface_id.frame_sink_id() == root_frame_sink_id;
    const bool is_main_renderer_surface =
        surface_id.frame_sink_id() == child_frame_sink_id;

    // If we have uncommitted main renderer frame, `commit_child_frames`
    // must be true.
    CHECK(!is_main_renderer_surface || commit_child_frames);

    if (!commit_child_frames) {
      // Commit only root frame, all child surfaces can be committed only
      // if we did have Draw on UI thread.
      return is_root_surface;
    }

    // Always commit frame from different begin frame sources, because we
    // can't order with them.
    if (frame_id.source_id != current_frame_id.source_id) {
      // We always should have single source_id except for the manual
      // acks.
      DCHECK_EQ(frame_id.source_id, viz::BeginFrameArgs::kManualSourceId);

      // For manual acks commit only one frame at time to avoid excessive
      // frame drops.
      auto [_, inserted] = manual_surfaces.insert(surface_id);
      return inserted;
    }

    // Commit all frames that are older than current one.
    if (frame_id.sequence_number < current_frame_id.sequence_number) {
      return true;
    }

    // All clients except main renderer and root surface are frame behind.
    const bool is_frame_behind = !is_main_renderer_surface && !is_root_surface;

    // If this surface is not frame behind, commit it for current frame
    // too.
    if (!is_frame_behind &&
        frame_id.sequence_number == current_frame_id.sequence_number) {
      return true;
    }

    return false;
  };

  GetFrameSinkManager()->surface_manager()->CommitFramesInRangeRecursively(
      viz::SurfaceRange(root_surface_id), commit_predicate);

  if (root_local_surface_id_ != local_surface_id) {
    root_local_surface_id_ = local_surface_id;
    display_->SetLocalSurfaceId(local_surface_id, device_scale_factor);
  }

  display_->Resize(viewport);
  display_->SetOutputSurfaceClipRect(clip);

  auto now = base::TimeTicks::Now();
  viz::DrawAndSwapParams params;
  params.begin_frame_args.frame_time = now;
  params.expected_display_time = now;
  display_->DrawAndSwap(params);

  child_frame->rendered = true;
  without_gpu_->SetContainedSurfaces(display_->GetContainedSurfaceIds());
}

void HardwareRenderer::OnViz::CheckPendingPresentationsOnViz() {
  DCHECK_CALLED_ON_VALID_THREAD(viz_thread_checker_);
  check_pending_presentations_task_.Cancel();
  bool processed_any = false;
  while (!pending_presentations_.empty()) {
    auto& [callback, stats] = pending_presentations_.front()->data;
    if (!callback) {
      if (!pending_presentations_.front()->HasOneRef()) {
        break;
      }
      pending_presentations_.pop_front();
      continue;
    }
    if (!stats.has_value()) {
      break;
    }
    base::TimeTicks signal_time;
    auto status = stats->present_fence.is_valid()
                      ? gfx::GpuFence::GetStatusChangeTime(
                            stats->present_fence.get(), &signal_time)
                      : gfx::GpuFence::kInvalid;
    if (status == gfx::GpuFence::kNotSignaled) {
      break;
    }
    const bool valid = status != gfx::GpuFence::kInvalid;
    if (!valid) {
      signal_time = stats->latch_time.is_null() ? base::TimeTicks::Now()
                                                : stats->latch_time;
    }
    gfx::PresentationFeedback feedback(
        signal_time, base::TimeDelta(),
        valid ? (gfx::PresentationFeedback::kHWCompletion |
                 gfx::PresentationFeedback::kVSync)
              : 0u);
    feedback.latch_timestamp = stats->latch_time;
    std::move(callback).Run(feedback);
    pending_presentations_.pop_front();
    processed_any = true;
  }
  auto* task_runner =
      VizCompositorThreadRunnerWebView::GetInstance()->task_runner();
  if (processed_any) {
    task_runner->PostTask(FROM_HERE,
                          base::BindOnce(&OnViz::SendFrameTimingDetailsOnViz,
                                         weak_factory_.GetWeakPtr()));
  }
  if (!pending_presentations_.empty() &&
      pending_presentations_.front()->data.second.has_value()) {
    check_pending_presentations_task_.Reset(base::BindOnce(
        &OnViz::CheckPendingPresentationsOnViz, weak_factory_.GetWeakPtr()));
    task_runner->PostDelayedTask(FROM_HERE,
                                 check_pending_presentations_task_.callback(),
                                 base::Seconds(1) / 60);
  }
}

void HardwareRenderer::OnViz::PostDrawOnViz(
    viz::FrameTimingDetailsMap* timing_details,
    std::vector<pid_t>* rendering_thread_ids,
    base::TimeDelta* preferred_frame_interval) {
  *timing_details = without_gpu_->TakeChildFrameTimingDetailsMap();

  auto renderer_thread_ids = without_gpu_->GetChildFrameRendererThreadIds();
  *rendering_thread_ids = std::vector<pid_t>();
  rendering_thread_ids->reserve(renderer_thread_ids.size());
  std::transform(renderer_thread_ids.begin(), renderer_thread_ids.end(),
                 std::back_inserter(*rendering_thread_ids),
                 [](const base::PlatformThreadId& tid) { return tid.raw(); });

  auto gpu_thread_ids =
      VizCompositorThreadRunnerWebView::GetInstance()->GetThreadIds();
  std::transform(gpu_thread_ids.begin(), gpu_thread_ids.end(),
                 std::back_inserter(*rendering_thread_ids),
                 [](const base::PlatformThreadId& tid) { return tid.raw(); });

  if (browser_io_thread_id_ != base::kInvalidThreadId) {
    rendering_thread_ids->push_back(browser_io_thread_id_.raw());
  }

  *preferred_frame_interval = preferred_frame_interval_;
}

void HardwareRenderer::OnViz::RemoveOverlaysOnViz() {
  if (overlay_processor_webview_) {
    overlay_processor_webview_->RemoveOverlays();
  }
}

viz::FrameSinkManagerImpl* HardwareRenderer::OnViz::GetFrameSinkManager() {
  DCHECK_CALLED_ON_VALID_THREAD(viz_thread_checker_);
  return VizCompositorThreadRunnerWebView::GetInstance()->GetFrameSinkManager();
}


void HardwareRenderer::OnViz::DisplayWillDrawAndSwap(
    bool will_draw_and_swap,
    viz::AggregatedRenderPassList* render_passes) {
  DCHECK_CALLED_ON_VALID_THREAD(viz_thread_checker_);
  hit_test_aggregator_->Aggregate(child_surface_id_);
}

// static
bool HardwareRenderer::CanUseOverlays(OverlaysParams::Mode overlays_mode,
                                      AwGLSurface* gl_surface) {
  return overlays_mode == OverlaysParams::Mode::Enabled &&
         (!gl_surface || !gl_surface->IsDrawingToFBO());
}

// static
ChildFrameQueue HardwareRenderer::WaitAndPruneFrameQueue(
    ChildFrameQueue* child_frames_ptr) {
  ChildFrameQueue& child_frames = *child_frames_ptr;
  ChildFrameQueue pruned_frames;
  if (child_frames.empty()) {
    return pruned_frames;
  }

  // First find the last non-empty frame.
  int remaining_frame_index = -1;
  for (size_t i = 0; i < child_frames.size(); ++i) {
    auto& child_frame = *child_frames[i];
    child_frame.WaitOnFutureIfNeeded();
    if (child_frame.frame) {
      remaining_frame_index = i;
    }
  }
  // If all empty, keep the last one.
  if (remaining_frame_index < 0) {
    remaining_frame_index = child_frames.size() - 1;
  }

  // Prune end.
  while (child_frames.size() > static_cast<size_t>(remaining_frame_index + 1)) {
    std::unique_ptr<ChildFrame> frame = std::move(child_frames.back());
    child_frames.pop_back();
    MoveCopyRequests(&frame->copy_requests,
                     &child_frames[remaining_frame_index]->copy_requests);

    // If we're dropping frames at the end, we need update begin frame args.
    child_frames[remaining_frame_index]->begin_frame_args = NewerBeginFrameArgs(
        child_frames[remaining_frame_index]->begin_frame_args,
        frame->begin_frame_args);
    // We shouldn't get rendered frames here.
    DCHECK(!frame->frame);
    DCHECK(!frame->rendered);
  }
  DCHECK_EQ(static_cast<size_t>(remaining_frame_index),
            child_frames.size() - 1);

  // Prune front.
  while (child_frames.size() > 1) {
    std::unique_ptr<ChildFrame> frame = std::move(child_frames.front());
    child_frames.pop_front();
    MoveCopyRequests(&frame->copy_requests,
                     &child_frames.back()->copy_requests);
    // We shouldn't drop newer frames.
    DCHECK(!frame->begin_frame_args.frame_id.IsNextInSequenceTo(
        child_frames.back()->begin_frame_args.frame_id));
    // We shouldn't get rendered frames here.
    DCHECK(!frame->rendered);
    if (frame->frame) {
      pruned_frames.emplace_back(std::move(frame));
    }
  }
  return pruned_frames;
}


HardwareRenderer::HardwareRenderer(RenderThreadManager* state,
                                   RootFrameSinkGetter root_frame_sink_getter,
                                   AwVulkanContextProvider* context_provider)
    : render_thread_manager_(state),
      last_egl_context_(eglGetCurrentContext()),
      output_surface_provider_(context_provider) {
  DCHECK_CALLED_ON_VALID_THREAD(render_thread_checker_);

  if (base::FeatureList::IsEnabled(::features::kWebViewEnableADPF)) {
    std::string soc_allowlist =
        ::features::kWebViewADPFSocManufacturerAllowlist.Get();
    std::string soc = base::SysInfo::SocManufacturer();
    report_rendering_threads_ =
        ::features::ShouldUseAdpfForSoc(soc_allowlist, soc);
  }

  CrashOnContextLoss();

  VizCompositorThreadRunnerWebView::GetInstance()->ScheduleOnVizAndBlock(
      base::BindOnce(&HardwareRenderer::InitializeOnViz, base::Unretained(this),
                     std::move(root_frame_sink_getter)));

  CrashOnContextLoss();
}

void HardwareRenderer::InitializeOnViz(
    RootFrameSinkGetter root_frame_sink_getter) {
  scoped_refptr<RootFrameSink> root_frame_sink =
      std::move(root_frame_sink_getter).Run();
  if (root_frame_sink) {
    on_viz_ = OnViz::Create(&output_surface_provider_,
                            std::move(root_frame_sink), render_thread_manager_);
  }
}

HardwareRenderer::~HardwareRenderer() {
  DCHECK_CALLED_ON_VALID_THREAD(render_thread_checker_);
  // Guard MakeCurrent() against a null or already-lost SharedContextState to
  // avoid spurious error logs during lost-context teardown. On non-ANGLE GL,
  // HWUI may have mutated native GL bindings since the last WebView draw, so
  // reset Skia's cached GL state before tearing down `on_viz_` (whose
  // ~SkiaOutputSurfaceImplOnGpu() destroys SharedImages and flushes Skia on
  // the shared GrDirectContext).
  if (gpu::SharedContextState* context_state =
          output_surface_provider_.shared_context_state().get();
      context_state && !context_state->context_lost() &&
      context_state->MakeCurrent(nullptr) && context_state->GrContextIsGL() &&
      !IsUsingANGLEOverGL()) {
    context_state->PessimisticallyResetGrContext();
  }
  if (on_viz_) {
    VizCompositorThreadRunnerWebView::GetInstance()->ScheduleOnVizAndBlock(
        base::DoNothingWithBoundArgs(std::move(on_viz_)));
  }

  if (gpu::SharedContextState* context_state =
          output_surface_provider_.shared_context_state().get()) {
    // Bind `context_state` before calling the helper so the temporary
    // `scoped_refptr` returned by `shared_context_state()` is destroyed before
    // `HasOneRef()` is checked, and `IsUsingANGLEOverGL()` only runs when
    // `context_state` is non-null.
    PurgeSharedContextCacheOnTeardown(*context_state, IsUsingANGLEOverGL());
  }

  // Reset draw constraints.
  if (child_frame_) {
    render_thread_manager_->PostParentDrawDataToChildCompositorOnRT(
        ParentCompositorDrawConstraints(), child_frame_->frame_sink_id,
        viz::FrameTimingDetailsMap(), preferred_frame_interval_);
  }
  for (auto& child_frame : child_frame_queue_) {
    child_frame->WaitOnFutureIfNeeded();
    ReturnChildFrame(std::move(child_frame));
  }
}

bool HardwareRenderer::IsUsingVulkan() const {
  DCHECK_CALLED_ON_VALID_THREAD(render_thread_checker_);
  DCHECK(output_surface_provider_.shared_context_state());
  return output_surface_provider_.shared_context_state()->GrContextIsVulkan();
}

bool HardwareRenderer::IsUsingANGLEOverGL() const {
  return !IsUsingVulkan() && gl::GLSurfaceEGL::GetGLDisplayEGL()
                                 ->IsANGLEExternalContextAndSurfaceSupported();
}

void HardwareRenderer::DrawAndSwap(
    const HardwareRendererDrawParams& params,
    const OverlaysParams& overlays_params,
    ReportRenderingThreadsCallback report_rendering_threads_callback) {
  TRACE_EVENT1("android_webview", "HardwareRenderer::Draw", "vulkan",
               IsUsingVulkan());

  DCHECK_CALLED_ON_VALID_THREAD(render_thread_checker_);

  if (base::FeatureList::IsEnabled(kDrawAndSwapInjectLatency)) {
    usleep(1000);
  }

  // Ensure that the context is synced from external and synced back before
  // returning. This is only necessary when using ANGLE to keep its internals
  // synced with the external context
  std::optional<ScopedAcquireExternalContext> scoped_acquire;
  if (output_surface_provider_.gl_surface()) {
    scoped_acquire.emplace(
        output_surface_provider_.shared_context_state().get(),
        output_surface_provider_.gl_surface().get(), IsUsingANGLEOverGL());
    if (!scoped_acquire->acquired()) {
      // MakeCurrent()/CheckResetStatus() detecting context loss posts
      // SkiaOutputSurfaceImpl::ContextLost() to Viz, which clears
      // `gr_context_thread_safe_`. Handle context loss on RenderThread before
      // dispatching DrawAndSwapOnViz behind it to avoid crashing Viz on a null
      // GrContextThreadSafeProxy.
      CrashOnContextLoss();
      return;
    }
  }

  if (!on_viz_) {
    return;
  }

  viz::FrameTimingDetailsMap timing_details;

  gfx::Transform transform = gfx::Transform::ColMajorF(params.transform);
  transform.Translate(scroll_offset_.x(), scroll_offset_.y());

  gfx::Size viewport(params.width, params.height);
  // Need to post the new transform matrix back to child compositor
  // because there is no onDraw during a Render Thread animation, and child
  // compositor might not have the tiles rasterized as the animation goes on.
  ParentCompositorDrawConstraints draw_constraints =
      ParentCompositorDrawConstraints(viewport, transform);
  bool need_to_update_draw_constraints =
      !child_frame_.get() || draw_constraints.NeedUpdate(*child_frame_);

  if (child_frame_) {
    viz::SurfaceId child_surface_id = child_frame_->GetSurfaceId();
    if (child_surface_id.is_valid() && child_surface_id != surface_id_) {
      surface_id_ = child_surface_id;
      device_scale_factor_ = child_frame_->device_scale_factor;
    }
  }

  if (!surface_id_.is_valid()) {
    if (need_to_update_draw_constraints) {
      // FrameSinkId is used only for FrameTimingDetails and we want to update
      // only draw constraints here.
      // TODO(vasilyt): Move frame timing details delivery over to
      // RootFrameSink.
      render_thread_manager_->PostParentDrawDataToChildCompositorOnRT(
          draw_constraints, viz::FrameSinkId(), viz::FrameTimingDetailsMap(),
          preferred_frame_interval_);
    }
    return;
  }

  gfx::Rect clip(params.clip_left, params.clip_top,
                 params.clip_right - params.clip_left,
                 params.clip_bottom - params.clip_top);

  if (output_surface_provider_.gl_surface()) {
    output_surface_provider_.gl_surface()->RecalculateClipAndTransform(
        &viewport, &clip, &transform);
  }

  // Reset Skia's state if not using ANGLE. For ANGLE, it is in general not
  // necessary as ANGLE will restore GL context state for us as long as Chrome
  // hasn't mucked with it outside ANGLE's knowledge. There is only one case
  // where Chrome does so: the complex clip case. That case is rare and
  // we can't know a priori whether we are going to hit it for this frame.
  // Hence, rather than resetting Skia state on every frame for ANGLE, we
  // instead detect whether this frame has hit the complex clip case at the end
  // of this function and reset the GR context as needed for ANGLE there.
  if (!gl::GLSurfaceEGL::GetGLDisplayEGL()
           ->IsANGLEExternalContextAndSurfaceSupported()) {
    DCHECK(output_surface_provider_.shared_context_state());
    output_surface_provider_.shared_context_state()
        ->PessimisticallyResetGrContext();
  }

  std::optional<OverlayProcessorWebView::ScopedSurfaceControlAvailable>
      allow_surface_control;

  auto* overlay_processor = on_viz_->overlay_processor();
  const bool can_use_overlays =
      CanUseOverlays(overlays_params.overlays_mode,
                     output_surface_provider_.gl_surface().get());
  if (can_use_overlays && overlay_processor) {
    DCHECK(overlays_params.get_surface_control);
    allow_surface_control.emplace(overlay_processor,
                                  overlays_params.get_surface_control);
  }

  VizCompositorThreadRunnerWebView::GetInstance()->ScheduleOnVizAndBlock(
      base::BindOnce(&HardwareRenderer::OnViz::DrawAndSwapOnViz,
                     base::Unretained(on_viz_.get()), viewport, clip, transform,
                     surface_id_, device_scale_factor_, params.color_space,
                     can_use_overlays, child_frame_.get()));

  MergeTransactionIfNeeded(overlays_params.merge_transaction);

  if (base::FeatureList::IsEnabled(
          features::kWebViewSurfaceControlPresentationTimestamps) &&
      overlays_params.merge_transaction && gfx::SurfaceControl::IsSupported() &&
      base::android::android_info::sdk_int() >=
          base::android::android_info::SDK_VERSION_Sv2) {
    scoped_refptr<OnViz::PendingPresentation> pending;
    auto* task_runner =
        VizCompositorThreadRunnerWebView::GetInstance()->task_runner();
    if (auto* vk = output_surface_provider_.vulkan_context_provider()) {
      if (auto* state = vk->active_draw_state();
          state && !state->post_submit_tasks.empty()) {
        pending = base::MakeRefCounted<OnViz::PendingPresentation>();
        state->presentation_receiver = base::BindPostTask(
            task_runner, base::BindOnce(&OnViz::OnPresentationCallbackOnViz,
                                        on_viz_->GetWeakPtr(), pending));
      }
    } else if (auto* gl = output_surface_provider_.gl_surface().get()) {
      if (auto cb = gl->TakePresentationCallback()) {
        pending = base::MakeRefCounted<OnViz::PendingPresentation>();
        pending->data.first = std::move(cb);
      }
    }
    if (pending) {
      task_runner->PostTask(
          FROM_HERE, base::BindOnce(&OnViz::EnqueuePendingPresentationOnViz,
                                    on_viz_->GetWeakPtr(), pending));
      gfx::SurfaceControl::Transaction transaction;
      transaction.SetOnCompleteCb(
          base::BindOnce(&OnViz::OnTransactionCompleteOnViz,
                         on_viz_->GetWeakPtr(), std::move(pending)),
          task_runner);
      overlays_params.merge_transaction(transaction.GetTransaction());
    }
  } else if (output_surface_provider_.gl_surface()) {
    output_surface_provider_.gl_surface()->MaybeDidPresent(
        gfx::PresentationFeedback(base::TimeTicks::Now(), base::TimeDelta(),
                                  0 /* flags */));
  }

  // Implement proper damage tracking, then deliver FrameTimingDetails
  // through the common begin frame path.
  std::vector<pid_t> rendering_thread_ids;
  base::TimeDelta preferred_frame_interval;
  VizCompositorThreadRunnerWebView::GetInstance()->ScheduleOnVizAndBlock(
      base::BindOnce(&HardwareRenderer::OnViz::PostDrawOnViz,
                     base::Unretained(on_viz_.get()), &timing_details,
                     &rendering_thread_ids, &preferred_frame_interval));
  if (report_rendering_threads_ && report_rendering_threads_callback) {
    std::move(report_rendering_threads_callback)
        .Run(rendering_thread_ids.data(), rendering_thread_ids.size());
  }

  bool frame_interval_changed =
      preferred_frame_interval_ != preferred_frame_interval;
  preferred_frame_interval_ = preferred_frame_interval;

  if (need_to_update_draw_constraints || !timing_details.empty() ||
      frame_interval_changed) {
    // |frame_token| will be reported through the FrameSinkManager so we pass 0
    // here.
    render_thread_manager_->PostParentDrawDataToChildCompositorOnRT(
        draw_constraints, child_frame_->frame_sink_id,
        std::move(timing_details), preferred_frame_interval_);
  }

  // If using ANGLE we have not reset Skia's state at the beginning of the draw,
  // as in general ANGLE will take care of saving/restoring GL state. However,
  // it is necessary to reset Skia's state in the complex clip case, as Chrome
  // mucks with GL state outside of ANGLE's knowledge in handling this case. We
  // need to do this check at the end of the frame as it is only at this point
  // that we know whether this frame hit the complex clip case. (For non-ANGLE
  // we need to reset Skia's state at the beginning of each draw in any case, so
  // doing it here would be redundant).
  if (gl::GLSurfaceEGL::GetGLDisplayEGL()
          ->IsANGLEExternalContextAndSurfaceSupported() &&
      output_surface_provider_.gl_surface() &&
      output_surface_provider_.gl_surface()->IsDrawingToFBO()) {
    DCHECK(output_surface_provider_.shared_context_state());
    output_surface_provider_.shared_context_state()
        ->PessimisticallyResetGrContext();
  }
}

void HardwareRenderer::RemoveOverlays(
    OverlaysParams::MergeTransactionFn merge_transaction) {
  if (!on_viz_) {
    return;
  }
  VizCompositorThreadRunnerWebView::GetInstance()->ScheduleOnVizAndBlock(
      base::BindOnce(&HardwareRenderer::OnViz::RemoveOverlaysOnViz,
                     base::Unretained(on_viz_.get())));

  MergeTransactionIfNeeded(merge_transaction);
}

void HardwareRenderer::MergeTransactionIfNeeded(
    OverlaysParams::MergeTransactionFn merge_transaction) {
  if (!on_viz_) {
    return;
  }
  auto* overlay_processor = on_viz_->overlay_processor();
  if (overlay_processor) {
    auto transaction = overlay_processor->TakeSurfaceTransactionOnRT();
    if (transaction) {
      DCHECK(merge_transaction);
      merge_transaction(transaction->GetTransaction());
    }
  }
}

void HardwareRenderer::CrashOnContextLoss() {
  DCHECK_CALLED_ON_VALID_THREAD(render_thread_checker_);

  auto* context_state = output_surface_provider_.shared_context_state().get();
  if (context_state && context_state->context_lost()) {
    if (auto reason = context_state->context_lost_reason()) {
      static ::crash_reporter::CrashKeyString<10> reason_key(
          crash_keys::kContextLossReason);
      reason_key.Set(base::NumberToString(static_cast<int>(*reason)));
    }

    // TODO(crbug.com/40143203): Debugging contexts loss crash on RenderThread
    // to understand the reason of context lost.
    LOG(FATAL) << "Non owned context lost!";
  }
}

void HardwareRenderer::CommitFrame() {
  TRACE_EVENT0("android_webview", "CommitFrame");
  scroll_offset_ = render_thread_manager_->GetScrollOffsetOnRT();
  ChildFrameQueue child_frames = render_thread_manager_->PassFramesOnRT();
  // |child_frames| should have at most one non-empty frame, and one current
  // and unwaited frame, in that order.
  DCHECK_LE(child_frames.size(), 2u);
  if (child_frames.empty()) {
    return;
  }
  // Insert all except last, ie current frame.
  while (child_frames.size() > 1u) {
    child_frame_queue_.emplace_back(std::move(child_frames.front()));
    child_frames.pop_front();
  }
  for (auto& pruned_frame : WaitAndPruneFrameQueue(&child_frame_queue_)) {
    ReturnChildFrame(std::move(pruned_frame));
  }
  DCHECK_LE(child_frame_queue_.size(), 1u);
  child_frame_queue_.emplace_back(std::move(child_frames.front()));
}

void HardwareRenderer::ReportDrawMetric(
    const HardwareRendererDrawParams& params) {
  const bool params_changed = last_draw_params_ == params;

  auto type = GetDrawAndSubmissionType(
      did_invalidate_, did_submit_compositor_frame_, params_changed);
  UMA_HISTOGRAM_ENUMERATION("Android.WebView.Gfx.HardwareDrawType", type);

  last_draw_params_ = params;
  did_invalidate_ = false;
  did_submit_compositor_frame_ = false;
}

void HardwareRenderer::Draw(
    const HardwareRendererDrawParams& params,
    const OverlaysParams& overlays_params,
    ReportRenderingThreadsCallback report_rendering_threads_callback) {
  TRACE_EVENT0("android_webview", "HardwareRenderer::Draw");

  for (auto& pruned_frame : WaitAndPruneFrameQueue(&child_frame_queue_)) {
    ReturnChildFrame(std::move(pruned_frame));
  }
  DCHECK_LE(child_frame_queue_.size(), 1u);
  if (!child_frame_queue_.empty()) {
    child_frame_ = std::move(child_frame_queue_.front());
    child_frame_queue_.clear();

    did_invalidate_ = child_frame_->did_invalidate;
    did_submit_compositor_frame_ = !!child_frame_->frame;
  }
  // 0u is not a valid frame_sink_id, but can happen when renderer did not
  // produce a frame. Keep the existing id in that case.
  if (child_frame_ && child_frame_->layer_tree_frame_sink_id > 0u) {
    last_committed_layer_tree_frame_sink_id_ =
        child_frame_->layer_tree_frame_sink_id;
  }

  ReportDrawMetric(params);

  if (last_egl_context_ && !IsUsingVulkan() && !IsUsingANGLEOverGL()) {
    // We need to watch if the current Android context has changed and enforce a
    // clean-up in the compositor.  This is only necessary for the validating
    // command decoder.
    EGLContext current_context = eglGetCurrentContext();
    DCHECK(current_context) << "Draw called without EGLContext";

    // TODO(boliu): Handle context loss.
    if (last_egl_context_ != current_context) {
      DLOG(WARNING) << "EGLContextChanged";
    }
  }

  DrawAndSwap(params, overlays_params,
              std::move(report_rendering_threads_callback));
}

void HardwareRenderer::ReturnChildFrame(
    std::unique_ptr<ChildFrame> child_frame) {
  if (!child_frame || !child_frame->frame) {
    return;
  }

  std::vector<viz::ReturnedResource> resources_to_return =
      viz::TransferableResource::ReturnResources(
          child_frame->frame->resource_list);

  // The child frame's frame_sink_id is not necessarily same as
  // |child_frame_sink_id_|.
  ReturnResourcesToCompositor(std::move(resources_to_return),
                              child_frame->frame_sink_id,
                              child_frame->layer_tree_frame_sink_id);
}

void HardwareRenderer::ReturnResourcesToCompositor(
    std::vector<viz::ReturnedResource> resources,
    const viz::FrameSinkId& frame_sink_id,
    uint32_t layer_tree_frame_sink_id) {
  render_thread_manager_->InsertReturnedResourcesOnRT(
      std::move(resources), frame_sink_id, layer_tree_frame_sink_id);
}

void HardwareRenderer::SetChildFrameForTesting(
    std::unique_ptr<ChildFrame> child_frame) {
  child_frame_ = std::move(child_frame);
}

}  // namespace android_webview
