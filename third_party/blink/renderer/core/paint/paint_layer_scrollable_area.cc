/*
 * Copyright (C) 2006, 2007, 2008, 2009, 2010, 2011, 2012 Apple Inc. All rights
 * reserved.
 *
 * Portions are Copyright (C) 1998 Netscape Communications Corporation.
 *
 * Other contributors:
 *   Robert O'Callahan <roc+@cs.cmu.edu>
 *   David Baron <dbaron@dbaron.org>
 *   Christian Biesinger <cbiesinger@gmail.com>
 *   Randall Jesup <rjesup@wgate.com>
 *   Roland Mainz <roland.mainz@informatik.med.uni-giessen.de>
 *   Josh Soref <timeless@mac.com>
 *   Boris Zbarsky <bzbarsky@mit.edu>
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301, USA
 *
 * Alternatively, the contents of this file may be used under the terms
 * of either the Mozilla Public License Version 1.1, found at
 * http://www.mozilla.org/MPL/ (the "MPL") or the GNU General Public
 * License Version 2.0, found at http://www.fsf.org/copyleft/gpl.html
 * (the "GPL"), in which case the provisions of the MPL or the GPL are
 * applicable instead of those above.  If you wish to allow use of your
 * version of this file only under the terms of one of those two
 * licenses (the MPL or the GPL) and not to allow others to use your
 * version of this file under the LGPL, indicate your decision by
 * deletingthe provisions above and replace them with the notice and
 * other provisions required by the MPL or the GPL, as the case may be.
 * If you do not delete the provisions above, a recipient may use your
 * version of this file under any of the LGPL, the MPL or the GPL.
 */

#include "third_party/blink/renderer/core/paint/paint_layer_scrollable_area.h"

#include <optional>
#include <utility>

#include "base/numerics/checked_math.h"
#include "base/task/single_thread_task_runner.h"
#include "cc/animation/animation_timeline.h"
#include "cc/base/features.h"
#include "cc/input/main_thread_scrolling_reason.h"
#include "cc/input/scroll_snap_data.h"
#include "cc/input/scroll_utils.h"
#include "cc/input/snap_selection_strategy.h"
#include "cc/layers/picture_layer.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/scroll/scroll_enums.mojom-blink.h"
#include "third_party/blink/public/mojom/scroll/scroll_into_view_params.mojom-blink.h"
#include "third_party/blink/public/mojom/scroll/scrollbar_mode.mojom-blink.h"
#include "third_party/blink/public/platform/platform.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/renderer/core/accessibility/ax_object_cache.h"
#include "third_party/blink/renderer/core/animation/scroll_timeline.h"
#include "third_party/blink/renderer/core/content_capture/content_capture_manager.h"
#include "third_party/blink/renderer/core/core_probes_inl.h"
#include "third_party/blink/renderer/core/css/color_scheme_flags.h"
#include "third_party/blink/renderer/core/css/container_query_evaluator.h"
#include "third_party/blink/renderer/core/css/container_state.h"
#include "third_party/blink/renderer/core/css/snapped_query_scroll_snapshot.h"
#include "third_party/blink/renderer/core/css/style_change_reason.h"
#include "third_party/blink/renderer/core/css/style_request.h"
#include "third_party/blink/renderer/core/dom/dom_node_ids.h"
#include "third_party/blink/renderer/core/dom/node.h"
#include "third_party/blink/renderer/core/dom/scroll_marker_group_pseudo_element.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/dom/tree_scope.h"
#include "third_party/blink/renderer/core/editing/frame_selection.h"
#include "third_party/blink/renderer/core/editing/markers/document_marker_controller.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_client.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/frame/page_scale_constraints_set.h"
#include "third_party/blink/renderer/core/frame/root_frame_viewport.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/frame/visual_viewport.h"
#include "third_party/blink/renderer/core/fullscreen/fullscreen.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/forms/html_select_element.h"
#include "third_party/blink/renderer/core/html/forms/text_control_element.h"
#include "third_party/blink/renderer/core/html/html_frame_owner_element.h"
#include "third_party/blink/renderer/core/input/event_handler.h"
#include "third_party/blink/renderer/core/inspector/inspector_trace_events.h"
#include "third_party/blink/renderer/core/layout/custom_scrollbar.h"
#include "third_party/blink/renderer/core/layout/geometry/axis.h"
#include "third_party/blink/renderer/core/layout/layout_custom_scrollbar_part.h"
#include "third_party/blink/renderer/core/layout/layout_embedded_content.h"
#include "third_party/blink/renderer/core/layout/layout_object_inlines.h"
#include "third_party/blink/renderer/core/layout/layout_theme.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/layout/physical_box_fragment.h"
#include "third_party/blink/renderer/core/loader/document_loader.h"
#include "third_party/blink/renderer/core/overscroll/overscroll_area_tracker.h"
#include "third_party/blink/renderer/core/page/autoscroll_controller.h"
#include "third_party/blink/renderer/core/page/chrome_client.h"
#include "third_party/blink/renderer/core/page/focus_controller.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/page/scrolling/fragment_anchor.h"
#include "third_party/blink/renderer/core/page/scrolling/root_scroller_controller.h"
#include "third_party/blink/renderer/core/page/scrolling/scrolling_coordinator.h"
#include "third_party/blink/renderer/core/page/scrolling/snap_coordinator.h"
#include "third_party/blink/renderer/core/page/scrolling/sticky_position_scrolling_constraints.h"
#include "third_party/blink/renderer/core/page/scrolling/top_document_root_scroller_controller.h"
#include "third_party/blink/renderer/core/paint/compositing/compositing_reason_finder.h"
#include "third_party/blink/renderer/core/paint/object_paint_invalidator.h"
#include "third_party/blink/renderer/core/paint/paint_invalidator.h"
#include "third_party/blink/renderer/core/paint/paint_layer.h"
#include "third_party/blink/renderer/core/paint/paint_layer_fragment.h"
#include "third_party/blink/renderer/core/scroll/programmatic_scroll_animator.h"
#include "third_party/blink/renderer/core/scroll/scroll_alignment.h"
#include "third_party/blink/renderer/core/scroll/scroll_animator_base.h"
#include "third_party/blink/renderer/core/scroll/scroll_into_view_util.h"
#include "third_party/blink/renderer/core/scroll/scrollable_area.h"
#include "third_party/blink/renderer/core/scroll/scrollbar_theme.h"
#include "third_party/blink/renderer/core/style/computed_style_constants.h"
#include "third_party/blink/renderer/core/timing/dom_window_performance.h"
#include "third_party/blink/renderer/core/timing/event_timing.h"
#include "third_party/blink/renderer/core/view_transition/view_transition.h"
#include "third_party/blink/renderer/core/view_transition/view_transition_utils.h"
#include "third_party/blink/renderer/platform/graphics/paint/drawing_recorder.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "ui/base/ui_base_features.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "ui/gfx/geometry/point_f.h"

namespace blink {

PaintLayerScrollableAreaRareData::PaintLayerScrollableAreaRareData() = default;

void PaintLayerScrollableAreaRareData::Trace(Visitor* visitor) const {
  visitor->Trace(snapped_query_snapshot_);
}

const int kResizerControlExpandRatioForTouch = 2;

PaintLayerScrollableArea::PaintLayerScrollableArea(PaintLayer& layer)
    : ScrollableArea(layer.GetLayoutBox()
                         ->GetDocument()
                         .GetPage()
                         ->GetAgentGroupScheduler()
                         .CompositorTaskRunner()),
      layer_(&layer),
      in_resize_mode_(false),
      scrolls_overflow_(false),
      needs_scroll_offset_clamp_(false),
      needs_relayout_(false),
      had_horizontal_scrollbar_before_relayout_(false),
      had_vertical_scrollbar_before_relayout_(false),
      had_resizer_before_relayout_(false),
      scroll_origin_changed_(false),
      is_scrollbar_freeze_root_(false),
      is_horizontal_scrollbar_frozen_(false),
      is_vertical_scrollbar_frozen_(false),
      scrollbar_manager_(*this),
      has_last_committed_scroll_offset_(false),
      scroll_corner_(nullptr),
      resizer_(nullptr),
      scroll_anchor_(this) {
  if (auto* element = DynamicTo<Element>(GetLayoutBox()->GetNode())) {
    // We save and restore only the scrollOffset as the other scroll values are
    // recalculated.
    scroll_offset_ = element->SavedLayerScrollOffset();
    if (!scroll_offset_.IsZero())
      GetScrollAnimator().SetCurrentOffset(scroll_offset_);
    element->SetSavedLayerScrollOffset(ScrollOffset());
  }

  if (LocalFrameView* frame_view = GetLayoutBox()->GetFrameView()) {
    frame_view->AddScrollableArea(*this);
  }
}

PaintLayerScrollableArea::~PaintLayerScrollableArea() {
  CHECK(HasBeenDisposed());
}

PaintLayerScrollableArea* PaintLayerScrollableArea::FromNode(const Node& node) {
  const LayoutBox* box = node.GetLayoutBox();
  return box ? box->GetScrollableArea() : nullptr;
}

void PaintLayerScrollableArea::DidCompositorScroll(const gfx::PointF& position,
                                                   cc::ScrollSourceType type) {
  ScrollableArea::DidCompositorScroll(position, type);
  // This should be alive if it receives composited scroll callbacks.
  CHECK(!HasBeenDisposed());
}

void PaintLayerScrollableArea::DisposeImpl() {
  rare_data_.Clear();

  for (ScrollMarkerGroupData* scroll_marker_group :
       scroll_marker_group_data_set_) {
    scroll_marker_group->SetNeedsScrollersMapUpdate();
  }
  if (InResizeMode()) {
    if (LocalFrame* frame = GetLayoutBox()->GetFrame())
      frame->GetEventHandler().ResizeScrollableAreaDestroyed();
  }

  if (LocalFrameView* frame_view = GetLayoutBox()->GetFrameView()) {
    frame_view->RemoveScrollableArea(*this);
    frame_view->RemovePendingStickyUpdate(this);
    probe::UpdateScrollableFlag(GetLayoutBox()->GetNode(), false);
  }

  if (auto* element = DynamicTo<Element>(GetLayoutBox()->GetNode())) {
    element->SetSavedLayerScrollOffset(scroll_offset_);
  }

  // Note: it is not safe to call ScrollAnchor::clear if the document is being
  // destroyed, because LayoutObjectChildList::removeChildNode skips the call to
  // willBeRemovedFromTree,
  // leaving the ScrollAnchor with a stale LayoutObject pointer.
  scroll_anchor_.Dispose();

  GetLayoutBox()
      ->GetDocument()
      .GetPage()
      ->GlobalRootScrollerController()
      .DidDisposeScrollableArea(*this);

  scrollbar_manager_.Dispose();

  if (scroll_corner_)
    scroll_corner_->Destroy();
  if (resizer_)
    resizer_->Destroy();

  ClearScrollableArea();

  layer_ = nullptr;
}

void PaintLayerScrollableArea::ApplyPendingHistoryRestoreScrollOffset() {
  if (!pending_view_state_)
    return;

  // TODO(pnoland): attempt to restore the anchor in more places than this.
  // Anchor-based restore should allow for earlier restoration.
  bool did_restore = RestoreScrollAnchor(
      {pending_view_state_->state.scroll_anchor_data_, *this});
  if (!did_restore) {
    SetScrollOffset(pending_view_state_->state.scroll_offset_,
                    mojom::blink::ScrollType::kProgrammatic,
                    cc::ScrollSourceType::kStationaryScroll,
                    pending_view_state_->scroll_behavior);
  }

  pending_view_state_.reset();
}

void PaintLayerScrollableArea::SetTickmarksOverride(
    Vector<gfx::Rect> tickmarks) {
  EnsureRareData().tickmarks_override_ = std::move(tickmarks);
}

void PaintLayerScrollableArea::Trace(Visitor* visitor) const {
  visitor->Trace(scrollbar_manager_);
  visitor->Trace(scroll_corner_);
  visitor->Trace(resizer_);
  visitor->Trace(scroll_anchor_);
  visitor->Trace(scrolling_background_display_item_client_);
  visitor->Trace(scroll_corner_display_item_client_);
  visitor->Trace(layer_);
  visitor->Trace(rare_data_);
  visitor->Trace(scroll_marker_group_data_set_);
  ScrollableArea::Trace(visitor);
}

bool PaintLayerScrollableArea::IsThrottled() const {
  return GetLayoutBox()->GetFrame()->ShouldThrottleRendering();
}

ChromeClient* PaintLayerScrollableArea::GetChromeClient() const {
  if (HasBeenDisposed())
    return nullptr;
  if (Page* page = GetLayoutBox()->GetFrame()->GetPage())
    return &page->GetChromeClient();
  return nullptr;
}

bool PaintLayerScrollableArea::IsActive() const {
  Page* page = GetLayoutBox()->GetFrame()->GetPage();
  return page && page->GetFocusController().IsActive();
}

bool PaintLayerScrollableArea::IsScrollCornerVisible() const {
  return !ScrollCornerRect().IsEmpty();
}

static int CornerStart(const LayoutBox& box,
                       int min_x,
                       int max_x,
                       int thickness) {
  if (box.ShouldPlaceBlockDirectionScrollbarOnLogicalLeft())
    return min_x + box.StyleRef().BorderLeftWidth();
  return max_x - thickness - box.StyleRef().BorderRightWidth();
}

gfx::Rect PaintLayerScrollableArea::CornerRect() const {
  int horizontal_thickness;
  int vertical_thickness;

  // If there is a custom scrollbar in either direction, then it will be a
  // non-overlay scrollbar and shouldn't have a fixed sized resizer.
  bool has_custom_scrollbar =
      (VerticalScrollbar() && VerticalScrollbar()->IsCustomScrollbar()) ||
      (HorizontalScrollbar() && HorizontalScrollbar()->IsCustomScrollbar());

  // We should use a fixed size for the corner if there is a resizer with no
  // non-overlay scrollbars in order to make sure that it is big enough for the
  // user to click or touch. We should not use a fixed size when there are
  // non-overlay scrollbars so that the resizer matches the size of the
  // scrollbar.
  bool use_fixed_size =
      RuntimeEnabledFeatures::TextAreaResizerFixedSizeEnabled() &&
      GetPageScrollbarTheme().UsesOverlayScrollbars() &&
      GetLayoutBox()->CanResize() && !has_custom_scrollbar &&
      // Custom resizers are excluded
      !Resizer();

  if (use_fixed_size) {
    // 15 DIP is a reasonable size for pointer hit testing, and becomes 30 DIP
    // for touch. It is also large enough to contain the 7x7 resizer with 2px
    // spacing.
    const float kFixedCornerSizeDIP = 15.0f;
    int thickness = std::round(kFixedCornerSizeDIP * ScaleFromDIP());
    horizontal_thickness = thickness;
    vertical_thickness = thickness;
  } else if (!VerticalScrollbar() && !HorizontalScrollbar()) {
    // We need to know the thickness of custom scrollbars even when they don't
    // exist in order to set the resizer square size properly.
    horizontal_thickness = GetPageScrollbarTheme().ScrollbarThickness(
        ScaleFromDIP(), EScrollbarWidth::kAuto);
    vertical_thickness = horizontal_thickness;
  } else if (VerticalScrollbar() && !HorizontalScrollbar()) {
    horizontal_thickness = VerticalScrollbar()->ScrollbarThickness();
    vertical_thickness = horizontal_thickness;
  } else if (HorizontalScrollbar() && !VerticalScrollbar()) {
    vertical_thickness = HorizontalScrollbar()->ScrollbarThickness();
    horizontal_thickness = vertical_thickness;
  } else {
    DCHECK(VerticalScrollbar() && HorizontalScrollbar());
    horizontal_thickness = VerticalScrollbar()->ScrollbarThickness();
    vertical_thickness = HorizontalScrollbar()->ScrollbarThickness();
  }
  gfx::Size border_box_size = PixelSnappedBorderBoxSize();
  return gfx::Rect(CornerStart(*GetLayoutBox(), 0, border_box_size.width(),
                               horizontal_thickness),
                   border_box_size.height() - vertical_thickness -
                       GetLayoutBox()->StyleRef().BorderBottomWidth(),
                   horizontal_thickness, vertical_thickness);
}

gfx::Rect PaintLayerScrollableArea::ScrollCornerRect() const {
  // We have a scrollbar corner when a scrollbar is visible and not filling the
  // entire length of the box.
  // This happens when:
  // (a) A resizer is present and at least one scrollbar is present
  // (b) Both scrollbars are present.
  bool has_horizontal_bar = HorizontalScrollbar();
  bool has_vertical_bar = VerticalScrollbar();
  bool has_resizer = GetLayoutBox()->CanResize();
  if ((has_horizontal_bar && has_vertical_bar) ||
      (has_resizer && (has_horizontal_bar || has_vertical_bar))) {
    return CornerRect();
  }
  return gfx::Rect();
}

void PaintLayerScrollableArea::SetScrollCornerNeedsPaintInvalidation() {
  ScrollableArea::SetScrollCornerNeedsPaintInvalidation();
}

gfx::Point
PaintLayerScrollableArea::ConvertFromContainingEmbeddedContentViewToScrollbar(
    const Scrollbar& scrollbar,
    const gfx::Point& parent_point) const {
  LayoutView* view = GetLayoutBox()->View();
  if (!view)
    return parent_point;

  gfx::Point point = ToRoundedPoint(
      GetLayoutBox()->AbsoluteToLocalPoint(PhysicalOffset(parent_point)));
  point -= ScrollbarOffset(scrollbar);
  return point;
}

gfx::Point PaintLayerScrollableArea::ConvertFromRootFrame(
    const gfx::Point& point_in_root_frame) const {
  LayoutView* view = GetLayoutBox()->View();
  if (!view)
    return point_in_root_frame;

  return view->GetFrameView()->ConvertFromRootFrame(point_in_root_frame);
}

gfx::Point PaintLayerScrollableArea::ConvertFromRootFrameToVisualViewport(
    const gfx::Point& point_in_root_frame) const {
  LocalFrameView* frame_view = GetLayoutBox()->GetFrameView();
  DCHECK(frame_view);
  const auto* page = frame_view->GetPage();
  const auto& viewport = page->GetVisualViewport();
  return viewport.RootFrameToViewport(point_in_root_frame);
}

int PaintLayerScrollableArea::ScrollSize(
    ScrollbarOrientation orientation) const {
  gfx::Vector2d scroll_dimensions =
      MaximumScrollOffsetInt() - MinimumScrollOffsetInt();
  return (orientation == kHorizontalScrollbar) ? scroll_dimensions.x()
                                               : scroll_dimensions.y();
}

void PaintLayerScrollableArea::UpdateScrollOffset(
    const ScrollOffset& new_offset,
    mojom::blink::ScrollType scroll_type,
    cc::ScrollSourceType source_type) {
  if (HasBeenDisposed() || GetScrollOffset() == new_offset)
    return;

  TRACE_EVENT2("blink", "PaintLayerScrollableArea::UpdateScrollOffset", "x",
               new_offset.x(), "y", new_offset.y());
  TRACE_EVENT_INSTANT("blink", "Type", "type", scroll_type);

  LocalFrameView* frame_view = GetLayoutBox()->GetFrameView();
  CHECK(frame_view);

  UpdateLastScrolled(scroll_offset_, new_offset, source_type);

  // If this is the first scroll offsets on the overscroll area parent, we need
  // to send an overscrollstart event.
  EnqueueOverscrollStartEventIfNeeded();

  // The ScrollOffsetTranslation paint property depends on the scroll offset.
  // (see: PaintPropertyTreeBuilder::UpdateScrollAndScrollTranslation).
  GetLayoutBox()->SetNeedsPaintPropertyUpdate();
  frame_view->SetIntersectionObservationState(
      LocalFrameView::kScrollAndVisibilityOnly);

  scroll_offset_ = new_offset;

  LocalFrame* frame = GetLayoutBox()->GetFrame();
  DCHECK(frame);

  bool is_root_layer = Layer()->IsRootLayer();

  DEVTOOLS_TIMELINE_TRACE_EVENT(
      "ScrollLayer", inspector_scroll_layer_event::Data, GetLayoutBox());

  // Update the positions of our child layers (if needed as only fixed layers
  // should be impacted by a scroll).
  if (!frame_view->IsInPerformLayout()) {
    // Update regions, scrolling may change the clip of a particular region.
    frame_view->UpdateDocumentDraggableRegions();

    if (is_root_layer &&
        !RuntimeEnabledFeatures::AvoidEmbeddedContentViewLocationEnabled()) {
      // As a performance optimization, the scroll offset of the root layer is
      // not included in EmbeddedContentView's stored frame rect, so there is no
      // reason to mark the FrameView as needing a geometry update here.
      frame_view->SetRootLayerDidScroll();
    } else {
      frame_view->SetNeedsUpdateGeometries();
    }
  }

  if (auto* scrolling_coordinator = GetScrollingCoordinator()) {
    if (!scrolling_coordinator->UpdateCompositorScrollOffset(*frame, *this)) {
      GetLayoutBox()->GetFrameView()->SetPaintArtifactCompositorNeedsUpdate();
    }
  }

  if (scroll_type == mojom::blink::ScrollType::kUser ||
      scroll_type == mojom::blink::ScrollType::kCompositor) {
    Page* page = frame->GetPage();
    if (page)
      page->GetChromeClient().ClearToolTip(*frame);
  }

  InvalidatePaintForScrollOffsetChange();

  // Don't enqueue a scroll event yet for scroll reasons that are not about
  // explicit changes to scroll. Instead, only do so at the time of the next
  // lifecycle update, to avoid scroll events that are out of date or don't
  // result in an actual scroll that is visible to the user. These scroll events
  // will then be dispatched at the *subsequent* animation frame, because
  // they happen after layout and therefore the next opportunity to fire the
  // events is at the next lifecycle update (*).
  //
  // (*) https://html.spec.whatwg.org/C/#update-the-rendering steps
  if (scroll_type == mojom::blink::ScrollType::kClamping ||
      scroll_type == mojom::blink::ScrollType::kAnchoring) {
    if (GetLayoutBox()->GetNode()) {
      frame_view->SetNeedsEnqueueDeferredScrollEvent(this);
    }
  } else {
    EnqueueScrollEventIfNeeded();
  }

  GetLayoutBox()->View()->ClearHitTestCache();

  if (LocalDOMWindow* current_window = frame->DomWindow()) {
    WindowPerformance* window_performance =
        DOMWindowPerformance::performance(*current_window);
    window_performance->OnPageScroll();
  }

  // Inform the FrameLoader of the new scroll position, so it can be restored
  // when navigating back.
  if (is_root_layer) {
    frame_view->GetFrame().Loader().SaveScrollState();
    frame_view->DidChangeScrollOffset(scroll_type);
    if (scroll_type == mojom::blink::ScrollType::kCompositor ||
        scroll_type == mojom::blink::ScrollType::kUser) {
      if (DocumentLoader* document_loader = frame->Loader().GetDocumentLoader())
        document_loader->GetInitialScrollState().was_scrolled_by_user = true;
    }
  }

  if (FragmentAnchor* anchor = frame_view->GetFragmentAnchor())
    anchor->DidScroll(scroll_type);

  if (IsExplicitScrollType(scroll_type) ||
      scroll_type == mojom::blink::ScrollType::kScrollStart) {
    ShowNonMacOverlayScrollbars();
    GetScrollAnchor()->Clear();
  }
  if (ContentCaptureManager* manager = frame_view->GetFrame()
                                           .LocalFrameRoot()
                                           .GetOrResetContentCaptureManager()) {
    manager->OnScrollPositionChanged();
  }
  if (AXObjectCache* cache =
          GetLayoutBox()->GetDocument().ExistingAXObjectCache())
    cache->HandleScrollPositionChanged(GetLayoutBox());
}

void PaintLayerScrollableArea::UpdateLastScrolled(
    const ScrollOffset& previous_offset,
    const ScrollOffset& new_offset,
    cc::ScrollSourceType source_type) {
  if (source_type != cc::ScrollSourceType::kRelativeScroll) {
    return;
  }
  if (previous_offset.x() > new_offset.x()) {
    last_scrolled_horizontal_ = ContainerScrolled::kStart;
  }
  if (previous_offset.x() < new_offset.x()) {
    last_scrolled_horizontal_ = ContainerScrolled::kEnd;
  }
  if (previous_offset.y() > new_offset.y()) {
    last_scrolled_vertical_ = ContainerScrolled::kStart;
  }
  if (previous_offset.y() < new_offset.y()) {
    last_scrolled_vertical_ = ContainerScrolled::kEnd;
  }
}

void PaintLayerScrollableArea::InvalidatePaintForScrollOffsetChange() {
  InvalidatePaintForStickyDescendants();

  auto* box = GetLayoutBox();
  auto* frame_view = box->GetFrameView();
  frame_view->InvalidateBackgroundAttachmentFixedDescendantsOnScroll(*box);
  if (!box->BackgroundNeedsFullPaintInvalidation() &&
      BackgroundNeedsRepaintOnScroll()) {
    box->SetBackgroundNeedsFullPaintInvalidation();
  }

  if (auto* compositor = frame_view->GetPaintArtifactCompositor()) {
    if (compositor->ShouldAlwaysUpdateOnScroll()) {
      compositor->SetNeedsUpdate();
    }
  }
}

// See the comment in .h about background-attachment:fixed.
bool PaintLayerScrollableArea::BackgroundNeedsRepaintOnScroll() const {
  const auto* box = GetLayoutBox();
  auto background_paint_location = box->GetBackgroundPaintLocation();
  bool background_paint_in_border_box =
      background_paint_location & kBackgroundPaintInBorderBoxSpace;
  bool background_paint_in_scrolling_contents =
      background_paint_location & kBackgroundPaintInContentsSpace;

  const auto& background_layers = box->StyleRef().BackgroundLayers();
  if (background_layers.AnyLayerHasLocalAttachmentImage() &&
      background_paint_in_border_box) {
    // Local-attachment background image scrolls, so needs invalidation if it
    // paints in non-scrolling space.
    return true;
  }
  if (background_layers.AnyLayerHasDefaultAttachmentImage() &&
      background_paint_in_scrolling_contents) {
    // Normal attachment background image doesn't scroll, so needs
    // invalidation if it paints in scrolling contents.
    return true;
  }
  if (background_layers.AnyLayerHasLocalAttachment() &&
      background_layers.AnyLayerUsesContentBox() &&
      background_paint_in_border_box && !box->PaddingOutsets().IsZero()) {
    // Local attachment content box background needs invalidation if there is
    // padding because the content area can change on scroll (e.g. the top
    // padding can disappear when the box scrolls to the bottom).
    return true;
  }
  return false;
}

ScrollOffset PaintLayerScrollableArea::GetScrollOffset() const {
  return scroll_offset_;
}

bool PaintLayerScrollableArea::EnqueueScrollEventIfNeeded() {
  if (scroll_offset_ == last_committed_scroll_offset_ &&
      has_last_committed_scroll_offset_) {
    return false;
  }
  last_committed_scroll_offset_ = scroll_offset_;
  has_last_committed_scroll_offset_ = true;
  if (HasBeenDisposed()) {
    // Disposed areas should not dispatch scroll or scrollend events.
    return false;
  }
  // Schedule the scroll DOM event.
  if (auto* node = EventTargetNode()) {
    node->GetDocument().EnqueueScrollEventForNode(node);
    return true;
  }
  return false;
}

void PaintLayerScrollableArea::ProcessDeferredScrollEvents() {
  bool did_enqueue_scroll = EnqueueScrollEventIfNeeded();

  // If we scrolled but aren't animating or gesture scrolling, it means the
  // scroll is already finished and we should enqueue scrollend.
  // TODO(crbug.com/564413058): Move scrollend handling logic into
  // EnqueueScrollEventIfNeeded and eliminate ProcessDeferredScrollEvents.
  if (did_enqueue_scroll && !HasRunningAnimation() &&
      !IsLatchedForGestureScroll()) {
    OnScrollFinished(/*enqueue_scrollend=*/true);
  }
}

gfx::Vector2d PaintLayerScrollableArea::MinimumScrollOffsetInt() const {
  return ClampNonScrollableAxesOffsets(-ScrollOrigin().OffsetFromOrigin());
}

gfx::Vector2d PaintLayerScrollableArea::MaximumScrollOffsetInt() const {
  return ClampNonScrollableAxesOffsets(-ScrollOrigin().OffsetFromOrigin() +
                                       ComputeScrollableSize());
}

void PaintLayerScrollableArea::VisibleSizeChanged() {
  ShowNonMacOverlayScrollbars();
  if (AXObjectCache* cache =
          GetLayoutBox()->GetDocument().ExistingAXObjectCache()) {
    cache->HandleScrollDimensionsChanged(GetLayoutBox());
  }
}

PhysicalRect PaintLayerScrollableArea::LayoutContentRect(
    IncludeScrollbarsInRect scrollbar_inclusion) const {
  // LayoutContentRect is conceptually the same as the box's client rect.
  const PhysicalSize layer_size = Size();
  const PhysicalBoxStrut border_scrollbar =
      GetLayoutBox()->BorderOutsets() +
      ((scrollbar_inclusion == kExcludeScrollbars)
           ? GetLayoutBox()->ComputeScrollbars()
           : PhysicalBoxStrut());

  PhysicalSize size(layer_size.width - border_scrollbar.HorizontalSum(),
                    layer_size.height - border_scrollbar.VerticalSum());
  size.ClampNegativeToZero();

  return PhysicalRect(PhysicalOffset::FromPointFRound(ScrollPosition()), size);
}

gfx::Rect PaintLayerScrollableArea::VisibleContentRect(
    IncludeScrollbarsInRect scrollbar_inclusion) const {
  PhysicalRect layout_content_rect(LayoutContentRect(scrollbar_inclusion));
  // TODO(szager): It's not clear that Floor() is the right thing to do here;
  // what is the correct behavior for fractional scroll offsets?
  gfx::Size size = ToRoundedSize(layout_content_rect.size);
  return gfx::Rect(ToFlooredPoint(layout_content_rect.offset), size);
}

PhysicalRect PaintLayerScrollableArea::VisibleScrollSnapportRect(
    IncludeScrollbarsInRect scrollbar_inclusion) const {
  const ComputedStyle& style = GetLayoutBox()->StyleRef();
  PhysicalRect layout_content_rect(LayoutContentRect(scrollbar_inclusion));
  layout_content_rect.Move(PhysicalOffset(-ScrollOrigin().OffsetFromOrigin()));
  PhysicalBoxStrut padding(MinimumValueForLength(style.ScrollPaddingTop(),
                                                 layout_content_rect.Height()),
                           MinimumValueForLength(style.ScrollPaddingRight(),
                                                 layout_content_rect.Width()),
                           MinimumValueForLength(style.ScrollPaddingBottom(),
                                                 layout_content_rect.Height()),
                           MinimumValueForLength(style.ScrollPaddingLeft(),
                                                 layout_content_rect.Width()));
  layout_content_rect.Contract(padding);
  return layout_content_rect;
}

gfx::Size PaintLayerScrollableArea::ContentsSize() const {
  // We need to take into account of the border/scrollbar/padding for
  // PaintLayerScrollableAreaTest.NotScrollsOverflowWithScrollableScrollbar.
  // TODO(crbug.com/962299): The pixel snapping is incorrect in some cases.
  return PixelSnappedContentsSize(
      GetLayoutBox()->PhysicalPaddingBoxRect().offset);
}

gfx::Size PaintLayerScrollableArea::PixelSnappedContentsSize(
    const PhysicalOffset& paint_offset) const {
  PhysicalSize size = overflow_rect_.size;

  // If we're capturing a transition snapshot, ensure the content size is
  // considered at least as large as the container. Otherwise, the snapshot
  // will be clipped by PendingLayer to the content size.
  if (IsA<LayoutView>(GetLayoutBox())) {
    if (auto* transition =
            ViewTransitionUtils::GetTransition(GetLayoutBox()->GetDocument());
        transition && transition->IsRootTransitioning()) {
      PhysicalSize container_size(transition->GetSnapshotRootSize());
      size.width = std::max(container_size.width, size.width);
      size.height = std::max(container_size.height, size.height);
    }
  }

  return ToPixelSnappedRect(PhysicalRect(paint_offset, size)).size();
}

void PaintLayerScrollableArea::ContentsResized() {
  ScrollableArea::ContentsResized();
  // Need to update the bounds of the scroll property.
  GetLayoutBox()->SetNeedsPaintPropertyUpdate();
  Layer()->SetNeedsCompositingInputsUpdate();
  GetLayoutBox()->GetFrameView()->SetIntersectionObservationState(
      LocalFrameView::kDesired);
  if (AXObjectCache* cache =
          GetLayoutBox()->GetDocument().ExistingAXObjectCache()) {
    cache->HandleScrollDimensionsChanged(GetLayoutBox());
  }
}

gfx::Point PaintLayerScrollableArea::LastKnownMousePosition() const {
  return GetLayoutBox()->GetFrame()
             ? gfx::ToFlooredPoint(GetLayoutBox()
                                       ->GetFrame()
                                       ->GetEventHandler()
                                       .LastKnownMousePositionInRootFrame())
             : gfx::Point();
}

bool PaintLayerScrollableArea::ScrollAnimatorEnabled() const {
  if (HasBeenDisposed())
    return false;
  if (Settings* settings = GetLayoutBox()->GetFrame()->GetSettings())
    return settings->GetScrollAnimatorEnabled();
  return false;
}

bool PaintLayerScrollableArea::ShouldSuspendScrollAnimations() const {
  if (HasBeenDisposed())
    return true;
  LayoutView* view = GetLayoutBox()->View();
  if (!view)
    return true;
  return !GetLayoutBox()->GetDocument().LoadEventFinished();
}

void PaintLayerScrollableArea::ScrollbarVisibilityChanged() {
  UpdateScrollbarEnabledState();

  // Paint properties need to be updated, because clip rects
  // are affected by overlay scrollbars.
  layer_->GetLayoutObject().SetNeedsPaintPropertyUpdate();

  if (LayoutView* view = GetLayoutBox()->View())
    view->ClearHitTestCache();
}

void PaintLayerScrollableArea::ScrollbarFrameRectChanged() {
  // TODO(crbug.com/1020913): This should be called only from layout once the
  // bug is fixed.

  // Size of non-overlay scrollbar affects overflow clip rect. size of overlay
  // scrollbar effects hit testing rect excluding overlay scrollbars.
  if (GetDocument()->Lifecycle().GetState() == DocumentLifecycle::kInPrePaint) {
    // In pre-paint we avoid marking the ancestor chain as this might cause
    // problems, see https://crbug.com/1377634. Note that we do not have
    // automated test case for this, so if you when modifying this code, please
    // verify that the test cases on the bug do not crash.
    GetLayoutBox()
        ->GetMutableForPainting()
        .SetOnlyThisNeedsPaintPropertyUpdate();
    return;
  }

  GetLayoutBox()->SetNeedsPaintPropertyUpdate();
}

bool PaintLayerScrollableArea::ScrollbarsCanBeActive() const {
  LayoutView* view = GetLayoutBox()->View();
  if (!view)
    return false;

  // TODO(szager): This conditional is weird and likely obsolete. Originally
  // added in commit eb0d49caaee2b275ff524d3945a74e8d9180eb7d.
  LocalFrameView* frame_view = view->GetFrameView();
  if (frame_view != frame_view->GetFrame().View())
    return false;

  return !!frame_view->GetFrame().GetDocument();
}

void PaintLayerScrollableArea::RegisterForAnimation() {
  if (HasBeenDisposed())
    return;
  if (LocalFrame* frame = GetLayoutBox()->GetFrame()) {
    if (LocalFrameView* frame_view = frame->View())
      frame_view->AddAnimatingScrollableArea(this);
  }
}

void PaintLayerScrollableArea::DeregisterForAnimation() {
  if (HasBeenDisposed())
    return;
  if (LocalFrame* frame = GetLayoutBox()->GetFrame()) {
    if (LocalFrameView* frame_view = frame->View())
      frame_view->RemoveAnimatingScrollableArea(this);
  }
}

bool PaintLayerScrollableArea::UserInputScrollable(
    ScrollbarOrientation orientation) const {
  if (orientation == kVerticalScrollbar &&
      GetLayoutBox()->GetDocument().IsVerticalScrollEnforced()) {
    return false;
  }

  if (IsA<LayoutView>(GetLayoutBox())) {
    Document& document = GetLayoutBox()->GetDocument();
    Element* fullscreen_element = Fullscreen::FullscreenElementFrom(document);
    if (fullscreen_element && fullscreen_element != document.documentElement())
      return false;

    mojom::blink::ScrollbarMode h_mode;
    mojom::blink::ScrollbarMode v_mode;
    To<LayoutView>(GetLayoutBox())->CalculateScrollbarModes(h_mode, v_mode);
    mojom::blink::ScrollbarMode mode =
        (orientation == kHorizontalScrollbar) ? h_mode : v_mode;
    return mode == mojom::blink::ScrollbarMode::kAuto ||
           mode == mojom::blink::ScrollbarMode::kAlwaysOn;
  }

  EOverflow overflow_style = (orientation == kHorizontalScrollbar)
                                 ? GetLayoutBox()->StyleRef().OverflowX()
                                 : GetLayoutBox()->StyleRef().OverflowY();
  return (overflow_style == EOverflow::kScroll ||
          overflow_style == EOverflow::kAuto ||
          overflow_style == EOverflow::kOverlay);
}

bool PaintLayerScrollableArea::ShouldPlaceVerticalScrollbarOnLeft() const {
  return GetLayoutBox()->ShouldPlaceBlockDirectionScrollbarOnLogicalLeft();
}

bool PaintLayerScrollableArea::IsRootFrameLayoutViewport() const {
  LocalFrame* frame = GetLayoutBox()->GetFrame();
  if (!frame || !frame->View())
    return false;

  RootFrameViewport* root_frame_viewport =
      frame->View()->GetRootFrameViewport();
  if (!root_frame_viewport)
    return false;

  return &root_frame_viewport->LayoutViewport() == this;
}

LayoutBox* PaintLayerScrollableArea::GetLayoutBox() const {
  return layer_ ? layer_->GetLayoutBox() : nullptr;
}

PaintLayer* PaintLayerScrollableArea::Layer() const {
  return layer_.Get();
}

PhysicalSize PaintLayerScrollableArea::Size() const {
  return layer_->IsRootLayer()
             ? PhysicalSize(GetLayoutBox()->GetFrameView()->Size())
             : GetLayoutBox()->StitchedSize();
}

LayoutUnit PaintLayerScrollableArea::ScrollWidth() const {
  return overflow_rect_.Width();
}

LayoutUnit PaintLayerScrollableArea::ScrollHeight() const {
  return overflow_rect_.Height();
}

gfx::Transform PaintLayerScrollableArea::InitializeResizeTransform(
    const gfx::Point& absolute_drag_start_point) {
  // Here we set up a transform that represents the conversion from a
  // mouse coordinate to the resulting size of the resized element.  We
  // want to cache this transform now since size changes to the element
  // that we're resizing could cause its position to change in arbitrary
  // ways, but we want the size changes to be predictable results from
  // the size of a drag (even if the mouse position no longer matches
  // the position of the drag corner).
  gfx::Transform resize_transform = GetLayoutBox()->LocalToAbsoluteTransform();

  if (GetLayoutBox()->ShouldPlaceBlockDirectionScrollbarOnLogicalLeft()) {
    // The size is relative to the original right edge of the box,
    // rather than its original left edge.
    resize_transform.Translate(PixelSnappedBorderBoxSize().width(), 0);
    // The size grows rightward rather than growing leftward.
    resize_transform.Scale(-1.0, 1.0);
  }

  resize_transform = resize_transform.InverseOrIdentity();

  // We need to account for the distance that the drag start position is away
  // from the point that represents the border-box size of the box.
  //
  // TODO(dbaron): This probably shouldn't round in element space (which
  // could be multiple pixels in physical space, given transforms).  (Removing
  // that rounding does require rebaselining some tests.)
  gfx::Point drag_start_position = ToRoundedPoint(
      resize_transform.ProjectPoint(gfx::PointF(absolute_drag_start_point)));
  PhysicalSize current_size = GetLayoutBox()->StitchedSize();
  resize_transform.PostTranslate(current_size.width - drag_start_position.x(),
                                 current_size.height - drag_start_position.y());
  return resize_transform;
}

void PaintLayerScrollableArea::UpdateScrollOrigin() {
  PhysicalRect scrollable_overflow = overflow_rect_;
  scrollable_overflow.Move(-GetLayoutBox()->BorderOutsets().Offset());
  gfx::Point new_origin = ToFlooredPoint(-scrollable_overflow.offset) +
                          GetLayoutBox()->OriginAdjustmentForScrollbars();
  if (new_origin != scroll_origin_) {
    scroll_origin_changed_ = true;
    // ScrollOrigin affects paint offsets of the scrolling contents.
    GetLayoutBox()->SetSubtreeShouldCheckForPaintInvalidation();
  }
  scroll_origin_ = new_origin;
}

void PaintLayerScrollableArea::UpdateScrollDimensions() {
  PhysicalRect new_overflow_rect = GetLayoutBox()->ScrollableOverflowRect();

  // The layout viewport can be larger than the document's scrollable overflow
  // when top controls are hidden.  Expand the overflow here to ensure that our
  // contents size >= visible size.
  new_overflow_rect.Unite(PhysicalRect(
      new_overflow_rect.offset, LayoutContentRect(kExcludeScrollbars).size));

  bool resized = overflow_rect_.size != new_overflow_rect.size;
  overflow_rect_ = new_overflow_rect;
  if (resized)
    ContentsResized();
  UpdateScrollOrigin();
}

void PaintLayerScrollableArea::UpdateScrollbarEnabledState(
    bool is_horizontal_scrollbar_frozen,
    bool is_vertical_scrollbar_frozen) {
  bool force_disable =
      GetPageScrollbarTheme().ShouldDisableInvisibleScrollbars() &&
      ScrollbarsHiddenIfOverlay();

  // Don't update the enabled state of a custom scrollbar if that scrollbar
  // is frozen. Otherwise re-running the style cascade with the change in
  // :disabled pseudo state matching for custom scrollbars can cause infinite
  // loops in layout.
  if (Scrollbar* horizontal_scrollbar = HorizontalScrollbar()) {
    if (!horizontal_scrollbar->IsCustomScrollbar() ||
        !is_horizontal_scrollbar_frozen) {
      horizontal_scrollbar->SetEnabled(
          (HasHorizontalOverflow() && !force_disable) ||
          ShouldSupplyScrollbarsForVisualViewport(kHorizontalScrollbar));
    }
  }

  if (Scrollbar* vertical_scrollbar = VerticalScrollbar()) {
    if (!vertical_scrollbar->IsCustomScrollbar() ||
        !is_vertical_scrollbar_frozen) {
      vertical_scrollbar->SetEnabled(
          (HasVerticalOverflow() && !force_disable) ||
          ShouldSupplyScrollbarsForVisualViewport(kVerticalScrollbar));
    }
  }
}

void PaintLayerScrollableArea::UpdateScrollbarProportions() {
  if (Scrollbar* horizontal_scrollbar = HorizontalScrollbar())
    horizontal_scrollbar->SetProportion(VisibleWidth(), ContentsSize().width());
  if (Scrollbar* vertical_scrollbar = VerticalScrollbar())
    vertical_scrollbar->SetProportion(VisibleHeight(), ContentsSize().height());
}

void PaintLayerScrollableArea::SetScrollOffsetUnconditionally(
    const ScrollOffset& offset,
    mojom::blink::ScrollType scroll_type) {
  CancelScrollAnimation();
  ScrollOffsetChanged(offset, scroll_type,
                      cc::ScrollSourceType::kAbsoluteScroll);
}

bool PaintLayerScrollableArea::ScrollByPageWithSnap(
    ScrollDirectionPhysical direction,
    mojom::blink::ScrollBehavior scroll_behavior) {
  gfx::Vector2dF displacement = ToScrollDelta(direction, 1);
  displacement.Scale(
      ScrollStep(ui::ScrollGranularity::kScrollByPage, kHorizontalScrollbar),
      ScrollStep(ui::ScrollGranularity::kScrollByPage, kVerticalScrollbar));

  gfx::PointF current_position = ScrollPosition();
  std::unique_ptr<cc::SnapSelectionStrategy> strategy =
      PageScrollSnapStrategy(direction);
  gfx::PointF new_position = GetSnapPositionAndSetTarget(*strategy).value_or(
      current_position + displacement);

  return SetScrollOffset(
      ScrollOffset(new_position - gfx::PointF(ScrollOrigin())),
      mojom::blink::ScrollType::kProgrammatic, cc::ScrollSourceType::kNone,
      scroll_behavior);
}

void PaintLayerScrollableArea::UpdateAfterLayout() {
  EnqueueForSnapUpdateIfNeeded();
  EnqueueForStickyUpdateIfNeeded();

  bool is_horizontal_scrollbar_frozen = IsHorizontalScrollbarFrozen();
  bool is_vertical_scrollbar_frozen = IsVerticalScrollbarFrozen();

  if (NeedsScrollbarReconstruction()) {
    RemoveScrollbarsForReconstruction();
    // In case that DelayScrollOffsetClampScope prevented destruction of the
    // scrollbars.
    scrollbar_manager_.DestroyDetachedScrollbars();
  }

  UpdateScrollDimensions();

  bool has_resizer = GetLayoutBox()->CanResize();
  bool resizer_will_change = had_resizer_before_relayout_ != has_resizer;
  had_resizer_before_relayout_ = has_resizer;

  bool had_horizontal_scrollbar = HasHorizontalScrollbar();
  bool had_vertical_scrollbar = HasVerticalScrollbar();

  bool needs_horizontal_scrollbar;
  bool needs_vertical_scrollbar;
  ComputeScrollbarExistence(needs_horizontal_scrollbar,
                            needs_vertical_scrollbar);

  if (!is_horizontal_scrollbar_frozen && !is_vertical_scrollbar_frozen &&
      TryRemovingAutoScrollbars(needs_horizontal_scrollbar,
                                needs_vertical_scrollbar)) {
    needs_horizontal_scrollbar = needs_vertical_scrollbar = false;
  }

  bool horizontal_scrollbar_should_change =
      needs_horizontal_scrollbar != had_horizontal_scrollbar;
  bool vertical_scrollbar_should_change =
      needs_vertical_scrollbar != had_vertical_scrollbar;

  bool scrollbars_will_change =
      (horizontal_scrollbar_should_change && !is_horizontal_scrollbar_frozen) ||
      (vertical_scrollbar_should_change && !is_vertical_scrollbar_frozen);
  if (scrollbars_will_change) {
    SetHasHorizontalScrollbar(needs_horizontal_scrollbar);
    SetHasVerticalScrollbar(needs_vertical_scrollbar);
    UpdateScrollOrigin();

    // If we change scrollbars on the layout viewport, the visual viewport
    // needs to update paint properties to account for the correct
    // scrollbounds.
    if (LocalFrameView* frame_view = GetLayoutBox()->GetFrameView()) {
      VisualViewport& visual_viewport =
          GetLayoutBox()->GetFrame()->GetPage()->GetVisualViewport();
      if (this == frame_view->LayoutViewport() &&
          visual_viewport.IsActiveViewport()) {
        visual_viewport.SetNeedsPaintPropertyUpdate();
      }
    }

    UpdateScrollCornerStyle();

    Layer()->UpdateSelfPaintingLayer();

    // Force an update since we know the scrollbars have changed things.
    if (GetLayoutBox()->GetDocument().HasDraggableRegions()) {
      GetLayoutBox()->GetDocument().SetDraggableRegionsDirty(true);
    }

    // Our proprietary overflow: overlay value doesn't trigger a layout.
    if (((horizontal_scrollbar_should_change &&
          GetLayoutBox()->StyleRef().OverflowX() != EOverflow::kOverlay) ||
         (vertical_scrollbar_should_change &&
          GetLayoutBox()->StyleRef().OverflowY() != EOverflow::kOverlay))) {
      if ((vertical_scrollbar_should_change &&
           GetLayoutBox()->IsHorizontalWritingMode()) ||
          (horizontal_scrollbar_should_change &&
           !GetLayoutBox()->IsHorizontalWritingMode())) {
        GetLayoutBox()->SetIntrinsicLogicalWidthsDirty();
      }
      // Just update the rectangles, in case scrollbars were added or
      // removed. The calling code on the layout side has its own scrollbar
      // change detection mechanism.
      UpdateScrollDimensions();
    }
  } else if (!HasScrollbar() && resizer_will_change) {
    Layer()->DirtyStackingContextZOrderLists();
  }

  {
    UpdateScrollbarEnabledState(is_horizontal_scrollbar_frozen,
                                is_vertical_scrollbar_frozen);

    UpdateScrollbarProportions();
  }

  hypothetical_horizontal_scrollbar_thickness_ = 0;
  if (NeedsHypotheticalScrollbarThickness(kHorizontalScrollbar)) {
    hypothetical_horizontal_scrollbar_thickness_ =
        ComputeHypotheticalScrollbarThickness(kHorizontalScrollbar, true);
  }
  hypothetical_vertical_scrollbar_thickness_ = 0;
  if (NeedsHypotheticalScrollbarThickness(kVerticalScrollbar)) {
    hypothetical_vertical_scrollbar_thickness_ =
        ComputeHypotheticalScrollbarThickness(kVerticalScrollbar, true);
  }

  DelayableClampScrollOffsetAfterOverflowChange();

  if (!is_horizontal_scrollbar_frozen || !is_vertical_scrollbar_frozen)
    UpdateScrollableAreaSet();

  PositionOverflowControls();

  if (IsApplyingScrollStart()) {
    ApplyScrollStart();
  }

  UpdateScrollMarkers();
}

Element* PaintLayerScrollableArea::GetElementForScrollStart() const {
  if (!GetLayoutBox()) {
    return nullptr;
  }

  const LayoutBox* box = GetLayoutBox();
  if (auto* element = DynamicTo<Element>(box->GetNode())) {
    return element;
  }

  Node* node = box->GetNode();
  if (!node && box->Parent() && box->Parent()->IsFieldset()) {
    return DynamicTo<Element>(box->Parent()->GetNode());
  }

  if (node && node->IsDocumentNode()) {
    return GetLayoutBox()->GetDocument().documentElement();
  }

  return nullptr;
}

void PaintLayerScrollableArea::SetShouldCheckForPaintInvalidation() {
  LayoutBox& box = *GetLayoutBox();
  // This function may be called during pre-paint, and in such cases we cannot
  // mark the ancestry for paint invalidation checking, since we may already be
  // done with those objects, and never get to visit them again.
  if (GetLayoutBox()->GetDocument().Lifecycle().GetState() ==
      DocumentLifecycle::DocumentLifecycle::kInPrePaint) {
    box.GetMutableForPainting().SetShouldCheckForPaintInvalidation();
  } else {
    box.SetShouldCheckForPaintInvalidation();
  }
}

bool PaintLayerScrollableArea::IsApplyingScrollStart() const {
  if (Element* element = GetElementForScrollStart()) {
    if (element->HasBeenExplicitlyScrolled()) {
      return false;
    }
    if (RuntimeEnabledFeatures::CSSScrollInitialTargetEnabled() &&
        GetScrollInitialTarget()) {
      return true;
    }
  }
  return false;
}

void PaintLayerScrollableArea::StopApplyingScrollStart() {
  if (Element* element = GetElementForScrollStart()) {
    element->SetHasBeenExplicitlyScrolled();
  }
}

void PaintLayerScrollableArea::DelayableClampScrollOffsetAfterOverflowChange() {
  if (HasBeenDisposed())
    return;
  if (DelayScrollOffsetClampScope::ClampingIsDelayed()) {
    DelayScrollOffsetClampScope::SetNeedsClamp(this);
    return;
  }
  ClampScrollOffsetAfterOverflowChangeInternal();
}

void PaintLayerScrollableArea::ClampScrollOffsetAfterOverflowChange() {
  ClampScrollOffsetAfterOverflowChangeInternal();
}

void PaintLayerScrollableArea::ClampScrollOffsetAfterOverflowChangeInternal() {
  if (HasBeenDisposed())
    return;

  // If a vertical scrollbar was removed, the min/max scroll offsets may have
  // changed, so the scroll offsets needs to be clamped.  If the scroll offset
  // did not change, but the scroll origin *did* change, we still need to notify
  // the scrollbars to update their dimensions.

  const Document& document = GetLayoutBox()->GetDocument();
  if (document.IsPrintingOrPaintingPreview()) {
    // Scrollable elements may change size when generating layout for printing,
    // which may require them to change the scroll position in order to keep the
    // same content within view. In vertical-rl writing-mode, even the root
    // frame may be attempted scrolled, because a viewport size change may
    // affect scroll origin. Save all scroll offsets before clamping, so that
    // everything can be restored the way it was after printing.
    if (Node* node = EventTargetNode())
      document.GetFrame()->EnsureSaveScrollOffset(*node);
  }

  UpdateScrollDimensions();
  if (ScrollOriginChanged()) {
    SetScrollOffsetUnconditionally(ClampScrollOffset(GetScrollOffset()));
  } else {
    // Avoid unpinning the associated scroll-marker group's selected marker by
    // indicating that this is a |targeted_scroll| if the group's selected
    // marker is currently pinned.
    ScrollMarkerGroupPseudoElement* group = GetScrollMarkerGroup();
    bool targeted_scroll = group && group->SelectedMarkerIsPinned();
    SetScrollOffset(GetScrollOffset(), mojom::blink::ScrollType::kClamping,
                    cc::ScrollSourceType::kStationaryScroll,
                    mojom::blink::ScrollBehavior::kInstant, targeted_scroll);
  }

  SetNeedsScrollOffsetClamp(false);
  ResetScrollOriginChanged();
  scrollbar_manager_.DestroyDetachedScrollbars();
}

void PaintLayerScrollableArea::DidChangeGlobalRootScroller() {
  // Being the global root scroller will affect clipping size due to browser
  // controls behavior so we need to update compositing based on updated clip
  // geometry.
  Layer()->SetNeedsCompositingInputsUpdate();
  GetLayoutBox()->SetNeedsPaintPropertyUpdate();

  // On Android, where the VisualViewport supplies scrollbars, we need to
  // remove the PLSA's scrollbars if we become the global root scroller.
  // In general, this would be problematic as that can cause layout but this
  // should only ever apply with overlay scrollbars.
  if (GetLayoutBox()->GetFrame()->GetSettings() &&
      GetLayoutBox()->GetFrame()->GetSettings()->GetViewportEnabled()) {
    bool needs_horizontal_scrollbar;
    bool needs_vertical_scrollbar;
    ComputeScrollbarExistence(needs_horizontal_scrollbar,
                              needs_vertical_scrollbar);
    SetHasHorizontalScrollbar(needs_horizontal_scrollbar);
    SetHasVerticalScrollbar(needs_vertical_scrollbar);
    UpdateScrollOrigin();
  }

  // Recalculate the snap container data since the scrolling behaviour for this
  // layout box changed (i.e. it either became the layout viewport or it
  // is no longer the layout viewport).
  if (!GetLayoutBox()->NeedsLayout()) {
    EnqueueForSnapUpdateIfNeeded();
  }
}

bool PaintLayerScrollableArea::ShouldPerformScrollAnchoring() const {
  return scroll_anchor_.HasScroller() && GetLayoutBox() &&
         GetLayoutBox()->StyleRef().OverflowAnchor() !=
             EOverflowAnchor::kNone &&
         !GetLayoutBox()->GetDocument().FinishingOrIsPrinting();
}

bool PaintLayerScrollableArea::RestoreScrollAnchor(
    const SerializedAnchor& serialized_anchor) {
  return ShouldPerformScrollAnchoring() &&
         scroll_anchor_.RestoreAnchor(serialized_anchor);
}

gfx::QuadF PaintLayerScrollableArea::LocalToVisibleContentQuad(
    const gfx::QuadF& quad,
    const LayoutObject* local_object,
    MapCoordinatesFlags flags) const {
  LayoutBox* box = GetLayoutBox();
  if (!box)
    return quad;
  DCHECK(local_object);
  return local_object->LocalToAncestorQuad(quad, box, flags);
}

scoped_refptr<base::SingleThreadTaskRunner>
PaintLayerScrollableArea::GetTimerTaskRunner() const {
  return GetLayoutBox()->GetFrame()->GetTaskRunner(TaskType::kInternalDefault);
}

mojom::blink::ScrollBehavior PaintLayerScrollableArea::ScrollBehaviorStyle()
    const {
  return GetLayoutBox()->StyleRef().GetScrollBehavior();
}

mojom::blink::ColorScheme PaintLayerScrollableArea::UsedColorSchemeScrollbars()
    const {
  const auto* layout_box = GetLayoutBox();
  CHECK(layout_box);

  // Use dark color scheme for root non-overlay scrollbars if all of the
  // following conditions are met:
  //   - color scheme flags are normal (including cases when flags are not
  //     specified),
  //   - the preferred color scheme is dark (OS-based),
  //   - the browser preferred color scheme is dark (based on the lightness of
  //     the toolbar's color).
  if (IsGlobalRootNonOverlayScroller() &&
      layout_box->StyleRef().ColorSchemeFlagsIsNormal()) {
    const auto& document = layout_box->GetDocument();
    if (document.GetPreferredColorScheme() ==
            mojom::blink::PreferredColorScheme::kDark &&
        document.GetSettings()->GetPreferredRootScrollbarColorScheme() ==
            mojom::blink::PreferredColorScheme::kDark) {
      UseCounter::Count(GetLayoutBox()->GetDocument(),
                        WebFeature::kUsedColorSchemeRootScrollbarsDark);
      return mojom::blink::ColorScheme::kDark;
    }
  }

  return GetLayoutBox()->StyleRef().UsedColorScheme();
}

bool PaintLayerScrollableArea::UsedColorSchemeScrollbarsChanged(
    const ComputedStyle* old_style) const {
  if (!old_style) {
    return false;
  }

  if (old_style->UsedColorScheme() !=
      GetLayoutBox()->StyleRef().UsedColorScheme()) {
    return true;
  }

  // Root scrollbars will be invalidated on preferred color scheme change
  // so here we only check for the changes in color scheme flags.
  if (IsGlobalRootNonOverlayScroller() &&
      old_style->ColorSchemeFlagsIsNormal() !=
          GetLayoutBox()->StyleRef().ColorSchemeFlagsIsNormal()) {
    return true;
  }

  return false;
}

bool PaintLayerScrollableArea::IsGlobalRootNonOverlayScroller() const {
  return GetLayoutBox()->IsGlobalRootScroller() &&
         !GetPageScrollbarTheme().UsesOverlayScrollbars();
}

bool PaintLayerScrollableArea::HasHorizontalOverflow() const {
  // TODO(szager): Make the algorithm for adding/subtracting overflow:auto
  // scrollbars memoryless (crbug.com/625300).  This client_width hack will
  // prevent the spurious horizontal scrollbar, but it can cause a converse
  // problem: it can leave a sliver of horizontal overflow hidden behind the
  // vertical scrollbar without creating a horizontal scrollbar.  This
  // converse problem seems to happen much less frequently in practice, so we
  // bias the logic towards preventing unwanted horizontal scrollbars, which
  // are more common and annoying.
  LayoutUnit client_width = LayoutContentRect(kIncludeScrollbars).Width() -
                            VerticalScrollbarWidth(kIgnoreOverlayScrollbarSize);
  if (NeedsRelayout() && !HadVerticalScrollbarBeforeRelayout())
    client_width += VerticalScrollbarWidth();
  return ScrollWidth().Round() > client_width.Round();
}

bool PaintLayerScrollableArea::HasVerticalOverflow() const {
  LayoutUnit client_height =
      LayoutContentRect(kIncludeScrollbars).Height() -
      HorizontalScrollbarHeight(kIgnoreOverlayScrollbarSize);
  return ScrollHeight().Round() > client_height.Round();
}

bool PaintLayerScrollableArea::CanPropagateScroll() const {
  auto* box = GetLayoutBox();
  if (!box || !box->IsScrollContainer() ||
      (!RuntimeEnabledFeatures::ScrollVisibilityHiddenScrollersEnabled() &&
       box->StyleRef().Visibility() != EVisibility::kVisible)) {
    return true;
  }
  if ((box->StyleRef().OverscrollBehaviorX() != EOverscrollBehavior::kAuto &&
       box->StyleRef().OverscrollBehaviorX() != EOverscrollBehavior::kChain) ||
      (box->StyleRef().OverscrollBehaviorY() != EOverscrollBehavior::kAuto &&
       box->StyleRef().OverscrollBehaviorY() != EOverscrollBehavior::kChain)) {
    return false;
  }
  return true;
}

// This function returns true if the given box requires overflow scrollbars (as
// opposed to the viewport scrollbars managed by VisualViewport).
static bool CanHaveOverflowScrollbars(const LayoutBox& box) {
  return box.GetDocument().ViewportDefiningElement() != box.GetNode();
}

void PaintLayerScrollableArea::UpdateAfterStyleChange(
    const ComputedStyle* old_style) {
  // Don't do this on first style recalc, before layout has ever happened.
  if (!overflow_rect_.size.IsZero())
    UpdateScrollableAreaSet();

  UpdateResizerStyle(old_style);

  // The scrollbar overlay color theme depends on styles such as the background
  // color and the used color scheme.
  RecalculateOverlayScrollbarColorScheme();

  if (NeedsScrollbarReconstruction()) {
    RemoveScrollbarsForReconstruction();
    return;
  }

  bool needs_horizontal_scrollbar;
  bool needs_vertical_scrollbar;
  ComputeScrollbarExistence(needs_horizontal_scrollbar,
                            needs_vertical_scrollbar, kOverflowIndependent);

  // Avoid some unnecessary computation if there were and will be no scrollbars.
  if (!HasScrollbar() && !needs_horizontal_scrollbar &&
      !needs_vertical_scrollbar)
    return;

  SetHasHorizontalScrollbar(needs_horizontal_scrollbar);
  SetHasVerticalScrollbar(needs_vertical_scrollbar);

  if (HorizontalScrollbar())
    HorizontalScrollbar()->StyleChanged();
  if (VerticalScrollbar())
    VerticalScrollbar()->StyleChanged();

  UpdateScrollCornerStyle();

  if (!old_style || UsedColorSchemeScrollbarsChanged(old_style) ||
      old_style->ScrollbarThumbColorResolved() !=
          GetLayoutBox()->StyleRef().ScrollbarThumbColorResolved() ||
      old_style->ScrollbarTrackColorResolved() !=
          GetLayoutBox()->StyleRef().ScrollbarTrackColorResolved() ||
      old_style->UsedPointerEvents() !=
          GetLayoutBox()->StyleRef().UsedPointerEvents()) {
    SetScrollControlsNeedFullPaintInvalidation();
  }
}

void PaintLayerScrollableArea::UpdateAfterOverflowRecalc() {
  UpdateScrollDimensions();
  UpdateScrollbarProportions();
  UpdateScrollbarEnabledState();

  bool needs_horizontal_scrollbar;
  bool needs_vertical_scrollbar;
  ComputeScrollbarExistence(needs_horizontal_scrollbar,
                            needs_vertical_scrollbar);

  bool horizontal_scrollbar_should_change =
      needs_horizontal_scrollbar != HasHorizontalScrollbar();
  bool vertical_scrollbar_should_change =
      needs_vertical_scrollbar != HasVerticalScrollbar();

  if ((GetLayoutBox()->HasAutoHorizontalScrollbar() &&
       horizontal_scrollbar_should_change) ||
      (GetLayoutBox()->HasAutoVerticalScrollbar() &&
       vertical_scrollbar_should_change)) {
    GetLayoutBox()->SetNeedsLayoutAndFullPaintInvalidation(
        layout_invalidation_reason::kUnknown);
  }

  ClampScrollOffsetAfterOverflowChange();
  UpdateScrollableAreaSet();
}

gfx::Rect PaintLayerScrollableArea::RectForHorizontalScrollbar() const {
  if (!HasHorizontalScrollbar())
    return gfx::Rect();

  const gfx::Rect& scroll_corner = ScrollCornerRect();
  const gfx::Size border_box_size = PixelSnappedBorderBoxSize();
  const PhysicalBoxStrut border = GetLayoutBox()->BorderOutsets();

  int left = border.left.ToInt();
  if (GetLayoutBox()->ShouldPlaceBlockDirectionScrollbarOnLogicalLeft()) {
    left += HasVerticalScrollbar()
                ? VerticalScrollbar()->ScrollbarThickness()
                : ResizerCornerRect(kResizerForPointer).width();
  }

  return gfx::Rect(left,
                   border_box_size.height() - border.bottom.ToInt() -
                       HorizontalScrollbar()->ScrollbarThickness(),
                   border_box_size.width() - border.HorizontalSum().ToInt() -
                       scroll_corner.width(),
                   HorizontalScrollbar()->ScrollbarThickness());
}

gfx::Rect PaintLayerScrollableArea::RectForVerticalScrollbar() const {
  if (!HasVerticalScrollbar())
    return gfx::Rect();

  const gfx::Rect& scroll_corner = ScrollCornerRect();
  const gfx::Size border_box_size = PixelSnappedBorderBoxSize();
  const PhysicalBoxStrut border = GetLayoutBox()->BorderOutsets();

  const int left =
      GetLayoutBox()->ShouldPlaceBlockDirectionScrollbarOnLogicalLeft()
          ? border.left.ToInt()
          : (border_box_size.width() - border.right.ToInt() -
             VerticalScrollbar()->ScrollbarThickness());

  return gfx::Rect(left, border.top.ToInt(),
                   VerticalScrollbar()->ScrollbarThickness(),
                   border_box_size.height() - border.VerticalSum().ToInt() -
                       scroll_corner.height());
}

gfx::Vector2d PaintLayerScrollableArea::ScrollbarOffset(
    const Scrollbar& scrollbar) const {
  if (&scrollbar == VerticalScrollbar()) {
    const gfx::Rect rect = RectForVerticalScrollbar();
    return {rect.x(), rect.y()};
  }

  if (&scrollbar == HorizontalScrollbar()) {
    const gfx::Rect rect = RectForHorizontalScrollbar();
    return gfx::Vector2d(rect.x(), rect.y());
  }

  NOTREACHED();
}

static inline const LayoutObject& ScrollbarStyleSource(
    const LayoutBox& layout_box) {
  if (IsA<LayoutView>(layout_box)) {
    Document& doc = layout_box.GetDocument();

    // If the layout box uses standard scrollbar styles use it as the style
    // source.
    if (layout_box.StyleRef().UsesStandardScrollbarStyle()) {
      return layout_box;
    }

    // Legacy custom scrollbar styles on the document element or the <body> may
    // apply to the viewport scrollbars. We don't propagate these styles to
    // LayoutView in StyleResolver like we do for the standard CSS scrollbar
    // styles because some conditions can only be checked here.
    if (Settings* settings = doc.GetSettings()) {
      LocalFrame* frame = layout_box.GetFrame();
      DCHECK(frame);
      DCHECK(frame->GetPage());

      VisualViewport& viewport = frame->GetPage()->GetVisualViewport();
      if (!settings->GetAllowCustomScrollbarInMainFrame() &&
          frame->IsMainFrame() && viewport.IsActiveViewport()) {
        return layout_box;
      }
    }

    // Try the <body> element as a scrollbar source, but only if the body
    // can scroll.
    Element* body = doc.body();
    if (body && body->GetLayoutObject() && body->GetLayoutObject()->IsBox() &&
        body->GetLayoutObject()->StyleRef().HasCustomScrollbarStyle(body)) {
      return *body->GetLayoutObject();
    }

    // If the <body> didn't have a custom style, then the root element might.
    Element* doc_element = doc.documentElement();
    if (doc_element && doc_element->GetLayoutObject() &&
        doc_element->GetLayoutObject()->StyleRef().HasCustomScrollbarStyle(
            doc_element) &&
        !layout_box.StyleRef().UsesStandardScrollbarStyle()) {
      return *doc_element->GetLayoutObject();
    }
  } else if (!layout_box.GetNode() && layout_box.Parent()) {
    return *layout_box.Parent();
  }

  return layout_box;
}

int PaintLayerScrollableArea::HypotheticalScrollbarThickness(
    ScrollbarOrientation orientation,
    bool should_include_overlay_thickness) const {
  DCHECK(NeedsHypotheticalScrollbarThickness(orientation));
  // The cached values are updated after layout, use them if we're layout clean.
  if (should_include_overlay_thickness &&
      GetLayoutBox()->GetDocument().Lifecycle().GetState() >=
          DocumentLifecycle::kLayoutClean) {
    return orientation == kHorizontalScrollbar
               ? hypothetical_horizontal_scrollbar_thickness_
               : hypothetical_vertical_scrollbar_thickness_;
  }
  return ComputeHypotheticalScrollbarThickness(
      orientation, should_include_overlay_thickness);
}

// Hypothetical scrollbar thickness is computed and cached during layout, but
// only as needed to avoid a performance penalty. It is needed for every
// LayoutView, to support frame view auto-sizing; and it's needed whenever CSS
// scrollbar-gutter requires it.
bool PaintLayerScrollableArea::NeedsHypotheticalScrollbarThickness(
    ScrollbarOrientation orientation) const {
  return GetLayoutBox()->IsLayoutView() ||
         GetLayoutBox()->HasScrollbarGutters(orientation);
}

int PaintLayerScrollableArea::ComputeHypotheticalScrollbarThickness(
    ScrollbarOrientation orientation,
    bool should_include_overlay_thickness) const {
  Scrollbar* scrollbar = orientation == kHorizontalScrollbar
                             ? HorizontalScrollbar()
                             : VerticalScrollbar();
  if (scrollbar)
    return scrollbar->ScrollbarThickness();

  const LayoutObject& style_source = ScrollbarStyleSource(*GetLayoutBox());
  if (style_source.StyleRef().HasCustomScrollbarStyle(
          GetElementForScrollStart())) {
    return CustomScrollbar::HypotheticalScrollbarThickness(this, orientation,
                                                           &style_source);
  }

  ScrollbarTheme& theme = GetPageScrollbarTheme();
  if (theme.UsesOverlayScrollbars() && !should_include_overlay_thickness)
    return 0;
  return theme.ScrollbarThickness(ScaleFromDIP(),
                                  style_source.StyleRef().UsedScrollbarWidth());
}

bool PaintLayerScrollableArea::NeedsScrollbarReconstruction() const {
  if (!HasScrollbar())
    return false;

  const LayoutObject& style_source = ScrollbarStyleSource(*GetLayoutBox());
  bool needs_custom =
      style_source.IsBox() && style_source.StyleRef().HasCustomScrollbarStyle(
                                  GetElementForScrollStart());

  Scrollbar* scrollbars[] = {HorizontalScrollbar(), VerticalScrollbar()};

  for (Scrollbar* scrollbar : scrollbars) {
    if (!scrollbar)
      continue;

    // We have a native scrollbar that should be custom, or vice versa.
    if (scrollbar->IsCustomScrollbar() != needs_custom)
      return true;

    // We have a scrollbar with a stale style source.
    if (scrollbar->StyleSource() != style_source) {
      return true;
    }

    if (needs_custom) {
      // Should use custom scrollbar and nothing should change.
      continue;
    }

    // Check if native scrollbar should change.
    Page* page = GetLayoutBox()->GetFrame()->LocalFrameRoot().GetPage();
    DCHECK(page);
    ScrollbarTheme* current_theme = &page->GetScrollbarTheme();

    if (current_theme != &scrollbar->GetTheme())
      return true;

    EScrollbarWidth current_width = scrollbar->CSSScrollbarWidth();
    if (current_width != style_source.StyleRef().UsedScrollbarWidth()) {
      return true;
    }
  }
  return false;
}

gfx::Size PaintLayerScrollableArea::ComputeScrollbarWidthsForViewportUnits(
    StyleBasedScrollbarData scrollbar_properties) const {
  DCHECK(!GetLayoutBox()->IsFieldset()) << "root element can't be a fieldset";
  DCHECK(!GetLayoutBox()->IsFrameSet()) << "root element can't be a frameset";
  DCHECK(GetLayoutBox()->GetFrame()->GetSettings());
  if (VisualViewportSuppliesScrollbars() ||
      GetLayoutBox()->GetFrame()->GetSettings()->GetHideScrollbars() ||
      GetPageScrollbarTheme().UsesOverlayScrollbars() ||
      scrollbar_properties.width == EScrollbarWidth::kNone) {
    return gfx::Size();
  }

  auto* layout_view = To<LayoutView>(GetLayoutBox());
  mojom::blink::ScrollbarMode h_mode = mojom::blink::ScrollbarMode::kAuto;
  mojom::blink::ScrollbarMode v_mode = mojom::blink::ScrollbarMode::kAuto;
  layout_view->CalculateScrollbarModes(h_mode, v_mode,
                                       scrollbar_properties.overflow_x,
                                       scrollbar_properties.overflow_y);

  const Page* page = GetDocument()->GetFrame()->GetPage();
  const ScrollbarTheme& theme = page->GetScrollbarTheme();
  const int scrollbar_thickness =
      theme.ScrollbarThickness(1.f, scrollbar_properties.width);
  gfx::Size scrollbar_thicknesses;
  if (h_mode == mojom::blink::ScrollbarMode::kAlwaysOn) {
    scrollbar_thicknesses.set_height(scrollbar_thickness);
  }
  if (v_mode == mojom::blink::ScrollbarMode::kAlwaysOn) {
    scrollbar_thicknesses.set_width(scrollbar_thickness);
  }
  if (scrollbar_properties.gutter & kScrollbarGutterBothEdges) {
    IsVerticalWritingMode(scrollbar_properties.writing_mode)
        ? scrollbar_thicknesses.set_height(scrollbar_thickness * 2)
        : scrollbar_thicknesses.set_width(scrollbar_thickness * 2);
  } else if (scrollbar_properties.gutter & kScrollbarGutterStable) {
    IsVerticalWritingMode(scrollbar_properties.writing_mode)
        ? scrollbar_thicknesses.set_height(scrollbar_thickness)
        : scrollbar_thicknesses.set_width(scrollbar_thickness);
  }
  return scrollbar_thicknesses;
}

void PaintLayerScrollableArea::ComputeScrollbarExistence(
    bool& needs_horizontal_scrollbar,
    bool& needs_vertical_scrollbar,
    ComputeScrollbarExistenceOption option) const {
  // Scrollbars may be hidden or provided by visual viewport or frame instead.
  DCHECK(GetLayoutBox()->GetFrame()->GetSettings());
  if (VisualViewportSuppliesScrollbars() ||
      !CanHaveOverflowScrollbars(*GetLayoutBox()) ||
      GetLayoutBox()->GetFrame()->GetSettings()->GetHideScrollbars() ||
      GetLayoutBox()->IsFieldset() || GetLayoutBox()->IsFrameSet() ||
      GetLayoutBox()->StyleRef().UsedScrollbarWidth() ==
          EScrollbarWidth::kNone) {
    needs_horizontal_scrollbar = false;
    needs_vertical_scrollbar = false;
    return;
  }

  mojom::blink::ScrollbarMode h_mode = mojom::blink::ScrollbarMode::kAuto;
  mojom::blink::ScrollbarMode v_mode = mojom::blink::ScrollbarMode::kAuto;

  // First, determine what behavior the scrollbars say they should have.
  {
    if (auto* layout_view = DynamicTo<LayoutView>(GetLayoutBox())) {
      // LayoutView is special as there's various quirks and settings that
      // style doesn't account for.
      layout_view->CalculateScrollbarModes(h_mode, v_mode);
    } else {
      auto overflow_x = GetLayoutBox()->StyleRef().OverflowX();
      if (overflow_x == EOverflow::kScroll) {
        h_mode = mojom::blink::ScrollbarMode::kAlwaysOn;
      } else if (overflow_x == EOverflow::kHidden ||
                 overflow_x == EOverflow::kClip ||
                 overflow_x == EOverflow::kVisible) {
        h_mode = mojom::blink::ScrollbarMode::kAlwaysOff;
      }

      auto overflow_y = GetLayoutBox()->StyleRef().OverflowY();
      if (overflow_y == EOverflow::kScroll) {
        v_mode = mojom::blink::ScrollbarMode::kAlwaysOn;
      } else if (overflow_y == EOverflow::kHidden ||
                 overflow_y == EOverflow::kClip ||
                 overflow_y == EOverflow::kVisible) {
        v_mode = mojom::blink::ScrollbarMode::kAlwaysOff;
      }
    }

    // Since overlay scrollbars (the fade-in/out kind, not overflow: overlay)
    // only appear when scrolling, we don't create them if there isn't overflow
    // to scroll. Thus, overlay scrollbars can't be "always on". i.e.
    // |overlay:scroll| behaves like |overlay:auto|.
    bool has_custom_scrollbar_style =
        ScrollbarStyleSource(*GetLayoutBox())
            .StyleRef()
            .HasCustomScrollbarStyle(GetElementForScrollStart());
    bool will_be_overlay = GetPageScrollbarTheme().UsesOverlayScrollbars() &&
                           !has_custom_scrollbar_style;
    if (will_be_overlay) {
      if (ShouldSupplyScrollbarsForVisualViewport(kHorizontalScrollbar)) {
        if (h_mode != mojom::blink::ScrollbarMode::kAlwaysOff) {
          h_mode = mojom::blink::ScrollbarMode::kAlwaysOn;
        }
      } else {
        if (h_mode == mojom::blink::ScrollbarMode::kAlwaysOn) {
          h_mode = mojom::blink::ScrollbarMode::kAuto;
        }
      }
      if (ShouldSupplyScrollbarsForVisualViewport(kVerticalScrollbar)) {
        if (v_mode != mojom::blink::ScrollbarMode::kAlwaysOff) {
          v_mode = mojom::blink::ScrollbarMode::kAlwaysOn;
        }
      } else {
        if (v_mode == mojom::blink::ScrollbarMode::kAlwaysOn) {
          v_mode = mojom::blink::ScrollbarMode::kAuto;
        }
      }
    }
  }

  // By default, don't make any changes.
  needs_horizontal_scrollbar = HasHorizontalScrollbar();
  needs_vertical_scrollbar = HasVerticalScrollbar();

  // If the behavior doesn't depend on overflow or any other information, we
  // can set it now.
  {
    if (h_mode == mojom::blink::ScrollbarMode::kAlwaysOn)
      needs_horizontal_scrollbar = true;
    else if (h_mode == mojom::blink::ScrollbarMode::kAlwaysOff)
      needs_horizontal_scrollbar = false;

    if (v_mode == mojom::blink::ScrollbarMode::kAlwaysOn)
      needs_vertical_scrollbar = true;
    else if (v_mode == mojom::blink::ScrollbarMode::kAlwaysOff)
      needs_vertical_scrollbar = false;
  }

  // If this is being performed before layout, we want to only update scrollbar
  // existence if its based on purely style based reasons.
  if (option == kOverflowIndependent) {
    return;
  }

  // If we have clean layout, we can make a decision on any scrollbars that
  // depend on overflow.
  {
    if (h_mode == mojom::blink::ScrollbarMode::kAuto) {
      // Don't add auto scrollbars if the box contents aren't visible.
      needs_horizontal_scrollbar =
          HasHorizontalOverflow() &&
          VisibleContentRect(kIncludeScrollbars).height();
    }
    if (v_mode == mojom::blink::ScrollbarMode::kAuto) {
      needs_vertical_scrollbar = HasVerticalOverflow() &&
                                 VisibleContentRect(kIncludeScrollbars).width();
    }
  }
}

bool PaintLayerScrollableArea::TryRemovingAutoScrollbars(
    const bool& needs_horizontal_scrollbar,
    const bool& needs_vertical_scrollbar) {
  if (!needs_horizontal_scrollbar && !needs_vertical_scrollbar)
    return false;

  if (ShouldSupplyScrollbarsForVisualViewport(kHorizontalScrollbar) ||
      ShouldSupplyScrollbarsForVisualViewport(kVerticalScrollbar)) {
    return false;
  }

  if (auto* layout_view = DynamicTo<LayoutView>(GetLayoutBox())) {
    mojom::blink::ScrollbarMode h_mode;
    mojom::blink::ScrollbarMode v_mode;
    layout_view->CalculateScrollbarModes(h_mode, v_mode);
    if (h_mode != mojom::blink::ScrollbarMode::kAuto ||
        v_mode != mojom::blink::ScrollbarMode::kAuto)
      return false;

    gfx::Size visible_size_with_scrollbars =
        VisibleContentRect(kIncludeScrollbars).size();
    if (ScrollWidth() <= visible_size_with_scrollbars.width() &&
        ScrollHeight() <= visible_size_with_scrollbars.height()) {
      return true;
    }
  } else {
    if (!GetLayoutBox()->HasAutoVerticalScrollbar() ||
        !GetLayoutBox()->HasAutoHorizontalScrollbar())
      return false;

    PhysicalSize client_size_with_scrollbars =
        LayoutContentRect(kIncludeScrollbars).size;
    if (ScrollWidth() <= client_size_with_scrollbars.width &&
        ScrollHeight() <= client_size_with_scrollbars.height) {
      return true;
    }
  }

  return false;
}

void PaintLayerScrollableArea::RemoveScrollbarsForReconstruction() {
  if (!HasHorizontalScrollbar() && !HasVerticalScrollbar())
    return;
  if (HasHorizontalScrollbar()) {
    SetScrollbarNeedsPaintInvalidation(kHorizontalScrollbar);
    scrollbar_manager_.SetHasHorizontalScrollbar(false);
  }
  if (HasVerticalScrollbar()) {
    SetScrollbarNeedsPaintInvalidation(kVerticalScrollbar);
    scrollbar_manager_.SetHasVerticalScrollbar(false);
  }
  UpdateScrollCornerStyle();

  // Force an update since we know the scrollbars have changed things.
  if (GetLayoutBox()->GetDocument().HasDraggableRegions()) {
    GetLayoutBox()->GetDocument().SetDraggableRegionsDirty(true);
  }
}

void PaintLayerScrollableArea::DidUpdateCullRect() {
  last_cull_rect_update_scroll_position_ = ScrollPosition();

  if (RuntimeEnabledFeatures::ScrollingContentsCullRectOnScrollNodeEnabled()) {
    auto& fragment = GetLayoutBox()->GetMutableForPainting().FirstFragment();
    if (auto* properties = fragment.PaintProperties()) {
      if (auto* scroll_node = properties->MutableScroll()) {
        scroll_node->SetScrollingContentsCullRect(
            fragment.GetContentsCullRect().Rect());
        if (auto* compositor =
                GetLayoutBox()->GetFrameView()->GetPaintArtifactCompositor()) {
          if (compositor->DirectlyUpdateScrollingContentsCullRect(
                  *scroll_node)) {
            scroll_node->CompositorSimpleValuesUpdated();
          } else {
            compositor->SetNeedsUpdate();
          }
        }
      }
    }
  }
}

CompositorElementId PaintLayerScrollableArea::GetScrollCornerElementId() const {
  CompositorElementId scrollable_element_id = GetScrollElementId();
  DCHECK(scrollable_element_id);
  return CompositorElementIdWithNamespace(
      scrollable_element_id, CompositorElementIdNamespace::kScrollCorner);
}

void PaintLayerScrollableArea::SetHasHorizontalScrollbar(bool has_scrollbar) {
  if (IsHorizontalScrollbarFrozen())
    return;

  if (has_scrollbar == HasHorizontalScrollbar())
    return;

  SetScrollbarNeedsPaintInvalidation(kHorizontalScrollbar);

  scrollbar_manager_.SetHasHorizontalScrollbar(has_scrollbar);

  // Destroying or creating one bar can cause our scrollbar corner to come and
  // go. We need to update the opposite scrollbar's style.
  if (HasHorizontalScrollbar())
    HorizontalScrollbar()->StyleChanged();
  if (HasVerticalScrollbar())
    VerticalScrollbar()->StyleChanged();

  SetScrollCornerNeedsPaintInvalidation();

  // Force an update since we know the scrollbars have changed things.
  if (GetLayoutBox()->GetDocument().HasDraggableRegions()) {
    GetLayoutBox()->GetDocument().SetDraggableRegionsDirty(true);
  }
}

void PaintLayerScrollableArea::SetHasVerticalScrollbar(bool has_scrollbar) {
  if (IsVerticalScrollbarFrozen())
    return;

  if (GetLayoutBox()->GetDocument().IsVerticalScrollEnforced()) {
    // When the policy is enforced the contents of document cannot be scrolled.
    // This would make rendering a scrollbar look strange
    // (https://crbug.com/898151).
    return;
  }

  if (has_scrollbar == HasVerticalScrollbar())
    return;

  SetScrollbarNeedsPaintInvalidation(kVerticalScrollbar);

  scrollbar_manager_.SetHasVerticalScrollbar(has_scrollbar);

  // Destroying or creating one bar can cause our scrollbar corner to come and
  // go. We need to update the opposite scrollbar's style.
  if (HasHorizontalScrollbar())
    HorizontalScrollbar()->StyleChanged();
  if (HasVerticalScrollbar())
    VerticalScrollbar()->StyleChanged();

  SetScrollCornerNeedsPaintInvalidation();

  // Force an update since we know the scrollbars have changed things.
  if (GetLayoutBox()->GetDocument().HasDraggableRegions()) {
    GetLayoutBox()->GetDocument().SetDraggableRegionsDirty(true);
  }
}

int PaintLayerScrollableArea::VerticalScrollbarWidth(
    OverlayScrollbarClipBehavior overlay_scrollbar_clip_behavior) const {
  if (!HasVerticalScrollbar())
    return 0;
  if (overlay_scrollbar_clip_behavior == kIgnoreOverlayScrollbarSize &&
      GetLayoutBox()->StyleRef().OverflowY() == EOverflow::kOverlay) {
    return 0;
  }
  if ((overlay_scrollbar_clip_behavior == kIgnoreOverlayScrollbarSize ||
       !VerticalScrollbar()->ShouldParticipateInHitTesting()) &&
      VerticalScrollbar()->IsOverlayScrollbar()) {
    return 0;
  }
  return VerticalScrollbar()->ScrollbarThickness();
}

int PaintLayerScrollableArea::HorizontalScrollbarHeight(
    OverlayScrollbarClipBehavior overlay_scrollbar_clip_behavior) const {
  if (!HasHorizontalScrollbar())
    return 0;
  if (overlay_scrollbar_clip_behavior == kIgnoreOverlayScrollbarSize &&
      GetLayoutBox()->StyleRef().OverflowX() == EOverflow::kOverlay) {
    return 0;
  }
  if ((overlay_scrollbar_clip_behavior == kIgnoreOverlayScrollbarSize ||
       !HorizontalScrollbar()->ShouldParticipateInHitTesting()) &&
      HorizontalScrollbar()->IsOverlayScrollbar()) {
    return 0;
  }
  return HorizontalScrollbar()->ScrollbarThickness();
}

const cc::SnapContainerData* PaintLayerScrollableArea::GetSnapContainerData()
    const {
  return RareData() && RareData()->snap_container_data_
             ? &RareData()->snap_container_data_.value()
             : nullptr;
}

void PaintLayerScrollableArea::SetSnapContainerData(
    std::optional<cc::SnapContainerData> data) {
  EnsureRareData().snap_container_data_ = std::move(data);
}

bool PaintLayerScrollableArea::SetTargetSnapAreaElementIds(
    cc::TargetSnapAreaElementIds snap_target_ids) {
  if (!RareData() || !RareData()->snap_container_data_)
    return false;
  if (RareData()->snap_container_data_.value().SetTargetSnapAreaElementIds(
          snap_target_ids)) {
    GetLayoutBox()->SetNeedsPaintPropertyUpdate();
    return true;
  }
  return false;
}

void PaintLayerScrollableArea::UpdateFocusDataForSnapAreas() {
  LayoutBox* layout_box = GetLayoutBox();
  if (!layout_box) {
    return;
  }
  if (!RareData() || !RareData()->snap_container_data_) {
    return;
  }
  std::optional<cc::SnapContainerData>& container_data =
      RareData()->snap_container_data_;
  std::map<cc::ElementId, size_t> id_to_index;
  for (size_t i = 0; i < container_data->size(); i++) {
    id_to_index.emplace(container_data->at(i).element_id, i);
  }

  for (auto& fragment : layout_box->PhysicalFragments()) {
    for (const auto& item : fragment.SnapAreas()) {
      if (auto* element = item.GetElementIfConsumed()) {
        cc::ElementId element_id =
            CompositorElementIdFromDOMNodeId(element->GetDomNodeId());
        container_data->UpdateSnapAreaFocus(id_to_index.at(element_id),
                                            element->HasFocusWithin());
      }
    }
  }
}

std::optional<cc::TargetSnapAreaElementIds>
PaintLayerScrollableArea::GetScrollsnapchangingTargetIds() const {
  return RareData() ? RareData()->scrollsnapchanging_target_ids_ : std::nullopt;
}

const cc::SnapSelectionStrategy* PaintLayerScrollableArea::GetImplSnapStrategy()
    const {
  return RareData() ? RareData()->impl_snap_strategy_.get() : nullptr;
}

void PaintLayerScrollableArea::SetImplSnapStrategy(
    std::unique_ptr<cc::SnapSelectionStrategy> strategy) {
  EnsureRareData().impl_snap_strategy_ = std::move(strategy);
}

std::optional<cc::SnapPositionData> PaintLayerScrollableArea::GetSnapPosition(
    const cc::SnapSelectionStrategy& strategy) const {
  if (!RareData() || !RareData()->snap_container_data_)
    return std::nullopt;

  const cc::SnapContainerData& data = RareData()->snap_container_data_.value();
  if (!data.size())
    return std::nullopt;

  cc::SnapPositionData snap = data.FindSnapPosition(strategy);
  return std::make_optional(snap);
}

std::optional<gfx::PointF>
PaintLayerScrollableArea::GetSnapPositionAndSetTarget(
    const cc::SnapSelectionStrategy& strategy) {
  std::optional<cc::SnapPositionData> snap = GetSnapPosition(strategy);
  if (!snap.has_value()) {
    return std::nullopt;
  }

  // Update the target element ids whether we found a snap position or not -
  // as we may have to clear them if we are no longer snapped.
  cc::SnapContainerData& data = RareData()->snap_container_data_.value();
  if (data.SetTargetSnapAreaElementIds(snap->target_element_ids)) {
    GetLayoutBox()->SetNeedsPaintPropertyUpdate();
  }

  if (snap->type == cc::SnapPositionData::Type::kNone) {
    return std::nullopt;
  }

  return std::make_optional<gfx::PointF>(snap->position);
}

bool PaintLayerScrollableArea::HasOverflowControls() const {
  // We do not need to check for ScrollCorner because it only exists iff there
  // are scrollbars, see: |ScrollCornerRect| and |UpdateScrollCornerStyle|.
  DCHECK(!ScrollCorner() || HasScrollbar());
  return HasScrollbar() || GetLayoutBox()->CanResize();
}

bool PaintLayerScrollableArea::HasOverlayOverflowControls() const {
  if (HasOverlayScrollbars())
    return true;
  if (!HasScrollbar() && GetLayoutBox()->CanResize())
    return true;
  if (GetLayoutBox()->StyleRef().OverflowX() == EOverflow::kOverlay ||
      GetLayoutBox()->StyleRef().OverflowY() == EOverflow::kOverlay)
    return true;
  return false;
}

bool PaintLayerScrollableArea::NeedsScrollCorner() const {
  // This is one of the differences between platform overlay scrollbars and
  // overflow:overlay scrollbars: the former don't need scroll corner, while
  // the latter do. HasOverlayScrollbars doesn't include overflow:overlay.
  return HasScrollbar() && !HasOverlayScrollbars();
}

bool PaintLayerScrollableArea::ShouldOverflowControlsPaintAsOverlay() const {
  if (HasOverlayOverflowControls())
    return true;

  // Frame and global root scroller (which can be a non-frame) scrollbars and
  // corner also paint as overlay so that they appear on top of all content
  // within their viewport. This is important for global root scrollers since
  // these scrollbars' transform state is
  // VisualViewport::TransformNodeForViewportScrollbars().
  return layer_->IsRootLayer() ||
         (GetLayoutBox() && GetLayoutBox()->IsGlobalRootScroller());
}

void PaintLayerScrollableArea::PositionOverflowControls() {
  if (!HasOverflowControls())
    return;

  if (Scrollbar* vertical_scrollbar = VerticalScrollbar()) {
    vertical_scrollbar->SetFrameRect(RectForVerticalScrollbar());
    if (auto* custom_scrollbar = DynamicTo<CustomScrollbar>(vertical_scrollbar))
      custom_scrollbar->PositionScrollbarParts();
  }

  if (Scrollbar* horizontal_scrollbar = HorizontalScrollbar()) {
    horizontal_scrollbar->SetFrameRect(RectForHorizontalScrollbar());
    if (auto* custom_scrollbar =
            DynamicTo<CustomScrollbar>(horizontal_scrollbar))
      custom_scrollbar->PositionScrollbarParts();
  }

  if (scroll_corner_) {
    PhysicalRect rect(ScrollCornerRect());
    scroll_corner_->SetOverriddenSize(rect.size);
    // TODO(crbug.com/1020913): This should be part of PaintPropertyTreeBuilder
    // when we support subpixel layout of overflow controls.
    scroll_corner_->GetMutableForPainting().FirstFragment().SetPaintOffset(
        rect.offset);
  }

  if (resizer_) {
    PhysicalRect rect(ResizerCornerRect(kResizerForPointer));
    resizer_->SetOverriddenSize(rect.size);
    // TODO(crbug.com/1020913): This should be part of PaintPropertyTreeBuilder
    // when we support subpixel layout of overflow controls.
    resizer_->GetMutableForPainting().FirstFragment().SetPaintOffset(
        rect.offset);
  }
}

void PaintLayerScrollableArea::UpdateScrollCornerStyle() {
  if (!NeedsScrollCorner()) {
    if (scroll_corner_) {
      scroll_corner_->Destroy();
      scroll_corner_ = nullptr;
    }
    return;
  }
  const LayoutObject& style_source = ScrollbarStyleSource(*GetLayoutBox());
  bool uses_standard_scrollbar_style =
      style_source.StyleRef().UsesStandardScrollbarStyle();
  const ComputedStyle* corner =
      (GetLayoutBox()->IsScrollContainer() && !uses_standard_scrollbar_style)
          ? style_source.GetUncachedPseudoElementStyle(StyleRequest(
                kPseudoIdScrollbarCorner, &style_source.StyleRef()))
          : nullptr;
  if (corner) {
    if (!scroll_corner_) {
      scroll_corner_ = LayoutCustomScrollbarPart::CreateAnonymous(
          GetLayoutBox()->GetDocument(), this);
    }
    scroll_corner_->SetStyle(*corner);
  } else if (scroll_corner_) {
    scroll_corner_->Destroy();
    scroll_corner_ = nullptr;
  }
}

bool PaintLayerScrollableArea::HitTestOverflowControls(
    HitTestResult& result,
    const gfx::Point& local_point) {
  if (!HasOverflowControls())
    return false;

  gfx::Rect resize_control_rect;
  if (GetLayoutBox()->CanResize()) {
    resize_control_rect = ResizerCornerRect(kResizerForPointer);
    if (resize_control_rect.Contains(local_point)) {
      result.SetIsOverResizer(true);
      return true;
    }
  }

  if (HasVerticalScrollbar() &&
      VerticalScrollbar()->ShouldParticipateInHitTesting()) {
    gfx::Rect v_bar_rect(RectForVerticalScrollbar());
    if (v_bar_rect.Contains(local_point)) {
      result.SetScrollbar(VerticalScrollbar());
      return true;
    }
  }

  if (HasHorizontalScrollbar() &&
      HorizontalScrollbar()->ShouldParticipateInHitTesting()) {
    gfx::Rect h_bar_rect(RectForHorizontalScrollbar());
    if (h_bar_rect.Contains(local_point)) {
      result.SetScrollbar(HorizontalScrollbar());
      return true;
    }
  }

  if (scroll_corner_ && ScrollCornerRect().Contains(local_point)) {
    result.SetIsOverScrollCorner(true);
    return true;
  }
  return false;
}

gfx::Rect PaintLayerScrollableArea::ResizerCornerRect(
    ResizerHitTestType resizer_hit_test_type) const {
  if (!GetLayoutBox()->CanResize())
    return gfx::Rect();
  gfx::Rect corner = CornerRect();

  if (resizer_hit_test_type == kResizerForTouch) {
    // We make the resizer virtually larger for touch hit testing. With the
    // expanding ratio k = ResizerControlExpandRatioForTouch, we first move
    // the resizer rect (of width w & height h), by (-w * (k-1), -h * (k-1)),
    // then expand the rect by new_w/h = w/h * k.
    corner.Offset(-corner.width() * (kResizerControlExpandRatioForTouch - 1),
                  -corner.height() * (kResizerControlExpandRatioForTouch - 1));
    corner.set_size(
        gfx::Size(corner.width() * kResizerControlExpandRatioForTouch,
                  corner.height() * kResizerControlExpandRatioForTouch));
  }

  return corner;
}

gfx::Rect PaintLayerScrollableArea::ScrollCornerAndResizerRect() const {
  gfx::Rect scroll_corner_and_resizer = ScrollCornerRect();
  if (scroll_corner_and_resizer.IsEmpty())
    return ResizerCornerRect(kResizerForPointer);
  return scroll_corner_and_resizer;
}

bool PaintLayerScrollableArea::IsAbsolutePointInResizeControl(
    const gfx::Point& absolute_point,
    ResizerHitTestType resizer_hit_test_type) const {
  if (GetLayoutBox()->StyleRef().Visibility() != EVisibility::kVisible ||
      !GetLayoutBox()->CanResize()) {
    return false;
  }

  gfx::Point local_point = ToRoundedPoint(
      GetLayoutBox()->AbsoluteToLocalPoint(PhysicalOffset(absolute_point)));
  return ResizerCornerRect(resizer_hit_test_type).Contains(local_point);
}

bool PaintLayerScrollableArea::IsLocalPointInResizeControl(
    const gfx::Point& local_point,
    ResizerHitTestType resizer_hit_test_type) const {
  if (GetLayoutBox()->StyleRef().Visibility() != EVisibility::kVisible ||
      !GetLayoutBox()->CanResize()) {
    return false;
  }

  return ResizerCornerRect(resizer_hit_test_type).Contains(local_point);
}

void PaintLayerScrollableArea::UpdateResizerStyle(
    const ComputedStyle* old_style) {
  // Change of resizer status affects HasOverlayOverflowControls(). Invalid
  // z-order lists to refresh overflow control painting order.
  bool had_resizer = old_style && old_style->HasResize();
  bool needs_resizer = GetLayoutBox()->CanResize();
  if (had_resizer != needs_resizer) {
    layer_->DirtyStackingContextZOrderLists();
    PositionOverflowControls();
  }

  if (!resizer_ && !needs_resizer)
    return;

  // Update custom resizer style.
  const LayoutObject& style_source = ScrollbarStyleSource(*GetLayoutBox());
  const ComputedStyle* resizer =
      GetLayoutBox()->IsScrollContainer()
          ? style_source.GetUncachedPseudoElementStyle(
                StyleRequest(kPseudoIdResizer, &style_source.StyleRef()))
          : nullptr;
  if (resizer) {
    if (!resizer_) {
      resizer_ = LayoutCustomScrollbarPart::CreateAnonymous(
          GetLayoutBox()->GetDocument(), this);
    }
    resizer_->SetStyle(*resizer);
  } else if (resizer_) {
    resizer_->Destroy();
    resizer_ = nullptr;
  }
}

void PaintLayerScrollableArea::EnqueueForSnapUpdateIfNeeded() {
  auto* box = GetLayoutBox();
  // Not all PLSAs are scroll containers!
  if (!box->IsScrollContainer()) {
    return;
  }

  if (box->IsOverscrollAreaParent()) {
    // ::-internal-overscroll-area-parent has implicit snap areas and should
    // always be enqueued for pending snap updates.
    box->GetFrameView()->AddPendingSnapUpdate(this);
  } else {
    // Enqueue ourselves for a snap update if we have any snap-areas, or if we
    // currently have snap-data (and it needs to be cleared).
    for (const auto& fragment : box->PhysicalFragments()) {
      if (!fragment.SnapAreas().empty() || GetSnapContainerData()) {
        box->GetFrameView()->AddPendingSnapUpdate(this);
        break;
      }
    }
  }
}

void PaintLayerScrollableArea::UpdateAllStickyConstraints() {
  for (const auto& fragment : GetLayoutBox()->PhysicalFragments()) {
    for (const auto& item : fragment.StickyDescendants()) {
      if (auto* sticky_descendant = item.GetIfConsumed()) {
        StickyConstraintsData data =
            sticky_descendant->ComputeStickyPositionConstraints(
                *Layer(), item.ConsumedAxes());
        sticky_descendant->SetStickyConstraints(data);
        sticky_descendant->StickyConstraints().ComputeStickyOffset(
            ScrollPosition(), item.ConsumedAxes());
      }
    }
  }
}

void PaintLayerScrollableArea::EnqueueForStickyUpdateIfNeeded() {
  // Enqueue ourselves for a sticky update if we have any sticky descendants.
  const auto* box = GetLayoutBox();
  for (const auto& fragment : box->PhysicalFragments()) {
    if (fragment.HasConsumedStickyDescendants()) {
      box->GetFrameView()->AddPendingStickyUpdate(this);
      break;
    }
  }
}

void PaintLayerScrollableArea::InvalidatePaintForStickyDescendants() {
  // Only allow access to the fragments if we are layout-clean.
  const auto* box = GetLayoutBox();
  if (box->NeedsLayout()) {
    return;
  }

  // We might already be enqueued for a sticky update once layout is complete,
  // skip updating the sticky constraints as they may not exist yet.
  if (box->GetFrameView()->HasPendingStickyUpdate(this)) {
    return;
  }

  for (const auto& fragment : GetLayoutBox()->PhysicalFragments()) {
    for (const auto& item : fragment.StickyDescendants()) {
      if (auto* sticky_descendant = item.GetIfConsumed()) {
        sticky_descendant->SetNeedsPaintPropertyUpdate();
        DCHECK(sticky_descendant->StickyConstraints().HasAnyConstraint());
        sticky_descendant->StickyConstraints().ComputeStickyOffset(
            ScrollPosition(), item.ConsumedAxes());
      }
    }
  }
}

void PaintLayerScrollableArea::Resize(
    const gfx::Point& pos,
    const gfx::Transform& position_to_size_transform) {
  // FIXME: This should be possible on generated content but is not right now.
  if (!InResizeMode() || !GetLayoutBox()->CanResize() ||
      !GetLayoutBox()->GetNode())
    return;

  DCHECK(GetLayoutBox()->GetNode()->IsElementNode());
  auto* element = To<Element>(GetLayoutBox()->GetNode());

  Document& document = element->GetDocument();

  float zoom_factor = GetLayoutBox()->StyleRef().EffectiveZoom();

  PhysicalSize current_size = GetLayoutBox()->StitchedSize();
  current_size.Scale(1 / zoom_factor);

  // TODO(dbaron): We should probably be caching the offset to the
  // root frame as part of the transform, rather than repositioning
  // relative to later adjustments to it.
  gfx::Point frame_point = document.View()->ConvertFromRootFrame(pos);

  gfx::Point local_point = ToRoundedPoint(
      position_to_size_transform.ProjectPoint(gfx::PointF(frame_point)));

  PhysicalSize new_size(
      LayoutUnit(static_cast<int>(local_point.x() / zoom_factor)),
      LayoutUnit(static_cast<int>(local_point.y() / zoom_factor)));

  // Ensure the new size is at least as large as the resize corner.
  //
  // TODO(dbaron): This should also account for the border and padding around
  // the resize corner.
  gfx::SizeF corner_rect(CornerRect().size());
  corner_rect.InvScale(zoom_factor);
  new_size.width = std::max(new_size.width, LayoutUnit(corner_rect.width()));
  new_size.height = std::max(new_size.height, LayoutUnit(corner_rect.height()));

  PhysicalSize difference(new_size - current_size);

  const bool is_box_sizing_border =
      GetLayoutBox()->StyleRef().BoxSizing() == EBoxSizing::kBorderBox;
  const PhysicalBoxStrut border_padding =
      GetLayoutBox()->BorderOutsets() + GetLayoutBox()->PaddingOutsets();

  EResize resize = GetLayoutBox()->StyleRef().UsedResize();
  if (resize != EResize::kVertical && difference.width) {
    LayoutUnit base_width =
        GetLayoutBox()->StitchedSize().width -
        (is_box_sizing_border ? LayoutUnit() : border_padding.HorizontalSum());
    base_width = LayoutUnit(base_width / zoom_factor);
    element->SetInlineStyleProperty(CSSPropertyID::kWidth,
                                    RoundToInt(base_width + difference.width),
                                    CSSPrimitiveValue::UnitType::kPixels);
  }

  if (resize != EResize::kHorizontal && difference.height) {
    LayoutUnit base_height =
        GetLayoutBox()->StitchedSize().height -
        (is_box_sizing_border ? LayoutUnit() : border_padding.VerticalSum());
    base_height = LayoutUnit(base_height / zoom_factor);
    element->SetInlineStyleProperty(CSSPropertyID::kHeight,
                                    RoundToInt(base_height + difference.height),
                                    CSSPrimitiveValue::UnitType::kPixels);
  }

  document.UpdateStyleAndLayout(DocumentUpdateReason::kSizeChange);

  // FIXME: We should also autoscroll the window as necessary to
  // keep the point under the cursor in view.
}

PhysicalAxes PaintLayerScrollableArea::ScrollableAxes() const {
  const auto* box = GetLayoutBox();

  // Only scroll containers can have scrollable axes.
  if (!box || !box->IsScrollContainer()) {
    return kPhysicalAxesNone;
  }

  // The LayoutView (viewport) always scrolls both axes.
  if (box->IsLayoutView()) {
    return kPhysicalAxesBoth;
  }

  PhysicalAxes axes = kPhysicalAxesNone;
  const auto& style = box->StyleRef();

  if (style.IsOverflowValueScrollableX()) {
    axes |= kPhysicalAxesHorizontal;
  }
  if (style.IsOverflowValueScrollableY()) {
    axes |= kPhysicalAxesVertical;
  }

  return axes;
}

PhysicalOffset PaintLayerScrollableArea::LocalToScrollOriginOffset() const {
  // There might be scroll bar between border_origin and scroll_origin.
  const gfx::Vector2d scroll_bar_adjustment =
      GetLayoutBox()->OriginAdjustmentForScrollbars();
  PhysicalOffset border_origin_to_scroll_origin =
      -GetLayoutBox()->BorderOutsets().Offset();
  border_origin_to_scroll_origin.left -= scroll_bar_adjustment.x();
  border_origin_to_scroll_origin.top -= scroll_bar_adjustment.y();
  border_origin_to_scroll_origin +=
      PhysicalOffset::FromVector2dFFloor(GetScrollOffset());
  return border_origin_to_scroll_origin;
}

PhysicalRect PaintLayerScrollableArea::ScrollIntoView(
    const PhysicalRect& absolute_rect,
    const PhysicalBoxStrut& scroll_margin,
    const mojom::blink::ScrollIntoViewParamsPtr& params,
    std::unique_ptr<ScrollPromiseResolver::ActiveScrollTracker>
        scroll_tracker) {
  // Ignore sticky position offsets for the purposes of scrolling elements into
  // view. See https://www.w3.org/TR/css-position-3/#stickypos-scroll for
  // details
  const MapCoordinatesFlags flag =
      (RuntimeEnabledFeatures::CSSPositionStickyStaticScrollPositionEnabled())
          ? MapCoordinatesFlags{MapCoordinatesMode::kIgnoreStickyOffset}
          : MapCoordinatesFlags{};

  PhysicalRect local_expose_rect =
      GetLayoutBox()->AbsoluteToLocalRect(absolute_rect);
  ScrollOffset target_offset = scroll_into_view_util::GetScrollOffsetToExpose(
      *this, local_expose_rect, scroll_margin, *params->align_x.get(),
      *params->align_y.get());
  ScrollOffset new_scroll_offset(
      ClampScrollOffset(gfx::ToRoundedVector2d(target_offset)));

  ScrollOffset old_scroll_offset = GetScrollOffset();
  if (params->type == mojom::blink::ScrollType::kUser) {
    if (!UserInputScrollable(kHorizontalScrollbar))
      new_scroll_offset.set_x(old_scroll_offset.x());
    if (!UserInputScrollable(kVerticalScrollbar))
      new_scroll_offset.set_y(old_scroll_offset.y());
  }

  gfx::PointF end_point = ScrollOffsetToPosition(new_scroll_offset);
  std::unique_ptr<cc::SnapSelectionStrategy> strategy =
      cc::SnapSelectionStrategy::CreateForEndPosition(end_point, true, true);
  end_point = GetSnapPositionAndSetTarget(*strategy).value_or(end_point);
  new_scroll_offset = ScrollPositionToOffset(end_point);

  mojom::blink::ScrollBehavior behavior =
      params->is_for_scroll_sequence
          ? DetermineScrollBehavior(
                params->behavior,
                GetLayoutBox()->StyleRef().GetScrollBehavior())
          : mojom::blink::ScrollBehavior::kInstant;
  SetScrollOffsetInternal(new_scroll_offset, params->type,
                          cc::ScrollSourceType::kAbsoluteScroll, behavior, true,
                          std::move(scroll_tracker));

  ScrollOffset scroll_offset_difference = new_scroll_offset - old_scroll_offset;
  // The container hasn't performed the scroll yet if it's for scroll sequence.
  // To calculate the result from the scroll, we move the |local_expose_rect| to
  // the will-be-scrolled location.
  local_expose_rect.Move(
      -PhysicalOffset::FromVector2dFRound(scroll_offset_difference));

  // Represent the rects in the container's border-box coordinate.
  // The adjusted expose rect includes everything that hasn't been clipped
  // even if it may be in the scroll padding region of the scroller.
  PhysicalRect scrollport_rect(LayoutContentRect());
  scrollport_rect.Move(PhysicalOffset(-ScrollOrigin().OffsetFromOrigin()));
  scrollport_rect.Move(-LocalToScrollOriginOffset());
  PhysicalRect intersect = Intersection(scrollport_rect, local_expose_rect);

  if (intersect.IsEmpty() && !scrollport_rect.IsEmpty() &&
      !local_expose_rect.IsEmpty()) {
    return GetLayoutBox()->LocalToAbsoluteRect(local_expose_rect, flag);
  }
  intersect = GetLayoutBox()->LocalToAbsoluteRect(intersect, flag);

  return intersect;
}

void PaintLayerScrollableArea::UpdateScrollableAreaSet() {
  LocalFrame* frame = GetLayoutBox()->GetFrame();
  if (!frame)
    return;

  LocalFrameView* frame_view = frame->View();
  if (!frame_view)
    return;

  const bool has_horizontal_overflow = HasHorizontalOverflow();
  const bool has_vertical_overflow = HasVerticalOverflow();
  bool has_overflow =
      !GetLayoutBox()->StitchedSize().IsZero() &&
      ((has_horizontal_overflow && GetLayoutBox()->ScrollsOverflowX()) ||
       (has_vertical_overflow && GetLayoutBox()->ScrollsOverflowY()));

  bool overflows_in_block_direction = GetLayoutBox()->IsHorizontalWritingMode()
                                          ? has_vertical_overflow
                                          : has_horizontal_overflow;

  if (overflows_in_block_direction) {
    DCHECK(CanHaveOverflowScrollbars(*GetLayoutBox()));
    frame_view->AddScrollAnchoringScrollableArea(this);
  } else {
    frame_view->RemoveScrollAnchoringScrollableArea(this);
  }

  bool is_visible =
      RuntimeEnabledFeatures::ScrollVisibilityHiddenScrollersEnabled() ||
      GetLayoutBox()->StyleRef().Visibility() == EVisibility::kVisible;
  bool did_scroll_overflow = scrolls_overflow_;
  if (auto* layout_view = DynamicTo<LayoutView>(GetLayoutBox())) {
    mojom::blink::ScrollbarMode h_mode;
    mojom::blink::ScrollbarMode v_mode;
    layout_view->CalculateScrollbarModes(h_mode, v_mode);
    if (h_mode == mojom::blink::ScrollbarMode::kAlwaysOff &&
        v_mode == mojom::blink::ScrollbarMode::kAlwaysOff)
      has_overflow = false;
  }

  scrolls_overflow_ =
      (has_overflow ||
       ShouldSupplyScrollbarsForVisualViewport(kHorizontalScrollbar) ||
       ShouldSupplyScrollbarsForVisualViewport(kVerticalScrollbar)) &&
      is_visible;

  if (GetLayoutBox()->IsScrollContainer() && !scrolls_overflow_ &&
      (GetLayoutBox()->StyleRef().OverscrollBehaviorX() !=
           EOverscrollBehavior::kAuto ||
       GetLayoutBox()->StyleRef().OverscrollBehaviorY() !=
           EOverscrollBehavior::kAuto)) {
    UseCounter::Count(
        GetLayoutBox()->GetDocument(),
        WebFeature::kOverscrollBehaviorOnNonScrollableScrollContainer);
    if (GetLayoutBox()->StyleRef().OverflowX() == EOverflow::kHidden &&
        GetLayoutBox()->StyleRef().OverflowY() == EOverflow::kHidden) {
      UseCounter::Count(GetLayoutBox()->GetDocument(),
                        WebFeature::kOverscrollBehaviorWithOverflowHidden);
    }
  }

  if (did_scroll_overflow == ScrollsOverflow())
    return;

  // Change of scrolls_overflow may affect whether we create ScrollTranslation
  // which is referenced from ScrollDisplayItem. Invalidate scrollbars (but not
  // their parts) to repaint the display item.
  if (auto* scrollbar = HorizontalScrollbar())
    scrollbar->SetNeedsPaintInvalidation(kNoPart);
  if (auto* scrollbar = VerticalScrollbar())
    scrollbar->SetNeedsPaintInvalidation(kNoPart);

  if (RuntimeEnabledFeatures::ImplicitRootScrollerEnabled() &&
      scrolls_overflow_) {
    if (IsA<LayoutView>(GetLayoutBox())) {
      if (Element* owner = GetLayoutBox()->GetDocument().LocalOwner()) {
        owner->GetDocument().GetRootScrollerController().ConsiderForImplicit(
            *owner);
      }
    } else {
      // In some cases, the LayoutBox may not be associated with a Node (e.g.
      // <input> and <fieldset> can generate anonymous LayoutBoxes for their
      // scrollers). We don't care about those cases for root scroller so
      // simply avoid these. https://crbug.com/1125621.
      if (GetLayoutBox()->GetNode()) {
        GetLayoutBox()
            ->GetDocument()
            .GetRootScrollerController()
            .ConsiderForImplicit(*GetLayoutBox()->GetNode());
      }
    }
  }

  // The scroll and scroll offset properties depend on |scrollsOverflow| (see:
  // PaintPropertyTreeBuilder::updateScrollAndScrollTranslation).
  GetLayoutBox()->SetNeedsPaintPropertyUpdate();

  // Scroll hit test data depend on whether the box scrolls overflow.
  // They are painted in the background phase
  // (see: BoxPainter::PaintBoxDecorationBackground).
  GetLayoutBox()->SetBackgroundNeedsFullPaintInvalidation();

  probe::UpdateScrollableFlag(GetLayoutBox()->GetNode(), std::nullopt);

  layer_->DidUpdateScrollsOverflow();

  if (AXObjectCache* cache =
          GetLayoutBox()->GetDocument().ExistingAXObjectCache()) {
    cache->MarkElementDirty(GetLayoutBox()->GetNode());
  }
}

ScrollingCoordinator* PaintLayerScrollableArea::GetScrollingCoordinator()
    const {
  LocalFrame* frame = GetLayoutBox()->GetFrame();
  if (!frame)
    return nullptr;

  Page* page = frame->GetPage();
  if (!page)
    return nullptr;

  return page->GetScrollingCoordinator();
}

bool PaintLayerScrollableArea::ShouldScrollOnMainThread() const {
  DCHECK_GE(GetDocument()->Lifecycle().GetState(),
            DocumentLifecycle::kPaintClean);
  if (HasBeenDisposed()) {
    return true;
  }

  if (!GetLayoutBox()->GetFrame()->Client()->GetWebFrame()) {
    // If there's no WebFrame, then there's no WebFrameWidget, and we can't do
    // threaded scrolling. This currently only happens in a WebPagePopup.
    return true;
  }

  if (const auto* paint_artifact_compositor =
          GetLayoutBox()->GetFrameView()->GetPaintArtifactCompositor()) {
    if (const auto* properties =
            GetLayoutBox()->FirstFragment().PaintProperties()) {
      if (const auto* scroll = properties->Scroll()) {
        return !paint_artifact_compositor->GetMainThreadRepaintReasons(*scroll)
                    .empty();
      }
    }
  }
  return true;
}

bool PaintLayerScrollableArea::PrefersNonCompositedScrolling() const {
  if (RuntimeEnabledFeatures::PreferNonCompositedScrollingEnabled()) {
    return true;
  }
  if (Node* node = GetLayoutBox()->GetNode()) {
    if (IsA<HTMLSelectElement>(node)) {
      return true;
    }
    if (TextControlElement* text_control = EnclosingTextControl(node)) {
      if (IsA<HTMLInputElement>(text_control)) {
        return true;
      }
    }
  }
  if (GetLayoutBox()->IsInCanvasSubtree()) {
    return true;
  }
  return false;
}

bool PaintLayerScrollableArea::UsesCompositedScrolling() const {
  const auto* properties = GetLayoutBox()->FirstFragment().PaintProperties();
  if (!properties || !properties->Scroll()) {
    return false;
  }
  const auto* paint_artifact_compositor =
      GetLayoutBox()->GetFrameView()->GetPaintArtifactCompositor();
  return paint_artifact_compositor &&
         paint_artifact_compositor->UsesCompositedScrolling(
             *properties->Scroll());
}

bool PaintLayerScrollableArea::VisualViewportSuppliesScrollbars() const {
  LocalFrame* frame = GetLayoutBox()->GetFrame();
  if (!frame || !frame->GetSettings())
    return false;

  // If we are forcing mobile-style scrollbars (can be set by emulation of
  // overlay scrollbars or mobile emulation), the VisualViewport must supply
  // them regardless of other settings.
  if (!frame->GetSettings()->GetForceAndroidOverlayScrollbar()) {
    // The VisualViewport is distinct from the LayoutViewport only when the
    // mobile-style viewport logic is enabled. On desktop, the LayoutViewport
    // handles all scrollbars.
    if (!frame->GetSettings()->GetViewportEnabled()) {
      return false;
    }

    // Even if the mobile viewport is enabled, on "desktop Android" (e.g.
    // large screen optimizations), we prefer the LayoutViewport to handle
    // scrollbars for a desktop-like experience.
    if (ScrollbarTheme::DesktopAndroidScrollbarsEnabled()) {
      return false;
    }
  }

  const TopDocumentRootScrollerController& controller =
      GetLayoutBox()->GetDocument().GetPage()->GlobalRootScrollerController();
  return controller.RootScrollerArea() == this;
}

bool PaintLayerScrollableArea::ShouldAvoidHidingOverlayScrollbars() const {
  return ShouldSupplyScrollbarsForVisualViewport(kHorizontalScrollbar) ||
         ShouldSupplyScrollbarsForVisualViewport(kVerticalScrollbar);
}

bool PaintLayerScrollableArea::ShouldSupplyScrollbarsForVisualViewport(
    ScrollbarOrientation orientation) const {
  // We're only interested in providing scrollbars for the browser window.
  if (!IsRootFrameLayoutViewport()) {
    return false;
  }

  // Shouldn't supply scrollbars if visual viewport is already doing that.
  if (VisualViewportSuppliesScrollbars()) {
    return false;
  }

  // Should only supply non-custom overlay scrollbars to avoid causing layout
  // changes.
  if (!GetPageScrollbarTheme().UsesOverlayScrollbars()) {
    return false;
  }
  if (ScrollbarStyleSource(*GetLayoutBox())
          .StyleRef()
          .HasCustomScrollbarStyle(GetElementForScrollStart())) {
    return false;
  }

  // Check if the visual viewport is scrollable.
  VisualViewport& visual_viewport =
      GetLayoutBox()->GetFrame()->GetPage()->GetVisualViewport();
  return visual_viewport.IsActiveViewport() &&
         visual_viewport.ScrollSize(orientation) > 0;
}

void PaintLayerScrollableArea::DidUpdateVisualViewport() {
  if (ScrollAnchor* anchor = GetScrollAnchor()) {
    anchor->Clear();
  }

  bool needs_horizontal_scrollbar;
  bool needs_vertical_scrollbar;
  ComputeScrollbarExistence(needs_horizontal_scrollbar,
                            needs_vertical_scrollbar);
  bool scrollbar_existence_changed =
      needs_horizontal_scrollbar != HasHorizontalScrollbar() ||
      needs_vertical_scrollbar != HasVerticalScrollbar();
  SetHasHorizontalScrollbar(needs_horizontal_scrollbar);
  SetHasVerticalScrollbar(needs_vertical_scrollbar);

  UpdateScrollbarProportions();
  if (scrollbar_existence_changed) {
    UpdateScrollbarEnabledState();
    UpdateScrollableAreaSet();
    PositionOverflowControls();
  }
}

bool PaintLayerScrollableArea::ScheduleAnimation() {
  if (ChromeClient* client =
          GetLayoutBox()->GetFrameView()->GetChromeClient()) {
    client->ScheduleAnimation(GetLayoutBox()->GetFrameView(),
                              cc::BeginMainFrameReason::kMainThreadScroll);
    return true;
  }
  return false;
}

cc::AnimationHost* PaintLayerScrollableArea::GetCompositorAnimationHost()
    const {
  return layer_->GetLayoutObject().GetFrameView()->GetCompositorAnimationHost();
}

cc::AnimationTimeline*
PaintLayerScrollableArea::GetCompositorAnimationTimeline() const {
  return layer_->GetLayoutObject().GetFrameView()->GetScrollAnimationTimeline();
}

bool PaintLayerScrollableArea::HasTickmarks() const {
  if (RareData() && !RareData()->tickmarks_override_.empty())
    return true;
  return layer_->IsRootLayer() &&
         To<LayoutView>(GetLayoutBox())->HasTickmarks();
}

Vector<gfx::Rect> PaintLayerScrollableArea::GetTickmarks() const {
  if (RareData() && !RareData()->tickmarks_override_.empty())
    return RareData()->tickmarks_override_;
  if (layer_->IsRootLayer())
    return To<LayoutView>(GetLayoutBox())->GetTickmarks();
  return Vector<gfx::Rect>();
}

void PaintLayerScrollableArea::ScrollbarManager::SetHasHorizontalScrollbar(
    bool has_scrollbar) {
  if (has_scrollbar) {
    if (!h_bar_) {
      h_bar_ = CreateScrollbar(kHorizontalScrollbar);
      h_bar_is_attached_ = 1;
      if (!h_bar_->IsCustomScrollbar())
        ScrollableArea()->DidAddScrollbar(*h_bar_, kHorizontalScrollbar);
    } else {
      h_bar_is_attached_ = 1;
    }
  } else {
    h_bar_is_attached_ = 0;
    if (!DelayScrollOffsetClampScope::ClampingIsDelayed())
      DestroyScrollbar(kHorizontalScrollbar);
  }
}

void PaintLayerScrollableArea::ScrollbarManager::SetHasVerticalScrollbar(
    bool has_scrollbar) {
  if (has_scrollbar) {
    if (!v_bar_) {
      v_bar_ = CreateScrollbar(kVerticalScrollbar);
      v_bar_is_attached_ = 1;
      if (!v_bar_->IsCustomScrollbar())
        ScrollableArea()->DidAddScrollbar(*v_bar_, kVerticalScrollbar);
    } else {
      v_bar_is_attached_ = 1;
    }
  } else {
    v_bar_is_attached_ = 0;
    if (!DelayScrollOffsetClampScope::ClampingIsDelayed())
      DestroyScrollbar(kVerticalScrollbar);
  }
}

Scrollbar* PaintLayerScrollableArea::ScrollbarManager::CreateScrollbar(
    ScrollbarOrientation orientation) {
  DCHECK(orientation == kHorizontalScrollbar ? !h_bar_is_attached_
                                             : !v_bar_is_attached_);
  Scrollbar* scrollbar = nullptr;
  Element* element = nullptr;
  const LayoutObject& style_source =
      ScrollbarStyleSource(*ScrollableArea()->GetLayoutBox());
  if (style_source.GetNode() && style_source.GetNode()->IsElementNode()) {
    element = To<Element>(style_source.GetNode());
  }
  if (style_source.StyleRef().HasCustomScrollbarStyle(element)) {
    DCHECK(element);
    scrollbar = MakeGarbageCollected<CustomScrollbar>(
        ScrollableArea(), orientation, &style_source);
  } else {
    scrollbar = MakeGarbageCollected<Scrollbar>(ScrollableArea(), orientation,
                                                &style_source);
  }
  ScrollableArea()->GetLayoutBox()->GetDocument().View()->AddScrollbar(
      scrollbar);
  return scrollbar;
}

void PaintLayerScrollableArea::ScrollbarManager::DestroyScrollbar(
    ScrollbarOrientation orientation) {
  Member<Scrollbar>& scrollbar =
      orientation == kHorizontalScrollbar ? h_bar_ : v_bar_;
  DCHECK(orientation == kHorizontalScrollbar ? !h_bar_is_attached_
                                             : !v_bar_is_attached_);
  if (!scrollbar)
    return;

  ScrollableArea()->SetScrollbarNeedsPaintInvalidation(orientation);

  if (!scrollbar->IsCustomScrollbar())
    ScrollableArea()->WillRemoveScrollbar(*scrollbar, orientation);

  ScrollableArea()->GetLayoutBox()->GetDocument().View()->RemoveScrollbar(
      scrollbar);
  scrollbar->DisconnectFromScrollableArea();
  ScrollableArea()
      ->GetLayoutBox()
      ->GetFrame()
      ->GetEventHandler()
      .OnScrollbarDestroyed(*scrollbar);
  scrollbar = nullptr;
}

void PaintLayerScrollableArea::ScrollbarManager::DestroyDetachedScrollbars() {
  DCHECK(!h_bar_is_attached_ || h_bar_);
  DCHECK(!v_bar_is_attached_ || v_bar_);
  if (h_bar_ && !h_bar_is_attached_)
    DestroyScrollbar(kHorizontalScrollbar);
  if (v_bar_ && !v_bar_is_attached_)
    DestroyScrollbar(kVerticalScrollbar);
}

void PaintLayerScrollableArea::ScrollbarManager::Dispose() {
  h_bar_is_attached_ = v_bar_is_attached_ = 0;
  DestroyScrollbar(kHorizontalScrollbar);
  DestroyScrollbar(kVerticalScrollbar);
}

void PaintLayerScrollableArea::ScrollbarManager::Trace(
    blink::Visitor* visitor) const {
  visitor->Trace(scrollable_area_);
  visitor->Trace(h_bar_);
  visitor->Trace(v_bar_);
}

int PaintLayerScrollableArea::FreezeScrollbarsScope::count_ = 0;

PaintLayerScrollableArea::FreezeScrollbarsRootScope::FreezeScrollbarsRootScope(
    const LayoutBox& box,
    bool freeze_horizontal,
    bool freeze_vertical)
    : scrollable_area_(box.GetScrollableArea()) {
  if (scrollable_area_ && !FreezeScrollbarsScope::ScrollbarsAreFrozen() &&
      (freeze_horizontal || freeze_vertical)) {
    scrollable_area_->EstablishScrollbarRoot(freeze_horizontal,
                                             freeze_vertical);
    freezer_.emplace();
  }
}

PaintLayerScrollableArea::FreezeScrollbarsRootScope::
    ~FreezeScrollbarsRootScope() {
  if (scrollable_area_)
    scrollable_area_->ClearScrollbarRoot();
}

int PaintLayerScrollableArea::DelayScrollOffsetClampScope::count_ = 0;

PaintLayerScrollableArea::DelayScrollOffsetClampScope::
    DelayScrollOffsetClampScope() {
  DCHECK(count_ > 0 || NeedsClampList().empty());
  count_++;
}

PaintLayerScrollableArea::DelayScrollOffsetClampScope::
    ~DelayScrollOffsetClampScope() {
  if (--count_ == 0)
    DelayScrollOffsetClampScope::ClampScrollableAreas();
}

void PaintLayerScrollableArea::DelayScrollOffsetClampScope::SetNeedsClamp(
    PaintLayerScrollableArea* scrollable_area) {
  if (!scrollable_area->NeedsScrollOffsetClamp()) {
    scrollable_area->SetNeedsScrollOffsetClamp(true);
    NeedsClampList().push_back(scrollable_area);
  }
}

void PaintLayerScrollableArea::DelayScrollOffsetClampScope::
    ClampScrollableAreas() {
  for (auto& scrollable_area : NeedsClampList())
    scrollable_area->ClampScrollOffsetAfterOverflowChange();
  NeedsClampList().clear();
}

HeapVector<Member<PaintLayerScrollableArea>>&
PaintLayerScrollableArea::DelayScrollOffsetClampScope::NeedsClampList() {
  using Holder =
      DisallowNewWrapper<HeapVector<Member<PaintLayerScrollableArea>>>;
  DEFINE_STATIC_LOCAL(Persistent<Holder>, needs_clamp_list,
                      (MakeGarbageCollected<Holder>()));
  return needs_clamp_list->Value();
}

ScrollbarTheme& PaintLayerScrollableArea::GetPageScrollbarTheme() const {
  // If PaintLayer is destructed before PaintLayerScrollable area, we can not
  // get the page scrollbar theme setting.
  DCHECK(!HasBeenDisposed());

  Page* page = GetLayoutBox()->GetFrame()->GetPage();
  DCHECK(page);

  return page->GetScrollbarTheme();
}

void PaintLayerScrollableArea::DidAddScrollbar(
    Scrollbar& scrollbar,
    ScrollbarOrientation orientation) {
  if (HasOverlayOverflowControls() ||
      layer_->NeedsReorderOverlayOverflowControls()) {
    // Z-order of existing or new recordered overflow controls is updated along
    // with the z-order lists.
    layer_->DirtyStackingContextZOrderLists();
  }
  ScrollableArea::DidAddScrollbar(scrollbar, orientation);
}

void PaintLayerScrollableArea::WillRemoveScrollbar(
    Scrollbar& scrollbar,
    ScrollbarOrientation orientation) {
  if (layer_->NeedsReorderOverlayOverflowControls()) {
    // Z-order of recordered overflow controls is updated along with the z-order
    // lists.
    layer_->DirtyStackingContextZOrderLists();
  }

  if (!scrollbar.IsCustomScrollbar()) {
    ObjectPaintInvalidator(*GetLayoutBox())
        .SlowSetPaintingLayerNeedsRepaintAndInvalidateDisplayItemClient(
            scrollbar, PaintInvalidationReason::kScrollControl);
  }

  ScrollableArea::WillRemoveScrollbar(scrollbar, orientation);
}

// Returns true if the scroll control is invalidated.
static bool ScrollControlNeedsPaintInvalidation(
    const gfx::Rect& new_visual_rect,
    const gfx::Rect& previous_visual_rect,
    bool needs_paint_invalidation) {
  if (new_visual_rect != previous_visual_rect)
    return true;
  if (previous_visual_rect.IsEmpty()) {
    DCHECK(new_visual_rect.IsEmpty());
    // Do not issue an empty invalidation.
    return false;
  }

  return needs_paint_invalidation;
}

bool PaintLayerScrollableArea::MayCompositeScrollbar(
    const Scrollbar& scrollbar) const {
  // Don't composite non-scrollable scrollbars.
  // TODO(crbug.com/1020913): !ScrollsOverflow() should imply
  // !scrollbar.Maximum(), but currently that isn't always true due to
  // different or incorrect rounding methods for scroll geometries.
  if ((!ScrollsOverflow() || !scrollbar.Maximum()) &&
      !ShouldSupplyScrollbarsForVisualViewport(scrollbar.Orientation())) {
    return false;
  }
  if (scrollbar.IsCustomScrollbar()) {
    return false;
  }
  // Disable composited scrollbars under canvas.
  const auto* box = GetLayoutBox();
  if (box->IsInCanvasSubtree()) {
    return false;
  }
  // Compositing of scrollbar is decided in PaintArtifactCompositor. We assume
  // compositing here so that paint invalidation will be skipped here. We'll
  // invalidate raster if needed after paint, without paint invalidation.
  // TODO(crbug.com/40517276): The above comment doesn't apply to
  // RasterInducingScroll.
  return true;
}

void PaintLayerScrollableArea::EstablishScrollbarRoot(bool freeze_horizontal,
                                                      bool freeze_vertical) {
  DCHECK(!FreezeScrollbarsScope::ScrollbarsAreFrozen());
  is_scrollbar_freeze_root_ = true;
  is_horizontal_scrollbar_frozen_ = freeze_horizontal;
  is_vertical_scrollbar_frozen_ = freeze_vertical;
}

void PaintLayerScrollableArea::ClearScrollbarRoot() {
  is_scrollbar_freeze_root_ = false;
  is_horizontal_scrollbar_frozen_ = false;
  is_vertical_scrollbar_frozen_ = false;
}

void PaintLayerScrollableArea::InvalidatePaintOfScrollbarIfNeeded(
    const PaintInvalidatorContext& context,
    bool needs_paint_invalidation,
    Scrollbar* scrollbar,
    bool force_invalidation_for_opaqueness,
    bool& previously_was_overlay,
    bool& previously_might_be_composited,
    gfx::Rect& visual_rect) {
  bool is_overlay = scrollbar && scrollbar->IsOverlayScrollbar();

  gfx::Rect new_visual_rect;
  if (scrollbar) {
    new_visual_rect = scrollbar->FrameRect();
    // TODO(crbug.com/1020913): We should not round paint_offset but should
    // consider subpixel accumulation when painting scrollbars.
    new_visual_rect.Offset(
        ToRoundedVector2d(context.fragment_data->PaintOffset()));
  }

  // Invalidate the box's display item client if the box's padding box size is
  // affected by change of the non-overlay scrollbar width. We detect change of
  // visual rect size instead of change of scrollbar width, which may have some
  // false-positives (e.g. the scrollbar changed length but not width) but won't
  // invalidate more than expected because in the false-positive case the box
  // must have changed size and have been invalidated.
  gfx::Size new_scrollbar_used_space_in_box;
  if (!is_overlay)
    new_scrollbar_used_space_in_box = new_visual_rect.size();
  gfx::Size previous_scrollbar_used_space_in_box;
  if (!previously_was_overlay)
    previous_scrollbar_used_space_in_box = visual_rect.size();

  // The IsEmpty() check avoids invalidation in cases when the visual rect
  // changes from (0,0 0x0) to (0,0 0x100).
  if (!(new_scrollbar_used_space_in_box.IsEmpty() &&
        previous_scrollbar_used_space_in_box.IsEmpty()) &&
      new_scrollbar_used_space_in_box != previous_scrollbar_used_space_in_box) {
    context.painting_layer->SetNeedsRepaint();
    const auto& box = *GetLayoutBox();
    ObjectPaintInvalidator(box).InvalidateDisplayItemClient(
        box, PaintInvalidationReason::kLayout);
  }

  previously_was_overlay = is_overlay;

  if (scrollbar) {
    bool may_be_composited = MayCompositeScrollbar(*scrollbar);
    if (may_be_composited != previously_might_be_composited) {
      needs_paint_invalidation = true;
      previously_might_be_composited = may_be_composited;
    } else if (may_be_composited &&
               (RuntimeEnabledFeatures::RasterInducingScrollEnabled() ||
                UsesCompositedScrolling())) {
      // Don't invalidate composited scrollbar if the change is only inside of
      // the scrollbar. ScrollbarDisplayItem will handle such change.
      // TODO(crbug.com/1505560): Avoid paint invalidation for non-composited
      // scrollbars for changes inside of the scrollbar.
      needs_paint_invalidation = false;
    }
  }

  if (scrollbar &&
      (force_invalidation_for_opaqueness ||
       ScrollControlNeedsPaintInvalidation(new_visual_rect, visual_rect,
                                           needs_paint_invalidation))) {
    context.painting_layer->SetNeedsRepaint();
    scrollbar->Invalidate(PaintInvalidationReason::kScrollControl);
    if (auto* custom_scrollbar = DynamicTo<CustomScrollbar>(scrollbar))
      custom_scrollbar->InvalidateDisplayItemClientsOfScrollbarParts();
  }

  visual_rect = new_visual_rect;
}

void PaintLayerScrollableArea::InvalidatePaintOfScrollControlsIfNeeded(
    const PaintInvalidatorContext& context) {
  if (context.subtree_flags & PaintInvalidatorContext::kSubtreeFullInvalidation)
    SetScrollControlsNeedFullPaintInvalidation();

  auto new_used_pointer_events = GetLayoutBox()->StyleRef().UsedPointerEvents();
  bool force_invalidation_for_opaqueness =
      last_used_pointer_events_ != new_used_pointer_events;
  last_used_pointer_events_ = new_used_pointer_events;

  InvalidatePaintOfScrollbarIfNeeded(
      context, HorizontalScrollbarNeedsPaintInvalidation(),
      HorizontalScrollbar(), force_invalidation_for_opaqueness,
      horizontal_scrollbar_previously_was_overlay_,
      horizontal_scrollbar_previously_might_be_composited_,
      horizontal_scrollbar_visual_rect_);
  InvalidatePaintOfScrollbarIfNeeded(
      context, VerticalScrollbarNeedsPaintInvalidation(), VerticalScrollbar(),
      force_invalidation_for_opaqueness,
      vertical_scrollbar_previously_was_overlay_,
      vertical_scrollbar_previously_might_be_composited_,
      vertical_scrollbar_visual_rect_);

  gfx::Rect new_scroll_corner_and_resizer_visual_rect =
      ScrollCornerAndResizerRect();
  // TODO(crbug.com/1020913): We should not round paint_offset but should
  // consider subpixel accumulation when painting scrollbars.
  new_scroll_corner_and_resizer_visual_rect.Offset(
      ToRoundedVector2d(context.fragment_data->PaintOffset()));
  if (force_invalidation_for_opaqueness ||
      ScrollControlNeedsPaintInvalidation(
          new_scroll_corner_and_resizer_visual_rect,
          scroll_corner_and_resizer_visual_rect_,
          ScrollCornerNeedsPaintInvalidation())) {
    scroll_corner_and_resizer_visual_rect_ =
        new_scroll_corner_and_resizer_visual_rect;
    if (LayoutCustomScrollbarPart* scroll_corner = ScrollCorner()) {
      DCHECK(!scroll_corner->PaintingLayer());
      ObjectPaintInvalidator(*scroll_corner)
          .InvalidateDisplayItemClient(*scroll_corner,
                                       PaintInvalidationReason::kScrollControl);
    }
    if (LayoutCustomScrollbarPart* resizer = Resizer()) {
      DCHECK(!resizer->PaintingLayer());
      ObjectPaintInvalidator(*resizer).InvalidateDisplayItemClient(
          *resizer, PaintInvalidationReason::kScrollControl);
    }

    context.painting_layer->SetNeedsRepaint();
    ObjectPaintInvalidator(*GetLayoutBox())
        .InvalidateDisplayItemClient(GetScrollCornerDisplayItemClient(),
                                     PaintInvalidationReason::kLayout);
  }

  ClearNeedsPaintInvalidationForScrollControls();
}

void PaintLayerScrollableArea::ScrollControlWasSetNeedsPaintInvalidation() {
  SetShouldCheckForPaintInvalidation();
}

void PaintLayerScrollableArea::DidScrollWithScrollbar(
    ScrollbarPart part,
    ScrollbarOrientation orientation,
    WebInputEvent::Type type) {
  WebFeature scrollbar_use_uma;
  switch (part) {
    case kBackButtonEndPart:
    case kForwardButtonStartPart:
      UseCounter::Count(
          GetLayoutBox()->GetDocument(),
          WebFeature::kScrollbarUseScrollbarButtonReversedDirection);
      [[fallthrough]];
    case kBackButtonStartPart:
    case kForwardButtonEndPart:
      scrollbar_use_uma =
          (orientation == kVerticalScrollbar
               ? WebFeature::kScrollbarUseVerticalScrollbarButton
               : WebFeature::kScrollbarUseHorizontalScrollbarButton);
      break;
    case kThumbPart:
      if (orientation == kVerticalScrollbar) {
        scrollbar_use_uma =
            (WebInputEvent::IsMouseEventType(type)
                 ? WebFeature::kVerticalScrollbarThumbScrollingWithMouse
                 : WebFeature::kVerticalScrollbarThumbScrollingWithTouch);
      } else {
        scrollbar_use_uma =
            (WebInputEvent::IsMouseEventType(type)
                 ? WebFeature::kHorizontalScrollbarThumbScrollingWithMouse
                 : WebFeature::kHorizontalScrollbarThumbScrollingWithTouch);
      }
      break;
    case kBackTrackPart:
    case kForwardTrackPart:
      scrollbar_use_uma =
          (orientation == kVerticalScrollbar
               ? WebFeature::kScrollbarUseVerticalScrollbarTrack
               : WebFeature::kScrollbarUseHorizontalScrollbarTrack);
      break;
    default:
      return;
  }

  Document& document = GetLayoutBox()->GetDocument();

  UseCounter::Count(document, scrollbar_use_uma);
}

CompositorElementId PaintLayerScrollableArea::GetScrollElementId() const {
  return CompositorElementIdFromUniqueObjectId(
      GetLayoutBox()->UniqueId(), CompositorElementIdNamespace::kScroll);
}

gfx::Size PaintLayerScrollableArea::PixelSnappedBorderBoxSize() const {
  // TODO(crbug.com/1020913): We use this method during
  // PositionOverflowControls() even before the paint offset is updated.
  // This can be fixed only after we support subpixels in overflow control
  // geometry. For now we ensure correct pixel snapping of overflow controls by
  // calling PositionOverflowControls() again when paint offset is updated.
  // TODO(crbug.com/962299): Only correct if the paint offset is correct.
  return PhysicalRect(GetLayoutBox()->FirstFragment().PaintOffset(),
                      GetLayoutBox()->StitchedSize())
      .PixelSnappedSize();
}

void PaintLayerScrollableArea::DropCompositorScrollDeltaNextCommit() {
  auto* frame_view = GetLayoutBox()->GetFrameView();
  CHECK(frame_view);
  if (auto* paint_artifact_compositor =
          frame_view->GetPaintArtifactCompositor()) {
    paint_artifact_compositor->DropCompositorScrollDeltaNextCommit(
        GetScrollElementId());
  }
}

gfx::Rect PaintLayerScrollableArea::ScrollingBackgroundVisualRect(
    const PhysicalOffset& paint_offset) const {
  const auto* box = GetLayoutBox();
  auto clip_rect = box->OverflowClipRect();
  clip_rect.Move(paint_offset);
  auto overflow_clip_rect = ToPixelSnappedRect(clip_rect);
  auto scroll_size = PixelSnappedContentsSize(clip_rect.offset);
  // Ensure scrolling contents are at least as large as the scroll clip
  scroll_size.SetToMax(overflow_clip_rect.size());
  return gfx::Rect(overflow_clip_rect.origin(), scroll_size);
}

String
PaintLayerScrollableArea::ScrollingBackgroundDisplayItemClient::DebugName()
    const {
  return StrCat({"Scrolling background of ",
                 scrollable_area_->GetLayoutBox()->DebugName()});
}

DOMNodeId
PaintLayerScrollableArea::ScrollingBackgroundDisplayItemClient::OwnerNodeId(
    bool) const {
  return static_cast<const DisplayItemClient*>(scrollable_area_->GetLayoutBox())
      ->OwnerNodeId(false);
}

String PaintLayerScrollableArea::ScrollCornerDisplayItemClient::DebugName()
    const {
  return StrCat(
      {"Scroll corner of ", scrollable_area_->GetLayoutBox()->DebugName()});
}

DOMNodeId PaintLayerScrollableArea::ScrollCornerDisplayItemClient::OwnerNodeId(
    bool) const {
  return static_cast<const DisplayItemClient*>(scrollable_area_->GetLayoutBox())
      ->OwnerNodeId(false);
}

void PaintLayerScrollableArea::
    UpdateSnappedTargetsAndEnqueueScrollSnapChange() {
  const cc::SnapContainerData* container_data = GetSnapContainerData();
  if (!container_data) {
    return;
  }

  cc::TargetSnapAreaElementIds new_target_ids =
      container_data->GetTargetSnapAreaElementIds();

  CreateAndSetSnappedQueryScrollSnapshotIfNeeded(new_target_ids);

  auto& rare_data = EnsureRareData();
  bool scrollsnapchange =
      !rare_data.scrollsnapchange_target_ids_ ||
      new_target_ids.x != rare_data.scrollsnapchange_target_ids_->x ||
      new_target_ids.y != rare_data.scrollsnapchange_target_ids_->y;
  if (scrollsnapchange) {
    rare_data.scrollsnapchange_target_ids_ = new_target_ids;
    rare_data.snapped_query_target_ids_ = new_target_ids;
    EnqueueScrollSnapChangeEvent();
  }
  EnqueueOverscrollFinishedEventIfNeeded(scrollsnapchange);
}

void PaintLayerScrollableArea::SetScrollsnapchangingTargetIds(
    std::optional<cc::TargetSnapAreaElementIds> ids) {
  EnsureRareData().scrollsnapchanging_target_ids_ = ids;
}

void PaintLayerScrollableArea::
    UpdateScrollSnapChangingTargetsAndEnqueueScrollSnapChanging(
        const cc::TargetSnapAreaElementIds& new_target_ids) {
  if (!RuntimeEnabledFeatures::CSSScrollSnapChangingEventEnabled() &&
      !RuntimeEnabledFeatures::OverscrollGesturesEnabled()) {
    return;
  }
  const cc::SnapContainerData* container_data = GetSnapContainerData();
  if (!container_data) {
    return;
  }

  CreateAndSetSnappedQueryScrollSnapshotIfNeeded(new_target_ids);

  auto& rare_data = EnsureRareData();
  bool scrollsnapchanging =
      !rare_data.scrollsnapchanging_target_ids_ ||
      new_target_ids.x != rare_data.scrollsnapchanging_target_ids_->x ||
      new_target_ids.y != rare_data.scrollsnapchanging_target_ids_->y;

  if (scrollsnapchanging) {
    rare_data.scrollsnapchanging_target_ids_ = new_target_ids;
    rare_data.snapped_query_target_ids_ = new_target_ids;
    if (RuntimeEnabledFeatures::CSSScrollSnapChangingEventEnabled()) {
      EnqueueScrollSnapChangingEvent();
    }

    // We potentially need to send overscrollstart, since this snap change could
    // have happened before any scroll update.
    EnqueueOverscrollStartEventIfNeeded();

    if (GetLayoutBox()->IsOverscrollAreaParent()) {
      EnqueueOverscrollChangingEventIfNeeded();
    }
  }
}

void PaintLayerScrollableArea::
    EnqueueScrollSnapChangingEventFromImplIfNeeded() {
  const cc::SnapContainerData* container_data = GetSnapContainerData();
  if (!container_data) {
    return;
  }
  const cc::SnapSelectionStrategy* strategy = GetImplSnapStrategy();
  if (!strategy) {
    return;
  }
  cc::SnapPositionData snap = container_data->FindSnapPosition(*strategy);
  UpdateScrollSnapChangingTargetsAndEnqueueScrollSnapChanging(
      snap.target_element_ids);
}

Element* PaintLayerScrollableArea::GetSnapTargetAlongAxis(
    cc::TargetSnapAreaElementIds ids,
    cc::SnapAxis axis) const {
  using cc::SnapAxis::kBlock;
  using cc::SnapAxis::kInline;
  using cc::SnapAxis::kX;
  using cc::SnapAxis::kY;
  if (!GetLayoutBox()) {
    return nullptr;
  }
  bool horiz = GetLayoutBox()->StyleRef().GetWritingDirection().IsHorizontal();
  cc::ElementId element_id;
  if (axis == kY || (axis == kBlock && horiz) || (axis == kInline && !horiz)) {
    element_id = ids.y;
  } else if (axis == kX || (axis == kInline && horiz) ||
             (axis == kBlock && !horiz)) {
    element_id = ids.x;
  }
  if (!element_id) {
    return nullptr;
  }
  auto* element = DynamicTo<Element>(
      DOMNodeIds::NodeForId(DOMNodeIdFromCompositorElementId(element_id)));
  if (!element || !element->isConnected() ||
      &element->GetDocument() != GetDocument()) {
    return nullptr;
  }
  return element;
}

Node* PaintLayerScrollableArea::GetSnapEventTargetAlongAxis(
    const AtomicString& event_type,
    cc::SnapAxis axis) const {
  std::optional<cc::TargetSnapAreaElementIds> ids;
  if (event_type == event_type_names::kScrollsnapchange) {
    ids = RareData()->scrollsnapchange_target_ids_;
  } else {
    ids = RareData()->scrollsnapchanging_target_ids_;
  }
  if (!ids) {
    return nullptr;
  }
  Element* element = GetSnapTargetAlongAxis(ids.value(), axis);
  if (!element) {
    return nullptr;
  }
  if (PseudoElement* pseudo_element = DynamicTo<PseudoElement>(element)) {
    element = &pseudo_element->UltimateOriginatingElement();
  }
  return &EventTargetNode()->GetTreeScope().Retarget(*element);
}

Element* PaintLayerScrollableArea::GetSnappedQueryTargetAlongAxis(
    cc::SnapAxis axis) const {
  if (RareData()) {
    std::optional<cc::TargetSnapAreaElementIds> ids =
        RareData()->snapped_query_target_ids_;
    if (ids) {
      return GetSnapTargetAlongAxis(ids.value(), axis);
    }
  }
  return nullptr;
}

void PaintLayerScrollableArea::SetScrollsnapchangeTargetIds(
    std::optional<cc::TargetSnapAreaElementIds> ids) {
  EnsureRareData().scrollsnapchange_target_ids_ = ids;
}

SnappedQueryScrollSnapshot&
PaintLayerScrollableArea::EnsureSnappedQueryScrollSnapshot() {
  PaintLayerScrollableAreaRareData& rare_data = EnsureRareData();
  if (rare_data.snapped_query_snapshot_ == nullptr) {
    rare_data.snapped_query_snapshot_ =
        MakeGarbageCollected<SnappedQueryScrollSnapshot>(*this);
  }
  return *rare_data.snapped_query_snapshot_;
}

SnappedQueryScrollSnapshot*
PaintLayerScrollableArea::GetSnappedQueryScrollSnapshot() {
  return RareData() ? RareData()->snapped_query_snapshot_ : nullptr;
}

void PaintLayerScrollableArea::CreateAndSetSnappedQueryScrollSnapshotIfNeeded(
    cc::TargetSnapAreaElementIds ids) {
  Element* target_x = nullptr;
  if (ids.x) {
    target_x = DynamicTo<Element>(
        DOMNodeIds::NodeForId(DOMNodeIdFromCompositorElementId(ids.x)));
  }
  Element* target_y = nullptr;
  if (ids.y) {
    target_y = DynamicTo<Element>(
        DOMNodeIds::NodeForId(DOMNodeIdFromCompositorElementId(ids.y)));
  }
  for (Element* target : {target_x, target_y}) {
    if (!target) {
      continue;
    }
    if (ContainerQueryEvaluator* evaluator =
            target->GetContainerQueryEvaluator()) {
      if (evaluator->DependsOnSnapped()) {
        EnsureSnappedQueryScrollSnapshot();
      }
    }
  }
}

void PaintLayerScrollableArea::SetSnappedQueryTargetIds(
    std::optional<cc::TargetSnapAreaElementIds> ids) {
  EnsureRareData().snapped_query_target_ids_ = ids;
}

ScrollMarkerGroupPseudoElement* PaintLayerScrollableArea::GetScrollMarkerGroup()
    const {
  Element* element = DynamicTo<Element>(GetLayoutBox()->GetNode());
  if (GetLayoutBox()->GetNode() &&
      GetLayoutBox()->GetNode()->IsDocumentNode()) {
    element = GetDocument()->documentElement();
  }
  if (!element) {
    return nullptr;
  }
  if (PseudoElement* before =
          element->GetPseudoElement(kPseudoIdScrollMarkerGroupBefore)) {
    auto* group_before = DynamicTo<ScrollMarkerGroupPseudoElement>(before);
    return group_before;
  } else if (PseudoElement* after =
                 element->GetPseudoElement(kPseudoIdScrollMarkerGroupAfter)) {
    auto* group_after = DynamicTo<ScrollMarkerGroupPseudoElement>(after);
    return group_after;
  }
  return nullptr;
}

void PaintLayerScrollableArea::AddScrollMarkerGroupContainerData(
    ScrollMarkerGroupData* scroll_marker_group_data) {
  scroll_marker_group_data_set_.insert(scroll_marker_group_data);
}

void PaintLayerScrollableArea::RemoveScrollMarkerGroupContainerData(
    ScrollMarkerGroupData* scroll_marker_group_data) {
  scroll_marker_group_data_set_.erase(scroll_marker_group_data);
}

void PaintLayerScrollableArea::UpdateScrollMarkers() {
  if (ScrollMarkerGroupPseudoElement* marker_group = GetScrollMarkerGroup()) {
    marker_group->UpdateSelectedScrollMarker();
  }
  for (ScrollMarkerGroupData* scroll_marker_group_data :
       scroll_marker_group_data_set_) {
    scroll_marker_group_data->UpdateSelectedScrollMarker();
  }
}

bool PaintLayerScrollableArea::HasRunningAnimation() {
  return GetScrollAnimator().HasRunningAnimation() ||
         GetProgrammaticScrollAnimator().HasRunningAnimation();
}

void PaintLayerScrollableArea::EnqueueOverscrollStartEventIfNeeded() {
  if (!GetLayoutBox()->IsOverscrollAreaParent() ||
      (RareData() && RareData()->in_active_overscroll_)) {
    return;
  }

  Element& overscroll_element = To<PseudoElement>(GetLayoutBox()->GetNode())
                                    ->UltimateOriginatingElement();
  Element* overscroll_container = overscroll_element.GetOverscrollContainer();

  EnsureRareData().in_active_overscroll_ = true;
  GetLayoutBox()->GetDocument().EnqueueOverscrollEvent(
      event_type_names::kOverscrollstart, overscroll_container,
      &overscroll_element, RareData()->is_currently_overscrolling_);
}

void PaintLayerScrollableArea::EnqueueOverscrollChangingEventIfNeeded() {
  if (!GetLayoutBox()->IsOverscrollAreaParent() || !RareData() ||
      !RareData()->in_active_overscroll_) {
    return;
  }

  Element& overscroll_element = To<PseudoElement>(GetLayoutBox()->GetNode())
                                    ->UltimateOriginatingElement();
  Element* overscroll_container = overscroll_element.GetOverscrollContainer();

  bool was_overscrolling = RareData()->is_currently_overscrolling_;
  // We should update the overscrolling value now, so that this and the "end"
  // event get the new value. This will also remain updated for the next
  // "start" event.
  RareData()->is_currently_overscrolling_ = [this]() {
    const cc::SnapContainerData* container_data = GetSnapContainerData();
    CHECK(container_data);
    CHECK_EQ(container_data->size(), 2u);

    CHECK(RareData()->scrollsnapchanging_target_ids_);
    cc::TargetSnapAreaElementIds target_snap_areas =
        *RareData()->scrollsnapchanging_target_ids_;
    const auto& first_target = container_data->at(0);

    return target_snap_areas.x != first_target.element_id ||
           target_snap_areas.y != first_target.element_id;
  }();

  if (was_overscrolling != RareData()->is_currently_overscrolling_) {
    overscroll_element.SetNeedsStyleRecalc(
        kLocalStyleChange,
        StyleChangeReasonForTracing::Create(style_change_reason::kPseudoClass));
    if (overscroll_container) {
      overscroll_container->SetNeedsStyleRecalc(
          kSubtreeStyleChange, StyleChangeReasonForTracing::Create(
                                   style_change_reason::kOverscroll));
    }
  }

  GetLayoutBox()->GetDocument().EnqueueOverscrollEvent(
      event_type_names::kOverscrollchanging, overscroll_container,
      &overscroll_element, RareData()->is_currently_overscrolling_);
}

void PaintLayerScrollableArea::EnqueueOverscrollFinishedEventIfNeeded(
    bool snap_changed) {
  if (!GetLayoutBox()->IsOverscrollAreaParent() || !RareData() ||
      !RareData()->in_active_overscroll_) {
    return;
  }

  Element& overscroll_element = To<PseudoElement>(GetLayoutBox()->GetNode())
                                    ->UltimateOriginatingElement();
  Element* overscroll_container = overscroll_element.GetOverscrollContainer();

  RareData()->in_active_overscroll_ = false;
  GetLayoutBox()->GetDocument().EnqueueOverscrollEvent(
      snap_changed ? event_type_names::kOverscrollend
                   : event_type_names::kOverscrollcancel,
      overscroll_container, &overscroll_element,
      RareData()->is_currently_overscrolling_);
}

gfx::Vector2d PaintLayerScrollableArea::ComputeScrollableSize() const {
  // Only an area with an associated scroll container has interior contents that
  // can move and therefore have a scrollable size.
  if (!GetLayoutBox() || !GetLayoutBox()->IsScrollContainer()) {
    return gfx::Vector2d();
  }

  gfx::Size contents_size = ContentsSize();

  Page* page = GetLayoutBox()->GetDocument().GetPage();
  DCHECK(page);
  TopDocumentRootScrollerController& controller =
      page->GlobalRootScrollerController();

  // The global root scroller should be clipped by the top LocalFrameView
  // rather than it's overflow clipping box. This is to ensure that content
  // exposed by hiding the URL bar at the bottom of the screen is visible.
  gfx::Size visible_size;
  if (this == controller.RootScrollerArea()) {
    visible_size = controller.RootScrollerVisibleArea();
  } else {
    visible_size = ToRoundedSize(
        GetLayoutBox()->OverflowClipRect(kIgnoreOverlayScrollbarSize).size);
  }

  // TODO(skobes): We should really ASSERT that contentSize >= visibleSize
  // when we are not the root layer, but we can't because contentSize is
  // based on stale scrollable overflow data (http://crbug.com/576933).
  contents_size.SetToMax(visible_size);

  return gfx::Vector2d(contents_size.width() - visible_size.width(),
                       contents_size.height() - visible_size.height());
}

gfx::Vector2d PaintLayerScrollableArea::ClampNonScrollableAxesOffsets(
    gfx::Vector2d offset) const {
  const PhysicalAxes scrollable_axes = ScrollableAxes();
  if (!(scrollable_axes & kPhysicalAxesHorizontal)) {
    offset.set_x(0);
  }
  if (!(scrollable_axes & kPhysicalAxesVertical)) {
    offset.set_y(0);
  }
  return offset;
}

}  // namespace blink
