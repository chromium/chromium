// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/compositor/compositor.h"

#include <stddef.h>

#include <algorithm>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/command_line.h"
#include "base/dcheck_is_on.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/numerics/ranges.h"
#include "base/observer_list.h"
#include "base/power_monitor/power_monitor.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/system/sys_info.h"
#include "base/task/single_thread_task_runner.h"
#include "base/trace_event/trace_event.h"
#include "build/build_config.h"
#include "cc/animation/animation_host.h"
#include "cc/animation/animation_id_provider.h"
#include "cc/animation/animation_timeline.h"
#include "cc/base/features.h"
#include "cc/base/switches.h"
#include "cc/input/input_handler.h"
#include "cc/layers/layer.h"
#include "cc/metrics/begin_main_frame_metrics.h"
#include "cc/metrics/custom_metrics_recorder.h"
#include "cc/metrics/frame_sequence_tracker.h"
#include "cc/trees/clip_node.h"
#include "cc/trees/layer_tree_host.h"
#include "cc/trees/layer_tree_settings.h"
#include "cc/trees/property_ids.h"
#include "cc/trees/property_tree.h"
#include "components/viz/common/features.h"
#include "components/viz/common/frame_sinks/begin_frame_args.h"
#include "components/viz/common/frame_sinks/begin_frame_source.h"
#include "components/viz/common/gpu/context_provider.h"
#include "components/viz/common/switches.h"
#include "components/viz/host/host_frame_sink_manager.h"
#include "components/viz/host/renderer_settings_creation.h"
#include "services/viz/privileged/mojom/compositing/display_private.mojom.h"
#include "services/viz/privileged/mojom/compositing/external_begin_frame_controller.mojom.h"
#include "services/viz/privileged/mojom/compositing/vsync_parameter_observer.mojom.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/ozone_buildflags.h"
#include "ui/base/ui_base_features.h"
#include "ui/base/ui_base_switches.h"
#include "ui/compositor/compositor_metrics_tracker.h"
#include "ui/compositor/compositor_observer.h"
#include "ui/compositor/compositor_property_tree_delegate.h"
#include "ui/compositor/compositor_switches.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/layer_animator_collection.h"
#include "ui/compositor/overscroll/scroll_input_handler.h"
#include "ui/display/display.h"
#include "ui/display/display_switches.h"
#include "ui/display/screen.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/gfx/presentation_feedback.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/gfx/switches.h"

#if BUILDFLAG(IS_WIN)
#include "base/time/time.h"
#endif

namespace ui {
namespace {

// Kill switch for enabling partial raster in ui::Compositor when zero-copy is
// enabled (default on Apple).
BASE_FEATURE(kUiCompositorPartialRasterWithZeroCopy,
             base::FEATURE_ENABLED_BY_DEFAULT);

}  // namespace

scoped_refptr<base::SingleThreadTaskRunner>
ContextFactory::GetCompositorTaskRunner() {
  return base::SingleThreadTaskRunner::GetCurrentDefault();
}

#if !BUILDFLAG(IS_IOS)
Compositor::PendingBeginFrameArgs::PendingBeginFrameArgs(
    const viz::BeginFrameArgs& args,
    base::OnceCallback<void(const viz::BeginFrameAck&)> callback)
    : args(args), callback(std::move(callback)) {}

Compositor::PendingBeginFrameArgs::~PendingBeginFrameArgs() = default;
#endif

Compositor::Compositor(const viz::FrameSinkId& frame_sink_id,
                       ui::ContextFactory* context_factory,
                       scoped_refptr<base::SingleThreadTaskRunner> task_runner,
                       bool enable_pixel_canvas,
                       bool use_external_begin_frame_control,
                       bool enable_compositing_based_throttling,
                       size_t memory_limit_when_visible_mb)
    : context_factory_(context_factory),
      frame_sink_id_(frame_sink_id),
      task_runner_(task_runner),
      use_external_begin_frame_control_(use_external_begin_frame_control),
      layer_animator_collection_(this),
      is_pixel_canvas_(enable_pixel_canvas),
      lock_manager_(task_runner) {
  CHECK(context_factory_, base::NotFatalUntil::M163);
  auto* host_frame_sink_manager = context_factory_->GetHostFrameSinkManager();
  host_frame_sink_manager->RegisterFrameSinkId(
      frame_sink_id_, this, viz::ReportFirstSurfaceActivation::kYes);
  host_frame_sink_manager->SetFrameSinkDebugLabel(frame_sink_id_, "Compositor");
  root_cc_layer_ = cc::Layer::Create();

  base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();

  cc::LayerTreeSettings settings;

  // This will ensure PictureLayers always can have LCD text, to match the
  // previous behaviour with ContentLayers, where LCD-not-allowed notifications
  // were ignored.
  settings.layers_always_allowed_lcd_text = true;
  // Use occlusion to allow more overlapping windows to take less memory.
  settings.use_occlusion_for_tile_prioritization = true;
  settings.main_frame_before_activation_enabled = false;

  // Browser UI generally doesn't get gains from keeping around hidden layers.
  // Better to release the resources and save memory.
  settings.release_tile_resources_for_hidden_layers = true;

  // Disable edge anti-aliasing in order to increase support for HW overlays.
  settings.enable_edge_anti_aliasing = false;

  // GPU rasterization in the UI compositor is controlled by a feature.
  settings.gpu_rasterization_disabled =
      !features::IsUiGpuRasterizationEnabled();

  if (command_line->HasSwitch(switches::kUIShowCompositedLayerBorders)) {
    std::string layer_borders_string = command_line->GetSwitchValueASCII(
        switches::kUIShowCompositedLayerBorders);
    std::vector<std::string_view> entries = base::SplitStringPiece(
        layer_borders_string, ",", base::TRIM_WHITESPACE, base::SPLIT_WANT_ALL);
    if (entries.empty()) {
      settings.initial_debug_state.show_debug_borders.set();
    } else {
      for (const auto& entry : entries) {
        const struct {
          const char* name;
          cc::DebugBorderType type;
        } kBorders[] = {
            {switches::kCompositedRenderPassBorders,
             cc::DebugBorderType::RENDERPASS},
            {switches::kCompositedSurfaceBorders, cc::DebugBorderType::SURFACE},
            {switches::kCompositedLayerBorders, cc::DebugBorderType::LAYER}};
        for (const auto& border : kBorders) {
          if (border.name == entry) {
            settings.initial_debug_state.show_debug_borders.set(border.type);
            break;
          }
        }
      }
    }
  }
  settings.initial_debug_state.show_fps_counter =
      command_line->HasSwitch(switches::kUIShowFPSCounter);
  settings.initial_debug_state.show_layer_animation_bounds_rects =
      command_line->HasSwitch(switches::kUIShowLayerAnimationBounds);
  settings.initial_debug_state.show_paint_rects =
      command_line->HasSwitch(switches::kUIShowPaintRects);
  settings.initial_debug_state.show_property_changed_rects =
      command_line->HasSwitch(switches::kUIShowPropertyChangedRects);
  settings.initial_debug_state.show_surface_damage_rects =
      command_line->HasSwitch(switches::kUIShowSurfaceDamageRects);
  settings.initial_debug_state.show_screen_space_rects =
      command_line->HasSwitch(switches::kUIShowScreenSpaceRects);

  settings.initial_debug_state.SetRecordRenderingStats(
      command_line->HasSwitch(switches::kEnableGpuBenchmarking));

  settings.use_zero_copy = IsUIZeroCopyEnabled();

  // Both GPU and zero-copy raster buffer providers support partial raster;
  // gate enabling it with zero-copy behind a kill switch.
  settings.use_partial_raster =
      !settings.use_zero_copy ||
      base::FeatureList::IsEnabled(kUiCompositorPartialRasterWithZeroCopy);

  settings.prefer_rgba_4444 =
      command_line->HasSwitch(switches::kUIEnableRGBA4444Textures);

#if BUILDFLAG(IS_APPLE)
  // Using CoreAnimation to composite requires using GpuMemoryBuffers, which
  // require zero copy.
  settings.use_gpu_memory_buffer_resources = settings.use_zero_copy;
  settings.enable_elastic_overscroll_on_root = true;
  settings.enable_elastic_overscroll_for_subscroll =
      base::FeatureList::IsEnabled(
          features::kOverscrollEffectOnNonRootScrollers);
#endif

#if BUILDFLAG(IS_WIN)
  // Rasterized tiles must be overlay candidates to be forwarded.
  // This is very similar to the line above for Apple.
  settings.use_gpu_memory_buffer_resources =
      features::ShouldEnableGpuMemoryBufferCompositorResources(
          /*is_for_ui=*/true);
#endif

  settings.memory_policy.bytes_limit_when_visible =
      (memory_limit_when_visible_mb > 0 ? memory_limit_when_visible_mb : 512) *
      1024 * 1024;

  settings.memory_policy.priority_cutoff_when_visible =
      gpu::MemoryAllocation::CUTOFF_ALLOW_NICE_TO_HAVE;

  settings.disallow_non_exact_resource_reuse =
      command_line->HasSwitch(switches::kDisallowNonExactResourceReuse);

  settings.wait_for_all_pipeline_stages_before_draw =
      command_line->HasSwitch(switches::kRunAllCompositorStagesBeforeDraw);

  settings.enable_compositing_based_throttling =
      enable_compositing_based_throttling;

  settings.is_layer_tree_for_ui = true;

#if DCHECK_IS_ON()
  if (command_line->HasSwitch(switches::kLogOnUIDoubleBackgroundBlur)) {
    settings.log_on_ui_double_background_blur = true;
  }
#endif

  animation_host_ = cc::AnimationHost::CreateMainInstance();

  cc::LayerTreeHost::InitParams params;
  params.client = this;
  params.task_graph_runner = context_factory_->GetTaskGraphRunner();
  params.settings = &settings;
  params.main_task_runner = task_runner_;
  params.mutator_host = animation_host_.get();

  uses_layer_lists_ =
      base::FeatureList::IsEnabled(features::kUiCompositorUsesLayerLists);
  if (uses_layer_lists_) {
    property_tree_delegate_ =
        std::make_unique<ui::CompositorPropertyTreeDelegate>();
    property_tree_delegate_->set_compositor(this);
    params.property_tree_delegate = property_tree_delegate_.get();
  }

  host_ = cc::LayerTreeHost::CreateSingleThreaded(this, std::move(params));
  if (uses_layer_lists_) {
    property_trees_.emplace();
  }

  const base::WeakPtr<cc::CompositorDelegateForInput>& compositor_delegate =
      host_->GetDelegateForInput();
  if (base::FeatureList::IsEnabled(features::kUiCompositorScrollWithLayers) &&
      compositor_delegate) {
    input_handler_weak_ = cc::InputHandler::Create(*compositor_delegate);
    scroll_input_handler_ =
        std::make_unique<ScrollInputHandler>(input_handler_weak_);
  }

  animation_timeline_ =
      cc::AnimationTimeline::Create(cc::AnimationIdProvider::NextTimelineId());
  animation_host_->AddAnimationTimeline(animation_timeline_.get());

  host_->SetRootLayer(root_cc_layer_);

  // This shouldn't be done in the constructor in order to match Widget.
  // See: http://crbug.com/956264.
  host_->SetVisible(true);

  if (auto* power_monitor = base::PowerMonitor::GetInstance();
      power_monitor->IsInitialized()) {
    power_monitor->AddPowerSuspendObserver(this);
  }

  if (command_line->HasSwitch(switches::kUISlowAnimations)) {
    slow_animations_ = std::make_unique<gfx::ScopedAnimationDurationScaleMode>(
        gfx::ScopedAnimationDurationScaleMode::SLOW_DURATION);
  } else if (command_line->HasSwitch(switches::kAnimationDurationScale)) {
    double animation_duration_scale = 1.0f;
    if (!base::StringToDouble(command_line->GetSwitchValueASCII(
                                  switches::kAnimationDurationScale),
                              &animation_duration_scale)) {
      animation_duration_scale = 1.0f;
    }
    slow_animations_ = std::make_unique<gfx::ScopedAnimationDurationScaleMode>(
        animation_duration_scale);
  }

  settings.disable_frame_rate_limit =
      command_line->HasSwitch(switches::kDisableFrameRateLimit);
}

Compositor::~Compositor() {
  TRACE_EVENT0("shutdown,viz", "Compositor::destructor");
  if (auto* power_monitor = base::PowerMonitor::GetInstance();
      power_monitor->IsInitialized()) {
    power_monitor->RemovePowerSuspendObserver(this);
  }

  observer_list_.Notify(&CompositorObserver::OnCompositingShuttingDown, this);

  animation_observer_list_.Notify(
      &CompositorAnimationObserver::OnCompositingShuttingDown, this);

  simple_begin_frame_observers_.Notify(
      &ui::HostBeginFrameObserver::SimpleBeginFrameObserver::
          OnBeginFrameSourceShuttingDown);

  if (root_layer_)
    root_layer_->ResetCompositor();

  if (animation_timeline_)
    animation_host_->RemoveAnimationTimeline(animation_timeline_.get());

  if (uses_layer_lists_) {
    // Delete references to the host_ before it is destroyed.
    property_tree_delegate_->set_compositor(nullptr);
    property_trees_.reset();
  }

  // Stop all outstanding draws before telling the ContextFactory to tear
  // down any contexts that the |host_| may rely upon.
  host_.reset();

  context_factory_->RemoveCompositor(this);
  auto* host_frame_sink_manager = context_factory_->GetHostFrameSinkManager();
  for (auto& client : child_frame_sinks_) {
    CHECK(client.is_valid(), base::NotFatalUntil::M163);
    host_frame_sink_manager->UnregisterFrameSinkHierarchy(frame_sink_id_,
                                                          client);
  }
  host_frame_sink_manager->InvalidateFrameSinkId(frame_sink_id_, this, {});
}

void Compositor::AddChildFrameSink(const viz::FrameSinkId& frame_sink_id) {
  context_factory_->GetHostFrameSinkManager()->RegisterFrameSinkHierarchy(
      frame_sink_id_, frame_sink_id);

  auto result = child_frame_sinks_.insert(frame_sink_id);
  CHECK(result.second, base::NotFatalUntil::M163);
}

void Compositor::RemoveChildFrameSink(const viz::FrameSinkId& frame_sink_id) {
  auto it = child_frame_sinks_.find(frame_sink_id);
  CHECK(it != child_frame_sinks_.end());
  CHECK(it->is_valid(), base::NotFatalUntil::M163);
  context_factory_->GetHostFrameSinkManager()->UnregisterFrameSinkHierarchy(
      frame_sink_id_, *it);
  child_frame_sinks_.erase(it);
}

void Compositor::SetLayerTreeFrameSink(
    std::unique_ptr<cc::LayerTreeFrameSink> layer_tree_frame_sink,
    mojo::AssociatedRemote<viz::mojom::DisplayPrivate> display_private) {
  layer_tree_frame_sink_requested_ = false;
  display_private_ = std::move(display_private);
  host_->SetLayerTreeFrameSink(std::move(layer_tree_frame_sink));
  // Display properties are reset when the output surface is lost, so update it
  // to match the Compositor's.
  if (display_private_) {
    display_private_->Resize(size());
    display_private_->SetDisplayVisible(
        host_->IsVisible() ? viz::mojom::DisplayVisibility::kVisible
                           : viz::mojom::DisplayVisibility::kInvisible);
    display_private_->SetDisplayColorSpaces(display_color_spaces_);
    display_private_->SetDisplayColorMatrix(
        gfx::SkM44ToTransform(display_color_matrix_));
    display_private_->SetOutputIsSecure(output_is_secure_);
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
    display_private_->SetVSyncDisplayID(display_id_);
#endif
    if (has_vsync_params_) {
      display_private_->SetDisplayVSyncParameters(vsync_timebase_,
                                                  vsync_interval_);
    }
    display_private_->SetMaxVSyncAndVrr(max_vsync_interval_, vrr_state_);
#if BUILDFLAG(IS_CHROMEOS)
    display_private_->SetSupportedRefreshRates(seamless_refresh_rates_);
#endif  // BUILDFLAG(IS_CHROMEOS)
  }

  MaybeUpdateObserveBeginFrame();
}

void Compositor::SetExternalBeginFrameController(
    mojo::AssociatedRemote<viz::mojom::ExternalBeginFrameController>
        external_begin_frame_controller) {
  CHECK(use_external_begin_frame_control(), base::NotFatalUntil::M163);
  external_begin_frame_controller_ = std::move(external_begin_frame_controller);
  if (pending_begin_frame_args_) {
#if BUILDFLAG(IS_IOS)
    external_begin_frame_controller_->IssueExternalBeginFrameNoAck(
        *pending_begin_frame_args_);
#else
    external_begin_frame_controller_->IssueExternalBeginFrame(
        pending_begin_frame_args_->args,
        std::move(pending_begin_frame_args_->callback));
#endif
    pending_begin_frame_args_.reset();
  }
}

void Compositor::OnChildResizing() {
  observer_list_.Notify(&CompositorObserver::OnCompositingChildResizing, this);
}

void Compositor::ScheduleDraw() {
  host_->SetNeedsCommit();
}

void Compositor::SetRootLayer(Layer* root_layer) {
  if (root_layer_ == root_layer)
    return;
  if (root_layer_)
    root_layer_->ResetCompositor();
  root_layer_ = root_layer;
  root_cc_layer_->RemoveAllChildren();
  if (root_layer_)
    root_layer_->SetCompositor(this, root_cc_layer_);

  if (uses_layer_lists_) {
    cc::ClipTree& ui_clip_tree = property_trees_->clip_tree_mutable();
    if (ui_clip_tree.size() > 2) {
      ui_clip_tree.RemoveNodes(ui_clip_tree.size() - 2);
      // TODO(crbug.com/389771428): Figure out what to do w/ needs_update.
      ui_clip_tree.set_needs_update(true);
    }
  }
}

void Compositor::DisableAnimations() {
  CHECK(animations_are_enabled_, base::NotFatalUntil::M163);
  animations_are_enabled_ = false;
  root_layer_->ResetCompositorForAnimatorsInTree(this);
}

void Compositor::EnableAnimations() {
  CHECK(!animations_are_enabled_, base::NotFatalUntil::M163);
  animations_are_enabled_ = true;
  root_layer_->SetCompositorForAnimatorsInTree(this);
}

cc::AnimationTimeline* Compositor::GetAnimationTimeline() const {
  return animation_timeline_.get();
}

void Compositor::SetDisplayColorMatrix(const SkM44& matrix) {
  display_color_matrix_ = matrix;
  if (display_private_)
    display_private_->SetDisplayColorMatrix(gfx::SkM44ToTransform(matrix));
}

void Compositor::ScheduleFullRedraw() {
  // TODO(enne): Some callers (mac) call this function expecting that it
  // will also commit.  This should probably just redraw the screen
  // from damage and not commit.  ScheduleDraw/ScheduleRedraw need
  // better names.
  host_->SetNeedsRedrawRect(host_->device_viewport_rect());
  host_->SetNeedsCommit();
}

void Compositor::ScheduleRedrawRect(const gfx::Rect& damage_rect) {
  // TODO(enne): Make this not commit.  See ScheduleFullRedraw.
  host_->SetNeedsRedrawRect(damage_rect);
  host_->SetNeedsCommit();
}

void Compositor::SetScaleAndSize(float scale,
                                 const gfx::Size& size_in_pixel,
                                 const viz::LocalSurfaceId& local_surface_id) {
  // TODO(crbug.com/591575193): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK_GT(scale, 0);
  bool device_scale_factor_changed = device_scale_factor_ != scale;
  device_scale_factor_ = scale;

  // cc requires the size to be non-empty (meaning DCHECKs if size is empty).
  if (!size_in_pixel.IsEmpty()) {
    bool size_changed = size_ != size_in_pixel;
    size_ = size_in_pixel;
    host_->SetViewportRectAndScale(gfx::Rect(size_in_pixel), scale,
                                   local_surface_id);
    if (uses_layer_lists_) {
      cc::ClipTree& ui_clip_tree = property_trees_->clip_tree_mutable();
      if (viewport_clip_id_ == cc::kInvalidPropertyNodeId) {
        cc::ClipNode clip_node;
        clip_node.clip = gfx::RectF(size_);
        clip_node.transform_id = cc::kRootPropertyNodeId;
        viewport_clip_id_ =
            ui_clip_tree.Insert(clip_node, cc::kRootPropertyNodeId);
      } else {
        ui_clip_tree.MutableNode(viewport_clip_id_).clip = gfx::RectF(size_);
      }
      ui_clip_tree.SetViewportClip(gfx::RectF(size_));

      // TODO(crbug.com/389771428): Figure out what to do w/ needs_update.
      ui_clip_tree.set_needs_update(true);
    }

    root_cc_layer_->SetBounds(size_in_pixel);
    if (display_private_ && size_changed) {
      display_private_->Resize(size_in_pixel);
    }
  }
  if (device_scale_factor_changed) {
    if (is_pixel_canvas())
      host_->SetRecordingScaleFactor(scale);
    if (root_layer_)
      root_layer_->OnDeviceScaleFactorChanged(scale);
  }
}

void Compositor::SetDisplayColorSpaces(
    const gfx::DisplayColorSpaces& display_color_spaces) {
  if (display_color_spaces_ == display_color_spaces)
    return;

  bool only_hdr_headroom_changed =
      gfx::DisplayColorSpaces::EqualExceptForHdrHeadroom(display_color_spaces_,
                                                         display_color_spaces);
  display_color_spaces_ = display_color_spaces;

  host_->SetDisplayColorSpaces(display_color_spaces_);

  // Always force the ui::Compositor to re-draw all layers, because damage
  // tracking bugs result in black flashes.
  // https://crbug.com/804430
  // TODO(ccameron): Remove this when the above bug is fixed.
  // b/329479347: This severely impacts performance when HDR capability is
  // ramped in and out. Restrict this to changes that would result in backbuffer
  // reallocation.
  if (!only_hdr_headroom_changed) {
    host_->SetNeedsDisplayOnAllLayers();
  }

  // Color space is reset when the output surface is lost, so this must also be
  // updated then.
  if (display_private_)
    display_private_->SetDisplayColorSpaces(display_color_spaces_);
}

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
void Compositor::SetVSyncDisplayID(const int64_t display_id,
                                   bool force_update) {
  if (display_id_ == display_id && !force_update) {
    return;
  }

  display_id_ = display_id;

  if (display_private_) {
    display_private_->SetVSyncDisplayID(display_id);
  }
}

int64_t Compositor::display_id() const {
  return display_id_;
}
#endif

#if BUILDFLAG(IS_MAC)
void Compositor::UpdateRefreshRate(float refresh_rate) {
  if (refresh_rate <= 0 ||
      base::IsApproximatelyEqual(refresh_rate_, refresh_rate,
                                 display::Display::kRefreshRateEpsilon)) {
    return;
  }

  refresh_rate_ = refresh_rate;

  if (display_private_) {
    display_private_->UpdateRefreshRate(refresh_rate);
  }
}

#endif

void Compositor::SetDisplayTransformHint(gfx::OverlayTransform hint) {
  host_->set_display_transform_hint(hint);
}

void Compositor::SetBackgroundColor(SkColor color) {
  // TODO(crbug.com/40219248): Remove FromColor and make all SkColor4f.
  host_->set_background_color(SkColor4f::FromColor(color));
  ScheduleDraw();
}

void Compositor::SetVisible(bool visible) {
  const bool changed = visible != IsVisible();
  if (changed) {
    // Since the compositor won't draw any frames when invisible, copy requests
    // for surfaces embedded by this compositor won't get serviced. This is
    // because copy requests are handled as a part of drawing a new frame.
    // Trigger an immediate draw to service pending copy requests before marking
    // the compositor invisible.
    if (!visible && display_private_ && !pending_surface_copies_.empty()) {
      display_private_->ForceImmediateDrawAndSwapIfPossible();
    }

    observer_list_.Notify(&CompositorObserver::OnCompositorVisibilityChanging,
                          this, visible);
  }

  host_->SetVisible(visible);
  // Visibility is reset when the output surface is lost, so this must also be
  // updated then. We need to call this even if the visibility hasn't changed,
  // for the same reason.
  if (display_private_) {
    display_private_->SetDisplayVisible(
        visible ? viz::mojom::DisplayVisibility::kVisible
                : viz::mojom::DisplayVisibility::kInvisible);
  }

  if (changed) {
    observer_list_.Notify(&CompositorObserver::OnCompositorVisibilityChanged,
                          this, visible);
  }
}

bool Compositor::IsVisible() {
  return host_->IsVisible();
}

// TODO(bokan): These calls should be delegated through the
// scroll_input_handler_ so that we don't have to keep a pointer to the
// cc::InputHandler in this class.
bool Compositor::ScrollLayerTo(cc::ElementId element_id,
                               const gfx::PointF& offset) {
  return input_handler_weak_ &&
         input_handler_weak_->ScrollLayerTo(element_id, offset);
}

bool Compositor::GetScrollOffsetForLayer(cc::ElementId element_id,
                                         gfx::PointF* offset) const {
  return input_handler_weak_ &&
         input_handler_weak_->GetScrollOffsetForLayer(element_id, offset);
}

void Compositor::SetDisplayVSyncParameters(base::TimeTicks timebase,
                                           base::TimeDelta interval) {
  static bool is_frame_rate_limit_disabled =
      base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kDisableFrameRateLimit);
  if (is_frame_rate_limit_disabled)
    return;

  if (interval.is_zero()) {
    // TODO(brianderson): We should not be receiving 0 intervals.
    interval = viz::BeginFrameArgs::DefaultInterval();
  }
  CHECK_GT(interval.InMillisecondsF(), 0, base::NotFatalUntil::M163);

  // This is called at high frequency on macOS, so early-out of redundant
  // updates here.
  if (vsync_timebase_ == timebase && vsync_interval_ == interval)
    return;

  if (interval != vsync_interval_)
    has_vsync_params_ = true;

  vsync_timebase_ = timebase;
  vsync_interval_ = interval;
  if (display_private_)
    display_private_->SetDisplayVSyncParameters(timebase, interval);
}

void Compositor::AddVSyncParameterObserver(
    mojo::PendingRemote<viz::mojom::VSyncParameterObserver> observer) {
  if (display_private_)
    display_private_->AddVSyncParameterObserver(std::move(observer));
}

void Compositor::SetMaxVSyncAndVrr(
    const std::optional<base::TimeDelta>& max_vsync_interval,
    display::VariableRefreshRateState vrr_state) {
  max_vsync_interval_ = max_vsync_interval;
  vrr_state_ = vrr_state;

  if (display_private_) {
    display_private_->SetMaxVSyncAndVrr(max_vsync_interval, vrr_state);
  }
}

void Compositor::SetAcceleratedWidget(gfx::AcceleratedWidget widget) {
  // This function should only get called once.
  CHECK(!widget_valid_, base::NotFatalUntil::M163);
  widget_ = widget;
  widget_valid_ = true;
  if (layer_tree_frame_sink_requested_) {
    context_factory_->CreateLayerTreeFrameSink(
        context_creation_weak_ptr_factory_.GetWeakPtr());
  }
}

gfx::AcceleratedWidget Compositor::ReleaseAcceleratedWidget() {
  CHECK(!IsVisible(), base::NotFatalUntil::M163);
  host_->ReleaseLayerTreeFrameSink();
  display_private_.reset();
  external_begin_frame_controller_.reset();
  context_factory_->RemoveCompositor(this);
  context_creation_weak_ptr_factory_.InvalidateWeakPtrs();
  widget_valid_ = false;
  gfx::AcceleratedWidget widget = widget_;
  widget_ = gfx::kNullAcceleratedWidget;
  return widget;
}

gfx::AcceleratedWidget Compositor::widget() const {
  CHECK(widget_valid_, base::NotFatalUntil::M163);
  return widget_;
}

void Compositor::AddObserver(CompositorObserver* observer) {
  observer_list_.AddObserver(observer);
}

void Compositor::RemoveObserver(CompositorObserver* observer) {
  observer_list_.RemoveObserver(observer);
}

bool Compositor::HasObserver(const CompositorObserver* observer) const {
  return observer_list_.HasObserver(observer);
}

void Compositor::AddAnimationObserver(CompositorAnimationObserver* observer) {
  animation_started_ = true;
  if (animation_observer_list_.empty()) {
    observer_list_.Notify(&CompositorObserver::OnFirstAnimationStarted, this);
  }
  observer->Start();
  animation_observer_list_.AddObserver(observer);
  host_->SetNeedsAnimate();
}

void Compositor::RemoveAnimationObserver(
    CompositorAnimationObserver* observer) {
  if (!animation_observer_list_.HasObserver(observer))
    return;

  // This may be called when an animation ends while processing OnAnimationStep,
  // and `Check()` is a concrete method that can be called reentrantly.
  animation_observer_list_.NotifyAllowReentrancy(
      &CompositorAnimationObserver::Check);

  animation_observer_list_.RemoveObserver(observer);
  if (animation_observer_list_.empty()) {
    // The only way to get here should be through the AddAnimationObserver.
    CHECK(animation_started_, base::NotFatalUntil::M163);

    // Request one more frame so that BeginMainFrame could notify the observers.
    host_->SetNeedsAnimate();
  }
}

bool Compositor::HasAnimationObserver(
    const CompositorAnimationObserver* observer) const {
  return animation_observer_list_.HasObserver(observer);
}

#if BUILDFLAG(IS_IOS)
void Compositor::IssueExternalBeginFrameNoAck(const viz::BeginFrameArgs& args) {
  if (!external_begin_frame_controller_) {
    // It's ok to call this repeatedly until |external_begin_frame_controller_|
    // is ready - we'll just update the |pending_begin_frame_args_|.
    pending_begin_frame_args_.emplace(args);
    return;
  }
  external_begin_frame_controller_->IssueExternalBeginFrameNoAck(args);
}
#else
void Compositor::IssueExternalBeginFrame(
    const viz::BeginFrameArgs& args,
    base::OnceCallback<void(const viz::BeginFrameAck&)> callback) {
  if (!external_begin_frame_controller_) {
    // When wait_for_all_frame_sinks() is false, IssueExternalBeginFrame()
    // shouldn't be called again before the previous begin frame is
    // acknowledged.
    CHECK(!pending_begin_frame_args_ || !wait_for_all_frame_sinks(),
          base::NotFatalUntil::M163);
    pending_begin_frame_args_.emplace(args, std::move(callback));
    return;
  }
  external_begin_frame_controller_->IssueExternalBeginFrame(
      args, std::move(callback));
}
#endif

CompositorMetricsTracker Compositor::RequestNewCompositorMetricsTracker() {
  return CompositorMetricsTracker(next_compositor_metrics_tracker_id_++,
                                  weak_ptr_factory_.GetWeakPtr());
}

double Compositor::GetAverageThroughput() const {
  return host_->GetAverageThroughput();
}

std::unique_ptr<cc::EventsMetricsManager::ScopedMonitor>
Compositor::GetScopedEventMetricsMonitor(
    cc::EventsMetricsManager::ScopedMonitor::DoneCallback done_callback) {
  return host_->GetScopedEventMetricsMonitor(std::move(done_callback));
}

void Compositor::DidBeginMainFrame() {
  observer_list_.Notify(&CompositorObserver::OnDidBeginMainFrame, this);
}

void Compositor::DidUpdateLayers() {
  // Dump property trees and layers if run with:
  //   --vmodule=*ui/compositor*=3
  VLOG(3) << "After updating layers:\n"
          << "property trees:\n"
          << host_->property_trees()->ToString() << "\n"
          << "cc::Layers:\n"
          << host_->LayersAsString();
}

void Compositor::BeginMainFrame(const viz::BeginFrameArgs& args) {
  CHECK(!IsLocked(), base::NotFatalUntil::M163);
  animation_observer_list_.Notify(&CompositorAnimationObserver::OnAnimationStep,
                                  args.frame_time);
  if (!animation_observer_list_.empty()) {
    host_->SetNeedsAnimate();
  } else if (animation_started_) {
    // When |animation_started_| is true but there are no animations observers
    // notify the compositor observers.
    animation_started_ = false;
    observer_list_.Notify(&CompositorObserver::OnFirstNonAnimatedFrameStarted,
                          this);
  }
}

void Compositor::BeginMainFrameNotExpectedSoon() {}

void Compositor::BeginMainFrameNotExpectedUntil(base::TimeTicks time) {}

// static
void Compositor::SendDamagedRectsRecursive(Layer* layer) {
  layer->SendDamagedRects();
  // Iterate using the size for the case of mutation during sending damaged
  // regions. https://crbug.com/1242257.
  for (size_t i = 0; i < layer->children().size(); ++i)
    SendDamagedRectsRecursive(layer->children()[i]);
}

void Compositor::UpdateLayerTreeHost() {
  if (!root_layer())
    return;
  SendDamagedRectsRecursive(root_layer());
}

void Compositor::RequestNewLayerTreeFrameSink() {
  CHECK(!layer_tree_frame_sink_requested_, base::NotFatalUntil::M163);
  layer_tree_frame_sink_requested_ = true;
  external_begin_frame_controller_.reset();
  if (widget_valid_) {
    context_factory_->CreateLayerTreeFrameSink(
        context_creation_weak_ptr_factory_.GetWeakPtr());
  }
}

void Compositor::DidFailToInitializeLayerTreeFrameSink() {
  task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(&Compositor::RequestNewLayerTreeFrameSink,
                     context_creation_weak_ptr_factory_.GetWeakPtr()));
}

void Compositor::DidCommit(int source_frame_number,
                           base::TimeTicks,
                           base::TimeTicks) {
  CHECK(!IsLocked(), base::NotFatalUntil::M163);
  observer_list_.Notify(&CompositorObserver::OnCompositingDidCommit, this);
}

std::unique_ptr<cc::BeginMainFrameMetrics>
Compositor::GetBeginMainFrameMetrics() {
#if BUILDFLAG(IS_CHROMEOS)
  auto metrics_data = std::make_unique<cc::BeginMainFrameMetrics>();
  metrics_data->should_measure_smoothness = true;
  return metrics_data;
#else
  return nullptr;
#endif
}

void Compositor::NotifyCompositorMetricsTrackerResults(
    cc::CustomTrackerResults results) {
  for (auto& pair : results)
    ReportMetricsForTracker(pair.first, std::move(pair.second));
}

void Compositor::DidReceiveCompositorFrameAckDeprecatedForCompositor() {
  observer_list_.Notify(&CompositorObserver::OnCompositingAckDeprecated, this);
}

void Compositor::DidPresentCompositorFrame(
    uint32_t frame_token,
    const viz::FrameTimingDetails& frame_timing_details) {
  TRACE_EVENT_MARK_WITH_TIMESTAMP1(
      "cc,benchmark", "FramePresented",
      frame_timing_details.presentation_feedback.timestamp, "environment",
      "browser");
  observer_list_.Notify(&CompositorObserver::OnDidPresentCompositorFrame, this,
                        frame_token,
                        frame_timing_details.presentation_feedback);
}

void Compositor::DidSubmitCompositorFrame() {
  base::TimeTicks start_time = base::TimeTicks::Now();
  observer_list_.Notify(&CompositorObserver::OnCompositingStarted, this,
                        start_time);
}

void Compositor::FrameIntervalUpdated(base::TimeDelta interval) {
  refresh_rate_ = interval.ToHz();
}

void Compositor::FrameSinksToThrottleUpdated(
    const base::flat_set<viz::FrameSinkId>& ids) {
  observer_list_.Notify(&CompositorObserver::OnFrameSinksToThrottleUpdated,
                        ids);
}

void Compositor::OnFirstSurfaceActivation(
    const viz::SurfaceInfo& surface_info) {
  observer_list_.Notify(&CompositorObserver::OnFirstSurfaceActivation, this,
                        surface_info);
}

void Compositor::OnFrameTokenChanged(uint32_t frame_token,
                                     base::TimeTicks activation_time) {
  // TODO(yiyix, fsamuel): Implement frame token propagation for Compositor.
  NOTREACHED();
}

Compositor::TrackerState::TrackerState() = default;
Compositor::TrackerState::TrackerState(TrackerState&&) = default;
Compositor::TrackerState& Compositor::TrackerState::operator=(TrackerState&&) =
    default;
Compositor::TrackerState::~TrackerState() = default;

void Compositor::StartMetricsTracker(
    TrackerId tracker_id,
    CompositorMetricsTrackerHost::ReportCallback callback) {
  CHECK(!compositor_metrics_tracker_map_.contains(tracker_id),
        base::NotFatalUntil::M163);

  auto& tracker_state = compositor_metrics_tracker_map_[tracker_id];
  tracker_state.report_callback = std::move(callback);

  animation_host_->StartCompositorMetricsTracking(tracker_id);
}

bool Compositor::StopMetricsTracker(TrackerId tracker_id) {
  auto it = compositor_metrics_tracker_map_.find(tracker_id);
  CHECK(it != compositor_metrics_tracker_map_.end());

  // Clean up if report has happened since StopCompositorMetricsTracking would
  // not trigger report in this case.
  if (it->second.report_attempted) {
    compositor_metrics_tracker_map_.erase(it);
    return false;
  }

  it->second.should_report = true;
  animation_host_->StopCompositorMetricsTracking(tracker_id);
  return true;
}

void Compositor::CancelMetricsTracker(TrackerId tracker_id) {
  auto it = compositor_metrics_tracker_map_.find(tracker_id);
  CHECK(it != compositor_metrics_tracker_map_.end());

  const bool should_stop = !it->second.report_attempted;

  compositor_metrics_tracker_map_.erase(it);

  if (should_stop)
    animation_host_->StopCompositorMetricsTracking(tracker_id);
}

void Compositor::OnResume() {
  // Restart the time upon resume.
  for (auto& obs : animation_observer_list_)
    obs.ResetIfActive();
}

#if BUILDFLAG(IS_LINUX) && BUILDFLAG(SUPPORTS_OZONE_X11)
void Compositor::OnCompleteSwapWithNewSize(const gfx::Size& size) {
  observer_list_.Notify(
      &CompositorObserver::OnCompositingCompleteSwapWithNewSize, this, size);
}
#endif  // BUILDFLAG(IS_LINUX) && BUILDFLAG(SUPPORTS_OZONE_X11)

void Compositor::SetOutputIsSecure(bool output_is_secure) {
  output_is_secure_ = output_is_secure;
  if (display_private_)
    display_private_->SetOutputIsSecure(output_is_secure);
}

const cc::LayerTreeDebugState& Compositor::GetLayerTreeDebugState() const {
  return host_->GetDebugState();
}

void Compositor::SetLayerTreeDebugState(
    const cc::LayerTreeDebugState& debug_state) {
  host_->SetDebugState(debug_state);
}

void Compositor::RequestPresentationTimeForNextFrame(
    PresentationTimeCallback callback) {
  host_->RequestPresentationTimeForNextFrame(std::move(callback));
}

void Compositor::RequestSuccessfulPresentationTimeForNextFrame(
    SuccessfulPresentationTimeCallback callback) {
  host_->RequestSuccessfulPresentationTimeForNextFrame(std::move(callback));
}

void Compositor::ReportMetricsForTracker(
    int tracker_id,
    const cc::FrameSequenceMetrics::CustomReportData& data) {
  auto it = compositor_metrics_tracker_map_.find(tracker_id);
  if (it == compositor_metrics_tracker_map_.end()) {
    return;
  }

  // Set `report_attempted` but not reporting if relevant
  // CompositorMetricsTrackers are not stopped and waiting for reports.
  if (!it->second.should_report) {
    it->second.report_attempted = true;
    return;
  }

  // Callback may modify `compositor_metrics_tracker_map_` so update the map
  // first. See https://crbug.com/1193382.
  auto callback = std::move(it->second.report_callback);
  compositor_metrics_tracker_map_.erase(it);
  std::move(callback).Run(data);
}

void Compositor::SetDelegatedInkPointRenderer(
    mojo::PendingReceiver<gfx::mojom::DelegatedInkPointRenderer> receiver) {
  if (display_private_)
    display_private_->SetDelegatedInkPointRenderer(std::move(receiver));
}

const cc::LayerTreeSettings& Compositor::GetLayerTreeSettings() const {
  return host_->GetSettings();
}

void Compositor::AddSimpleBeginFrameObserver(
    ui::HostBeginFrameObserver::SimpleBeginFrameObserver* obs) {
  CHECK(obs, base::NotFatalUntil::M163);
  simple_begin_frame_observers_.AddObserver(obs);
  MaybeUpdateObserveBeginFrame();
}

void Compositor::RemoveSimpleBeginFrameObserver(
    ui::HostBeginFrameObserver::SimpleBeginFrameObserver* obs) {
  CHECK(obs, base::NotFatalUntil::M163);
  simple_begin_frame_observers_.RemoveObserver(obs);
  MaybeUpdateObserveBeginFrame();
}

void Compositor::MaybeUpdateObserveBeginFrame() {
  if (simple_begin_frame_observers_.empty() || !display_private_) {
    host_begin_frame_observer_.reset();
    return;
  }

  if (host_begin_frame_observer_) {
    return;
  }

  host_begin_frame_observer_ = std::make_unique<ui::HostBeginFrameObserver>(
      simple_begin_frame_observers_, task_runner_);
  display_private_->SetStandaloneBeginFrameObserver(
      host_begin_frame_observer_->GetBoundRemote());
}

#if BUILDFLAG(IS_CHROMEOS)
void Compositor::SetSeamlessRefreshRates(
    const std::vector<float>& seamless_refresh_rates) {
  seamless_refresh_rates_ = seamless_refresh_rates;

  if (display_private_) {
    display_private_->SetSupportedRefreshRates(seamless_refresh_rates);
  }
}

void Compositor::OnSetPreferredRefreshRate(float refresh_rate) {
  observer_list_.Notify(&CompositorObserver::OnSetPreferredRefreshRate, this,
                        refresh_rate);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

Compositor::ScopedKeepSurfaceAliveCallback
Compositor::TakeScopedKeepSurfaceAliveCallback(
    const viz::SurfaceId& surface_id) {
  CHECK(surface_id.is_valid()) << "Compositor Visible: " << IsVisible();
  CHECK(!pending_surface_copies_.contains(pending_surface_copy_id_));
  pending_surface_copies_[pending_surface_copy_id_] =
      host_->CreateScopedKeepSurfaceAlive(surface_id);
  PendingSurfaceCopyId pending_surface_copy_id(pending_surface_copy_id_);
  ++(*pending_surface_copy_id_);
  return base::ScopedClosureRunner(base::BindOnce(
      &Compositor::RemoveScopedKeepSurfaceAlive, weak_ptr_factory_.GetWeakPtr(),
      std::move(pending_surface_copy_id)));
}

void Compositor::RemoveScopedKeepSurfaceAlive(
    const PendingSurfaceCopyId& scoped_keep_surface_alive_id) {
  CHECK(pending_surface_copies_.find(scoped_keep_surface_alive_id) !=
        pending_surface_copies_.end());
  pending_surface_copies_.erase(scoped_keep_surface_alive_id);
}

const cc::PropertyTrees* Compositor::property_trees() const {
  CHECK(uses_layer_lists_);
  CHECK(property_trees_.has_value());
  return &property_trees_.value();
}

void Compositor::CheckPropertyTrees() const {
  CHECK(uses_layer_lists_, base::NotFatalUntil::M163);
  // TODO(crbug.com/389771428): Make this work for all of the property trees.

#if DCHECK_IS_ON()
  // Check that just the first two nodes and the viewport clip are correct.
  // TODO: Get the whole clip tree to pass, not just the first two nodes.
  const cc::ClipTree& ui_clip_tree = property_trees_->clip_tree();
  const cc::ClipTree& cc_clip_tree = host_->property_trees()->clip_tree();
  CHECK_EQ(ui_clip_tree.Node(cc::kRootPropertyNodeId),
           cc_clip_tree.Node(cc::kRootPropertyNodeId),
           base::NotFatalUntil::M163);
  CHECK_EQ(ui_clip_tree.ViewportClip(), cc_clip_tree.ViewportClip(),
           base::NotFatalUntil::M163);
  CHECK_NE(viewport_clip_id_, cc::kInvalidPropertyNodeId,
           base::NotFatalUntil::M163);
  CHECK_EQ(ui_clip_tree.Node(viewport_clip_id_),
           cc_clip_tree.Node(viewport_clip_id_), base::NotFatalUntil::M163);

  if (!root_layer()) {
    CHECK_EQ(ui_clip_tree.size(), (unsigned long)2, base::NotFatalUntil::M163);
  }
#endif
}

}  // namespace ui
