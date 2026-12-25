// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "cc/trees/layer_tree_impl.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <utility>
#include <vector>

#include "base/containers/adapters.h"
#include "base/debug/crash_logging.h"
#include "base/debug/dump_without_crashing.h"
#include "base/json/json_writer.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/stack_allocated.h"
#include "base/metrics/histogram_macros.h"
#include "base/notreached.h"
#include "base/parameter_pack.h"
#include "base/strings/stringprintf.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "base/trace_event/trace_event.h"
#include "base/trace_event/traced_value.h"
#include "cc/base/devtools_instrumentation.h"
#include "cc/base/features.h"
#include "cc/base/histograms.h"
#include "cc/base/math_util.h"
#include "cc/base/synced_property.h"
#include "cc/input/browser_controls_offset_manager_interface.h"
#include "cc/input/page_scale_animation.h"
#include "cc/input/scrollbar_animation_controller.h"
#include "cc/layers/effect_tree_layer_list_iterator.h"
#include "cc/layers/heads_up_display_layer_impl.h"
#include "cc/layers/layer.h"
#include "cc/layers/layer_impl.h"
#include "cc/layers/picture_layer_impl.h"
#include "cc/layers/render_surface_impl.h"
#include "cc/layers/scroll_hit_test_rect.h"
#include "cc/layers/scrollbar_layer_impl_base.h"
#include "cc/layers/touch_action_region.h"
#include "cc/paint/element_id.h"
#include "cc/resources/ui_resource_request.h"
#include "cc/trees/clip_node.h"
#include "cc/trees/draw_property_utils.h"
#include "cc/trees/effect_node.h"
#include "cc/trees/layer_tree_frame_sink.h"
#include "cc/trees/layer_tree_host_delegate.h"
#include "cc/trees/layer_tree_host_impl.h"
#include "cc/trees/mutator_host.h"
#include "cc/trees/occlusion_tracker.h"
#include "cc/trees/property_tree.h"
#include "cc/trees/scroll_node.h"
#include "cc/trees/transform_node.h"
#include "cc/trees/tree_synchronizer.h"
#include "cc/view_transition/view_transition_request.h"
#include "components/viz/common/frame_sinks/begin_frame_args.h"
#include "components/viz/common/frame_sinks/copy_output_request.h"
#include "components/viz/common/traced_value.h"
#include "components/viz/common/view_transition_element_resource_id.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "third_party/perfetto/include/perfetto/tracing/track_event_args.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/quad_f.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/geometry/size_conversions.h"
#include "ui/gfx/geometry/vector2d_conversions.h"

namespace cc {
namespace {
// Small helper class that saves the current viewport location as the user sees
// it and resets to the same location.
class ViewportAnchor {
 public:
  ViewportAnchor(ScrollNode* inner_scroll,
                 ScrollNode* outer_scroll,
                 LayerTreeImpl* tree_impl)
      : inner_(inner_scroll), outer_(outer_scroll), tree_impl_(tree_impl) {
    viewport_in_content_coordinates_ =
        scroll_tree()
            .current_scroll_offset(inner_->element_id)
            .OffsetFromOrigin();

    if (outer_) {
      viewport_in_content_coordinates_ +=
          scroll_tree()
              .current_scroll_offset(outer_->element_id)
              .OffsetFromOrigin();
    }
  }

  void ResetViewportToAnchoredPosition() {
    DCHECK(outer_);

    scroll_tree().ClampScrollToMaxScrollOffset(*inner_, tree_impl_);
    scroll_tree().ClampScrollToMaxScrollOffset(*outer_, tree_impl_);

    gfx::Vector2dF viewport_location =
        scroll_tree()
            .current_scroll_offset(inner_->element_id)
            .OffsetFromOrigin() +
        scroll_tree()
            .current_scroll_offset(outer_->element_id)
            .OffsetFromOrigin();

    gfx::Vector2dF delta = viewport_in_content_coordinates_ - viewport_location;

    delta = scroll_tree().ScrollBy(*inner_, delta, tree_impl_);
    scroll_tree().ScrollBy(*outer_, delta, tree_impl_);
  }

 private:
  ScrollTree& scroll_tree() {
    return tree_impl_->property_trees()->scroll_tree_mutable();
  }

  raw_ptr<ScrollNode> inner_;
  raw_ptr<ScrollNode> outer_;
  raw_ptr<LayerTreeImpl> tree_impl_;
  gfx::Vector2dF viewport_in_content_coordinates_;
};

std::pair<gfx::PointF, gfx::PointF> GetVisibleSelectionEndPoints(
    const gfx::RectF& rect,
    const gfx::PointF& top,
    const gfx::PointF& bottom) {
  gfx::PointF start(std::clamp(top.x(), rect.x(), rect.right()),
                    std::clamp(top.y(), rect.y(), rect.bottom()));
  gfx::PointF end = start + (bottom - top);
  return {start, end};
}

}  // namespace

void LayerTreeLifecycle::AdvanceTo(LifecycleState next_state) {
  switch (next_state) {
    case (kNotSyncing):
      DCHECK_EQ(state_, kLastSyncState);
      break;
    case (kBeginningSync):
    case (kSyncedPropertyTrees):
    case (kSyncedLayerProperties):
      // Only allow tree synchronization states to be transitioned in order.
      DCHECK_EQ(state_ + 1, next_state);
      break;
  }
  state_ = next_state;
}

LayerTreeImpl::LayerTreeImpl(
    LayerTreeHostImpl& host_impl,
    viz::BeginFrameArgs begin_frame_args,
    scoped_refptr<SyncedScale> page_scale_factor,
    scoped_refptr<SyncedBrowserControls> top_controls_shown_ratio,
    scoped_refptr<SyncedBrowserControls> bottom_controls_shown_ratio)
    : host_impl_(&host_impl),
      created_begin_frame_args_(begin_frame_args),
      source_frame_number_(-1),
      hud_layer_(nullptr),
      background_color_(SkColors::kTransparent),
      page_scale_factor_(page_scale_factor),
      min_page_scale_factor_(1.f),
      max_page_scale_factor_(1.f),
      external_page_scale_factor_(1.f),
      device_scale_factor_(1.f),
      painted_device_scale_factor_(1.f),
      event_listener_properties_(),
      top_controls_shown_ratio_(std::move(top_controls_shown_ratio)),
      bottom_controls_shown_ratio_(std::move(bottom_controls_shown_ratio)) {
  property_trees()->set_is_main_thread(false);
}

LayerTreeImpl::~LayerTreeImpl() {
  // Need to explicitly clear the tree prior to destroying this so that
  // the LayerTreeImpl pointer is still valid in the LayerImpl dtor.
  DCHECK(LayerListIsEmpty());
}

void LayerTreeImpl::Shutdown() {
  DetachLayers();
  BreakSwapPromises(IsActiveTree() ? SwapPromise::SWAP_FAILS
                                   : SwapPromise::ACTIVATION_FAILS);
  DCHECK(LayerListIsEmpty());
}

void LayerTreeImpl::ReleaseResources() {
  for (auto* layer : *this)
    layer->ReleaseResources();
}

void LayerTreeImpl::OnPurgeMemory() {
  for (auto* layer : *this)
    layer->OnPurgeMemory();
}

void LayerTreeImpl::ReleaseTileResources() {
  for (auto* layer : *this)
    layer->ReleaseTileResources();
}

void LayerTreeImpl::RecreateTileResources() {
  for (auto* layer : *this)
    layer->RecreateTileResources();
}

void LayerTreeImpl::SetVisible(bool visible) {
  if (!visible) {
    for (auto* layer : *this) {
      layer->SetInInvisibleLayerTree();
    }
  }
}

void LayerTreeImpl::DidUpdateScrollOffset(
    ElementId id,
    bool pushed_from_main_or_pending_tree) {
  DCHECK(lifecycle().AllowsPropertyTreeAccess());
  const ScrollTree& scroll_tree = property_trees()->scroll_tree();
  const auto* scroll_node = scroll_tree.FindNodeFromElementId(id);

  if (!scroll_node) {
    // A scroll node should always exist on the active tree but may not exist
    // if we're updating the other trees from the active tree. This can occur
    // when the pending tree represents a different page, for example.
    DCHECK(!IsActiveTree());
    return;
  }

  bool can_realize_on_active_tree =
      scroll_tree.CanRealizeScrollsOnActiveTree(*scroll_node);
  bool can_realize_on_pending_tree =
      scroll_tree.CanRealizeScrollsOnPendingTree(*scroll_node);
  // This bit controls whether we'll update the transform node based on a
  // changed scroll offset. We have mutated the scroll nodes, but if the scroll
  // needs additional handling in the pending tree or the main thread, we don't
  // want to produce any immediate changes in the active tree or any compositor
  // tree. For example, if the scroll needs main thread, we want the scroll to
  // propagate through Blink in a commit and have Blink update properties,
  // paint, compositing, etc. Thus, we avoid mutating the transform tree in
  // these cases.
  bool can_realize_now = can_realize_on_active_tree;
  if (!IsActiveTree()) {
    can_realize_now |= can_realize_on_pending_tree;
  }

  if (can_realize_now) {
    CHECK_NE(scroll_node->transform_id, kInvalidPropertyNodeId);
    TransformTree& transform_tree = property_trees()->transform_tree_mutable();
    auto& transform_node =
        transform_tree.MutableNode(scroll_node->transform_id);
    if (transform_node.scroll_offset() !=
        scroll_tree.current_scroll_offset(id)) {
      transform_node.SetScrollOffset(scroll_tree.current_scroll_offset(id),
                                     DamageReason::kCompositorScroll);
      transform_node.needs_local_transform_update = true;
      transform_tree.set_needs_update(true);
    }
    transform_node.SetTransformChanged(DamageReason::kCompositorScroll);
    property_trees()->set_changed(true);
    set_needs_update_draw_properties();
  }

  if (can_realize_on_pending_tree) {
    host_impl_->RequestImplSideInvalidationForRasterInducingScroll(id);
  }

  if (IsActiveTree()) {
    // Ensure the other trees are kept in sync.
    if (host_impl_->pending_tree() && !pushed_from_main_or_pending_tree) {
      host_impl_->pending_tree()->DidUpdateScrollOffset(
          id, pushed_from_main_or_pending_tree);
    }
    if (host_impl_->recycle_tree()) {
      host_impl_->recycle_tree()->DidUpdateScrollOffset(
          id, pushed_from_main_or_pending_tree);
    }

    // If the scroll offset is pushed from main or pending tree, we'll call
    // UpdateAllScrollbarGeometries() soon, so no need to update here. Also we
    // can't do that here because the needed data may not be complete yet.
    if (!pushed_from_main_or_pending_tree) {
      if (scroll_node == InnerViewportScrollNode() ||
          scroll_node == OuterViewportScrollNode()) {
        UpdateViewportScrollbarGeometries();
      } else {
        UpdateScrollbarGeometries(*scroll_node);
      }
    }
  }
}

bool LayerTreeImpl::SetTargetSnapAreaElementIds(
    ElementId scroll_element_id,
    TargetSnapAreaElementIds snap_target_ids) {
  ScrollNode* scroll_node =
      property_trees()->scroll_tree_mutable().MutableFindNodeFromElementId(
          scroll_element_id);
  if (!scroll_node || !scroll_node->snap_container_data.has_value()) {
    // A commit may have removed the scroller, or its snap container data, from
    // the sync tree. E.g. the pending tree may no longer contain a scroller
    // that's still on the active tree.
    return false;
  }
  bool changed = scroll_node->snap_container_data->SetTargetSnapAreaElementIds(
      snap_target_ids);
  if (IsActiveTree()) {
    // Keep the pending tree in sync. If there isn't one, update the recycle
    // tree instead, since it's reused as the next pending tree.
    if (host_impl_->pending_tree()) {
      host_impl_->pending_tree()->SetTargetSnapAreaElementIds(scroll_element_id,
                                                              snap_target_ids);
    }
    if (host_impl_->recycle_tree()) {
      host_impl_->recycle_tree()->SetTargetSnapAreaElementIds(scroll_element_id,
                                                              snap_target_ids);
    }
  }
  return changed;
}

void LayerTreeImpl::UpdateAllScrollbarGeometries() {
  if (!IsActiveTree())
    return;

  // Property tree and layer properties such should be up-to-date.
  DCHECK(lifecycle().AllowsPropertyTreeAccess());
  DCHECK(lifecycle().AllowsLayerPropertyAccess());

  for (auto& pair : element_id_to_scrollbar_layer_ids_) {
    if (const auto* scroll_node =
            property_trees()->scroll_tree().FindNodeFromElementId(pair.first)) {
      UpdateScrollbarGeometries(*scroll_node);
    }
  }
}

void LayerTreeImpl::UpdateViewportScrollbarGeometries() {
  if (!IsActiveTree()) {
    return;
  }
  if (auto* inner_scroll = InnerViewportScrollNode()) {
    UpdateScrollbarGeometries(*inner_scroll);
  }
  if (auto* outer_scroll = OuterViewportScrollNode()) {
    UpdateScrollbarGeometries(*outer_scroll);
  }
}

void LayerTreeImpl::UpdateScrollbarGeometries(const ScrollNode& scroll_node) {
  DCHECK(IsActiveTree());
  const auto& scroll_tree = property_trees()->scroll_tree();
  gfx::PointF current_offset =
      scroll_tree.current_scroll_offset(scroll_node.element_id);
  gfx::SizeF scrolling_size(scroll_node.bounds);
  gfx::Size bounds_size(scroll_tree.container_bounds(scroll_node.id));

  bool is_viewport_scrollbar = &scroll_node == InnerViewportScrollNode() ||
                               &scroll_node == OuterViewportScrollNode();
  if (is_viewport_scrollbar) {
    current_offset = TotalScrollOffset();
    gfx::SizeF viewport_bounds(bounds_size);
    if (&scroll_node == InnerViewportScrollNode()) {
      auto* outer_scroll_node = OuterViewportScrollNode();
      if (!outer_scroll_node) {
        return;
      }

      gfx::SizeF outer_viewport_bounds(
          scroll_tree.container_bounds(outer_scroll_node->id));
      // Inner viewport scroll node container bounds are in device space; divide
      // by page scale factor to get them in content space.
      viewport_bounds.InvScale(current_page_scale_factor());
      viewport_bounds.SetToMin(outer_viewport_bounds);
      // The scrolling size is only determined by the outer viewport.
      scrolling_size = gfx::SizeF(outer_scroll_node->bounds);
    } else {
      DCHECK_EQ(&scroll_node, OuterViewportScrollNode());
      auto* inner_scroll_node = InnerViewportScrollNode();
      if (!inner_scroll_node) {
        return;
      }
      gfx::SizeF inner_viewport_bounds(
          scroll_tree.container_bounds(inner_scroll_node->id));
      // Inner viewport scroll node container bounds are in device space; divide
      // by page scale factor to get them in content space.
      inner_viewport_bounds.InvScale(current_page_scale_factor());
      viewport_bounds.SetToMin(inner_viewport_bounds);
    }
    bounds_size = ToCeiledSize(viewport_bounds);
  }
  current_offset = gfx::PointF(gfx::ToRoundedPoint(current_offset));
  for (auto* scrollbar : ScrollbarsFor(scroll_node.element_id)) {
    if (scrollbar->orientation() == ScrollbarOrientation::kHorizontal) {
      scrollbar->SetCurrentPos(current_offset.x());
      scrollbar->SetClipLayerLength(bounds_size.width());
      scrollbar->SetScrollLayerLength(scrolling_size.width());
    } else {
      scrollbar->SetCurrentPos(current_offset.y());
      scrollbar->SetClipLayerLength(bounds_size.height());
      scrollbar->SetScrollLayerLength(scrolling_size.height());
    }
    if (scrollbar->is_overlay_scrollbar() &&
        scrollbar->GetScrollbarAnimator() != LayerTreeSettings::NO_ANIMATOR &&
        !scrollbar->CanScrollOrientation() &&
        scrollbar->OverlayScrollbarOpacity() > 0.f) {
      scrollbar->SetOverlayScrollbarLayerOpacityAnimated(
          0.f, /*fade_out_animation=*/false);
    }
    if (is_viewport_scrollbar) {
      scrollbar->SetVerticalAdjust(
          property_trees_.inner_viewport_container_bounds_delta().y());
    }
  }
}

const RenderSurfaceImpl* LayerTreeImpl::RootRenderSurface() const {
  // We only compute root layer damage if the tree is not empty and property
  // trees are initialized.
  // The property tree must have a size greater than kContentsRootPropertyNodeId
  // (which is index 1) to ensure the content root node exists. An "empty" tree
  // has a size of 1 (containing only the root node at index 0).
  // The content root node at index 1 is the owner of the root render surface;
  // if it doesn't exist, there is no root damage to compute.
  // During synchronization-only updates (TreesInViz flushes), expensive render
  // surface recomputations might be skipped, meaning render_surfaces_ may be
  // smaller than the number of nodes even if the content root node exists.
  if (property_trees_.effect_tree().size() > kContentsRootPropertyNodeId &&
      static_cast<size_t>(kContentsRootPropertyNodeId) <
          property_trees_.effect_tree().num_render_surfaces()) {
    return property_trees_.effect_tree().GetRenderSurface(
        kContentsRootPropertyNodeId);
  }
  return nullptr;
}

bool LayerTreeImpl::LayerListIsEmpty() const {
  return layer_list_.empty();
}

void LayerTreeImpl::SetRootLayerForTesting(std::unique_ptr<LayerImpl> layer) {
  DetachLayers();
  if (layer) {
    auto* layer_ptr = layer.get();
    AddLayer(std::move(layer));
    AddLayerShouldPushProperties(layer_ptr);
  }
  host_impl_->OnCanDrawStateChangedForTree();
}

void LayerTreeImpl::OnCanDrawStateChangedForTree() {
  host_impl_->OnCanDrawStateChangedForTree();
}

void LayerTreeImpl::InvalidateRegionForImages(
    const PaintImageIdFlatSet& images_to_invalidate) {
  TRACE_EVENT_BEGIN("cc", "LayerTreeImpl::InvalidateRegionForImages",
                    "total_layer_count", picture_layers().size());
  DCHECK(IsSyncTree());

  size_t no_images_count = 0;
  size_t no_invalidation_count = 0;
  size_t invalidated_count = 0;
  if (!images_to_invalidate.empty()) {
    // TODO(khushalsagar): It might be better to keep track of layers with
    // images and only iterate through those here.
    for (PictureLayerImpl* picture_layer : picture_layers()) {
      auto result =
          picture_layer->InvalidateRegionForImages(images_to_invalidate);
      switch (result) {
        case PictureLayerImpl::ImageInvalidationResult::kNoImages:
          ++no_images_count;
          break;
        case PictureLayerImpl::ImageInvalidationResult::kNoInvalidation:
          ++no_invalidation_count;
          break;
        case PictureLayerImpl::ImageInvalidationResult::kInvalidated:
          ++invalidated_count;
          break;
      }
    }
  }
  TRACE_EVENT_END(
      "cc", "counts",
      base::StringPrintf("no_images[%zu] no_invalidaton[%zu] invalidated[%zu]",
                         no_images_count, no_invalidation_count,
                         invalidated_count));
}

void LayerTreeImpl::InvalidateRasterInducingScrolls(
    const base::flat_set<ElementId>& scrolls_to_invalidate) {
  DCHECK(IsSyncTree());
  if (scrolls_to_invalidate.empty()) {
    did_raster_inducing_scroll_ = false;
    return;
  }
  did_raster_inducing_scroll_ = true;
  for (PictureLayerImpl* picture_layer : picture_layers()) {
    picture_layer->InvalidateRasterInducingScrolls(scrolls_to_invalidate);
  }
}

void LayerTreeImpl::InvalidateDeferredValues(
    const base::flat_set<DeferredPropertyKey>& keys_to_invalidate) {
  DCHECK(IsSyncTree());
  if (keys_to_invalidate.empty()) {
    return;
  }

  // Invalidate tiles on each picture layer that paints any changed key.
  bool invalidated = false;
  for (PictureLayerImpl* picture_layer : picture_layers()) {
    invalidated |= picture_layer->InvalidateDeferredValues(keys_to_invalidate);
  }

  // PrepareTiles() skips work when tile priorities are clean, so mark them
  // dirty to make sure the invalidated tiles get rasterized.
  if (invalidated && !is_in_resourceless_software_draw_mode()) {
    DidModifyTilePriorities(/*pending_update_tiles=*/false);
  }
}

void LayerTreeImpl::UpdateViewportContainerSizes() {
  auto* inner_viewport_scroll_node = InnerViewportScrollNode();
  auto* outer_viewport_scroll_node = OuterViewportScrollNode();
  if (!inner_viewport_scroll_node || !outer_viewport_scroll_node) {
    return;
  }

  // A Viz display tree mirrors the client's compositor state. The client runs
  // this same anchoring logic and sends the resulting inner and outer viewport
  // scroll offsets, so re-running it here applies the correction a second
  // time, possibly against intermediate state (e.g. SetBrowserControlsParams()
  // runs this with the new params but the old shown ratio). Any offset change
  // made here is never corrected, because the client only sends scroll updates
  // when its own offsets change. Viz has no authority over these offsets, so
  // don't anchor at all.
  std::optional<ViewportAnchor> anchor;
  if (!settings().trees_in_viz_in_viz_process) {
    anchor.emplace(inner_viewport_scroll_node, outer_viewport_scroll_node,
                   this);
  }
  const float top_controls_shown_ratio =
      top_controls_shown_ratio_->Current(IsActiveTree());
  const float bottom_controls_shown_ratio =
      bottom_controls_shown_ratio_->Current(IsActiveTree());
  const float top_controls_layout_height = browser_controls_shrink_blink_size()
                                               ? top_controls_height()
                                               : top_controls_min_height();
  const float top_content_offset =
      top_controls_height() > 0
          ? top_controls_height() * top_controls_shown_ratio
          : 0.f;
  float delta_from_top_controls =
      top_controls_layout_height - top_content_offset;
  const float bottom_controls_layout_height =
      browser_controls_shrink_blink_size() ? bottom_controls_height()
                                           : bottom_controls_min_height();
  const float bottom_content_offset =
      bottom_controls_height() > 0
          ? bottom_controls_height() * bottom_controls_shown_ratio
          : 0.f;
  delta_from_top_controls +=
      bottom_controls_layout_height - bottom_content_offset;

  // The delta to be added to transform matrix if dynamic safe area is
  // supported.
  auto* property_trees = this->property_trees();

  // Blink SAI is based on bottom controls shown ratio. Subtract the delta
  // added by Blink SAI.
  const float blink_bottom_content_offset =
      bottom_content_offset -
      bottom_controls_height() * bottom_controls_shown_ratio_->Delta();

  const float real_saib =
      std::max(0.0f, max_safe_area_inset_bottom() - bottom_content_offset);
  const float blink_saib = std::max(
      0.0f, max_safe_area_inset_bottom() - blink_bottom_content_offset);
  float transform_delta_by_safe_area_inset_bottom = -(real_saib - blink_saib);

  DCHECK_GT(min_page_scale_factor(), 0.f);
  transform_delta_by_safe_area_inset_bottom /= min_page_scale_factor();

  if (property_trees->transform_delta_by_safe_area_inset_bottom() !=
      transform_delta_by_safe_area_inset_bottom) {
    property_trees->SetTransformDeltaBySafeAreaInsetBottom(
        transform_delta_by_safe_area_inset_bottom);
  }

  // Adjust the viewport layers by shrinking/expanding the container to account
  // for changes in the size (e.g. browser controls) since the last resize from
  // Blink.
  gfx::Vector2dF bounds_delta(0.f, delta_from_top_controls);
  if (property_trees->inner_viewport_container_bounds_delta() == bounds_delta) {
    return;
  }

  property_trees->SetInnerViewportContainerBoundsDelta(bounds_delta);

  // Adjust the outer viewport container as well, since adjusting only the
  // inner may cause its bounds to exceed those of the outer, causing scroll
  // clamping.
  gfx::Vector2dF scaled_bounds_delta = bounds_delta;
  if (min_page_scale_factor() > 0.f) {
    scaled_bounds_delta =
        gfx::ScaleVector2d(bounds_delta, 1.f / min_page_scale_factor());
  }

  property_trees->SetOuterViewportContainerBoundsDelta(scaled_bounds_delta);
  // outer_viewport_container_bounds_delta and
  // inner_viewport_scroll_bounds_delta are the same thing.
  DCHECK_EQ(scaled_bounds_delta,
            property_trees->inner_viewport_scroll_bounds_delta());

  if (auto* outer_clip_node = OuterViewportClipNode()) {
    float adjusted_container_height =
        OuterViewportScrollNode()->container_bounds.height() +
        scaled_bounds_delta.y();
    outer_clip_node->clip.set_height(adjusted_container_height);

    // Expand all clips between the outer viewport and the inner viewport.
    auto* outer_ancestor =
        property_trees->clip_tree_mutable().HasParent(*outer_clip_node)
            ? &property_trees->clip_tree_mutable().MutableParent(
                  *outer_clip_node)
            : nullptr;
    while (outer_ancestor && outer_ancestor->id != kRootPropertyNodeId) {
      outer_ancestor->clip.Union(outer_clip_node->clip);
      outer_ancestor =
          property_trees->clip_tree_mutable().HasParent(*outer_ancestor)
              ? &property_trees->clip_tree_mutable().MutableParent(
                    *outer_ancestor)
              : nullptr;
    }
  }

  if (anchor) {
    anchor->ResetViewportToAnchoredPosition();
  }

  property_trees->clip_tree_mutable().set_needs_update(true);
  property_trees->set_full_tree_damaged(true);
  set_needs_update_draw_properties();

  // Viewport scrollbar positions are determined using the viewport bounds
  // delta.
  UpdateViewportScrollbarGeometries();
}

bool LayerTreeImpl::IsRootLayer(const LayerImpl* layer) const {
  return !layer_list_.empty() && layer_list_[0].get() == layer;
}

gfx::PointF LayerTreeImpl::TotalScrollOffset() const {
  gfx::Vector2dF offset;
  const auto& scroll_tree = property_trees()->scroll_tree();

  auto* inner_scroll = InnerViewportScrollNode();
  auto* outer_scroll = OuterViewportScrollNode();
  if (inner_scroll && outer_scroll) {
    offset += scroll_tree.current_scroll_offset(inner_scroll->element_id)
                  .OffsetFromOrigin() +
              scroll_tree.current_scroll_offset(outer_scroll->element_id)
                  .OffsetFromOrigin();
  }

  return gfx::PointAtOffsetFromOrigin(offset);
}
gfx::PointF LayerTreeImpl::TotalScrollOffset(ElementId element_id) const {
  gfx::Vector2dF offset;
  const auto& scroll_tree = property_trees()->scroll_tree();
  const ScrollNode* scroll_node = scroll_tree.FindNodeFromElementId(element_id);
  if (scroll_node) {
    offset = scroll_tree.current_scroll_offset(scroll_node->element_id)
                 .OffsetFromOrigin();
  }

  return gfx::PointAtOffsetFromOrigin(offset);
}

gfx::PointF LayerTreeImpl::TotalMaxScrollOffset() const {
  gfx::Vector2dF offset;
  const auto& scroll_tree = property_trees()->scroll_tree();

  if (viewport_property_ids_.inner_scroll != kInvalidPropertyNodeId) {
    offset += scroll_tree.MaxScrollOffset(viewport_property_ids_.inner_scroll)
                  .OffsetFromOrigin();
  }

  if (viewport_property_ids_.outer_scroll != kInvalidPropertyNodeId) {
    offset += scroll_tree.MaxScrollOffset(viewport_property_ids_.outer_scroll)
                  .OffsetFromOrigin();
  }

  return gfx::PointAtOffsetFromOrigin(offset);
}

gfx::PointF LayerTreeImpl::TotalMaxScrollOffset(ElementId element_id) const {
  gfx::Vector2dF offset;
  const auto& scroll_tree = property_trees()->scroll_tree();
  const ScrollNode* scroll_node = scroll_tree.FindNodeFromElementId(element_id);

  if (scroll_node) {
    offset = scroll_tree.MaxScrollOffset(scroll_node->id).OffsetFromOrigin();
  }

  return gfx::PointAtOffsetFromOrigin(offset);
}

OwnedLayerImplList LayerTreeImpl::DetachLayers() {
  ClearLayersThatShouldPushProperties();
  render_surface_list_.clear();
  set_needs_update_draw_properties();
  // Clear the HUD layer pointer since we're detaching all layers. If there is a
  // HUD layer, it will be reset during PullLayerTreePropertiesFrom. But we must
  // clear the ptr before then in case the HUD layer is destroyed, which would
  // leave a dangling pointer.
  hud_layer_ = nullptr;
  OwnedLayerImplList result = std::move(layer_list_);
  // TODO(crbug.com/40778609): remove diagnostic CHECK
  CHECK(!layer_list_.size());
  return result;
}

OwnedLayerImplList LayerTreeImpl::DetachLayersKeepingRootLayerForTesting() {
  auto layers = DetachLayers();
  SetRootLayerForTesting(                               // IN-TEST
      layers.ReleaseLayerForTesting(layers[0]->id()));  // IN-TEST
  return layers;
}

OwnedLayerImplList LayerTreeImpl::SwapLayers(OwnedLayerImplList new_layers) {
  OwnedLayerImplList result = DetachLayers();
  layer_list_ = std::move(new_layers);
  set_needs_update_draw_properties();
  return result;
}

void LayerTreeImpl::SetPropertyTrees(
    PropertyTrees& property_trees,
    const ViewportPropertyIds& viewport_property_ids,
    bool preserve_change_tracking) {
  if (preserve_change_tracking) {
    property_trees_.CollectChangeState();
    property_trees.ApplyChangeStateFrom(property_trees_);
  }

  // Updating the scroll tree shouldn't clobber the currently scrolling node so
  // stash it and restore it at the end of this method.  To maintain the
  // current scrolling node we need to use element ids which are stable across
  // the property tree update in SetPropertyTrees.
  ElementId scrolling_element_id;
  if (IsActiveTree()) {
    if (ScrollNode* scrolling_node = CurrentlyScrollingNode()) {
      scrolling_element_id = scrolling_node->element_id;
    }
  }

  std::vector<std::unique_ptr<RenderSurfaceImpl>> old_render_surfaces;
  property_trees_.effect_tree_mutable().TakeRenderSurfaces(
      &old_render_surfaces);

  // TODO(crbug.com/492151880): This could use std::move semantics when
  // populating the pending tree, but the assignment operator for PropertyTrees
  // is full of non-standard behaviors.
  property_trees_ = property_trees;

  property_trees_.ApplyChangedNodes(property_trees.changed_effect_nodes(),
                                    property_trees.changed_transform_nodes());
  property_trees_.set_changed(property_trees.changed());
  property_trees_.set_needs_rebuild(property_trees.needs_rebuild());
  property_trees_.set_full_tree_damaged(property_trees.full_tree_damaged());
  bool render_surfaces_changed =
      property_trees_.effect_tree_mutable().CreateOrReuseRenderSurfaces(
          &old_render_surfaces, this);
  property_trees_.effect_tree_mutable().ApplyRenderSurfaceChangedFlags(
      property_trees.surface_property_changed_flags());
  if (render_surfaces_changed) {
    set_needs_update_draw_properties();
  }
  auto copy_requests = property_trees.effect_tree_mutable().TakeCopyRequests();
  property_trees_.effect_tree_mutable().PullCopyRequestsFrom(copy_requests);
  property_trees_.set_is_main_thread(false);
  property_trees_.set_is_active(IsActiveTree());
  // The value of some effect node properties (like is_drawn) depends on
  // whether we are on the active tree or not. So, we need to update the
  // effect tree.
  if (IsActiveTree()) {
    property_trees_.effect_tree_mutable().set_needs_update(true);
  }

  const ScrollNode* scrolling_node = nullptr;
  if (scrolling_element_id) {
    auto& scroll_tree = property_trees_.scroll_tree();
    scrolling_node = scroll_tree.FindNodeFromElementId(scrolling_element_id);
  }
  SetCurrentlyScrollingNode(scrolling_node);

  // Viewport property IDs store indices pointing into property trees. Updating
  // property trees above invalidates the old viewport property IDs, so they
  // must be updated immediately to ensure they remain valid for any subsequent
  // queries against the new trees.
  SetViewportPropertyIds(viewport_property_ids);
}

void LayerTreeImpl::PullPropertiesFrom(
    CommitState& commit_state,
    const ThreadUnsafeCommitState& unsafe_state) {
  lifecycle().AdvanceTo(LayerTreeLifecycle::kBeginningSync);

  if (commit_state.next_commit_forces_redraw)
    ForceRedrawNextActivation();
  if (commit_state.next_commit_forces_minimal_damage) {
    ForceMinimalDamageNextActivation();
  }
  if (commit_state.next_commit_forces_recalculate_raster_scales)
    ForceRecalculateRasterScales();
  AddPresentationCallbacks(
      std::move(commit_state.pending_presentation_callbacks));
  AddSuccessfulPresentationCallbacks(
      std::move(commit_state.pending_successful_presentation_callbacks));

  if (commit_state.needs_full_tree_sync) {
    TreeSynchronizer::SynchronizeTrees(commit_state, unsafe_state, this);
  }

  if (commit_state.clear_caches_on_next_commit) {
    host_impl_->ClearHistory();
    host_impl_->ClearCaches();
  }

  TRACE_EVENT0("cc", "LayerTreeImpl::PullProperties");

  PullPropertyTreesFrom(commit_state, unsafe_state);
  lifecycle().AdvanceTo(LayerTreeLifecycle::kSyncedPropertyTrees);

  if (commit_state.needs_surface_ranges_sync) {
    ClearSurfaceRanges();
    SetSurfaceRanges(commit_state.SurfaceRanges());
  }

  {
    DiscardableImageMapUpdater updater(this);
    TreeSynchronizer::PushLayerProperties(commit_state, unsafe_state, this);
    lifecycle().AdvanceTo(LayerTreeLifecycle::kSyncedLayerProperties);

    for (const ElementId& id : commit_state.scrollers_clobbering_active_value) {
      property_trees()->scroll_tree_mutable().SetScrollOffsetClobberActiveValue(
          id);
    }

    for (const int layer_id :
         commit_state.picture_layer_ids_with_new_raster_source) {
      static_cast<PictureLayerImpl*>(LayerById(layer_id))
          ->CommitPendingRasterSource();
    }

    // This must happen after synchronizing property trees and after pushing
    // properties,  which updates the clobber_active_value flag (specifically in
    // Layer::PushPropertiesTo).
    // TODO(pdr): Enforce this comment with DCHECKS and a lifecycle state.
    property_trees()->scroll_tree_mutable().PushScrollUpdatesFromMainThread(
        commit_state.property_trees, this,
        settings().commit_fractional_scroll_deltas);

    // The scope should end (when the DiscardableImageMapUpdater will update
    // discardable image maps) after scroll updates because the discardable
    // image map may depend on raster-inducing scroll offsets.
  }

  PullLayerTreePropertiesFrom(commit_state);

  PassSwapPromises(std::move(commit_state.swap_promises));
  AppendEventsMetricsFromMainThread(std::move(commit_state.event_metrics));

  set_ui_resource_request_queue(commit_state.ui_resource_request_queue);

  // This must happen after synchronizing property trees and after push
  // properties, which updates property tree indices, but before animation
  // host pushes properties as animation host push properties can change
  // KeyframeModel::InEffect and we want the old InEffect value for updating
  // property tree scrolling and animation.
  // TODO(pdr): Enforce this comment with DCHECKS and a lifecycle state.
  UpdatePropertyTreeAnimationFromMainThread();

  TRACE_EVENT0("cc", "LayerTreeHost::AnimationHost::PushProperties");
  DCHECK(mutator_host());
  unsafe_state.mutator_host->PushPropertiesTo(mutator_host(),
                                              commit_state.property_trees);

  // Make sure that property tree based changes are moved to layers
  // and draw properties are invalidated.
  MoveChangeTrackingToLayers();

  UpdateAllScrollbarGeometries();

  lifecycle().AdvanceTo(LayerTreeLifecycle::kNotSyncing);
}

void LayerTreeImpl::PullPropertyTreesFrom(
    CommitState& commit_state,
    const ThreadUnsafeCommitState& unsafe_state) {
  // Property trees may store damage status. We preserve the sync tree damage
  // status by pushing the damage status from sync tree property trees to main
  // thread property trees or by moving it onto the layers.
  bool preserve_change_tracking = false;
  if (unsafe_state.root_layer && IsActiveTree() && property_trees_.changed()) {
    if (commit_state.property_trees.sequence_number() ==
        property_trees_.sequence_number()) {
      preserve_change_tracking = true;
    } else {
      MoveChangeTrackingToLayers();
    }
  }

  // In commit-to-active-tree mode there is no pending tree, so
  // ActivateSyncTree() skips its pending-tree sync path. Preserve live
  // compositor-controlled overlay scrollbar opacities in
  // commit_state.property_trees before SetPropertyTrees() copies them over
  // (matching ActivateSyncTree()). Blink never drives overlay scrollbar effect
  // opacity from the main thread and always commits 1.0 so scrollbar layer
  // updates still run.
  if (IsActiveTree()) {
    host_impl_->PushScrollbarOpacitiesFromActiveTo(commit_state.property_trees);
  }

  SetPropertyTrees(commit_state.property_trees,
                   commit_state.viewport_property_ids,
                   preserve_change_tracking);
}

void LayerTreeImpl::PullLayerTreePropertiesFrom(CommitState& commit_state) {
  if (settings().TreesInVizInClientProcess()) {
    // With TreesInViz, there can be multiple pull operations in between remote
    // display tree updates. Once a pull operation requires a full tree sync,
    // that bit must stay sticky until the update is actually processed by
    // VizLayerContext::UpdateDisplayTreeFrom() (which will reset the bit).
    set_needs_full_tree_sync(needs_full_tree_sync_ ||
                             commit_state.needs_full_tree_sync);
  } else {
    set_needs_full_tree_sync(commit_state.needs_full_tree_sync);
  }

  if (commit_state.hud_layer_id != Layer::INVALID_ID) {
    LayerImpl* hud_impl = LayerById(commit_state.hud_layer_id);
    set_hud_layer(static_cast<HeadsUpDisplayLayerImpl*>(hud_impl));
  } else {
    set_hud_layer(nullptr);
  }

  set_background_color(commit_state.background_color);
  set_have_scroll_event_handlers(commit_state.have_scroll_event_handlers);
  set_event_listener_properties(EventListenerClass::kTouchStartOrMove,
                                commit_state.GetEventListenerProperties(
                                    EventListenerClass::kTouchStartOrMove));
  set_event_listener_properties(
      EventListenerClass::kMouseWheel,
      commit_state.GetEventListenerProperties(EventListenerClass::kMouseWheel));
  set_event_listener_properties(EventListenerClass::kTouchEndOrCancel,
                                commit_state.GetEventListenerProperties(
                                    EventListenerClass::kTouchEndOrCancel));
  property_change_forces_commit_criteria_ =
      commit_state.property_change_forces_commit_criteria;

  SetViewportPropertyIds(commit_state.viewport_property_ids);

  RegisterSelection(commit_state.selection);

  PushPageScaleFromMainThread(commit_state.page_scale_factor,
                              commit_state.min_page_scale_factor,
                              commit_state.max_page_scale_factor,
                              commit_state.page_scale_factor_limits_set);

  SetBrowserControlsParams(commit_state.browser_controls_params);
  set_overscroll_behavior(commit_state.overscroll_behavior);
  PushBrowserControlsFromMainThread(commit_state.top_controls_shown_ratio,
                                    commit_state.bottom_controls_shown_ratio);

  SetDisplayColorSpaces(commit_state.display_color_spaces);
  SetExternalPageScaleFactor(commit_state.external_page_scale_factor);

  set_painted_device_scale_factor(commit_state.painted_device_scale_factor);
  SetDeviceScaleFactor(commit_state.device_scale_factor);
  SetDeviceViewportRect(commit_state.device_viewport_rect);

  SetMaxSafeAreaInsetBottom(commit_state.max_safe_area_insets.bottom());

  if (commit_state.new_local_surface_id_request)
    RequestNewLocalSurfaceId();

  if (!commit_state.screenshot_destination_token.is_empty()) {
    SetScreenshotDestinationToken(commit_state.screenshot_destination_token);
  }

  set_primary_main_frame_item_sequence_number(
      commit_state.primary_main_frame_item_sequence_number);

  SetLocalSurfaceIdFromParent(commit_state.local_surface_id_from_parent);

  if (commit_state.pending_page_scale_animation) {
    SetPendingPageScaleAnimation(
        std::move(commit_state.pending_page_scale_animation));
  }

  if (commit_state.force_send_metadata_request)
    RequestForceSendMetadata();

  set_display_transform_hint(commit_state.display_transform_hint);

  if (commit_state.delegated_ink_metadata)
    set_delegated_ink_metadata(std::move(commit_state.delegated_ink_metadata));
  else
    delegated_ink_metadata_.reset();

  // Transfer page transition directives.
  for (auto& request : commit_state.view_transition_requests)
    AddViewTransitionRequest(std::move(request));
}

void LayerTreeImpl::PushPropertyTreesTo(LayerTreeImpl* target_tree) {
  TRACE_EVENT0("cc", "LayerTreeImpl::PushPropertyTreesTo");
  bool preserve_change_tracking = false;

  // If there is no change in the active tree's property tree, pending tree's
  // property tree is directly overwritten on active tree via
  // |target_tree->SetPropertyTrees()|.
  if (target_tree->property_trees()->changed()) {
    if (property_trees()->sequence_number() ==
        target_tree->property_trees()->sequence_number()) {
      // If active tree's property tree have changed, and both active tree and
      // pending tree's property tree have same sequence number/structure,
      // i.e., no new nodes were added or removed, both property trees can
      // be merged. This is done by setting |preserve_change_tracking| here so
      // that |target_tree->SetPropertyTrees()| can merge it.
      preserve_change_tracking = true;
    } else {
      // If active tree's property tree have changed in a way that a new node
      // was added or removed and the property trees of both pending and active
      // tree can not be merged, all active tree changes are first moved to
      // layers to preserve those changes before
      // |target_tree->SetPropertyTrees()| overwrites the active tree's
      // property tree with pending tree's property tree.
      target_tree->MoveChangeTrackingToLayers();
    }
  }

  // This either overwrites active tree's property tree completely with pending
  // tree's property tree OR merge pending tree's property tree on active tree's
  // property tree depending upon |preserve_change_tracking| flag.
  target_tree->SetPropertyTrees(property_trees_, viewport_property_ids_,
                                preserve_change_tracking);

  EventMetrics::List events_metrics, raster_event_metrics;
  events_metrics.swap(events_metrics_from_main_thread_);
  raster_event_metrics.swap(event_metrics_from_raster_thread_);
  target_tree->AppendEventsMetricsFromMainThread(std::move(events_metrics));
  target_tree->AppendEventMetricsFromRasterThread(
      std::move(raster_event_metrics));
}

void LayerTreeImpl::PushSurfaceRangesTo(LayerTreeImpl* target_tree) {
  if (needs_surface_ranges_sync()) {
    target_tree->ClearSurfaceRanges();
    target_tree->SetSurfaceRanges(SurfaceRanges());
    // Reset for next update
    set_needs_surface_ranges_sync(false);
  }
}

void LayerTreeImpl::PushPropertiesTo(LayerTreeImpl* target_tree) {
  TRACE_EVENT0("cc", "LayerTreeImpl::PushPropertiesTo");
  // The request queue should have been processed and does not require a push.
  DCHECK_EQ(ui_resource_request_queue_.size(), 0u);

  PushSurfaceRangesTo(target_tree);
  target_tree->property_trees()
      ->scroll_tree_mutable()
      .PushScrollUpdatesFromPendingTree(&property_trees_, target_tree);

  if (next_activation_forces_redraw_) {
    target_tree->ForceRedrawNextActivation();
    next_activation_forces_redraw_ = false;
  }
  if (next_activation_forces_minimal_damage_) {
    target_tree->ForceMinimalDamageNextActivation();
    next_activation_forces_minimal_damage_ = false;
  }

  target_tree->PassSwapPromises(std::move(swap_promise_list_));
  swap_promise_list_.clear();

  // The page scale factor update can affect scrolling which requires that
  // these ids are set, so this must be before PushPageScaleFactorAndLimits.
  // Setting browser controls below also needs viewport scroll properties.
  target_tree->SetViewportPropertyIds(viewport_property_ids_);

  // Active tree already shares the page_scale_factor object with pending
  // tree so only the limits need to be provided.
  target_tree->PushPageScaleFactorAndLimits(nullptr, min_page_scale_factor(),
                                            max_page_scale_factor(),
                                            page_scale_factor_limits_set_);
  target_tree->SetExternalPageScaleFactor(external_page_scale_factor_);

  target_tree->SetBrowserControlsParams(browser_controls_params_);
  target_tree->PushBrowserControls(nullptr, nullptr);

  target_tree->set_overscroll_behavior(overscroll_behavior_);

  target_tree->SetDisplayColorSpaces(display_color_spaces_);

  target_tree->set_painted_device_scale_factor(painted_device_scale_factor());
  target_tree->SetDeviceScaleFactor(device_scale_factor());
  target_tree->SetDeviceViewportRect(device_viewport_rect_);

  target_tree->SetMaxSafeAreaInsetBottom(max_safe_area_inset_bottom_);

  if (TakeNewLocalSurfaceIdRequest())
    target_tree->RequestNewLocalSurfaceId();
  target_tree->SetLocalSurfaceIdFromParent(local_surface_id_from_parent());

  if (auto token = TakeScreenshotDestinationToken(); !token.is_empty()) {
    target_tree->SetScreenshotDestinationToken(std::move(token));
  }

  target_tree->set_primary_main_frame_item_sequence_number(
      primary_main_frame_item_sequence_number());

  target_tree->pending_page_scale_animation_ =
      std::move(pending_page_scale_animation_);

  if (TakeForceSendMetadataRequest())
    target_tree->RequestForceSendMetadata();

  target_tree->RegisterSelection(selection_);

  // This should match the property synchronization in
  // LayerTreeHost::finishCommitOnImplThread().
  target_tree->set_source_frame_number(source_frame_number());
  target_tree->set_trace_id(trace_id());
  target_tree->set_background_color(background_color());
  target_tree->SetDeferredValues(deferred_values_);
  target_tree->set_have_scroll_event_handlers(have_scroll_event_handlers());
  target_tree->did_raster_inducing_scroll_ = did_raster_inducing_scroll_;
  target_tree->set_event_listener_properties(
      EventListenerClass::kTouchStartOrMove,
      event_listener_properties(EventListenerClass::kTouchStartOrMove));
  target_tree->set_event_listener_properties(
      EventListenerClass::kMouseWheel,
      event_listener_properties(EventListenerClass::kMouseWheel));
  target_tree->set_event_listener_properties(
      EventListenerClass::kTouchEndOrCancel,
      event_listener_properties(EventListenerClass::kTouchEndOrCancel));

  if (hud_layer())
    target_tree->set_hud_layer(static_cast<HeadsUpDisplayLayerImpl*>(
        target_tree->LayerById(hud_layer()->id())));
  else
    target_tree->set_hud_layer(nullptr);

  // Note: this needs to happen after SetPropertyTrees.
  target_tree->HandleTickmarksVisibilityChange();
  target_tree->UpdateAllScrollbarGeometries();
  target_tree->HandleScrollbarShowRequests();
  target_tree->AddPresentationCallbacks(std::move(presentation_callbacks_));
  presentation_callbacks_.clear();
  target_tree->AddSuccessfulPresentationCallbacks(
      std::move(successful_presentation_callbacks_));
  successful_presentation_callbacks_.clear();

  if (delegated_ink_metadata_) {
    TRACE_EVENT("delegated_ink_trails", "Delegated ink metadata pushed to tree",
                perfetto::Flow::Global(delegated_ink_metadata_->trace_id()),
                "metadata", delegated_ink_metadata_->ToString());
    target_tree->set_delegated_ink_metadata(std::move(delegated_ink_metadata_));
  } else if (target_tree->delegated_ink_metadata()) {
    target_tree->clear_delegated_ink_metadata();
  }

  for (auto& request : TakeViewTransitionRequests(
           /*should_set_needs_update_draw_properties=*/true)) {
    target_tree->AddViewTransitionRequest(std::move(request));
  }

  // With TreesInViz, the Viz process is responsible for calling
  // MoveChangeTrackingToLayers. Calling it here is redundant because the
  // renderer's active tree is not used for drawing. Also calling it here
  // causes fanout of property tree to all layers which increases serialization
  // overhead with TreesInViz. However, it does need to update the top-level
  // "changed" status of its property trees so that HasDamage() will do damage
  // calculations as expected. This is achieved by calling
  // |UpdateChangeTracking()| on property tree.
  if (!target_tree->settings().TreesInVizInClientProcess()) {
    target_tree->MoveChangeTrackingToLayers();
  } else {
    // Note that both UpdateChangeTracking() and UpdateDrawProperties()
    // performs property change propagation but there is some difference.
    // UpdateChangeTracking() is a lightweight operation that updates property
    // tree damage flags. This is crucial because the Scheduler calls
    // LayerTreeHostImpl::WillBeginImplFrame(), which in turn calls
    // HasDamage(). HasDamage() relies on these flags to determine if there is
    // damage. If there is, the Scheduler proceeds with the frame and
    // eventually calls the heavyweight UpdateDrawProperties() to perform the
    // full calculations required for drawing.
    target_tree->property_trees()->UpdateChangeTracking();
  }
  target_tree->SetCreatedBeginFrameArgs(std::move(created_begin_frame_args_));
}

void LayerTreeImpl::HandleTickmarksVisibilityChange() {
  if (!host_impl_->OuterViewportScrollNode())
    return;

  ScrollbarAnimationController* controller =
      host_impl_->ScrollbarAnimationControllerForElementId(
          host_impl_->OuterViewportScrollNode()->element_id);

  if (!controller)
    return;

  for (ScrollbarLayerImplBase* scrollbar : controller->Scrollbars()) {
    if (scrollbar->orientation() != ScrollbarOrientation::kVertical) {
      continue;
    }

    // Android Overlay Scrollbar don't have FindInPage Tickmarks.
    if (scrollbar->GetScrollbarAnimator() != LayerTreeSettings::AURA_OVERLAY)
      DCHECK(!scrollbar->has_find_in_page_tickmarks());

    controller->UpdateTickmarksVisibility(
        scrollbar->has_find_in_page_tickmarks());
  }
}

void LayerTreeImpl::RequestShowScrollbars(ElementId scroll_element_id) {
  if (IsActiveTree()) {
    show_scrollbar_requests_.insert(scroll_element_id);
  }
}

void LayerTreeImpl::HandleScrollbarShowRequests() {
  for (ElementId scroll_element_id : show_scrollbar_requests_) {
    if (ScrollbarAnimationController* controller =
            host_impl_->ScrollbarAnimationControllerForElementId(
                scroll_element_id)) {
      controller->DidRequestShow();
    }
  }
  show_scrollbar_requests_.clear();
}

void LayerTreeImpl::MoveChangeTrackingToLayers() {
  // We need to update the change tracking on property trees before we move it
  // onto the layers.
  property_trees_.UpdateChangeTracking();
  for (auto* layer : *this) {
    if (layer->LayerPropertyChanged()) {
      if (layer->LayerPropertyChangedFromPropertyTrees()) {
        layer->NoteLayerPropertyChangedFromPropertyTrees();
      }
    }
  }
  EffectTree& effect_tree = property_trees_.effect_tree_mutable();
  for (int id = kContentsRootPropertyNodeId;
       id < static_cast<int>(effect_tree.size()); ++id) {
    RenderSurfaceImpl* render_surface = effect_tree.GetRenderSurface(id);
    if (render_surface && render_surface->AncestorPropertyChanged())
      render_surface->NoteAncestorPropertyChanged();
  }
}

void LayerTreeImpl::ForceRecalculateRasterScales() {
  for (PictureLayerImpl* layer : picture_layers()) {
    layer->ResetRasterScale();
  }
}

bool LayerTreeImpl::IsElementInPropertyTree(ElementId element_id) const {
  return property_trees()->HasElement(element_id);
}

ElementListType LayerTreeImpl::GetElementTypeForAnimation() const {
  return IsActiveTree() ? ElementListType::ACTIVE : ElementListType::PENDING;
}

void LayerTreeImpl::ValidateEffectTreeMapping(ElementId element_id,
                                              PropertyMutation mutation) {
  auto count = property_trees()->effect_tree().element_id_to_node_index().count(
      element_id);

  if (count != 1) {
    UMA_HISTOGRAM_ENUMERATION(
        "Compositing.Animation.MissingPropertyNodeForElementId", mutation);
  }
}

void LayerTreeImpl::RequestCommitForPropertyMutationIfNeeded(
    PropertyMutation mutation) {
  // If the animation isn't active on the sync tree then it has been invalidated
  // on the main thread and the main thread doesn't need to react to it.
  if (!IsPendingTree() && !IsRecycleTree()) {
    return;
  }
  bool needs_commit = false;
  switch (mutation) {
    case PropertyMutation::kTransform:
      needs_commit = property_change_forces_commit_criteria_ !=
                     PropertyChangeForcesCommitCriteria::kNone;
      break;
    case PropertyMutation::kOpacity:
    case PropertyMutation::kFilter:
    case PropertyMutation::kBackdropFilter:
      needs_commit = property_change_forces_commit_criteria_ ==
                     PropertyChangeForcesCommitCriteria::kAny;
      break;
    default:
      NOTREACHED();
  }
  if (needs_commit) {
    host_impl_->SetNeedsCommit();
  }
}

void LayerTreeImpl::SetTransformMutated(ElementId element_id,
                                        const gfx::Transform& transform) {
  ValidateEffectTreeMapping(element_id, PropertyMutation::kTransform);
  if (property_trees()->transform_tree_mutable().OnTransformAnimated(
          element_id, transform)) {
    set_needs_update_draw_properties();
    RequestCommitForPropertyMutationIfNeeded(PropertyMutation::kTransform);
  }
}

void LayerTreeImpl::SetOpacityMutated(ElementId element_id, float opacity) {
  ValidateEffectTreeMapping(element_id, PropertyMutation::kOpacity);
  if (property_trees()->effect_tree_mutable().OnOpacityAnimated(element_id,
                                                                opacity)) {
    set_needs_update_draw_properties();
    RequestCommitForPropertyMutationIfNeeded(PropertyMutation::kOpacity);
  }
}

void LayerTreeImpl::SetFilterMutated(ElementId element_id,
                                     const FilterOperations& filters) {
  ValidateEffectTreeMapping(element_id, PropertyMutation::kFilter);
  if (property_trees()->effect_tree_mutable().OnFilterAnimated(element_id,
                                                               filters)) {
    set_needs_update_draw_properties();
    RequestCommitForPropertyMutationIfNeeded(PropertyMutation::kFilter);
  }
}

void LayerTreeImpl::SetBackdropFilterMutated(
    ElementId element_id,
    const FilterOperations& backdrop_filters) {
  ValidateEffectTreeMapping(element_id, PropertyMutation::kBackdropFilter);
  if (property_trees()->effect_tree_mutable().OnBackdropFilterAnimated(
          element_id, backdrop_filters)) {
    set_needs_update_draw_properties();
    RequestCommitForPropertyMutationIfNeeded(PropertyMutation::kBackdropFilter);
  }
}

void LayerTreeImpl::AddPresentationCallbacks(
    std::vector<PresentationTimeCallbackBuffer::Callback> callbacks) {
  std::ranges::move(callbacks, std::back_inserter(presentation_callbacks_));
}

std::vector<PresentationTimeCallbackBuffer::Callback>
LayerTreeImpl::TakePresentationCallbacks() {
  std::vector<PresentationTimeCallbackBuffer::Callback> callbacks;
  callbacks.swap(presentation_callbacks_);
  return callbacks;
}

void LayerTreeImpl::AddSuccessfulPresentationCallbacks(
    std::vector<PresentationTimeCallbackBuffer::SuccessfulCallbackWithDetails>
        callbacks) {
  std::ranges::move(callbacks,
                    std::back_inserter(successful_presentation_callbacks_));
}

std::vector<PresentationTimeCallbackBuffer::SuccessfulCallbackWithDetails>
LayerTreeImpl::TakeSuccessfulPresentationCallbacks() {
  std::vector<PresentationTimeCallbackBuffer::SuccessfulCallbackWithDetails>
      callbacks;
  callbacks.swap(successful_presentation_callbacks_);
  return callbacks;
}

LayerImpl* LayerTreeImpl::InnerViewportScrollLayerForTesting() const {
  if (auto* scroll_node = InnerViewportScrollNode())
    return LayerByElementId(scroll_node->element_id);
  return nullptr;
}

LayerImpl* LayerTreeImpl::OuterViewportScrollLayerForTesting() const {
  if (auto* scroll_node = OuterViewportScrollNode())
    return LayerByElementId(scroll_node->element_id);
  return nullptr;
}

ScrollNode* LayerTreeImpl::CurrentlyScrollingNode() {
  DCHECK(IsActiveTree());
  return property_trees_.scroll_tree_mutable().CurrentlyScrollingNode();
}

const ScrollNode* LayerTreeImpl::CurrentlyScrollingNode() const {
  return property_trees_.scroll_tree().CurrentlyScrollingNode();
}

void LayerTreeImpl::SetCurrentlyScrollingNode(const ScrollNode* node) {
  ScrollTree& scroll_tree = property_trees()->scroll_tree_mutable();
  ScrollNode* old_node = scroll_tree.CurrentlyScrollingNode();

  ElementId old_element_id = old_node ? old_node->element_id : ElementId();
  ElementId new_element_id = node ? node->element_id : ElementId();
  if (old_element_id == new_element_id)
    return;

  scroll_tree.set_currently_scrolling_node(node ? node->id
                                                : kInvalidPropertyNodeId);
}

void LayerTreeImpl::ClearCurrentlyScrollingNode() {
  SetCurrentlyScrollingNode(nullptr);
}

float LayerTreeImpl::ClampPageScaleFactorToLimits(
    float page_scale_factor) const {
  if (!page_scale_factor_limits_set_) {
    return page_scale_factor;
  }
  if (page_scale_factor < min_page_scale_factor_) {
    return min_page_scale_factor_;
  }
  if (page_scale_factor > max_page_scale_factor_) {
    return max_page_scale_factor_;
  }
  return page_scale_factor;
}

void LayerTreeImpl::UpdatePropertyTreeAnimationFromMainThread() {
  // TODO(enne): This should get replaced by pulling out animations into their
  // own trees.  Then animations would have their own ways of synchronizing
  // across commits.  This occurs to push updates from animations that have
  // ticked since begin frame to a newly-committed property tree.
  if (layer_list_.empty())
    return;

  // Note we lazily delete element ids from the |element_id_to_xxx|
  // maps below if we find they have no node present in their
  // respective tree. This can be the case if the layer associated
  // with that element id has been removed.

  // This code is assumed to only run on the sync tree; the node updates are
  // then synced when the tree is activated. See http://crbug.com/916512
  DCHECK(IsSyncTree());
  auto& transform_tree = property_trees_.transform_tree_mutable();

  for (auto iter : transform_tree.element_id_to_node_index())
    UpdateTransformAnimation(iter.first, iter.second);
}

void LayerTreeImpl::UpdateTransformAnimation(ElementId element_id,
                                             int transform_node_index) {
  // This includes all animations, even those that are finished but
  // haven't yet been deleted.

  // A given ElementId should be associated with only a single transform
  // property.  However, the ElementId is opaque to cc.  (If it comes from
  // blink, it was constructed with a CompositorElementIdNamespace specific to
  // the correct property.  Otherwise, only the transform property should be
  // used.)
  const TargetProperty::Type transform_properties[] = {
      TargetProperty::TRANSFORM, TargetProperty::SCALE, TargetProperty::ROTATE,
      TargetProperty::TRANSLATE};
#if DCHECK_IS_ON()
  unsigned property_count = 0u;
#endif

  for (TargetProperty::Type property : transform_properties) {
    if (mutator_host()->HasAnyAnimationTargetingProperty(element_id,
                                                         property)) {
#if DCHECK_IS_ON()
      ++property_count;
#endif
      TransformTree& transform_tree =
          property_trees()->transform_tree_mutable();
      if (transform_node_index != kInvalidPropertyNodeId) {
        TransformNode& node = transform_tree.MutableNode(transform_node_index);
        ElementListType list_type = GetElementTypeForAnimation();
        bool has_potential_animation =
            mutator_host()->HasPotentiallyRunningAnimationForProperty(
                element_id, list_type, property);
        if (node.has_potential_animation != has_potential_animation) {
          node.has_potential_animation = has_potential_animation;
          node.maximum_animation_scale =
              mutator_host()->MaximumScale(element_id, list_type);
          transform_tree.set_needs_update(true);
          set_needs_update_draw_properties();
        }
      }
    }
  }
#if DCHECK_IS_ON()
  DCHECK_LE(property_count, 1u);
#endif
}

void LayerTreeImpl::UpdatePageScaleNode() {
  if (!PageScaleTransformNode()) {
    DCHECK(layer_list_.empty() || current_page_scale_factor() == 1);
    return;
  }
  draw_property_utils::UpdatePageScaleFactor(
      property_trees(), PageScaleTransformNode(), current_page_scale_factor());
}

void LayerTreeImpl::SetPageScaleOnActiveTree(float active_page_scale) {
  DCHECK(IsActiveTree());
  DCHECK(lifecycle().AllowsPropertyTreeAccess());
  float clamped_page_scale = ClampPageScaleFactorToLimits(active_page_scale);
  // Temporary crash logging for https://crbug.com/845097.
  static bool has_dumped_without_crashing = false;
  if (!host_impl_->settings().is_for_scalable_page &&
      clamped_page_scale != 1.f && !has_dumped_without_crashing) {
    has_dumped_without_crashing = true;
    static auto* psf_oopif_error = base::debug::AllocateCrashKeyString(
        "psf_oopif_error", base::debug::CrashKeySize::Size32);
    base::debug::SetCrashKeyString(
        psf_oopif_error, base::StringPrintf("%f", clamped_page_scale));
    base::debug::DumpWithoutCrashing();
  }
  if (page_scale_factor()->SetCurrent(clamped_page_scale))
    DidUpdatePageScale(/*page_scale_changed=*/true);
}

void LayerTreeImpl::PushPageScaleFromMainThread(float page_scale_factor,
                                                float min_page_scale_factor,
                                                float max_page_scale_factor,
                                                bool limits_set) {
  PushPageScaleFactorAndLimits(&page_scale_factor, min_page_scale_factor,
                               max_page_scale_factor, limits_set);
}

void LayerTreeImpl::SetPageScaleFactorAndLimitsForDisplayTree(
    float page_scale_factor,
    float min_page_scale_factor,
    float max_page_scale_factor) {
  DCHECK(settings().trees_in_viz_in_viz_process);
  const bool changed_page_scale =
      page_scale_factor_->SetCurrent(page_scale_factor);
  const bool changed_limits =
      SetPageScaleFactorLimits(min_page_scale_factor, max_page_scale_factor,
                               /*limits_set=*/true);

  if (changed_page_scale || changed_limits) {
    DidUpdatePageScale(changed_page_scale);
  }
}

void LayerTreeImpl::PushPageScaleFactorAndLimits(const float* page_scale_factor,
                                                 float min_page_scale_factor,
                                                 float max_page_scale_factor,
                                                 bool limits_set) {
  DCHECK(page_scale_factor || IsActiveTree());
  const float previous_page_scale = current_page_scale_factor();
  const bool changed_limits = SetPageScaleFactorLimits(
      min_page_scale_factor, max_page_scale_factor, limits_set);
  bool changed_page_scale = false;

  if (page_scale_factor) {
    DCHECK(!IsActiveTree() || !host_impl_->pending_tree());
    changed_page_scale |=
        page_scale_factor_->PushMainToPending(*page_scale_factor);
  }

  if (IsActiveTree()) {
    changed_page_scale |= page_scale_factor_->PushPendingToActive();
  }

  if (changed_page_scale || changed_limits) {
    DidUpdatePageScale(IsActiveTree() &&
                       current_page_scale_factor() != previous_page_scale);
  }
}

void LayerTreeImpl::SetBrowserControlsParams(
    const BrowserControlsParams& params) {
  if (browser_controls_params_ == params)
    return;

  browser_controls_params_ = params;
  UpdateViewportContainerSizes();

  if (IsActiveTree()) {
    // Without TreeAnimationsInViz, the Viz display tree mirrors browser
    // controls ratios produced by the renderer. Do not initialize a local
    // height-change animation because it will never be ticked and its
    // animation bounds would clamp the incoming renderer ratios.
    const bool can_animate_browser_controls =
        !settings().trees_in_viz_in_viz_process ||
        settings().TreeAnimationsInVizInVizProcess();

    host_impl_->browser_controls_manager()->OnBrowserControlsParamsChanged(
        params.animate_browser_controls_height_changes &&
        can_animate_browser_controls);
  }
}

void LayerTreeImpl::set_overscroll_behavior(
    const OverscrollBehavior& behavior) {
  overscroll_behavior_ = behavior;
}

bool LayerTreeImpl::ClampTopControlsShownRatio() {
  float ratio = top_controls_shown_ratio_->Current(true);
  auto range = std::make_pair(0.f, 1.f);
  if (IsActiveTree()) {
    // BCOM might need to set ratios outside the [0, 1] range (e.g. animation
    // running). So, use the values it provides instead of clamping to [0, 1].
    range =
        host_impl_->browser_controls_manager()->TopControlsShownRatioRange();
  }
  return top_controls_shown_ratio_->SetCurrent(
      std::clamp(ratio, range.first, range.second));
}

bool LayerTreeImpl::ClampBottomControlsShownRatio() {
  float ratio = bottom_controls_shown_ratio_->Current(true);
  auto range = std::make_pair(0.f, 1.f);
  if (IsActiveTree()) {
    // BCOM might need to set ratios outside the [0, 1] range (e.g. animation
    // running). So, use the values it provides instead of clamping to [0, 1].
    range =
        host_impl_->browser_controls_manager()->BottomControlsShownRatioRange();
  }
  return bottom_controls_shown_ratio_->SetCurrent(
      std::clamp(ratio, range.first, range.second));
}

bool LayerTreeImpl::SetCurrentBrowserControlsShownRatio(float top_ratio,
                                                        float bottom_ratio) {
  TRACE_EVENT2("cc", "LayerTreeImpl::SetCurrentBrowserControlsShownRatio",
               "top_ratio", top_ratio, "bottom_ratio", bottom_ratio);
  bool changed = top_controls_shown_ratio_->SetCurrent(top_ratio);
  changed |= ClampTopControlsShownRatio();
  changed |= bottom_controls_shown_ratio_->SetCurrent(bottom_ratio);
  changed |= ClampBottomControlsShownRatio();
  return changed;
}

void LayerTreeImpl::PushBrowserControlsFromMainThread(
    float top_controls_shown_ratio,
    float bottom_controls_shown_ratio) {
  PushBrowserControls(&top_controls_shown_ratio, &bottom_controls_shown_ratio);
}

void LayerTreeImpl::PushBrowserControls(
    const float* top_controls_shown_ratio,
    const float* bottom_controls_shown_ratio) {
  DCHECK(top_controls_shown_ratio || bottom_controls_shown_ratio ||
         IsActiveTree());
  DCHECK(!top_controls_shown_ratio || bottom_controls_shown_ratio);
  DCHECK(top_controls_shown_ratio || IsActiveTree());

  if (top_controls_shown_ratio) {
    DCHECK(!IsActiveTree() || !host_impl_->pending_tree());
    top_controls_shown_ratio_->PushMainToPending(*top_controls_shown_ratio);
    bottom_controls_shown_ratio_->PushMainToPending(
        *bottom_controls_shown_ratio);
    if (!IsActiveTree())
      UpdateViewportContainerSizes();
  }
  if (IsActiveTree()) {
    bool changed_active = top_controls_shown_ratio_->PushPendingToActive();
    changed_active |= ClampTopControlsShownRatio();
    changed_active |= bottom_controls_shown_ratio_->PushPendingToActive();
    changed_active |= ClampBottomControlsShownRatio();
    if (changed_active)
      host_impl_->DidChangeBrowserControlsPosition();
  }
}

bool LayerTreeImpl::SetPageScaleFactorLimits(float min_page_scale_factor,
                                             float max_page_scale_factor,
                                             bool limits_set) {
  DCHECK_GT(min_page_scale_factor, 0.f);
  DCHECK_GE(max_page_scale_factor, min_page_scale_factor);

  if (page_scale_factor_limits_set_ == limits_set &&
      min_page_scale_factor == min_page_scale_factor_ &&
      max_page_scale_factor == max_page_scale_factor_) {
    return false;
  }

  page_scale_factor_limits_set_ = limits_set;
  min_page_scale_factor_ = min_page_scale_factor;
  max_page_scale_factor_ = max_page_scale_factor;

  return true;
}

void LayerTreeImpl::DidUpdatePageScale(bool page_scale_changed) {
  if (IsActiveTree()) {
    page_scale_changed |= page_scale_factor()->SetCurrent(
        ClampPageScaleFactorToLimits(current_page_scale_factor()));

    // Ensure the other trees are kept in sync.
    if (host_impl_->pending_tree())
      host_impl_->pending_tree()->DidUpdatePageScale(page_scale_changed);
    if (host_impl_->recycle_tree())
      host_impl_->recycle_tree()->DidUpdatePageScale(page_scale_changed);

    if (page_scale_changed) {
      if (settings().scrollbar_flash_once_after_scroll_update) {
        host_impl_->OnPageScaleUpdated();
      } else if (auto* scroll_node = host_impl_->OuterViewportScrollNode()) {
        if (ScrollbarAnimationController* controller =
                host_impl_->ScrollbarAnimationControllerForElementId(
                    scroll_node->element_id)) {
          controller->DidScrollUpdate();
        }
      }
    }
  }

  DCHECK(lifecycle().AllowsPropertyTreeAccess());
  UpdatePageScaleNode();

  set_needs_update_draw_properties();

  // Viewport scrollbar sizes depend on the page scale factor.
  UpdateViewportScrollbarGeometries();
}

void LayerTreeImpl::SetDeviceScaleFactor(float device_scale_factor) {
  if (device_scale_factor == device_scale_factor_)
    return;
  device_scale_factor_ = device_scale_factor;

  set_needs_update_draw_properties();
  if (IsActiveTree())
    host_impl_->SetViewportDamage(GetDeviceViewport());
}

void LayerTreeImpl::SetLocalSurfaceIdFromParent(
    const viz::LocalSurfaceId& local_surface_id_from_parent) {
  local_surface_id_from_parent_ = local_surface_id_from_parent;
}

void LayerTreeImpl::RequestNewLocalSurfaceId() {
  new_local_surface_id_request_ = true;
}

bool LayerTreeImpl::TakeNewLocalSurfaceIdRequest() {
  bool new_local_surface_id_request = new_local_surface_id_request_;
  new_local_surface_id_request_ = false;
  return new_local_surface_id_request;
}

void LayerTreeImpl::SetScreenshotDestinationToken(
    base::UnguessableToken destination_token) {
  screenshot_destination_ = std::move(destination_token);
}

base::UnguessableToken LayerTreeImpl::TakeScreenshotDestinationToken() {
  base::UnguessableToken token = std::move(screenshot_destination_);
  screenshot_destination_ = base::UnguessableToken();
  return token;
}

void LayerTreeImpl::SetDeviceViewportRect(
    const gfx::Rect& device_viewport_rect) {
  if (device_viewport_rect == device_viewport_rect_)
    return;
  device_viewport_rect_ = device_viewport_rect;
  device_viewport_rect_changed_ = true;

  set_needs_update_draw_properties();
  if (!IsActiveTree())
    return;

  UpdateViewportContainerSizes();
  host_impl_->OnCanDrawStateChangedForTree();
  host_impl_->SetViewportDamage(GetDeviceViewport());
}

gfx::Rect LayerTreeImpl::GetDeviceViewport() const {
  // TODO(fsamuel): We should plumb |external_viewport| similar to the
  // way we plumb |device_viewport_rect_|.
  const gfx::Rect& external_viewport = host_impl_->external_viewport();
  if (external_viewport.IsEmpty())
    return device_viewport_rect_;
  return external_viewport;
}

void LayerTreeImpl::SetMaxSafeAreaInsetBottom(
    float max_safe_area_inset_bottom) {
  max_safe_area_inset_bottom_ = max_safe_area_inset_bottom;
}

void LayerTreeImpl::SetDisplayColorSpaces(
    const gfx::DisplayColorSpaces& display_color_spaces) {
  if (display_color_spaces_ == display_color_spaces)
    return;
  display_color_spaces_ = display_color_spaces;
}

void LayerTreeImpl::SetExternalPageScaleFactor(
    float external_page_scale_factor) {
  if (external_page_scale_factor_ == external_page_scale_factor)
    return;

  external_page_scale_factor_ = external_page_scale_factor;
  DidUpdatePageScale(/*page_scale_changed=*/true);
}

SyncedScale* LayerTreeImpl::page_scale_factor() {
  return page_scale_factor_.get();
}

const SyncedScale* LayerTreeImpl::page_scale_factor() const {
  return page_scale_factor_.get();
}

gfx::SizeF LayerTreeImpl::ScrollableViewportSize() const {
  if (!InnerViewportScrollNode())
    return gfx::SizeF();

  gfx::Size container_bounds = property_trees()->scroll_tree().container_bounds(
      viewport_property_ids_.inner_scroll);
  return gfx::ScaleSize(gfx::SizeF(container_bounds),
                        1.0f / page_scale_factor_for_scroll());
}

gfx::Rect LayerTreeImpl::RootScrollLayerDeviceViewportBounds() const {
  const ScrollNode* root_scroll_node = OuterViewportScrollNode();
  if (!root_scroll_node) {
    DCHECK(!InnerViewportScrollNode());
    return gfx::Rect();
  }
  return MathUtil::MapEnclosingClippedRect(
      property_trees()->transform_tree().ToScreen(
          root_scroll_node->transform_id),
      gfx::Rect(root_scroll_node->bounds));
}

void LayerTreeImpl::ApplySentScrollAndScaleDeltasFromAbortedCommit(
    bool next_bmf,
    bool main_frame_applied_deltas) {
  DCHECK(IsActiveTree());

  page_scale_factor()->AbortCommit(next_bmf, main_frame_applied_deltas);
  top_controls_shown_ratio()->AbortCommit(next_bmf, main_frame_applied_deltas);
  bottom_controls_shown_ratio()->AbortCommit(next_bmf,
                                             main_frame_applied_deltas);

  if (layer_list_.empty())
    return;

  property_trees()
      ->scroll_tree_mutable()
      .ApplySentScrollDeltasFromAbortedCommit(next_bmf,
                                              main_frame_applied_deltas);
}

void LayerTreeImpl::SetViewportPropertyIds(const ViewportPropertyIds& ids) {
  viewport_property_ids_ = ids;
  // Outer viewport properties exist only if inner viewport property exists.
  DCHECK(ids.inner_scroll != kInvalidPropertyNodeId ||
         (ids.outer_scroll == kInvalidPropertyNodeId &&
          ids.outer_clip == kInvalidPropertyNodeId));

  if (auto* inner_scroll = InnerViewportScrollNode()) {
    if (auto* inner_scroll_layer = LayerByElementId(inner_scroll->element_id))
      inner_scroll_layer->set_is_inner_viewport_scroll_layer();
  }
}

const TransformNode* LayerTreeImpl::OverscrollElasticityTransformNode() const {
  // TODO(500458345): Convert these to const refs.
  int id = viewport_property_ids_.overscroll_elasticity_transform;
  if (id == kInvalidPropertyNodeId) {
    return nullptr;
  }
  return &property_trees()->transform_tree().Node(id);
}

const TransformNode* LayerTreeImpl::PageScaleTransformNode() const {
  // TODO(500458345): Convert these to const refs.
  int id = viewport_property_ids_.page_scale_transform;
  if (id == kInvalidPropertyNodeId) {
    return nullptr;
  }
  return &property_trees()->transform_tree().Node(id);
}

const ScrollNode* LayerTreeImpl::InnerViewportScrollNode() const {
  // TODO(500458345): Convert these to const refs.
  int id = viewport_property_ids_.inner_scroll;
  if (id == kInvalidPropertyNodeId) {
    return nullptr;
  }
  return &property_trees()->scroll_tree().Node(id);
}

const ClipNode* LayerTreeImpl::OuterViewportClipNode() const {
  // TODO(500458345): Convert these to const refs.
  int id = viewport_property_ids_.outer_clip;
  if (id == kInvalidPropertyNodeId) {
    return nullptr;
  }
  return &property_trees()->clip_tree().Node(id);
}

const ScrollNode* LayerTreeImpl::OuterViewportScrollNode() const {
  // TODO(500458345): Convert these to const refs.
  int id = viewport_property_ids_.outer_scroll;
  if (id == kInvalidPropertyNodeId) {
    return nullptr;
  }
  return &property_trees()->scroll_tree().Node(id);
}

// For unit tests, we use the layer's id as its element id.
void LayerTreeImpl::SetElementIdsForTesting() {
  for (auto* layer : *this) {
    if (!layer->element_id())
      layer->SetElementId(LayerIdToElementIdForTesting(layer->id()));
  }
}

bool LayerTreeImpl::UpdateDrawProperties(
    bool update_tiles,
    bool update_image_animation_controller,
    LayerImplList* output_update_layer_list_for_testing) {
  if (!needs_update_draw_properties_)
    return true;

  TRACE_EVENT0("cc,benchmark", "LayerTreeImpl::UpdateDrawProperties");

  // Calling UpdateDrawProperties must clear this flag, so there can be no
  // early outs before this.
  needs_update_draw_properties_ = false;
  needs_update_tiles_ = false;

  // For max_texture_size. When a new output surface is received the needs
  // update draw properties flag is set again.
  if (!host_impl_->layer_tree_frame_sink())
    return false;

  // Clear this after the renderer early out, as it should still be
  // possible to hit test even without a renderer.
  render_surface_list_.clear();

  if (layer_list_.empty()) {
    return true;
  }

  {
    base::ElapsedTimer timer;
    TRACE_EVENT2("cc,benchmark",
                 "LayerTreeImpl::UpdateDrawProperties::CalculateDrawProperties",
                 "IsActive", IsActiveTree(), "SourceFrameNumber",
                 source_frame_number_);
    // We verify visible rect calculations whenever we verify clip tree
    // calculations except when this function is explicitly passed a flag asking
    // us to skip it.
    draw_property_utils::CalculateDrawProperties(
        this, &render_surface_list_, output_update_layer_list_for_testing);
  }

  TRACE_EVENT2("cc,benchmark", "LayerTreeImpl::UpdateDrawProperties::Occlusion",
               "IsActive", IsActiveTree(), "SourceFrameNumber",
               source_frame_number_);
  OcclusionTracker occlusion_tracker(RootRenderSurface()->content_rect(),
                                     &property_trees()->effect_tree());
  occlusion_tracker.set_minimum_tracking_size(
      settings().minimum_occlusion_tracking_size);

  for (EffectTreeLayerListIterator it(*this);
       it.state() != EffectTreeLayerListIterator::State::kEnd;
       it.Advance(*this)) {
    occlusion_tracker.EnterLayer(it, *this);

    if (it.state() == EffectTreeLayerListIterator::State::kLayer) {
      LayerImpl* layer = it.CurrentLayer(*this);
      layer->draw_properties().occlusion_in_content_space =
          occlusion_tracker.GetCurrentOcclusionForLayer(layer->DrawTransform());
    }

    // TODO(khushalsagar) : Skip computing occlusion for shared elements. See
    // crbug.com/1258058.
    if (it.state() ==
        EffectTreeLayerListIterator::State::kContributingSurface) {
      const RenderSurfaceImpl* occlusion_surface =
          occlusion_tracker.OcclusionSurfaceForContributingSurface();
      gfx::Transform draw_transform;
      RenderSurfaceImpl* render_surface = it.CurrentRenderSurface(*this);
      if (occlusion_surface) {
        // We are calculating transform between two render surfaces. So, we
        // need to apply the surface contents scale at target and remove the
        // surface contents scale at source.
        property_trees()->GetToTarget(render_surface->TransformTreeIndex(),
                                      occlusion_surface->EffectTreeIndex(),
                                      &draw_transform);
        const EffectNode& effect_node = property_trees()->effect_tree().Node(
            render_surface->EffectTreeIndex());
        draw_property_utils::ConcatInverseSurfaceContentsScale(effect_node,
                                                               &draw_transform);
        draw_transform.PostTranslate(
            occlusion_surface->pixel_alignment_offset());
      }

      Occlusion occlusion =
          occlusion_tracker.GetCurrentOcclusionForContributingSurface(
              draw_transform);
      render_surface->set_occlusion_in_content_space(occlusion);
    }

    occlusion_tracker.LeaveLayer(it, *this);
  }

  unoccluded_screen_space_region_ =
      occlusion_tracker.ComputeVisibleRegionInScreen(this);

  // Resourceless draw do not need tiles and should not affect existing tile
  // priorities.
  if (!is_in_resourceless_software_draw_mode()) {
    needs_update_tiles_ = true;
    bool tile_priorities_may_be_updated = true;
    if (update_tiles) {
      tile_priorities_may_be_updated = UpdateTiles();
    }
    if (tile_priorities_may_be_updated) {
      DidModifyTilePriorities(/*pending_update_tiles=*/!update_tiles);
    }
  }

  if (update_image_animation_controller && image_animation_controller()) {
    CHECK(!settings().trees_in_viz_in_viz_process);
    image_animation_controller()->UpdateStateFromDrivers(
        host_impl()->GatherAnimatedImageDriverState());
  }

  device_viewport_rect_changed_ = false;

  DCHECK(!needs_update_draw_properties_)
      << "CalcDrawProperties should not set_needs_update_draw_properties()";
  return true;
}

bool LayerTreeImpl::UpdateTiles() {
  if (!needs_update_tiles_) {
    return false;
  }
  needs_update_tiles_ = false;

  TRACE_EVENT_BEGIN("cc,benchmark", "LayerTreeImpl::UpdateTiles", "IsActive",
                    IsActiveTree(), "SourceFrameNumber", source_frame_number_);
  size_t layers_updated_count = 0;
  bool tile_priorities_updated = false;
  const bool release_tile_resources_for_hidden_layers =
      settings().release_tile_resources_for_hidden_layers;
  for (PictureLayerImpl* layer : picture_layers()) {
    if (!layer->HasValidTilePriorities()) {
      if (release_tile_resources_for_hidden_layers) {
        layer->ReleaseResources();
      }
      continue;
    }
    ++layers_updated_count;
    tile_priorities_updated |= layer->UpdateTiles();
  }

  TRACE_EVENT_END("cc,benchmark", "layers_updated_count", layers_updated_count);
  return tile_priorities_updated;
}

const RenderSurfaceList& LayerTreeImpl::GetRenderSurfaceList() const {
  // If this assert triggers, then the list is dirty.
  DCHECK(!needs_update_draw_properties_);
  return render_surface_list_;
}

RenderSurfaceImpl* LayerTreeImpl::GetRenderSurface(int effect_id) {
  return property_trees_.effect_tree_mutable().GetRenderSurface(effect_id);
}

const RenderSurfaceImpl* LayerTreeImpl::GetRenderSurface(int effect_id) const {
  return property_trees_.effect_tree().GetRenderSurface(effect_id);
}

const Region& LayerTreeImpl::UnoccludedScreenSpaceRegion() const {
  // If this assert triggers, then the render_surface_list_ is dirty, so the
  // unoccluded_screen_space_region_ is not valid anymore.
  DCHECK(!needs_update_draw_properties_);
  return unoccluded_screen_space_region_;
}

gfx::SizeF LayerTreeImpl::ScrollableSize() const {
  auto* scroll_node = OuterViewportScrollNode();
  if (!scroll_node) {
    DCHECK(!InnerViewportScrollNode());
    return gfx::SizeF();
  }
  const auto& scroll_tree = property_trees()->scroll_tree();
  auto size = scroll_tree.scroll_bounds(scroll_node->id);
  size.SetToMax(gfx::SizeF(scroll_tree.container_bounds(scroll_node->id)));
  return size;
}

LayerImpl* LayerTreeImpl::LayerById(int id) const {
  auto iter = layer_list_.find(id);
  return iter != layer_list_.end() ? iter->get() : nullptr;
}

// TODO(masonf): If this shows up on profiles, this could use
// a layer_element_map_ approach similar to LayerById().
LayerImpl* LayerTreeImpl::LayerByElementId(ElementId element_id) const {
  auto it = std::ranges::find(base::Reversed(*this), element_id,
                              &LayerImpl::element_id);
  if (it == rend())
    return nullptr;
  return *it;
}

void LayerTreeImpl::SetSurfaceRanges(
    base::flat_set<viz::SurfaceRange> surface_ranges) {
  DCHECK(surface_layer_ranges_.empty());
  surface_layer_ranges_ = std::move(surface_ranges);
  needs_surface_ranges_sync_ = true;
}

const base::flat_set<viz::SurfaceRange>& LayerTreeImpl::SurfaceRanges() const {
  return surface_layer_ranges_;
}

void LayerTreeImpl::ClearSurfaceRanges() {
  surface_layer_ranges_.clear();
  needs_surface_ranges_sync_ = true;
}

void LayerTreeImpl::AddLayerShouldPushProperties(LayerImpl* layer) {
  layer_list_.SetShouldPushProperties(layer);
}

void LayerTreeImpl::ClearLayersThatShouldPushProperties() {
  layer_list_.ClearLayersShouldPushProperties();
}

void LayerTreeImpl::ReserveLayers(size_t count) {
  layer_list_.reserve(count);
}

void LayerTreeImpl::AddLayer(std::unique_ptr<LayerImpl> layer) {
  DCHECK(layer);
  layer_list_.push_back(std::move(layer));
  set_needs_update_draw_properties();
}

size_t LayerTreeImpl::NumLayers() {
  return layer_list_.size();
}

void LayerTreeImpl::DidBecomeActive() {
  if (next_activation_forces_redraw_) {
    host_impl_->SetViewportDamage(GetDeviceViewport());
    next_activation_forces_redraw_ = false;
  }
  if (next_activation_forces_minimal_damage_) {
    const gfx::Rect viewport = GetDeviceViewport();
    host_impl_->SetViewportDamage(gfx::IntersectRects(
        viewport, gfx::Rect(viewport.origin(), gfx::Size(1, 1))));
    next_activation_forces_minimal_damage_ = false;
  }

  // Always reset this flag on activation, as we would only have activated
  // if we were in a good state.
  host_impl_->ResetRequiresHighResToDraw();

  for (auto* layer : *this)
    layer->DidBecomeActive();

  for (const auto& swap_promise : swap_promise_list_)
    swap_promise->DidActivate();
  if (!host_impl_->GetSettings().is_layer_tree_for_ui) {
    devtools_instrumentation::DidActivateLayerTree(host_impl_->id(),
                                                   source_frame_number_);
  }
}

bool LayerTreeImpl::RequiresHighResToDraw() const {
  return host_impl_->RequiresHighResToDraw();
}

TaskRunnerProvider* LayerTreeImpl::task_runner_provider() const {
  return host_impl_->task_runner_provider();
}

LayerTreeFrameSink* LayerTreeImpl::layer_tree_frame_sink() {
  return host_impl_->layer_tree_frame_sink();
}

int LayerTreeImpl::max_texture_size() const {
  return host_impl_->max_texture_size();
}

const LayerTreeSettings& LayerTreeImpl::settings() const {
  return host_impl_->settings();
}

const LayerTreeDebugState& LayerTreeImpl::debug_state() const {
  return host_impl_->debug_state();
}

viz::RasterContextProvider* LayerTreeImpl::context_provider() const {
  return host_impl_->layer_tree_frame_sink()->context_provider();
}

viz::ClientResourceProvider* LayerTreeImpl::resource_provider() const {
  return host_impl_->resource_provider();
}

TileManager* LayerTreeImpl::tile_manager() const {
  return host_impl_->tile_manager();
}

ImageDecodeCache* LayerTreeImpl::image_decode_cache() const {
  return host_impl_->GetImageDecodeCache();
}

ImageAnimationController* LayerTreeImpl::image_animation_controller() const {
  return host_impl_->image_animation_controller();
}

FrameSorter* LayerTreeImpl::frame_sorter() const {
  return host_impl_->frame_sorter();
}

MemoryHistory* LayerTreeImpl::memory_history() const {
  return host_impl_->memory_history();
}

DebugRectHistory* LayerTreeImpl::debug_rect_history() const {
  return host_impl_->debug_rect_history();
}

bool LayerTreeImpl::IsActiveTree() const {
  return host_impl_->active_tree() == this;
}

bool LayerTreeImpl::IsPendingTree() const {
  return host_impl_->pending_tree() == this;
}

bool LayerTreeImpl::IsRecycleTree() const {
  return host_impl_->recycle_tree() == this;
}

bool LayerTreeImpl::IsSyncTree() const {
  return host_impl_->sync_tree() == this;
}

bool LayerTreeImpl::HasPendingTree() const {
  return host_impl_->pending_tree() != nullptr;
}

LayerImpl* LayerTreeImpl::FindActiveTreeLayerById(int id) {
  LayerTreeImpl* tree = host_impl_->active_tree();
  if (!tree)
    return nullptr;
  return tree->LayerById(id);
}

LayerImpl* LayerTreeImpl::FindPendingTreeLayerById(int id) {
  LayerTreeImpl* tree = host_impl_->pending_tree();
  if (!tree)
    return nullptr;
  return tree->LayerById(id);
}

bool LayerTreeImpl::PinchGestureActive() const {
  return host_impl_->IsPinchGestureActive();
}

const viz::BeginFrameArgs& LayerTreeImpl::CurrentBeginFrameArgs() const {
  return host_impl_->CurrentBeginFrameArgs();
}

const viz::BeginFrameArgs& LayerTreeImpl::CreatedBeginFrameArgs() const {
  return created_begin_frame_args_;
}

void LayerTreeImpl::SetCreatedBeginFrameArgs(viz::BeginFrameArgs new_args) {
  created_begin_frame_args_ = std::move(new_args);
}

base::TimeDelta LayerTreeImpl::CurrentBeginFrameInterval() const {
  return host_impl_->CurrentBeginFrameInterval();
}

const gfx::Rect LayerTreeImpl::ViewportRectForTilePriority() const {
  const gfx::Rect& viewport_rect_for_tile_priority =
      host_impl_->viewport_rect_for_tile_priority();
  return viewport_rect_for_tile_priority.IsEmpty()
             ? GetDeviceViewport()
             : viewport_rect_for_tile_priority;
}

std::unique_ptr<ScrollbarAnimationController>
LayerTreeImpl::CreateScrollbarAnimationController(
    ElementId scroll_element_id,
    float initial_opacity,
    LayerTreeSettings::ScrollbarAnimator animator) {
  base::TimeDelta fade_delay = settings().scrollbar_fade_delay;
  base::TimeDelta fade_duration = settings().scrollbar_fade_duration;
  switch (animator) {
    case LayerTreeSettings::ANDROID_OVERLAY: {
      return ScrollbarAnimationController::
          CreateScrollbarAnimationControllerAndroid(
              scroll_element_id, host_impl_, fade_delay, fade_duration,
              initial_opacity);
    }
    case LayerTreeSettings::AURA_OVERLAY: {
      base::TimeDelta thinning_duration =
          settings().scrollbar_thinning_duration;
      float idle_thickness_scale = settings().idle_thickness_scale;
      return ScrollbarAnimationController::
          CreateScrollbarAnimationControllerAuraOverlay(
              scroll_element_id, host_impl_, fade_delay, fade_duration,
              thinning_duration, initial_opacity, idle_thickness_scale);
    }
    case LayerTreeSettings::NO_ANIMATOR:
      NOTREACHED();
  }
  return nullptr;
}

void LayerTreeImpl::DidAnimateScrollOffset() {
  host_impl_->DidAnimateScrollOffset();
}

const RasterCapabilities& LayerTreeImpl::raster_caps() const {
  return host_impl_->raster_caps();
}

void LayerTreeImpl::SetNeedsRedraw() {
  host_impl_->SetNeedsRedraw(/*animation_only=*/false,
                             /*skip_if_inside_draw=*/false);
}

void LayerTreeImpl::GetAllPrioritizedTilesForTracing(
    std::vector<PrioritizedTile>* prioritized_tiles) const {
  for (auto* layer : base::Reversed(*this)) {
    if (!layer->contributes_to_drawn_render_surface())
      continue;
    layer->GetAllPrioritizedTilesForTracing(prioritized_tiles);
  }
}

void LayerTreeImpl::AsValueInto(base::trace_event::TracedValue* state) const {
  viz::TracedValue::MakeDictIntoImplicitSnapshot(state, "cc::LayerTreeImpl",
                                                 viz::TracedValue::Id(this));
  state->SetInteger("source_frame_number", source_frame_number_);

  state->BeginArray("render_surface_layer_list");
  for (auto* layer : base::Reversed(*this)) {
    if (!layer->contributes_to_drawn_render_surface()) {
      continue;
    }
    viz::TracedValue::AppendIDRef(viz::TracedValue::Id(layer), state);
  }
  state->EndArray();

  state->BeginArray("swap_promise_trace_ids");
  for (const auto& swap_promise : swap_promise_list_)
    state->AppendDouble(swap_promise->GetTraceId());
  state->EndArray();

  state->BeginArray("pinned_swap_promise_trace_ids");
  for (const auto& swap_promise : pinned_swap_promise_list_)
    state->AppendDouble(swap_promise->GetTraceId());
  state->EndArray();

  state->BeginArray("layers");
  for (auto* layer : *this) {
    state->BeginDictionary();
    layer->AsValueInto(state);
    state->EndDictionary();
  }
  state->EndArray();
}

void LayerTreeImpl::QueueSwapPromise(
    std::unique_ptr<SwapPromise> swap_promise) {
  DCHECK(swap_promise);
  swap_promise_list_.push_back(std::move(swap_promise));
}

void LayerTreeImpl::QueuePinnedSwapPromise(
    std::unique_ptr<SwapPromise> swap_promise) {
  DCHECK(IsActiveTree());
  DCHECK(swap_promise);
  pinned_swap_promise_list_.push_back(std::move(swap_promise));
}

void LayerTreeImpl::PassSwapPromises(
    std::vector<std::unique_ptr<SwapPromise>> new_swap_promises) {
  std::vector<std::unique_ptr<SwapPromise>> previous_swap_promises =
      std::exchange(swap_promise_list_, std::move(new_swap_promises));
  base::TimeTicks timestamp = base::TimeTicks::Now();
  for (auto& swap_promise : previous_swap_promises) {
    if (swap_promise->DidNotSwap(SwapPromise::SWAP_FAILS, timestamp) ==
        SwapPromise::DidNotSwapAction::KEEP_ACTIVE) {
      // `swap_promise` must remain active, so keep it in `swap_promise_list_`
      // in order to keep it alive and active.
      swap_promise_list_.push_back(std::move(swap_promise));
    }
  }
}

void LayerTreeImpl::AppendSwapPromises(
    std::vector<std::unique_ptr<SwapPromise>> new_swap_promises) {
  std::move(new_swap_promises.begin(), new_swap_promises.end(),
            std::back_inserter(swap_promise_list_));
  new_swap_promises.clear();
}

void LayerTreeImpl::FinishSwapPromises(viz::CompositorFrameMetadata* metadata) {
  for (const auto& swap_promise : swap_promise_list_)
    swap_promise->WillSwap(metadata);
  for (const auto& swap_promise : pinned_swap_promise_list_)
    swap_promise->WillSwap(metadata);
}

void LayerTreeImpl::ClearSwapPromises() {
  std::vector<std::unique_ptr<SwapPromise>> swap_promises =
      std::exchange(swap_promise_list_, {});
  std::vector<std::unique_ptr<SwapPromise>> pinned_swap_promises =
      std::exchange(pinned_swap_promise_list_, {});

  for (const auto& swap_promise : swap_promises) {
    swap_promise->DidSwap();
  }
  swap_promises.clear();

  for (const auto& swap_promise : pinned_swap_promises) {
    swap_promise->DidSwap();
  }
}

void LayerTreeImpl::BreakSwapPromises(SwapPromise::DidNotSwapReason reason) {
  base::TimeTicks invocation_timestamp = base::TimeTicks::Now();
  std::vector<std::unique_ptr<SwapPromise>> current_swap_promises =
      std::exchange(swap_promise_list_, {});
  std::vector<std::unique_ptr<SwapPromise>> current_pinned_swap_promises =
      std::exchange(pinned_swap_promise_list_, {});

  for (auto& swap_promise : current_swap_promises) {
    if (swap_promise->DidNotSwap(reason, invocation_timestamp) ==
        SwapPromise::DidNotSwapAction::KEEP_ACTIVE) {
      // Persistent swap promises must remain active even when swap fails.
      swap_promise_list_.push_back(std::move(swap_promise));
    }
  }
  current_swap_promises.clear();

  for (auto& swap_promise : current_pinned_swap_promises) {
    if (swap_promise->DidNotSwap(reason, invocation_timestamp) ==
        SwapPromise::DidNotSwapAction::KEEP_ACTIVE) {
      // Persistent swap promises must remain active even when swap fails.
      pinned_swap_promise_list_.push_back(std::move(swap_promise));
    }
  }
}

void LayerTreeImpl::DidModifyTilePriorities(bool pending_update_tiles) {
  host_impl_->DidModifyTilePriorities(pending_update_tiles);
}

void LayerTreeImpl::set_ui_resource_request_queue(
    UIResourceRequestQueue queue) {
  ui_resource_request_queue_ = std::move(queue);
}

viz::ResourceId LayerTreeImpl::ResourceIdForUIResource(UIResourceId uid) const {
  return host_impl_->ResourceIdForUIResource(uid);
}

gfx::Size LayerTreeImpl::GetUIResourceSize(UIResourceId uid) const {
  return host_impl_->GetUIResourceSize(uid);
}

bool LayerTreeImpl::IsUIResourceOpaque(UIResourceId uid) const {
  return host_impl_->IsUIResourceOpaque(uid);
}

void LayerTreeImpl::ProcessUIResourceRequestQueue() {
  TRACE_EVENT1("cc", "ProcessUIResourceRequestQueue", "queue_size",
               ui_resource_request_queue_.size());
  for (const auto& req : ui_resource_request_queue_) {
    switch (req.GetType()) {
      case UIResourceRequest::Type::kCreate:
        host_impl_->CreateUIResource(req.GetId(), req.GetBitmap());
        break;
      case UIResourceRequest::Type::kDelete:
        host_impl_->DeleteUIResource(req.GetId());
        break;
    }
  }
  ui_resource_request_queue_.clear();

  // If all UI resource evictions were not recreated by processing this queue,
  // then another commit is required.
  if (host_impl_->EvictedUIResourcesExist())
    host_impl_->SetNeedsCommit();
}

void LayerTreeImpl::NotifyLayerHasAnimatedImagesChanged(
    PictureLayerImpl* layer,
    bool has_animated_images) {
  if (has_animated_images) {
    layer_list_.SetPictureLayerWithAnimatedImages(layer);
  } else {
    layer_list_.RemovePictureLayerWithAnimatedImages(layer);
  }
  DCHECK_EQ(has_animated_images,
            std::ranges::contains(layer_list_.PictureLayersWithAnimatedImages(),
                                  layer));
}

void LayerTreeImpl::AnnotateAnimatedImages(
    AnimatedImageDriverMap& driver_map) const {
  for (auto* layer : layer_list_.PictureLayersWithAnimatedImages()) {
    layer->AnnotateAnimatedImages(driver_map);
  }
}

void LayerTreeImpl::NotifyLayerHasPaintWorkletsChanged(PictureLayerImpl* layer,
                                                       bool has_worklets) {
  if (has_worklets) {
    layer_list_.SetPictureLayerWithWorklet(layer);
  } else {
    layer_list_.RemovePictureLayerWithWorklet(layer);
  }
  DCHECK_EQ(has_worklets, std::ranges::contains(
                              layer_list_.PictureLayersWithWorklets(), layer));
}

void LayerTreeImpl::RegisterScrollbar(ScrollbarLayerImplBase* scrollbar_layer) {
  ElementId scroll_element_id = scrollbar_layer->scroll_element_id();
  if (!scroll_element_id)
    return;

  auto* scrollbar_ids = &element_id_to_scrollbar_layer_ids_[scroll_element_id];
  int* scrollbar_layer_id =
      scrollbar_layer->orientation() == ScrollbarOrientation::kHorizontal
          ? &scrollbar_ids->horizontal
          : &scrollbar_ids->vertical;

  // We used to DCHECK this was not the case but this can occur on Android: as
  // the visual viewport supplies scrollbars for the outer viewport, if the
  // outer viewport is changed, we race between updating the visual viewport
  // scrollbars and registering new scrollbars on the old outer viewport. It'd
  // be nice if we could fix this to be cleaner but its harmless to just
  // unregister here.
  if (*scrollbar_layer_id != Layer::INVALID_ID) {
    UnregisterScrollbar(scrollbar_layer);

    // The scrollbar_ids could have been erased above so get it again.
    scrollbar_ids = &element_id_to_scrollbar_layer_ids_[scroll_element_id];
    scrollbar_layer_id =
        scrollbar_layer->orientation() == ScrollbarOrientation::kHorizontal
            ? &scrollbar_ids->horizontal
            : &scrollbar_ids->vertical;
  }

  *scrollbar_layer_id = scrollbar_layer->id();

  if (IsActiveTree()) {
    host_impl_->DidRegisterScrollbarLayer(scroll_element_id,
                                          scrollbar_layer->orientation());
  }

  const LayerTreeSettings::ScrollbarAnimator animator =
      scrollbar_layer->GetScrollbarAnimator();
  if (IsActiveTree() && scrollbar_layer->is_overlay_scrollbar() &&
      animator != LayerTreeSettings::NO_ANIMATOR) {
    if (ScrollbarAnimationController* controller =
            host_impl_->ScrollbarAnimationControllerForElementId(
                scroll_element_id)) {
      controller->DidRegisterScrollbar(scrollbar_layer);
    } else {
      const bool is_inner_viewport_scrollbar =
          InnerViewportScrollNode() &&
          scroll_element_id == InnerViewportScrollNode()->element_id;
      // Fluent overlay scrollbars and VisualViewport's
      // SolidColorScrollbarLayers on the inner viewport start invisible until
      // explicitly shown (their main-thread effect nodes keep opacity 1 so
      // LayerTreeHost::DoUpdateLayers() runs Update()).
      if (scrollbar_layer->IsFluentOverlayScrollbarEnabled() ||
          (animator == LayerTreeSettings::ANDROID_OVERLAY &&
           is_inner_viewport_scrollbar)) {
        scrollbar_layer->SetOverlayScrollbarLayerOpacityAnimated(
            0.f, /*fade_out_animation=*/false);
      }
      host_impl_->RegisterScrollbarAnimationController(
          scroll_element_id, scrollbar_layer->Opacity(), animator);
    }
  }
}

void LayerTreeImpl::UnregisterScrollbar(
    ScrollbarLayerImplBase* scrollbar_layer) {
  ElementId scroll_element_id = scrollbar_layer->scroll_element_id();
  if (!scroll_element_id)
    return;

  auto& scrollbar_ids = element_id_to_scrollbar_layer_ids_[scroll_element_id];
  if (scrollbar_layer->orientation() == ScrollbarOrientation::kHorizontal) {
    scrollbar_ids.horizontal = Layer::INVALID_ID;
  } else {
    scrollbar_ids.vertical = Layer::INVALID_ID;
  }

  if (scrollbar_ids.horizontal == Layer::INVALID_ID &&
      scrollbar_ids.vertical == Layer::INVALID_ID) {
    element_id_to_scrollbar_layer_ids_.erase(scroll_element_id);
  }

  if (IsActiveTree()) {
    host_impl_->DidUnregisterScrollbarLayer(scroll_element_id,
                                            scrollbar_layer->orientation());
  }
}

ScrollbarSet LayerTreeImpl::ScrollbarsFor(ElementId scroll_element_id) const {
  ScrollbarSet scrollbars;
  auto it = element_id_to_scrollbar_layer_ids_.find(scroll_element_id);
  if (it != element_id_to_scrollbar_layer_ids_.end()) {
    const ScrollbarLayerIds& layer_ids = it->second;
    if (layer_ids.horizontal != Layer::INVALID_ID) {
      if (auto* layer_impl = LayerById(layer_ids.horizontal)) {
        scrollbars.insert(ToScrollbarLayer(layer_impl));
      }
    }
    if (layer_ids.vertical != Layer::INVALID_ID) {
      if (auto* layer_impl = LayerById(layer_ids.vertical)) {
        scrollbars.insert(ToScrollbarLayer(layer_impl));
      }
    }
  }
  return scrollbars;
}

static bool PointHitsRect(
    const gfx::PointF& screen_space_point,
    const gfx::Transform& local_space_to_screen_space_transform,
    const gfx::Rect& local_space_rect,
    float* distance_to_camera) {
  // If the transform is not invertible, then assume that this point doesn't hit
  // this rect.
  gfx::Transform inverse_local_space_to_screen_space;
  if (!local_space_to_screen_space_transform.GetInverse(
          &inverse_local_space_to_screen_space))
    return false;

  // Transform the hit test point from screen space to the local space of the
  // given rect.
  bool clipped = false;
  gfx::PointF hit_test_point_in_local_space = MathUtil::ProjectPoint(
      inverse_local_space_to_screen_space, screen_space_point, &clipped);

  // If ProjectPoint could not project to a valid value, then we assume that
  // this point doesn't hit this rect.
  if (clipped)
    return false;

  if (!gfx::RectF(local_space_rect).Contains(hit_test_point_in_local_space))
    return false;

  if (distance_to_camera) {
    // To compute the distance to the camera, we have to take the planar point
    // and pull it back to world space and compute the displacement along the
    // z-axis.
    gfx::Point3F planar_point_in_screen_space =
        local_space_to_screen_space_transform.MapPoint(
            gfx::Point3F(hit_test_point_in_local_space));
    *distance_to_camera = planar_point_in_screen_space.z();
  }

  return true;
}

static bool PointIsClippedByAncestorClipNode(
    const gfx::PointF& screen_space_point,
    const LayerImpl* layer) {
  // We need to visit all ancestor clip nodes to check this. Checking with just
  // the combined clip stored at a clip node is not enough because parent
  // combined clip can sometimes be smaller than current combined clip. This can
  // happen when we have transforms like rotation that inflate the combined
  // clip's bounds. Also, the point can be clipped by the content rect of an
  // ancestor render surface.

  // We first check if the point is clipped by viewport, unless the layer is
  // part of an unbounded element which extends beyond the viewport.
  const PropertyTrees* property_trees =
      layer->layer_tree_impl()->property_trees();
  const ClipTree& clip_tree = property_trees->clip_tree();
  const TransformTree& transform_tree = property_trees->transform_tree();
  if (!layer->IsUnboundedMember()) {
    gfx::Rect clip = gfx::ToEnclosingRect(clip_tree.Node(1).clip);
    if (!PointHitsRect(screen_space_point, gfx::Transform(), clip, nullptr)) {
      return true;
    }
  }

  for (int id = layer->clip_tree_index(); id > kViewportPropertyNodeId;
       id = clip_tree.Node(id).parent_id) {
    const ClipNode& clip_node = clip_tree.Node(id);
    if (clip_node.AppliesLocalClip()) {
      gfx::Rect clip = gfx::ToEnclosingRect(clip_node.clip);

      gfx::Transform screen_space_transform =
          transform_tree.ToScreen(clip_node.transform_id);
      if (!PointHitsRect(screen_space_point, screen_space_transform, clip,
                         nullptr)) {
        return true;
      }
    }
  }
  return false;
}

static bool PointIsClippedBySurfaceOrClipRect(
    const gfx::PointF& screen_space_point,
    const LayerImpl* layer) {
  // Walk up the layer tree and hit-test any render_surfaces and any layer
  // clip rects that are active.
  return PointIsClippedByAncestorClipNode(screen_space_point, layer);
}

static bool PointHitsRegion(const gfx::RectF& screen_space_touch_rect,
                            const gfx::Transform& screen_space_transform,
                            const Region& layer_space_region,
                            const LayerImpl* layer_impl) {
  if (layer_space_region.IsEmpty())
    return false;

  // If the transform is not invertible, then assume that this point doesn't hit
  // this region.
  gfx::Transform inverse_screen_space_transform;
  if (!screen_space_transform.GetInverse(&inverse_screen_space_transform))
    return false;

  // Transform the hit test point from screen space to the local space of the
  // given region.
  bool clipped = false;
  const gfx::RectF hit_test_rect_in_layer_space =
      MathUtil::MapQuad(inverse_screen_space_transform,
                        gfx::QuadF(screen_space_touch_rect), &clipped)
          .BoundingBox();

  // If ProjectPoint could not project to a valid value, then we assume that
  // this point doesn't hit this region.
  if (clipped)
    return false;

  // We need to walk up the parents to ensure that the layer is not clipped in
  // such a way that it is impossible for the point to hit the layer.
  if (layer_impl && PointIsClippedBySurfaceOrClipRect(
                        screen_space_touch_rect.CenterPoint(), layer_impl)) {
    return false;
  }

  const gfx::Rect hit_test_touch_rect_in_layer_space(
      gfx::ToRoundedPoint(hit_test_rect_in_layer_space.origin()),
      gfx::Size(
          std::max(
              1, base::ClampRound(hit_test_rect_in_layer_space.size().width())),
          std::max(1, base::ClampRound(
                          hit_test_rect_in_layer_space.size().height()))));
  return layer_space_region.Intersects(hit_test_touch_rect_in_layer_space);
}

static bool PointHitsLayer(const LayerImpl* layer,
                           const gfx::PointF& screen_space_point,
                           float* distance_to_intersection) {
  gfx::Rect content_rect(layer->bounds());
  if (!PointHitsRect(screen_space_point, layer->ScreenSpaceTransform(),
                     content_rect, distance_to_intersection)) {
    return false;
  }

  // At this point, we think the point does hit the layer, but we need to walk
  // up the parents to ensure that the layer was not clipped in such a way
  // that the hit point actually should not hit the layer.
  if (PointIsClippedBySurfaceOrClipRect(screen_space_point, layer))
    return false;

  // Skip the HUD layer.
  if (layer == layer->layer_tree_impl()->hud_layer())
    return false;

  return true;
}

struct FindClosestMatchingLayerState {
  STACK_ALLOCATED();

 public:
  FindClosestMatchingLayerState()
      : closest_match(nullptr),
        closest_distance(-std::numeric_limits<float>::infinity()) {}
  LayerImpl* closest_match = nullptr;
  // Note that the positive z-axis points towards the camera, so bigger means
  // closer in this case, counterintuitively.
  float closest_distance;
};

template <typename Functor>
static void FindClosestMatchingLayer(const gfx::RectF& screen_space_touch_rect,
                                     LayerImpl* root_layer,
                                     const Functor& func,
                                     FindClosestMatchingLayerState* state) {
  CHECK(root_layer);

  // We want to iterate from front to back when hit testing.
  for (auto* layer : base::Reversed(*root_layer->layer_tree_impl())) {
    // TODO(crbug.com/445727120): We currently only handle proximity based hit
    // testing for regions within the current layer. We don't handle cases where
    // the touch_rect center point misses a layer but the rect intersects a
    // touch region in that layer.
    if (!func(layer)) {
      continue;
    }

    float distance_to_intersection = 0.f;
    bool hit = false;
    if (layer->Is3dSorted()) {
      hit = PointHitsLayer(layer, screen_space_touch_rect.CenterPoint(),
                           &distance_to_intersection);
    } else {
      hit =
          PointHitsLayer(layer, screen_space_touch_rect.CenterPoint(), nullptr);
    }

    if (!hit)
      continue;

    bool in_front_of_previous_candidate =
        state->closest_match &&
        layer->GetSortingContextId() ==
            state->closest_match->GetSortingContextId() &&
        distance_to_intersection >
            state->closest_distance + std::numeric_limits<float>::epsilon();

    if (!state->closest_match || in_front_of_previous_candidate) {
      state->closest_distance = distance_to_intersection;
      state->closest_match = layer;
    }
  }
}

struct HitTestVisibleScrollableOrTouchableFunctor {
  bool operator()(LayerImpl* layer) const { return layer->HitTestable(); }
};

LayerImpl* LayerTreeImpl::FindLayerThatIsHitByPoint(
    const gfx::PointF& screen_space_point) {
  if (layer_list_.empty())
    return nullptr;
  bool update_tiles = !features::IsCCSlimmingEnabled();
  if (!UpdateDrawProperties(update_tiles,
                            /*update_image_animation_controller=*/true)) {
    return nullptr;
  }
  FindClosestMatchingLayerState state;
  FindClosestMatchingLayer(
      gfx::RectF(screen_space_point, gfx::SizeF()), layer_list_[0].get(),
      HitTestVisibleScrollableOrTouchableFunctor(), &state);
  return state.closest_match;
}

struct FindTouchEventLayerFunctor {
  bool operator()(LayerImpl* layer) const {
    if (!layer->has_touch_action_regions())
      return false;
    return PointHitsRegion(screen_space_touch_rect,
                           layer->ScreenSpaceTransform(),
                           layer->GetAllTouchActionRegions(), layer);
  }
  const gfx::RectF screen_space_touch_rect;
};

struct FindWheelEventHandlerLayerFunctor {
  bool operator()(LayerImpl* layer) const {
    return PointHitsRegion(screen_space_touch_rect,
                           layer->ScreenSpaceTransform(),
                           layer->wheel_event_handler_region(), layer);
  }
  const gfx::RectF screen_space_touch_rect;
};

template <typename Functor>
LayerImpl* LayerTreeImpl::FindLayerThatIsHitByPointInEventHandlerRegion(
    const gfx::RectF& screen_space_touch_rect,
    const Functor& func) {
  if (layer_list_.empty())
    return nullptr;
  bool update_tiles = !features::IsCCSlimmingEnabled();
  if (!UpdateDrawProperties(update_tiles,
                            /*update_image_animation_controller=*/true)) {
    return nullptr;
  }
  FindClosestMatchingLayerState state;
  FindClosestMatchingLayer(screen_space_touch_rect, layer_list_[0].get(), func,
                           &state);
  return state.closest_match;
}

LayerImpl* LayerTreeImpl::FindLayerThatIsHitByPointInTouchHandlerRegion(
    const gfx::RectF& screen_space_touch_rect) {
  FindTouchEventLayerFunctor func = {screen_space_touch_rect};
  return FindLayerThatIsHitByPointInEventHandlerRegion(screen_space_touch_rect,
                                                       func);
}

LayerImpl* LayerTreeImpl::FindLayerThatIsHitByPointInTouchHandlerRegion(
    const gfx::PointF& screen_space_point) {
  return FindLayerThatIsHitByPointInTouchHandlerRegion(
      gfx::RectF(screen_space_point, gfx::SizeF()));
}

LayerImpl* LayerTreeImpl::FindLayerThatIsHitByPointInWheelEventHandlerRegion(
    const gfx::PointF& screen_space_point) {
  const gfx::RectF screen_space_touch_rect(screen_space_point, gfx::SizeF());
  FindWheelEventHandlerLayerFunctor func = {screen_space_touch_rect};
  return FindLayerThatIsHitByPointInEventHandlerRegion(screen_space_touch_rect,
                                                       func);
}

std::vector<const LayerImpl*>
LayerTreeImpl::FindLayersUpToFirstScrollableOrOpaqueToHitTest(
    const gfx::PointF& screen_space_point) {
  std::vector<const LayerImpl*> layers;
  if (layer_list_.empty())
    return layers;
  bool update_tiles = !features::IsCCSlimmingEnabled();
  if (!UpdateDrawProperties(update_tiles,
                            /*update_image_animation_controller=*/true)) {
    return layers;
  }

  // If we hit a layer in a 3d context we can't rely on layer orders, we need
  // to sort the layers by distance to hit. This is used only if the first_hit
  // layer is in a 3d rendering context.
  std::vector<std::pair<const LayerImpl*, float>> layers_3d;

  const LayerImpl* first_hit = nullptr;

  // We want to iterate from front to back when hit testing.
  LayerImpl* root_layer = layer_list_[0].get();
  for (const auto* layer : base::Reversed(*root_layer->layer_tree_impl())) {
    if (!layer->HitTestable())
      continue;

    if (first_hit && layer->Is3dSorted() &&
        layer->GetSortingContextId() != first_hit->GetSortingContextId()) {
      // The intention here is to skip over any layers that belong to a
      // different 3d sorting context than the first_hit layer.
      //
      // TODO(crbug.com/40887983): This code is kind of broken for the case of a
      // scroller inside a preserve-3d: we assign a sorting_context_id to the
      // scroller's main layer, which is marked as scrollable, but not its
      // scrolling-contents layer, which is first_hit.  Currently we rely on
      // InputHandler::IsInitialScrollHitTestReliable to discover this situation
      // and send us into the main thread hit test.
      continue;
    }

    float distance_to_intersection = 0.f;
    bool hit = false;
    if (layer->Is3dSorted()) {
      hit =
          PointHitsLayer(layer, screen_space_point, &distance_to_intersection);
    } else {
      hit = PointHitsLayer(layer, screen_space_point, nullptr);
    }

    if (!hit)
      continue;

    if (!first_hit)
      first_hit = layer;

    if (first_hit->Is3dSorted() && layer->Is3dSorted()) {
      layers_3d.emplace_back(
          std::pair<const LayerImpl*, float>(layer, distance_to_intersection));
    } else {
      layers.push_back(layer);
      if (settings().enable_hit_test_opaqueness
              ? layer->OpaqueToHitTest()
              : layer->IsScrollerOrScrollbar()) {
        break;
      }
    }
  }

  if (!first_hit) {
    DCHECK(layers.empty());
    DCHECK(layers_3d.empty());
    return layers;
  }

  if (first_hit->Is3dSorted()) {
    std::vector<const LayerImpl*> result;
    DCHECK(!layers_3d.empty());

    // Since we hit a layer in a rendering context, we need to sort the layers
    // based on their distance then add all until the first scrollable one to
    // the return vector.
    std::sort(layers_3d.begin(), layers_3d.end(),
              [](const std::pair<const LayerImpl*, float>& a,
                 const std::pair<const LayerImpl*, float>& b) {
                return a.second > b.second;
              });

    for (const auto& pair : layers_3d) {
      const LayerImpl* layer = pair.first;

      result.push_back(layer);
      if (settings().enable_hit_test_opaqueness
              ? layer->OpaqueToHitTest()
              : layer->IsScrollerOrScrollbar()) {
        return result;
      }
    }
    // Append 2D layers if none of the 3D layers were scrollable.
    result.insert(result.end(), layers.begin(), layers.end());
    return result;
  } else {
    DCHECK(!layers.empty());
    DCHECK(layers_3d.empty());
  }

  return layers;
}

bool LayerTreeImpl::PointHitsMainThreadScrollHitTestRegion(
    const gfx::PointF& screen_space_point,
    const LayerImpl& layer) const {
  // We assume the layer has already been hit tested.
  DCHECK(PointHitsLayer(&layer, screen_space_point, nullptr));

  if (layer.main_thread_scroll_hit_test_region().IsEmpty()) {
    return false;
  }

  return PointHitsRegion(gfx::RectF(screen_space_point, gfx::SizeF()),
                         layer.ScreenSpaceTransform(),
                         layer.main_thread_scroll_hit_test_region(), &layer);
}

ElementId LayerTreeImpl::PointHitsNonCompositedScroll(
    const gfx::PointF& screen_space_point,
    const LayerImpl& layer) const {
  const std::vector<ScrollHitTestRect>* hit_test_rects =
      layer.non_composited_scroll_hit_test_rects();
  if (!hit_test_rects) {
    return ElementId();
  }
  for (const ScrollHitTestRect& rect : std::views::reverse(*hit_test_rects)) {
    if (PointHitsRect(screen_space_point, layer.ScreenSpaceTransform(),
                      rect.hit_test_rect, /*distance_to_camera=*/nullptr)) {
      return rect.scroll_element_id;
    }
  }
  return ElementId();
}

static ElementId GetFrameElementIdForLayer(const LayerImpl* layer) {
  const auto& transform_tree =
      layer->layer_tree_impl()->property_trees()->transform_tree();
  int node_id = layer->transform_tree_index();
  while (node_id != kInvalidPropertyNodeId) {
    const TransformNode& node = transform_tree.Node(node_id);
    if (node.visible_frame_element_id) {
      return node.visible_frame_element_id;
    }
    node_id = node.parent_frame_id;
  }
  return ElementId();
}

static void FindClosestMatchingLayerForAttribution(
    const gfx::PointF& screen_space_point,
    const LayerImpl* root_layer,
    FindClosestMatchingLayerState* state) {
  absl::flat_hash_set<ElementId> hit_visible_frame_element_ids;
  // We want to iterate from front to back when hit testing.
  for (auto* layer : base::Reversed(*root_layer->layer_tree_impl())) {
    if (!layer->HitTestable()) {
      continue;
    }

    float distance_to_intersection = 0.f;
    bool hit = false;
    if (layer->Is3dSorted()) {
      hit =
          PointHitsLayer(layer, screen_space_point, &distance_to_intersection);
    } else {
      hit = PointHitsLayer(layer, screen_space_point, nullptr);
    }

    if (!hit)
      continue;

    bool in_front_of_previous_candidate =
        state->closest_match &&
        layer->GetSortingContextId() ==
            state->closest_match->GetSortingContextId() &&
        distance_to_intersection >
            state->closest_distance + std::numeric_limits<float>::epsilon();

    if (!state->closest_match || in_front_of_previous_candidate) {
      state->closest_distance = distance_to_intersection;
      state->closest_match = layer;
    }

    ElementId visible_frame_element_id = GetFrameElementIdForLayer(layer);
    hit_visible_frame_element_ids.insert(visible_frame_element_id);
  }

  // Iterate through the transform tree of the hit layer in order to derive the
  // frame path. If we hit any frame layer in our hit testing that belonged to
  // a frame outside of this hierarchy, bail out.
  //
  // We explicitly allow occluding layers whose frames are parents of the
  // targeted frame so that we can properly attribute the (common) parent ->
  // child frame relationship. This is made possible since we can accurately
  // hit test within layerized subframes, but not for all occluders.
  if (auto* layer = state->closest_match) {
    const auto& transform_tree =
        layer->layer_tree_impl()->property_trees()->transform_tree();
    int node_id = layer->transform_tree_index();
    while (node_id != kInvalidPropertyNodeId) {
      const TransformNode& node = transform_tree.Node(node_id);
      hit_visible_frame_element_ids.erase(node.visible_frame_element_id);
      if (hit_visible_frame_element_ids.size() == 0) {
        break;
      }
      node_id = node.parent_frame_id;
    }

    if (hit_visible_frame_element_ids.size() > 0) {
      state->closest_distance = 0.f;
      state->closest_match = nullptr;
    }
  }
}

ElementId LayerTreeImpl::FindFrameElementIdAtPoint(
    const gfx::PointF& screen_space_point) {
  if (layer_list_.empty())
    return {};
  bool update_tiles = !features::IsCCSlimmingEnabled();
  if (!UpdateDrawProperties(update_tiles,
                            /*update_image_animation_controller=*/true)) {
    return {};
  }
  FindClosestMatchingLayerState state;
  FindClosestMatchingLayerForAttribution(screen_space_point,
                                         layer_list_[0].get(), &state);

  if (const auto* layer = state.closest_match) {
    // TODO(crbug.com/40121347): Permit hit testing only if the framed
    // element hit has a simple mask/clip. We don't have enough information
    // about complex masks/clips on the impl-side to do accurate hit testing.
    bool layer_hit_test_region_is_masked =
        property_trees()->effect_tree().HitTestMayBeAffectedByMask(
            layer->effect_tree_index());

    if (!layer_hit_test_region_is_masked)
      return GetFrameElementIdForLayer(layer);
  }

  return {};
}

void LayerTreeImpl::RegisterSelection(const LayerSelection& selection) {
  if (selection_ == selection)
    return;

  handle_visibility_changed_ = true;
  selection_ = selection;
}

void LayerTreeImpl::ResetHandleVisibilityChanged() {
  handle_visibility_changed_ = false;
}

static gfx::SelectionBound ComputeViewportSelectionBound(
    const LayerSelectionBound& layer_bound,
    LayerImpl* layer,
    float device_scale_factor) {
  gfx::SelectionBound viewport_bound;
  viewport_bound.set_type(layer_bound.type);

  if (!layer || layer_bound.type == gfx::SelectionBound::EMPTY)
    return viewport_bound;

  auto layer_start = gfx::PointF(layer_bound.edge_start);
  auto layer_end = gfx::PointF(layer_bound.edge_end);
  gfx::Transform screen_space_transform = layer->ScreenSpaceTransform();

  bool clipped = false;
  gfx::PointF screen_start =
      MathUtil::MapPoint(screen_space_transform, layer_start, &clipped);
  gfx::PointF screen_end =
      MathUtil::MapPoint(screen_space_transform, layer_end, &clipped);

  const float inv_scale = 1.f / device_scale_factor;
  viewport_bound.SetEdgeStart(gfx::ScalePoint(screen_start, inv_scale));
  viewport_bound.SetEdgeEnd(gfx::ScalePoint(screen_end, inv_scale));

  // If |layer_bound| is already hidden due to being occluded by painted content
  // within the layer, it must remain hidden. Otherwise, check whether its
  // position is outside the bounds of the layer.
  if (layer_bound.hidden) {
    viewport_bound.set_visible(false);
  } else {
    const bool selection_edge_visibility_uses_full_edge =
        base::FeatureList::IsEnabled(
            features::kSelectionEdgeVisibilityUsesFullEdge);
    auto is_visible = [&](const gfx::PointF& point) {
      bool point_clipped = false;
      gfx::PointF test_point =
          MathUtil::MapPoint(screen_space_transform, point, &point_clipped);
      return PointHitsLayer(layer, test_point, nullptr);
    };

    bool visible = false;
    if (selection_edge_visibility_uses_full_edge) {
      // Check whether start/end points of the edge are hit-test visible.
      visible = is_visible(layer_end) || is_visible(layer_start);
      if (!visible) {
        // Both endpoints missed the layer. Check whether any part of the edge
        // intersects the layer bounds, then sample the overlap center. This
        // catches cases where both endpoints overflow but the middle passes
        // through the layer (e.g. will-change:transform input with
        // line-height > height, crbug.com/451833352).
        gfx::RectF edge_rect = gfx::BoundingRect(layer_start, layer_end);
        gfx::RectF layer_rect(gfx::SizeF(layer->bounds()));
        if (edge_rect.InclusiveIntersect(layer_rect)) {
          visible = is_visible(edge_rect.CenterPoint());
        }
      }
    } else {
      // The bottom edge point is used for visibility testing as it is the
      // logical focal point for bound selection handles (this may change in
      // the future). Shifting the visibility point fractionally inward ensures
      // that neighboring or logically coincident layers aligned to integral
      // DPI coordinates will not spuriously occlude the bound.
      gfx::Vector2dF visibility_offset = layer_start - layer_end;
      visibility_offset.Scale(device_scale_factor / visibility_offset.Length());
      gfx::PointF visibility_point = layer_end + visibility_offset;
      if (visibility_point.x() < 0) {
        visibility_point.set_x(visibility_point.x() + device_scale_factor);
      }
      visible = is_visible(visibility_point);
    }

    viewport_bound.set_visible(visible);
  }

  if (viewport_bound.visible()) {
    viewport_bound.SetVisibleEdge(viewport_bound.edge_start(),
                                  viewport_bound.edge_end());
  } else {
    // The |layer_start| and |layer_end| might be clipped.
    gfx::RectF visible_layer_rect(layer->visible_layer_rect());
    auto visible_layer_start = layer_start;
    auto visible_layer_end = layer_end;
    if (!visible_layer_rect.Contains(visible_layer_start) &&
        !visible_layer_rect.Contains(visible_layer_end))
      std::tie(visible_layer_start, visible_layer_end) =
          GetVisibleSelectionEndPoints(visible_layer_rect, layer_start,
                                       layer_end);

    gfx::PointF visible_screen_start = MathUtil::MapPoint(
        screen_space_transform, visible_layer_start, &clipped);
    gfx::PointF visible_screen_end =
        MathUtil::MapPoint(screen_space_transform, visible_layer_end, &clipped);

    viewport_bound.SetVisibleEdgeStart(
        gfx::ScalePoint(visible_screen_start, inv_scale));
    viewport_bound.SetVisibleEdgeEnd(
        gfx::ScalePoint(visible_screen_end, inv_scale));
  }

  return viewport_bound;
}

void LayerTreeImpl::GetViewportSelection(
    viz::Selection<gfx::SelectionBound>* selection) {
  DCHECK(selection);

  selection->start = ComputeViewportSelectionBound(
      selection_.start,
      selection_.start.layer_id ? LayerById(selection_.start.layer_id)
                                : nullptr,
      device_scale_factor() * painted_device_scale_factor());
  if (selection->start.type() == gfx::SelectionBound::CENTER ||
      selection->start.type() == gfx::SelectionBound::HIDDEN ||
      selection->start.type() == gfx::SelectionBound::EMPTY) {
    selection->end = selection->start;
  } else {
    selection->end = ComputeViewportSelectionBound(
        selection_.end,
        selection_.end.layer_id ? LayerById(selection_.end.layer_id) : nullptr,
        device_scale_factor() * painted_device_scale_factor());
  }
}

bool LayerTreeImpl::SmoothnessTakesPriority() const {
  return host_impl_->GetTreePriority() == SMOOTHNESS_TAKES_PRIORITY;
}

VideoFrameControllerClient* LayerTreeImpl::GetVideoFrameControllerClient()
    const {
  return host_impl_;
}

void LayerTreeImpl::UpdateImageDecodingHints(
    base::flat_map<PaintImage::Id, PaintImage::DecodingMode>
        decoding_mode_map) {
  host_impl_->UpdateImageDecodingHints(std::move(decoding_mode_map));
}

int LayerTreeImpl::GetMSAASampleCountForRaster(
    const DisplayItemList& display_list) const {
  return host_impl_->GetMSAASampleCountForRaster(display_list);
}

TargetColorParams LayerTreeImpl::GetTargetColorParams(
    gfx::ContentColorUsage content_color_usage) const {
  return host_impl_->GetTargetColorParams(content_color_usage);
}

void LayerTreeImpl::SetPendingPageScaleAnimation(
    std::unique_ptr<PendingPageScaleAnimation> pending_animation) {
  pending_page_scale_animation_ = std::move(pending_animation);
}

std::unique_ptr<PendingPageScaleAnimation>
LayerTreeImpl::TakePendingPageScaleAnimation() {
  return std::move(pending_page_scale_animation_);
}

void LayerTreeImpl::AppendEventsMetricsFromMainThread(
    EventMetrics::List events_metrics) {
  events_metrics_from_main_thread_.reserve(
      events_metrics_from_main_thread_.size() + events_metrics.size());
  events_metrics_from_main_thread_.insert(
      events_metrics_from_main_thread_.end(),
      std::make_move_iterator(events_metrics.begin()),
      std::make_move_iterator(events_metrics.end()));
}

void LayerTreeImpl::AppendEventMetricsFromRasterThread(
    EventMetrics::List event_metrics) {
  event_metrics_from_raster_thread_.reserve(
      event_metrics_from_raster_thread_.size() + event_metrics.size());
  event_metrics_from_raster_thread_.insert(
      event_metrics_from_raster_thread_.end(),
      std::make_move_iterator(event_metrics.begin()),
      std::make_move_iterator(event_metrics.end()));
}

EventMetrics::List LayerTreeImpl::TakeEventsMetrics() {
  EventMetrics::List main_event_metrics_result;
  main_event_metrics_result.swap(events_metrics_from_main_thread_);
  return main_event_metrics_result;
}

EventMetrics::List LayerTreeImpl::TakeRasterEventsMetrics() {
  EventMetrics::List raster_event_metrics_result;
  raster_event_metrics_result.swap(event_metrics_from_raster_thread_);
  return raster_event_metrics_result;
}

bool LayerTreeImpl::TakeForceSendMetadataRequest() {
  bool force_send_metadata_request = force_send_metadata_request_;
  force_send_metadata_request_ = false;
  return force_send_metadata_request;
}

void LayerTreeImpl::ResetAllChangeTracking() {
  // Iterate over all layers, including masks.
  for (auto* layer : *this)
    layer->ResetChangeTracking();
  property_trees_.ResetAllChangeTracking();
}

std::string LayerTreeImpl::LayerListAsJson() const {
  base::trace_event::TracedValueJSON value;
  value.BeginArray("LayerTreeImpl");
  for (auto* layer : *this) {
    value.BeginDictionary();
    layer->AsValueInto(&value);
    value.EndDictionary();
  }
  value.EndArray();
  return value.ToFormattedJSON();
}

void LayerTreeImpl::AddViewTransitionRequest(
    std::unique_ptr<ViewTransitionRequest> request) {
  if (IsActiveTree() && request->type() == ViewTransitionRequest::Type::kSave) {
    // If the next frame will capture view transition snapshots, the main
    // thread will have already computed all transforms based on the current
    // location. Prevent any browser controls animation from ticking which
    // would make the transition state inconsistent with what is visually
    // displayed.
    host_impl_->browser_controls_manager()->ResetAnimations();
  }
  view_transition_requests_.push_back(std::move(request));
  // We need to send the request to viz.
  SetNeedsRedraw();
}

std::vector<std::unique_ptr<ViewTransitionRequest>>
LayerTreeImpl::TakeViewTransitionRequests(
    bool should_set_needs_update_draw_properties) {
  if (HasViewTransitionRequests() && should_set_needs_update_draw_properties) {
    set_needs_update_draw_properties();
  }
  return std::move(view_transition_requests_);
}

bool LayerTreeImpl::HasViewTransitionRequests() const {
  return !view_transition_requests_.empty();
}

bool LayerTreeImpl::HasViewTransitionSaveRequest() const {
  for (const auto& request : view_transition_requests_) {
    if (request->type() == ViewTransitionRequest::Type::kSave) {
      return true;
    }
  }
  return false;
}

bool LayerTreeImpl::IsAnimatingHUDContents() const {
  if (settings().trees_in_viz_in_viz_process) {
    return is_animating_hud_contents_;
  }
  return hud_layer() && hud_layer()->IsAnimatingHUDContents();
}

base::flat_set<blink::ViewTransitionToken>
LayerTreeImpl::GetCaptureViewTransitionTokens() const {
  base::flat_set<blink::ViewTransitionToken> result;
  for (const auto& request : view_transition_requests_) {
    if (request->type() == ViewTransitionRequest::Type::kSave) {
      result.insert(request->token());
    }
  }
  return result;
}

void LayerTreeImpl::SetViewTransitionContentRect(
    const viz::ViewTransitionElementResourceId& id,
    const gfx::RectF& rect) {
  // TODO(noamr) this could be more efficient, but usually there would be only 1
  // or 2 anyway.
  for (const auto& request : view_transition_requests_) {
    if (request->type() == ViewTransitionRequest::Type::kSave &&
        request->token() == id.transition_token()) {
      host_impl_->SetViewTransitionContentRect(request->sequence_id(), id,
                                               rect);
    }
  }
}

bool LayerTreeImpl::IsReadyToActivate() const {
  return host_impl_->IsReadyToActivate();
}

void LayerTreeImpl::RequestImplSideInvalidationForRerasterTiling() {
  host_impl_->RequestImplSideInvalidationForRerasterTiling();
}

void LayerTreeImpl::AddLayerNeedingUpdateDiscardableImageMap(
    PictureLayerImpl* layer) {
  CHECK(discardable_image_map_updater_);
  discardable_image_map_updater_->AddLayerNeedingUpdate(layer);
}

LayerTreeImpl::DiscardableImageMapUpdater::DiscardableImageMapUpdater(
    LayerTreeImpl* layer_tree_impl)
    : layer_tree_impl_(layer_tree_impl) {
  CHECK(layer_tree_impl->IsSyncTree());
  CHECK(!layer_tree_impl->discardable_image_map_updater_);
  layer_tree_impl_->discardable_image_map_updater_ = this;
}

LayerTreeImpl::DiscardableImageMapUpdater::~DiscardableImageMapUpdater() {
  DCHECK_EQ(layer_tree_impl_->discardable_image_map_updater_, this);
  for (auto& layer : layers_needing_update_) {
    layer->RegenerateDiscardableImageMap();
  }
  layer_tree_impl_->discardable_image_map_updater_ = nullptr;
}

}  // namespace cc
