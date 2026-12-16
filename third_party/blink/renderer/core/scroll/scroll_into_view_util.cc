// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/scroll/scroll_into_view_util.h"

#include <optional>
#include <tuple>

#include "third_party/blink/public/mojom/scroll/scroll_into_view_params.mojom-blink.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_scroll_axis.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_scroll_into_view_options.h"
#include "third_party/blink/renderer/core/dom/column_pseudo_element.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/scroll_marker_group_pseudo_element.h"
#include "third_party/blink/renderer/core/dom/scroll_marker_pseudo_element.h"
#include "third_party/blink/renderer/core/execution_context/security_context.h"
#include "third_party/blink/renderer/core/frame/frame.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/root_frame_viewport.h"
#include "third_party/blink/renderer/core/frame/visual_viewport.h"
#include "third_party/blink/renderer/core/html/html_frame_owner_element.h"
#include "third_party/blink/renderer/core/layout/geometry/axis.h"
#include "third_party/blink/renderer/core/layout/geometry/box_strut.h"
#include "third_party/blink/renderer/core/layout/geometry/physical_rect.h"
#include "third_party/blink/renderer/core/layout/layout_box.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/layout/map_coordinates_flags.h"
#include "third_party/blink/renderer/core/page/chrome_client.h"
#include "third_party/blink/renderer/core/page/frame_tree.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/scroll/scroll_alignment.h"
#include "third_party/blink/renderer/core/scroll/scroll_promise_resolver.h"
#include "third_party/blink/renderer/core/scroll/scrollable_area.h"
#include "third_party/blink/renderer/platform/geometry/physical_offset.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_set.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "ui/gfx/geometry/rect_f.h"

namespace blink {

namespace {

ScrollMarkerPseudoElement* FindScrollMarkerForTargetedScroll(
    Element* target_element,
    ScrollMarkerGroupPseudoElement* group) {
  if (!target_element || !group) {
    return nullptr;
  }
  if (auto* this_marker =
          DynamicTo<ScrollMarkerPseudoElement>(target_element)) {
    if (this_marker->ScrollMarkerGroup() == group) {
      return this_marker;
    }
  } else if (PseudoElement* scroll_marker =
                 target_element->GetPseudoElement(kPseudoIdScrollMarker)) {
    auto* marker = DynamicTo<ScrollMarkerPseudoElement>(scroll_marker);
    if (marker && marker->ScrollMarkerGroup() == group) {
      return marker;
    }
  }

  // The target may be the scroll container that `group` belongs to, e.g.
  // when a ::column::scroll-marker is activated the scroller itself is the
  // box being scrolled. There is no scroll target inside the scroller to map
  // to a scroll marker in that case. Searching backwards in layout order from
  // the scroller must also be avoided, since it would walk into the
  // ::scroll-marker-group box if it is laid out before the scroller and pick
  // up its last ::scroll-marker.
  if (target_element == &group->UltimateOriginatingElement()) {
    return nullptr;
  }

  LayoutObject* target_obj = target_element->GetLayoutObject();
  if (!target_obj) {
    return nullptr;
  }

  // Search for the scroll-marker before |target_element| in pre-order.
  ScrollMarkerPseudoElement* dom_marker = nullptr;
  for (LayoutObject* obj = target_obj->PreviousInPreOrder(); obj;
       obj = obj->PreviousInPreOrder()) {
    if (obj == group->UltimateOriginatingElement().GetLayoutObject()) {
      break;
    }
    auto* obj_node = obj->GetNode();
    if (!obj_node) {
      continue;
    }
    if (ScrollMarkerPseudoElement* marker_node =
            DynamicTo<ScrollMarkerPseudoElement>(obj_node)) {
      if (marker_node->ScrollMarkerGroup() == group) {
        dom_marker = marker_node;
        break;
      }
    } else if (auto* obj_element = DynamicTo<Element>(obj_node)) {
      if (ScrollMarkerPseudoElement* previous_marker =
              DynamicTo<ScrollMarkerPseudoElement>(
                  obj_element->GetPseudoElement(kPseudoIdScrollMarker))) {
        if (previous_marker->ScrollMarkerGroup() == group) {
          dom_marker = previous_marker;
          break;
        }
      }
    }
  }

  // We might have found a marker before |target_element| in DOM-order, but we
  // need to do one last check for whether the scroll target is within a
  // scroll-marker-generating ::column which might be preferable to the
  // already-found marker.
  const LayoutBox* containing_box = target_obj->ContainingScrollContainer();
  while (containing_box) {
    if (ScrollableArea* scrollable_area = containing_box->GetScrollableArea()) {
      if (scrollable_area->GetScrollMarkerGroup() == group) {
        break;
      }
    }
    containing_box = containing_box->ContainingScrollContainer();
  }

  if (!containing_box) {
    return dom_marker;
  }
  const Element* containing_element =
      DynamicTo<Element>(containing_box->GetNode());
  if (!containing_element) {
    return dom_marker;
  }
  const ColumnPseudoElementsVector* cols =
      containing_element->GetColumnPseudoElements();
  if (!cols) {
    return dom_marker;
  }
  const LayoutBox* target_box = target_element->GetLayoutBox();
  if (!target_box) {
    return dom_marker;
  }
  PhysicalRect scroll_target_rect = target_box->LocalToAncestorRect(
      target_box->PhysicalBorderBoxRect(), containing_box);
  ScrollableArea* current_scroll_area = containing_box->GetScrollableArea();
  if (current_scroll_area) {
    // Account for scroll translation.
    scroll_target_rect.Move(current_scroll_area->LocalToScrollOriginOffset());
  } else {
    NOTREACHED();
  }
  for (const ColumnPseudoElement* column_pseudo : *cols) {
    ScrollMarkerPseudoElement* column_marker =
        DynamicTo<ScrollMarkerPseudoElement>(
            column_pseudo->GetPseudoElement(kPseudoIdScrollMarker));
    const PhysicalRect& column_rect = column_pseudo->ColumnRect();
    if (column_marker && column_marker->ScrollMarkerGroup() == group &&
        column_rect.Intersects(scroll_target_rect)) {
      if (!dom_marker) {
        // We didn't have a scroll-marker from the DOM search to begin, the
        // ::column::scroll-marker we found will have to do.
        return column_marker;
      }
      // If we already had a marker from the initial DOM search,
      // we should figure out whether |dom_marker| belongs to an element that
      // was flowed the scroll-marker-generating ::column, in which case
      // |dom_marker| is the preferred scroll marker. Otherwise the
      // scroll-marker belonging to the ::column is preferred.
      LayoutBox* dom_marker_box =
          dom_marker->UltimateOriginatingElement().GetLayoutBox();
      if (!dom_marker_box) {
        return column_marker;
      }
      PhysicalRect dom_search_target_rect = dom_marker_box->LocalToAncestorRect(
          dom_marker_box->PhysicalBorderBoxRect(), containing_box);
      if (current_scroll_area) {
        dom_search_target_rect.Move(
            current_scroll_area->LocalToScrollOriginOffset());
      }
      return column_rect.Intersects(dom_search_target_rect) ? dom_marker
                                                            : column_marker;
    }
  }
  return dom_marker;
}

// Returns true if a scroll into view can continue to cause scrolling in the
// parent frame.
bool AllowedToPropagateToParent(
    const LocalFrame& from_frame,
    const mojom::blink::ScrollIntoViewParamsPtr& params) {
  // Focused editable scrolling (i.e. scroll an input the user tapped on)
  // always originates from a user action in the browser so it should always be
  // allowed to cross origins and we shouldn't stop it for policy or other
  // reasons.
  DCHECK(!params->for_focused_editable || params->cross_origin_boundaries);
  if (params->for_focused_editable)
    return true;

  // TODO(bokan): For now, we'll do the safe thing and just block all other
  // types of scrollIntoView from propagating out of a fenced frame but we may
  // need to loosen this if we find other critical use cases.
  // https://crbug.com/1324816.
  if (from_frame.IsFencedFrameRoot())
    return false;

  if (!params->cross_origin_boundaries) {
    Frame* parent_frame = from_frame.Tree().Parent();
    if (parent_frame &&
        !parent_frame->GetSecurityContext()->GetSecurityOrigin()->CanAccess(
            from_frame.GetSecurityContext()->GetSecurityOrigin())) {
      return false;
    }
  }

  if (params->type != mojom::blink::ScrollType::kProgrammatic)
    return true;

  if (!from_frame.GetDocument())
    return true;

  return !from_frame.GetDocument()->IsVerticalScrollEnforced();
}

// Anchor-positioned fixed boxes still need to move with the anchor when the
// frame scrolls (https://www.w3.org/TR/css-anchor-position/#scroll).
bool IsFixedToFrame(const LayoutBox& box) {
  return box.Style().GetPosition() == EPosition::kFixed &&
         box.Container() == box.View() &&
         !box.NeedsAnchorPositionScrollAdjustmentInX() &&
         !box.NeedsAnchorPositionScrollAdjustmentInY();
}

// Helper to return the parent LayoutBox, crossing local frame boundaries, that
// a scroll should bubble up to or nullptr if the local root has been reached.
// The return optional will be empty if the scroll is blocked from bubbling to
// the root.
std::optional<LayoutBox*> GetScrollParent(
    const LayoutBox& box,
    const mojom::blink::ScrollIntoViewParamsPtr& params) {
  bool is_fixed_to_frame = IsFixedToFrame(box);

  // Within a document scrolls bubble along the containing block chain but if
  // we're in a position:fixed element, we want to immediately bubble up across
  // the frame boundary since scrolling the frame won't affect the box's
  // position.
  if (box.ContainingBox() && !is_fixed_to_frame) {
    return box.ContainingBox();
  }

  // Otherwise, we're bubbling across a frame boundary. We may be
  // prevented from doing so for security or policy reasons. If so, we're
  // done.
  if (!AllowedToPropagateToParent(*box.GetFrame(), params))
    return std::nullopt;

  if (!box.GetFrame()->IsLocalRoot()) {
    // The parent is a local iframe, convert to the absolute coordinate space
    // of its document and continue from the owner's LayoutBox.
    HTMLFrameOwnerElement* owner_element = box.GetDocument().LocalOwner();
    DCHECK(owner_element);

    // A display:none iframe can have a LayoutView but its owner element won't
    // have a LayoutObject. If that happens, don't bubble the scroll.
    if (!owner_element->GetLayoutObject())
      return std::nullopt;

    return owner_element->GetLayoutObject()->EnclosingBox();
  }

  // If the owner is remote, the scroll must continue via IPC.
  DCHECK(box.GetFrame()->IsMainFrame() ||
         box.GetFrame()->Parent()->IsRemoteFrame());
  return nullptr;
}

ALWAYS_INLINE void AdjustRectToNotEmpty(PhysicalRect& rect) {
  if (rect.Width() <= 0) {
    rect.SetWidth(LayoutUnit(1));
  }
  if (rect.Height() <= 0) {
    rect.SetHeight(LayoutUnit(1));
  }
}

ALWAYS_INLINE bool AdjustRectAndParamsForParentFrame(
    const LayoutBox& current_box,
    const LayoutBox* next_box,
    PhysicalRect& absolute_rect_to_scroll,
    PhysicalBoxStrut& active_scroll_margin,
    mojom::blink::ScrollIntoViewParamsPtr& params) {
  // If the next box to scroll is in another frame, we need to convert the
  // scroll box to the new frame's absolute coordinates.
  if (next_box && next_box->View() != current_box.View()) {
    const PhysicalRect view_rect = current_box.View()->ViewRect();

    // Do not propagate the child element's scroll-margin into ancestor
    // documents; use the frame owner's scroll-margin (matching
    // RemoteFrame::ScrollRectToVisible).
    active_scroll_margin = next_box->Style().ScrollMarginStrut();

    // Clamp to the child frame's viewport so ancestors are only asked to reveal
    // a region within the child frame, matching
    // RemoteFrame::ScrollRectToVisible.
    if (params->for_focused_editable) {
      std::optional<PhysicalRect> mapped_rect =
          scroll_into_view_util::ClampAndMapRectToParentFrame(
              gfx::RectF(absolute_rect_to_scroll), gfx::RectF(view_rect),
              params, *current_box.View(), *next_box->View());
      if (!mapped_rect.has_value()) {
        return false;
      }
      absolute_rect_to_scroll = *mapped_rect;
    } else {
      absolute_rect_to_scroll.Intersect(view_rect);
      absolute_rect_to_scroll = current_box.View()->LocalToAncestorRect(
          absolute_rect_to_scroll, next_box->View(),
          {MapCoordinatesMode::kTraverseDocumentBoundaries});
    }
  }
  return true;
}

// Internal result structure for PerformBubblingScrollIntoView
struct BubblingScrollResult {
  std::optional<PhysicalRect> rect;
  bool did_scroll = false;
};

// Helper that reveals the given rect, given in absolute coordinates, by
// scrolling the given `box` LayoutBox and then all its ancestors up to the
// local root frame.  To continue the reveal through remote ancestors, use
// LayoutObject::ScrollRectToVisible. If the scroll bubbled up to the local
// root successfully, returns the updated absolute rect in the absolute
// coordinates of the local root. Otherwise returns an empty optional.
BubblingScrollResult PerformBubblingScrollIntoViewWithResult(
    const LayoutBox& box,
    const PhysicalRect& absolute_rect,
    mojom::blink::ScrollIntoViewParamsPtr& params,
    const PhysicalBoxStrut& scroll_margin,
    const LayoutObject* container,
    bool from_remote_frame,
    bool include_self,
    ScrollPromiseResolver* resolver) {
  DCHECK(params->type == mojom::blink::ScrollType::kProgrammatic ||
         params->type == mojom::blink::ScrollType::kUser);

  if (!box.GetFrameView()) {
    return BubblingScrollResult{};
  }

  PhysicalRect absolute_rect_to_scroll = absolute_rect;
  PhysicalBoxStrut active_scroll_margin = scroll_margin;
  bool any_actual_scroll = false;

  // TODO(bokan): Temporary, to track cross-origin scroll-into-view prevalence.
  // https://crbug.com/1339003.
  const SecurityOrigin* starting_frame_origin =
      box.GetFrame()->GetSecurityContext()->GetSecurityOrigin();

  const LayoutBox* current_box = &box;
  HeapHashSet<Member<const LayoutBox>> stop_at;
  if (const LayoutObject* halt_object =
          container && !container->IsDocumentElement()
              ? current_box->CommonAncestor(*container)
              : nullptr) {
    for (; halt_object; halt_object = halt_object->Parent()) {
      if (const LayoutBox* halt_box = DynamicTo<LayoutBox>(halt_object)) {
        stop_at.insert(halt_box);
      }
    }
  }

  const LayoutBox* previous_current_box = &box;
  while (current_box) {
    AdjustRectToNotEmpty(absolute_rect_to_scroll);

    // If we've reached the main frame's layout viewport (which is always set to
    // the global root scroller, see ViewportScrollCallback::SetScroller), if
    // this scroll-into-view is for focusing an editable. We do this so
    // that we can allow a smooth "scroll and zoom" animation to do the final
    // scroll in cases like scrolling a focused editable box into view.
    // TODO(bokan): Ensure a fenced frame doesn't get a global root scroller
    // and then remove the !IsInFencedFrameTree condition.
    // https://crbug.com/1314858
    if (!current_box->GetFrame()->IsInFencedFrameTree() &&
        params->for_focused_editable && current_box->IsGlobalRootScroller()) {
      break;
    }

    ScrollableArea* area_to_scroll = nullptr;
    if (include_self || current_box != &box) {
      area_to_scroll = scroll_into_view_util::GetScrollableAreaForLayoutBox(
          *current_box, params->make_visible_in_visual_viewport);
    }
    if (area_to_scroll) {
      if (ScrollMarkerGroupPseudoElement* group =
              area_to_scroll->GetScrollMarkerGroup()) {
        // TODO(crbug.com/380062280): Remove this when last targeted element is
        // properly tracked by each scrollable area.
        Node* target_node = previous_current_box->GetNode();
        Element* target_element = nullptr;
        if (target_node) {
          if (auto* element = DynamicTo<Element>(target_node)) {
            target_element = element;
          } else {
            target_element = target_node->ParentOrShadowHostElement();
          }
        }
        if (ScrollMarkerPseudoElement* marker =
                FindScrollMarkerForTargetedScroll(target_element, group)) {
          group->PinSelectedMarker(marker, /*apply_snap_alignment=*/true);
        } else {
          group->UnPinSelectedMarker();
        }
      }
      ScrollOffset scroll_before = area_to_scroll->GetScrollOffset();

      absolute_rect_to_scroll = area_to_scroll->ScrollIntoView(
          absolute_rect_to_scroll, active_scroll_margin, params,
          resolver ? resolver->CreateActiveScrollTracker() : nullptr);

      // TODO(bokan): Temporary, to track cross-origin scroll-into-view
      // prevalence. https://crbug.com/1339003.
      // If this is for a scroll sequence, GetScrollOffset won't change until
      // all the animations in the sequence are run which happens
      // asynchronously after this method returns. Thus, for scroll sequences,
      // check instead if an entry was added to the sequence which occurs only
      // if the scroll offset is changed as a result of ScrollIntoView.
      bool scroll_changed = area_to_scroll->GetScrollOffset() != scroll_before;
      if (scroll_changed) {
        any_actual_scroll = true;
      }
      if (scroll_changed && !params->for_focused_editable &&
          params->type == mojom::blink::ScrollType::kProgrammatic) {
        const SecurityOrigin* current_frame_origin =
            current_box->GetFrame()->GetSecurityContext()->GetSecurityOrigin();
        if (!current_frame_origin->CanAccess(starting_frame_origin) ||
            from_remote_frame) {
          // ScrollIntoView caused a visible scroll in an origin that can't be
          // accessed from where the ScrollIntoView was initiated.
          DCHECK(params->cross_origin_boundaries);
          UseCounter::Count(
              current_box->GetFrame()->LocalFrameRoot().GetDocument(),
              WebFeature::kCrossOriginScrollIntoView);
        }
      }
      previous_current_box = current_box;
    }

    bool is_fixed_to_frame = IsFixedToFrame(*current_box);

    VisualViewport& visual_viewport =
        current_box->GetFrame()->GetPage()->GetVisualViewport();
    if (is_fixed_to_frame && params->make_visible_in_visual_viewport) {
      // If we're in a position:fixed element, scrolling the layout viewport
      // won't have any effect and would be wrong so we want to bubble up to
      // the layout viewport's parent. For subframes that's the frame's owner.
      // For the main frame that's the visual viewport but it isn't associated
      // with a LayoutBox so we just scroll it here as a special case.
      // Note: In non-fixed cases, the visual viewport will have been scrolled
      // by the frame scroll via the RootFrameViewport
      // (GetFrameView()->GetScrollableArea() above).
      if (current_box->GetFrame()->IsMainFrame() &&
          visual_viewport.IsActiveViewport()) {
        ScrollOffset viewport_scroll_before = visual_viewport.GetScrollOffset();
        absolute_rect_to_scroll =
            current_box->GetFrame()
                ->GetPage()
                ->GetVisualViewport()
                .ScrollIntoView(
                    absolute_rect_to_scroll, active_scroll_margin, params,
                    resolver ? resolver->CreateActiveScrollTracker() : nullptr);
        if (visual_viewport.GetScrollOffset() != viewport_scroll_before) {
          any_actual_scroll = true;
        }
      }

      // TODO(bokan): To be correct we should continue to bubble the scroll
      // from a subframe since ancestor frames can still scroll the element
      // into view. However, making that change had some compat-impact so we
      // intentionally keep this behavior for now while
      // https://crbug.com/1334265 is resolved.

      // Breaking out of the loop from a non-local-root subframe would return
      // unconverted subframe coordinates and skip
      // AdjustRectAndParamsForParentFrame.
      if (!current_box->GetFrame()->IsLocalRoot()) {
        return BubblingScrollResult{std::nullopt, any_actual_scroll};
      }
      break;
    }

    // If the scroll was stopped prior to reaching the local root, we cannot
    // return a rect since the caller cannot know which frame it's relative to.
    std::optional<LayoutBox*> next_box_opt =
        GetScrollParent(*current_box, params);
    if (!next_box_opt) {
      return BubblingScrollResult{std::nullopt, any_actual_scroll};
    }

    LayoutBox* next_box = *next_box_opt;

    if (container) {
      // If we just found a scrolling container that is or contains the
      // requested container, stop scrolling.
      // Additionally stop scrolling if we would continue on to scroll a
      // different frame.
      // TODO(crbug.com/416730010): Revisit this if we allow passing a
      // container from a different document.
      if ((area_to_scroll &&
           stop_at.Contains(current_box)) ||
          (next_box && next_box->GetFrame() != current_box->GetFrame())) {
        return BubblingScrollResult{std::nullopt, any_actual_scroll};
      }
    }

    if (!AdjustRectAndParamsForParentFrame(*current_box, next_box,
                                           absolute_rect_to_scroll,
                                           active_scroll_margin, params)) {
      return BubblingScrollResult{std::nullopt, any_actual_scroll};
    }

    current_box = next_box;
  }

  return BubblingScrollResult{absolute_rect_to_scroll, any_actual_scroll};
}

struct LayoutRange {
  LayoutRange(LayoutUnit range_start, LayoutUnit range_end)
      : start(range_start), end(range_end) {}

  LayoutUnit Length() const { return end - start; }
  LayoutUnit start;
  LayoutUnit end;
};

LayoutRange IntersectRange(const LayoutRange& a, const LayoutRange& b) {
  return LayoutRange(std::max(a.start, b.start), std::min(a.end, b.end));
}

// Full intersection if one range completely encapsulates the other
bool FullyIntersects(const LayoutRange& a, const LayoutRange& b) {
  LayoutRange intersection = IntersectRange(a, b);
  return intersection.Length() == a.Length() ||
         intersection.Length() == b.Length();
}

bool PartiallyIntersects(const LayoutRange& a, const LayoutRange& b) {
  return IntersectRange(a, b).Length() > 0;
}

LayoutRange RangeFrom(const PhysicalRect& rect, PhysicalAxis axis) {
  if (axis == PhysicalAxis::kHorizontal) {
    return LayoutRange(rect.X(), rect.Right());
  }
  return LayoutRange(rect.Y(), rect.Bottom());
}

// Return the scroll behavior from |alignment| for |axis| given the
// visible scrollport, and rectangle to be exposed with and without margins.
// We want to include the margin for deciding whether it is fully visible,
// but exclude it when determining if the element is partially visible or
// completely hidden in that axis.
mojom::blink::ScrollAlignment::Behavior CalculateScrollAlignment(
    const mojom::blink::ScrollAlignment& alignment,
    PhysicalAxis axis,
    const PhysicalRect& scrollport,
    const PhysicalRect& expose_rect_no_margin,
    const PhysicalRect& expose_rect) {
  LayoutRange scrollport_range = RangeFrom(scrollport, axis);
  if (FullyIntersects(scrollport_range, RangeFrom(expose_rect, axis))) {
    // If the rectangle is fully visible with its expected scroll margin,
    // or is bigger than the visible area,
    // use the specified visible behavior.
    return alignment.rect_visible;
  }
  if (PartiallyIntersects(scrollport_range,
                          RangeFrom(expose_rect_no_margin, axis))) {
    // If the rectangle is partially visible,
    // use the specified partial behavior.
    return alignment.rect_partial;
  }
  return alignment.rect_hidden;
}

V8ScrollLogicalPosition::Enum ResolveAutoAlignment(
    V8ScrollAxis::Enum axis,
    cc::SnapAlignment snap_alignment) {
  CHECK(axis == V8ScrollAxis::Enum::kBlock ||
        axis == V8ScrollAxis::Enum::kInline);

  if (RuntimeEnabledFeatures::ScrollIntoViewAlignAutoEnabled() &&
      snap_alignment != cc::SnapAlignment::kNone) {
    return scroll_into_view_util::SnapAlignmentToV8ScrollLogicalPosition(
        snap_alignment);
  }

  return axis == V8ScrollAxis::Enum::kBlock
             ? V8ScrollLogicalPosition::Enum::kStart
             : V8ScrollLogicalPosition::Enum::kNearest;
}

}  // namespace

namespace scroll_into_view_util {

ScrollableArea* GetScrollableAreaForLayoutBox(
    const LayoutBox& box,
    bool make_visible_in_visual_viewport) {
  if (box.IsScrollContainer() && !box.IsLayoutView()) {
    return box.GetScrollableArea();
  } else if (!box.ContainingBox()) {
    return make_visible_in_visual_viewport
               ? box.GetFrameView()->GetScrollableArea()
               : box.GetFrameView()->LayoutViewport();
  }
  return nullptr;
}

bool ScrollRectToVisible(const LayoutObject& layout_object,
                         const PhysicalRect& absolute_rect_to_scroll,
                         mojom::blink::ScrollIntoViewParamsPtr params,
                         const LayoutObject* container,
                         bool from_remote_frame,
                         bool include_self,
                         ScrollPromiseResolver* resolver) {
  LayoutBox* enclosing_box = layout_object.EnclosingBox();
  if (!enclosing_box) {
    return false;
  }
  // If we've already skipped the layout object, we shouldn't skip scrolling
  // an ancestor scrolling container.
  if (layout_object != enclosing_box) {
    include_self = true;
  }

  LocalFrame* frame = layout_object.GetFrame();

  params->is_for_scroll_sequence |=
      params->type == mojom::blink::ScrollType::kProgrammatic;

  const PhysicalBoxStrut scroll_margin =
      layout_object.Style().ScrollMarginStrut();
  BubblingScrollResult result = PerformBubblingScrollIntoViewWithResult(
      *enclosing_box, absolute_rect_to_scroll, params, scroll_margin, container,
      from_remote_frame, include_self, resolver);
  // If the scroll into view stopped early (i.e. before the local root),
  // there's no need to continue bubbling or finishing a scroll focused
  // editable into view.
  if (!result.rect) {
    return result.did_scroll;
  }

  LocalFrame& local_root = frame->LocalFrameRoot();
  LocalFrameView* local_root_view = local_root.View();

  if (!local_root_view) {
    return result.did_scroll;
  }

  if (!local_root.IsOutermostMainFrame()) {
    // Continue the scroll via IPC if there's a remote ancestor.
    if (AllowedToPropagateToParent(local_root, params)) {
      local_root_view->ScrollRectToVisibleInRemoteParent(*result.rect,
                                                         std::move(params));
    }
  } else if (params->for_focused_editable) {
    // If we're scrolling a focused editable into view, once we reach the main
    // frame we need to perform an animated scroll and zoom to bring the
    // editable into a legible size.
    gfx::RectF caret_rect_in_root_frame(*result.rect);
    DCHECK(!caret_rect_in_root_frame.IsEmpty());
    local_root.GetPage()->GetChromeClient().FinishScrollFocusedEditableIntoView(
        caret_rect_in_root_frame, std::move(params));
  }

  return result.did_scroll;
}

gfx::RectF FocusedEditableBoundsFromParams(
    const gfx::RectF& caret_rect,
    const mojom::blink::ScrollIntoViewParamsPtr& params) {
  DCHECK(params->for_focused_editable);
  DCHECK(!params->for_focused_editable->size.IsEmpty());

  gfx::PointF editable_location =
      caret_rect.origin() + params->for_focused_editable->relative_location;
  return gfx::RectF(editable_location, params->for_focused_editable->size);
}

std::optional<PhysicalRect> ClampAndMapRectToParentFrame(
    const gfx::RectF& rect_in_src,
    const gfx::RectF& frame_bounds,
    mojom::blink::ScrollIntoViewParamsPtr& params,
    const LayoutObject& src_frame,
    const LayoutView& dest_frame) {
  // The source frame will be a LayoutView if the conversion is local or a
  // LayoutEmbeddedContent if we're crossing a remote boundary.
  DCHECK(src_frame.IsLayoutView() || src_frame.IsLayoutEmbeddedContent());

  gfx::RectF clamped_rect = rect_in_src;
  clamped_rect.Intersect(frame_bounds);

  if (auto& focused_editable = params->for_focused_editable) {
    if (rect_in_src.IsEmpty()) {
      return std::nullopt;
    }
    const gfx::PointF editable_origin =
        rect_in_src.origin() + focused_editable->relative_location;
    gfx::RectF clamped_editable_rect(editable_origin, focused_editable->size);
    clamped_editable_rect.Intersect(frame_bounds);
    if (clamped_editable_rect.IsEmpty()) {
      return std::nullopt;
    }
    // Preserve scrolling when the editable is visible inside the frame but the
    // caret sits on the right/bottom boundary or is clipped outside the frame.
    if (clamped_rect.IsEmpty()) {
      clamped_rect = rect_in_src;
      clamped_rect.AdjustToFit(clamped_editable_rect);
    }

    PhysicalRect editable_bounds_in_dest = src_frame.LocalToAncestorRect(
        PhysicalRect::EnclosingRect(clamped_editable_rect), &dest_frame,
        {MapCoordinatesMode::kTraverseDocumentBoundaries});
    PhysicalRect caret_rect_in_dest = src_frame.LocalToAncestorRect(
        PhysicalRect::EnclosingRect(clamped_rect), &dest_frame,
        {MapCoordinatesMode::kTraverseDocumentBoundaries});
    if (editable_bounds_in_dest.IsEmpty() || caret_rect_in_dest.IsEmpty()) {
      return std::nullopt;
    }

    focused_editable->relative_location = gfx::Vector2dF(
        editable_bounds_in_dest.offset - caret_rect_in_dest.offset);
    focused_editable->size = gfx::SizeF(editable_bounds_in_dest.size);
    return caret_rect_in_dest;
  }

  return src_frame.LocalToAncestorRect(
      PhysicalRect::EnclosingRect(clamped_rect), &dest_frame,
      {MapCoordinatesMode::kTraverseDocumentBoundaries});
}

mojom::blink::ScrollIntoViewParamsPtr CreateScrollIntoViewParams(
    const mojom::blink::ScrollAlignment& align_x,
    const mojom::blink::ScrollAlignment& align_y,
    mojom::blink::ScrollType scroll_type,
    bool make_visible_in_visual_viewport,
    mojom::blink::ScrollBehavior scroll_behavior,
    bool is_for_scroll_sequence,
    bool cross_origin_boundaries) {
  auto params = mojom::blink::ScrollIntoViewParams::New();
  params->align_x = mojom::blink::ScrollAlignment::New(align_x);
  params->align_y = mojom::blink::ScrollAlignment::New(align_y);
  params->type = scroll_type;
  params->make_visible_in_visual_viewport = make_visible_in_visual_viewport;
  params->behavior = scroll_behavior;
  params->is_for_scroll_sequence = is_for_scroll_sequence;
  params->cross_origin_boundaries = cross_origin_boundaries;
  return params;
}

mojom::blink::ScrollAlignment ResolveToPhysicalAlignment(
    V8ScrollLogicalPosition::Enum inline_alignment,
    V8ScrollLogicalPosition::Enum block_alignment,
    PhysicalAxis axis,
    const ComputedStyle& computed_style) {
  bool is_horizontal_writing_mode = computed_style.IsHorizontalWritingMode();
  V8ScrollLogicalPosition::Enum alignment =
      ((axis == PhysicalAxis::kHorizontal && is_horizontal_writing_mode) ||
       (axis == PhysicalAxis::kVertical && !is_horizontal_writing_mode))
          ? inline_alignment
          : block_alignment;

  if (alignment == V8ScrollLogicalPosition::Enum::kCenter) {
    return ScrollAlignment::CenterAlways();
  }
  if (alignment == V8ScrollLogicalPosition::Enum::kNearest) {
    return ScrollAlignment::ToEdgeIfNeeded();
  }
  if (alignment == V8ScrollLogicalPosition::Enum::kStart) {
    PhysicalToLogical<const mojom::blink::ScrollAlignment& (*)()> to_logical(
        computed_style.GetWritingDirection(), ScrollAlignment::TopAlways,
        ScrollAlignment::RightAlways, ScrollAlignment::BottomAlways,
        ScrollAlignment::LeftAlways);
    if (axis == PhysicalAxis::kHorizontal) {
      return is_horizontal_writing_mode ? (*to_logical.InlineStart())()
                                        : (*to_logical.BlockStart())();
    } else {
      return is_horizontal_writing_mode ? (*to_logical.BlockStart())()
                                        : (*to_logical.InlineStart())();
    }
  }
  if (alignment == V8ScrollLogicalPosition::Enum::kEnd) {
    PhysicalToLogical<const mojom::blink::ScrollAlignment& (*)()> to_logical(
        computed_style.GetWritingDirection(), ScrollAlignment::TopAlways,
        ScrollAlignment::RightAlways, ScrollAlignment::BottomAlways,
        ScrollAlignment::LeftAlways);
    if (axis == PhysicalAxis::kHorizontal) {
      return is_horizontal_writing_mode ? (*to_logical.InlineEnd())()
                                        : (*to_logical.BlockEnd())();
    } else {
      return is_horizontal_writing_mode ? (*to_logical.BlockEnd())()
                                        : (*to_logical.InlineEnd())();
    }
  }

  // Default values
  if (is_horizontal_writing_mode) {
    return (axis == PhysicalAxis::kHorizontal)
               ? ScrollAlignment::ToEdgeIfNeeded()
               : ScrollAlignment::TopAlways();
  }
  return (axis == PhysicalAxis::kHorizontal)
             ? ScrollAlignment::LeftAlways()
             : ScrollAlignment::ToEdgeIfNeeded();
}

V8ScrollLogicalPosition::Enum SnapAlignmentToV8ScrollLogicalPosition(
    cc::SnapAlignment alignment) {
  switch (alignment) {
    case cc::SnapAlignment::kNone:
      return V8ScrollLogicalPosition::Enum::kNearest;
    case cc::SnapAlignment::kStart:
      return V8ScrollLogicalPosition::Enum::kStart;
    case cc::SnapAlignment::kEnd:
      return V8ScrollLogicalPosition::Enum::kEnd;
    case cc::SnapAlignment::kCenter:
      return V8ScrollLogicalPosition::Enum::kCenter;
  }
}

mojom::blink::ScrollIntoViewParamsPtr CreateScrollIntoViewParams(
    const ScrollIntoViewOptions& options,
    const ComputedStyle& computed_style) {
  mojom::blink::ScrollBehavior behavior = mojom::blink::ScrollBehavior::kAuto;
  if (options.behavior().AsEnum() == V8ScrollBehavior::Enum::kSmooth) {
    behavior = mojom::blink::ScrollBehavior::kSmooth;
  }
  if (options.behavior() == V8ScrollBehavior::Enum::kInstant) {
    behavior = mojom::blink::ScrollBehavior::kInstant;
  }

  V8ScrollLogicalPosition::Enum block_align = options.block().AsEnum();
  if (block_align == V8ScrollLogicalPosition::Enum::kAuto) {
    block_align = ResolveAutoAlignment(
        V8ScrollAxis::Enum::kBlock,
        computed_style.GetScrollSnapAlign().alignment_block);
  }

  V8ScrollLogicalPosition::Enum inline_align =
      options.inlinePosition().AsEnum();
  if (inline_align == V8ScrollLogicalPosition::Enum::kAuto) {
    inline_align = ResolveAutoAlignment(
        V8ScrollAxis::Enum::kInline,
        computed_style.GetScrollSnapAlign().alignment_inline);
  }

  auto align_x = ResolveToPhysicalAlignment(
      inline_align, block_align, PhysicalAxis::kHorizontal, computed_style);
  auto align_y = ResolveToPhysicalAlignment(
      inline_align, block_align, PhysicalAxis::kVertical, computed_style);

  mojom::blink::ScrollIntoViewParamsPtr params =
      CreateScrollIntoViewParams(align_x, align_y);
  params->behavior = behavior;
  return params;
}

ScrollOffset GetScrollOffsetToExpose(
    const ScrollableArea& scroll_area,
    const PhysicalRect& local_expose_rect,
    const PhysicalBoxStrut& expose_scroll_margin,
    const mojom::blink::ScrollAlignment& align_x,
    const mojom::blink::ScrollAlignment& align_y) {
  // Represent the rect in the container's scroll-origin coordinate.
  PhysicalRect expose_rect_no_margin = local_expose_rect;
  expose_rect_no_margin.Move(scroll_area.LocalToScrollOriginOffset());
  PhysicalRect scroll_origin_to_expose_rect = expose_rect_no_margin;
  scroll_origin_to_expose_rect.Expand(expose_scroll_margin);
  // Prevent degenerate cases by giving the visible rect a minimum non-0 size.
  PhysicalRect non_zero_visible_rect =
      scroll_area.VisibleScrollSnapportRect(kExcludeScrollbars);
  ScrollOffset current_scroll_offset = scroll_area.GetScrollOffset();
  LayoutUnit minimum_layout_unit;
  minimum_layout_unit.SetRawValue(1);
  if (non_zero_visible_rect.Width() <= LayoutUnit()) {
    non_zero_visible_rect.SetWidth(minimum_layout_unit);
  }
  if (non_zero_visible_rect.Height() <= LayoutUnit()) {
    non_zero_visible_rect.SetHeight(minimum_layout_unit);
  }

  // Determine the appropriate X behavior.
  mojom::blink::ScrollAlignment::Behavior scroll_x = CalculateScrollAlignment(
      align_x, PhysicalAxis::kHorizontal, non_zero_visible_rect,
      expose_rect_no_margin, scroll_origin_to_expose_rect);

  if (scroll_x == mojom::blink::ScrollAlignment::Behavior::kClosestEdge) {
    // Closest edge is the right in two cases:
    // (1) exposeRect to the right of and smaller than nonZeroVisibleRect
    // (2) exposeRect to the left of and larger than nonZeroVisibleRect
    if ((scroll_origin_to_expose_rect.Right() > non_zero_visible_rect.Right() &&
         scroll_origin_to_expose_rect.Width() <
             non_zero_visible_rect.Width()) ||
        (scroll_origin_to_expose_rect.Right() < non_zero_visible_rect.Right() &&
         scroll_origin_to_expose_rect.Width() >
             non_zero_visible_rect.Width())) {
      scroll_x = mojom::blink::ScrollAlignment::Behavior::kRight;
    }
  }

  // Determine the appropriate Y behavior.
  mojom::blink::ScrollAlignment::Behavior scroll_y = CalculateScrollAlignment(
      align_y, PhysicalAxis::kVertical, non_zero_visible_rect,
      expose_rect_no_margin, scroll_origin_to_expose_rect);

  if (scroll_y == mojom::blink::ScrollAlignment::Behavior::kClosestEdge) {
    // Closest edge is the bottom in two cases:
    // (1) exposeRect below and smaller than nonZeroVisibleRect
    // (2) exposeRect above and larger than nonZeroVisibleRect
    if ((scroll_origin_to_expose_rect.Bottom() >
             non_zero_visible_rect.Bottom() &&
         scroll_origin_to_expose_rect.Height() <
             non_zero_visible_rect.Height()) ||
        (scroll_origin_to_expose_rect.Bottom() <
             non_zero_visible_rect.Bottom() &&
         scroll_origin_to_expose_rect.Height() >
             non_zero_visible_rect.Height())) {
      scroll_y = mojom::blink::ScrollAlignment::Behavior::kBottom;
    }
  }

  // We would like calculate the ScrollPosition to move
  // |scroll_origin_to_expose_rect| inside the scroll_snapport, which is based
  // on the scroll_origin of the scroller.
  non_zero_visible_rect.Move(
      -PhysicalOffset::FromVector2dFRound(current_scroll_offset));

  // Given the X behavior, compute the X coordinate.
  float x;
  if (scroll_x == mojom::blink::ScrollAlignment::Behavior::kNoScroll) {
    x = current_scroll_offset.x();
  } else if (scroll_x == mojom::blink::ScrollAlignment::Behavior::kRight) {
    x = (scroll_origin_to_expose_rect.Right() - non_zero_visible_rect.Right())
            .ToFloat();
  } else if (scroll_x == mojom::blink::ScrollAlignment::Behavior::kCenter) {
    x = ((scroll_origin_to_expose_rect.X() +
          scroll_origin_to_expose_rect.Right() -
          (non_zero_visible_rect.X() + non_zero_visible_rect.Right())) /
         2)
            .ToFloat();
  } else {
    x = (scroll_origin_to_expose_rect.X() - non_zero_visible_rect.X())
            .ToFloat();
  }

  // Given the Y behavior, compute the Y coordinate.
  float y;
  if (scroll_y == mojom::blink::ScrollAlignment::Behavior::kNoScroll) {
    y = current_scroll_offset.y();
  } else if (scroll_y == mojom::blink::ScrollAlignment::Behavior::kBottom) {
    y = (scroll_origin_to_expose_rect.Bottom() - non_zero_visible_rect.Bottom())
            .ToFloat();
  } else if (scroll_y == mojom::blink::ScrollAlignment::Behavior::kCenter) {
    y = ((scroll_origin_to_expose_rect.Y() +
          scroll_origin_to_expose_rect.Bottom() -
          (non_zero_visible_rect.Y() + non_zero_visible_rect.Bottom())) /
         2)
            .ToFloat();
  } else {
    y = (scroll_origin_to_expose_rect.Y() - non_zero_visible_rect.Y())
            .ToFloat();
  }

  return ScrollOffset(x, y);
}

mojom::blink::ScrollAlignment PhysicalAlignmentFromSnapAlignStyle(
    const LayoutObject& object,
    PhysicalAxis axis) {
  cc::ScrollSnapAlign snap = object.Style().GetScrollSnapAlign();
  return ResolveToPhysicalAlignment(
      SnapAlignmentToV8ScrollLogicalPosition(snap.alignment_inline),
      SnapAlignmentToV8ScrollLogicalPosition(snap.alignment_block), axis,
      object.Style());
}

}  // namespace scroll_into_view_util

}  // namespace blink
