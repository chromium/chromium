// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/overscroll/overscroll_area_tracker.h"

#include "cc/input/scroll_snap_data.h"
#include "third_party/blink/renderer/core/css/style_change_reason.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/dom_node_ids.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/flat_tree_traversal.h"
#include "third_party/blink/renderer/core/dom/node.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/html/html_capability_element_base.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/layout/layout_box.h"
#include "third_party/blink/renderer/core/paint/paint_layer_scrollable_area.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/platform/graphics/compositor_element_id.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {

namespace {

PaintLayerScrollableArea* GetScrollableAreaFor(Element* overscroll_area) {
  auto* overscroll_area_parent =
      overscroll_area->GetPseudoElement(kPseudoIdOverscrollAreaParent);
  if (!overscroll_area_parent) {
    return nullptr;
  }
  auto* overscroll_area_object =
      DynamicTo<LayoutBox>(overscroll_area_parent->GetLayoutObject());
  if (!overscroll_area_object) {
    return nullptr;
  }
  return DynamicTo<PaintLayerScrollableArea>(
      overscroll_area_object->GetScrollableArea());
}

const cc::SnapAreaData* FindSnapAreaForNode(
    const cc::SnapContainerData& container_data,
    const Node& node) {
  DOMNodeId dom_node_id = DOMNodeIds::ExistingIdForNode(&node);
  if (dom_node_id == kInvalidDOMNodeId) {
    return nullptr;
  }
  const CompositorElementId element_id =
      CompositorElementIdFromDOMNodeId(dom_node_id);
  for (size_t i = 0; i < container_data.size(); ++i) {
    if (container_data.at(i).element_id == element_id) {
      return &container_data.at(i);
    }
  }
  return nullptr;
}

ScrollOffset ComputeOpenScrollOffset(
    const PaintLayerScrollableArea& scrollable_area,
    const gfx::RectF& target_rect) {
  const gfx::PointF scroll_origin(scrollable_area.ScrollOrigin());
  const PhysicalSize box_size =
      scrollable_area.GetLayoutBox()->PhysicalContentBoxRect().size;

  // `[min(start, end), max(start, end)]` is the range of scroll offsets that
  // align `target_rect` with `box_size` (or cover `box_size` when `target_rect`
  // is larger). Clamping 0 to this range yields the minimal scroll from the
  // origin to open the area: 0 on the non-opening axis (even if the area
  // overflows that axis) and the adjacent edge offset on the opening axis.
  float start_x = target_rect.x() - scroll_origin.x();
  float end_x =
      target_rect.right() - box_size.width.ToFloat() - scroll_origin.x();
  float start_y = target_rect.y() - scroll_origin.y();
  float end_y =
      target_rect.bottom() - box_size.height.ToFloat() - scroll_origin.y();

  float open_x =
      std::clamp(0.f, std::min(start_x, end_x), std::max(start_x, end_x));
  float open_y =
      std::clamp(0.f, std::min(start_y, end_y), std::max(start_y, end_y));

  ScrollOffset new_offset;
  if (open_x != 0.f || open_y != 0.f) {
    if (std::abs(open_x) > std::abs(open_y)) {
      new_offset.set_x(open_x);
    } else {
      new_offset.set_y(open_y);
    }
  } else {
    // Fallback when `target_rect` already surrounds the origin on both axes.
    float min_x_offset = std::min(start_x, 0.f);
    float min_y_offset = std::min(start_y, 0.f);
    float max_x_offset = std::max(end_x, 0.f);
    float max_y_offset = std::max(end_y, 0.f);
    if (std::max(-min_x_offset, max_x_offset) >
        std::max(-min_y_offset, max_y_offset)) {
      new_offset.set_x(-min_x_offset >= max_x_offset ? min_x_offset
                                                     : max_x_offset);
    } else {
      new_offset.set_y(-min_y_offset >= max_y_offset ? min_y_offset
                                                     : max_y_offset);
    }
  }
  return new_offset;
}

void ScrollTo(PaintLayerScrollableArea* scrollable_area, ScrollOffset offset) {
  // Snap on both axes to ensure target snap area element IDs are updated on
  // both axes even for single-axis scrolls or no-op offsets.
  std::unique_ptr<cc::SnapSelectionStrategy> strategy =
      cc::SnapSelectionStrategy::CreateForEndPosition(
          scrollable_area->ScrollOffsetToPosition(offset),
          /*scrolled_x=*/true, /*scrolled_y=*/true);
  std::optional<gfx::PointF> snap_point =
      scrollable_area->GetSnapPositionAndSetTarget(*strategy);
  if (snap_point.has_value()) {
    offset = scrollable_area->ScrollPositionToOffset(snap_point.value());
  }

  scrollable_area->SetScrollOffset(offset,
                                   mojom::blink::ScrollType::kProgrammatic,
                                   cc::ScrollSourceType::kAbsoluteScroll,
                                   mojom::blink::ScrollBehavior::kAuto);
}

void AdjustAreaOrContentInertness(const Element& element,
                                  const ComputedStyle& parent_style,
                                  std::optional<bool>& html_inert,
                                  bool& can_escape_overscroll_inertness) {
  Element* parent = FlatTreeTraversal::ParentElement(element);
  if (!parent) {
    return;
  }

  auto* tracker = parent->GetOverscrollAreaTracker();

  if (element.IsValidOverscrollArea()) {
    // A closed overscroll area is always inert. An open overscroll area is
    // inert if another overscroll area above it in visual stacking order is
    // open.
    if (!element.MatchesOverscrollOpen()) {
      html_inert = true;
      can_escape_overscroll_inertness = !parent_style.IsInert();
    } else {
      CHECK(tracker);
      if (tracker->HasOpenAreaAbove(&element)) {
        html_inert = true;
      }
    }
    return;
  }

  // Regular content of an overscroll container is inerted when any of its
  // overscroll areas are open.
  if (tracker && tracker->HasAnyOpenArea()) {
    html_inert = true;
  }
}

void AdjustInvokerInertness(const Element& element,
                            const ComputedStyle& parent_style,
                            std::optional<bool>& html_inert) {
  if (html_inert.has_value() || !parent_style.CanEscapeOverscrollInertness()) {
    return;
  }

  auto* html_element = DynamicTo<HTMLElement>(&element);
  if (!html_element || !html_element->CanBeCommandInvoker()) {
    return;
  }

  // Command invokers are declaratively bound via HTML attributes (command and
  // commandfor) per the HTML Command Buttons specification.
  CommandEventType command = HTMLElement::GetCommandEventType(
      html_element->FastGetAttribute(html_names::kCommandAttr),
      html_element->GetExecutionContext());
  if (command != CommandEventType::kToggleOverscroll) {
    return;
  }

  Element* target = html_element->commandForElement();
  if (!target || target->GetTreeScope() != html_element->GetTreeScope()) {
    return;
  }

  Element* container = target->GetOverscrollContainer();
  if (!container) {
    return;
  }

  auto* tracker = container->GetOverscrollAreaTracker();
  CHECK(tracker);
  if (tracker->ShouldRemoveInertness(html_element, target)) {
    html_inert = false;
  }
}

}  // namespace

OverscrollAreaTracker::OverscrollAreaTracker(Element* element)
    : PostLayoutSnapshotClient(element->GetDocument().GetFrame()),
      container_(element) {}

void OverscrollAreaTracker::AddOverscroll(Element* element) {
  CHECK(!element->GetOverscrollContainer());
  DCHECK(element->isConnected());
  element->SetOverscrollContainer(container_);
  overscroll_members_.push_back(element);
  container_->SetNeedsReattachLayoutTree();
  needs_dom_sort_ = overscroll_members_.size() > 1;
}

const VectorOf<Element>& OverscrollAreaTracker::DOMSortedElements() {
  if (needs_dom_sort_) {
    std::sort(overscroll_members_.begin(), overscroll_members_.end(),
              [](const Member<Element>& a, const Member<Element>& b) {
                return a->compareDocumentPosition(b) &
                       Node::kDocumentPositionFollowing;
              });
    needs_dom_sort_ = false;
  }
  return overscroll_members_;
}

// static
bool OverscrollAreaTracker::ShouldBeOverscrollArea(Element& element) {
  if (!element.FastHasAttribute(html_names::kOverscrollareaAttr) ||
      !RuntimeEnabledFeatures::OverscrollAreasEnabled(
          element.GetExecutionContext()) ||
      IsA<HTMLCapabilityElementBase>(element)) {
    return false;
  }
  const ComputedStyle* parent_style = element.ParentComputedStyle();
  if (!parent_style || parent_style->EffectiveOverscrollContainerType() ==
                           EOverscrollContainerType::kNone) {
    return false;
  }
  Element* parent = FlatTreeTraversal::ParentElement(element);
  if (!parent || parent->GetTreeScope() != element.GetTreeScope()) {
    return false;
  }
  if (element.IsInTopLayer()) {
    return false;
  }
  return element.GetDocument().IsOverscrollCommandTarget(element);
}

// static
bool OverscrollAreaTracker::UpdateOverscrollArea(Element& element) {
  Element* old_container = element.GetOverscrollContainer();
  Element* new_container = ShouldBeOverscrollArea(element)
                               ? FlatTreeTraversal::ParentElement(element)
                               : nullptr;
  if (old_container == new_container) {
    return false;
  }
  if (old_container) {
    element.DetachOverscroll();
  }
  if (new_container) {
    new_container->EnsureOverscrollAreaTracker().AddOverscroll(&element);
  }
  // The layout object of an overscroll area is a child of the layout object of
  // its ::-internal-overscroll-area-parent.
  element.SetNeedsReattachLayoutTree();
  return true;
}

// static
void OverscrollAreaTracker::AdjustInertness(
    const Element& element,
    const ComputedStyle& parent_style,
    std::optional<bool>& html_inert,
    bool& can_escape_overscroll_inertness) {
  AdjustAreaOrContentInertness(element, parent_style, html_inert,
                               can_escape_overscroll_inertness);
  AdjustInvokerInertness(element, parent_style, html_inert);
}

bool OverscrollAreaTracker::HasOpenAreaAbove(const Element* area) {
  DCHECK(area);
  DCHECK(overscroll_members_.Contains(area));
  for (Element* member : DOMSortedElements()) {
    if (member == area) {
      break;
    }
    if (IsOpen(*member)) {
      return true;
    }
  }
  return false;
}

bool OverscrollAreaTracker::UpdateOpenState(Element& area) {
  DCHECK_EQ(area.GetOverscrollContainer(), container_);
  auto* scrollable_area = GetScrollableAreaFor(&area);
  bool open = scrollable_area && scrollable_area->IsCurrentlyOverscrolling();
  if (open == IsOpen(area)) {
    return false;
  }
  if (open) {
    open_areas_.insert(&area);
  } else {
    open_areas_.erase(&area);
  }
  InvalidateOpenStateDependents();
  return true;
}

bool OverscrollAreaTracker::UpdateSnapshot() {
  if (overscroll_members_.empty() && open_areas_.empty()) {
    return false;
  }
  bool changed = false;
  // Drop areas that are no longer areas of this container. They already don't
  // match :overscroll-open, but the rest of the content is inert until they're
  // dropped.
  wtf_size_t open_count = open_areas_.size();
  open_areas_.erase_if([this](const Member<const Element>& area) {
    return area->GetOverscrollContainer() != container_;
  });
  if (open_areas_.size() != open_count) {
    InvalidateOpenStateDependents();
    changed = true;
  }
  for (Element* area : overscroll_members_) {
    changed |= UpdateOpenState(*area);
  }
  return changed;
}

void OverscrollAreaTracker::InvalidateOpenStateDependents() {
  // :overscroll-open on the areas, and the inertness of the areas, the rest of
  // the content, and the invokers inside them. Areas are flat tree children of
  // the container, so this covers them too.
  container_->SetNeedsStyleRecalc(
      kSubtreeStyleChange,
      StyleChangeReasonForTracing::Create(style_change_reason::kOverscroll));
}

const Element* OverscrollAreaTracker::ContainingOverscrollArea(
    const Element* element) const {
  for (const Element* current = element; current;
       current = FlatTreeTraversal::ParentElement(*current)) {
    if (FlatTreeTraversal::ParentElement(*current) == container_) {
      return overscroll_members_.Contains(current) ? current : nullptr;
    }
  }
  return nullptr;
}

bool OverscrollAreaTracker::ShouldRemoveInertness(const Element* invoker,
                                                  const Element* target) {
  CHECK(invoker);
  CHECK(target);
  DCHECK(overscroll_members_.Contains(target));
  if (invoker->GetTreeScope() != target->GetTreeScope()) {
    return false;
  }
  // If the container itself is inert (e.g. via modal dialog or the inert
  // attribute), nothing inside it should have inertness removed.
  if (container_->GetComputedStyle() &&
      container_->GetComputedStyle()->IsInert()) {
    return false;
  }

  // Only a toggle invoker inside a closed overscroll area escapes inertness
  // (e.g. a handle or tab peaking out when the area is closed), provided it is
  // not covered by an open area above it in visual stacking order.
  if (ContainingOverscrollArea(invoker) == target &&
      !target->MatchesOverscrollOpen() && !HasOpenAreaAbove(target)) {
    return true;
  }

  return false;
}

void OverscrollAreaTracker::RemoveAllOverscroll() {
  VectorOf<Element> members;
  members.swap(overscroll_members_);
  needs_dom_sort_ = false;
  for (auto& member : members) {
    member->ClearOverscrollContainer();
  }
}

void OverscrollAreaTracker::RemoveOverscroll(Element* element) {
  CHECK_EQ(element->GetOverscrollContainer(), container_);
  Erase(overscroll_members_, element);
  needs_dom_sort_ = needs_dom_sort_ && overscroll_members_.size() > 1;
  element->ClearOverscrollContainer();
}

void OverscrollAreaTracker::ToggleArea(Element* overscroll_area) {
  CHECK(RuntimeEnabledFeatures::OverscrollAreasEnabled(
      overscroll_area->GetExecutionContext()));
  CHECK_EQ(overscroll_area->GetOverscrollContainer(), container_);
  auto* scrollable_area = GetScrollableAreaFor(overscroll_area);
  if (!scrollable_area) {
    return;
  }

  const cc::SnapContainerData* container_data =
      scrollable_area->GetSnapContainerData();
  if (!container_data) {
    return;
  }
  const cc::SnapAreaData* area_snap_area =
      FindSnapAreaForNode(*container_data, *overscroll_area);
  if (!area_snap_area) {
    return;
  }

  // Check whether either axis targets `overscroll_area` directly rather than
  // comparing against the initial snap area, so empty target IDs (e.g. when
  // layout snapping is deferred during an active scroll gesture) are treated
  // as closed.
  const cc::TargetSnapAreaElementIds& target_ids =
      container_data->GetTargetSnapAreaElementIds();
  const bool is_open = target_ids.x == area_snap_area->element_id ||
                       target_ids.y == area_snap_area->element_id;
  if (is_open) {
    CloseArea(overscroll_area);
  } else {
    OpenArea(overscroll_area);
  }
}

void OverscrollAreaTracker::OpenArea(Element* overscroll_area) {
  CHECK(RuntimeEnabledFeatures::OverscrollAreasEnabled(
      overscroll_area->GetExecutionContext()));
  CHECK_EQ(overscroll_area->GetOverscrollContainer(), container_);
  auto* scrollable_area = GetScrollableAreaFor(overscroll_area);
  if (!scrollable_area) {
    return;
  }

  const cc::SnapContainerData* container_data =
      scrollable_area->GetSnapContainerData();
  if (!container_data) {
    return;
  }
  const cc::SnapAreaData* area_snap_area =
      FindSnapAreaForNode(*container_data, *overscroll_area);
  if (!area_snap_area) {
    return;
  }

  ScrollTo(scrollable_area,
           ComputeOpenScrollOffset(*scrollable_area, area_snap_area->rect));
}

void OverscrollAreaTracker::CloseArea(Element* overscroll_area) {
  CHECK(RuntimeEnabledFeatures::OverscrollAreasEnabled(
      overscroll_area->GetExecutionContext()));
  CHECK_EQ(overscroll_area->GetOverscrollContainer(), container_);
  auto* scrollable_area = GetScrollableAreaFor(overscroll_area);
  if (!scrollable_area) {
    return;
  }
  ScrollTo(scrollable_area, ScrollOffset());
}

void OverscrollAreaTracker::CloseAllAreas() {
  // CloseArea() scrolls synchronously, which can update draggable regions or
  // slot assignments and run script or flat-tree updates that remove areas
  // from, or free the backing of, `overscroll_members_`. Iterate over a
  // snapshot and skip areas that are no longer tracked by this container.
  const VectorOf<Element> members(overscroll_members_);
  for (Element* member : members) {
    if (member->GetOverscrollContainer() != container_) {
      continue;
    }
    CloseArea(member);
  }
}

void OverscrollAreaTracker::Trace(Visitor* visitor) const {
  NodeRareDataField::Trace(visitor);

  visitor->Trace(container_);
  visitor->Trace(overscroll_members_);
  visitor->Trace(open_areas_);
  PostLayoutSnapshotClient::Trace(visitor);
}

}  // namespace blink
