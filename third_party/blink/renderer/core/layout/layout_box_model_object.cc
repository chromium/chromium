/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2005 Allan Sandfeld Jensen (kde@carewolf.com)
 *           (C) 2005, 2006 Samuel Weinig (sam.weinig@gmail.com)
 * Copyright (C) 2005, 2006, 2007, 2008, 2009 Apple Inc. All rights reserved.
 * Copyright (C) 2010 Google Inc. All rights reserved.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
 */

#include "third_party/blink/renderer/core/layout/layout_box_model_object.h"

#include "cc/input/main_thread_scrolling_reason.h"
#include "third_party/blink/renderer/core/editing/editing_utilities.h"
#include "third_party/blink/renderer/core/editing/ime/input_method_controller.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/frame/web_feature.h"
#include "third_party/blink/renderer/core/html/html_body_element.h"
#include "third_party/blink/renderer/core/html/html_html_element.h"
#include "third_party/blink/renderer/core/layout/constraint_space.h"
#include "third_party/blink/renderer/core/layout/geometry/axis.h"
#include "third_party/blink/renderer/core/layout/geometry/transform_state.h"
#include "third_party/blink/renderer/core/layout/inline/inline_cursor.h"
#include "third_party/blink/renderer/core/layout/layout_block.h"
#include "third_party/blink/renderer/core/layout/layout_inline.h"
#include "third_party/blink/renderer/core/layout/layout_object_inlines.h"
#include "third_party/blink/renderer/core/layout/layout_result.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/layout/svg/svg_layout_support.h"
#include "third_party/blink/renderer/core/layout/svg/svg_resources.h"
#include "third_party/blink/renderer/core/layout/table/layout_table_section.h"
#include "third_party/blink/renderer/core/page/scrolling/sticky_position_scrolling_constraints.h"
#include "third_party/blink/renderer/core/paint/inline_paint_context.h"
#include "third_party/blink/renderer/core/paint/object_paint_invalidator.h"
#include "third_party/blink/renderer/core/paint/paint_layer.h"
#include "third_party/blink/renderer/core/paint/paint_layer_scrollable_area.h"
#include "third_party/blink/renderer/core/style/computed_style_base_constants.h"
#include "third_party/blink/renderer/core/style/fill_layer.h"
#include "third_party/blink/renderer/core/style/shadow_list.h"
#include "third_party/blink/renderer/platform/geometry/length_functions.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"

namespace blink {

namespace {

void MarkBoxForRelayoutAfterSplit(LayoutBoxModelObject* box) {
  box->SetNeedsLayoutAndIntrinsicWidthsRecalcAndFullPaintInvalidation(
      layout_invalidation_reason::kAnonymousBlockChange);
}

void CollapseLoneAnonymousBlockChild(LayoutBox* parent, LayoutObject* child) {
  auto* child_block_flow = DynamicTo<LayoutBlockFlow>(child);
  auto* parent_block_flow = DynamicTo<LayoutBlockFlow>(parent);
  if (!child->IsAnonymousBlockFlow() || !child_block_flow) {
    return;
  }
  if (!parent_block_flow)
    return;
  parent_block_flow->CollapseAnonymousBlockChild(child_block_flow);
}

bool NeedsAnchorPositionScrollData(Element& element,
                                   const ComputedStyle& style) {
  // `AnchorPositionScrollData` is for anchor positioned elements, which must be
  // absolutely positioned.
  if (!style.HasOutOfFlowPosition()) {
    return false;
  }
  using Type = StylePositionAnchor::Type;
  switch (style.GetDefaultAnchorData().GetType()) {
    case Type::kNone:
      return false;
    case Type::kAuto:
      // Now we have `position-anchor: auto`. We need `AnchorPositionScrollData`
      // only if there's an implicit anchor element to track.
      return static_cast<bool>(element.ImplicitAnchorElement());
    case Type::kName:
      // There's an explicitly set default anchor.
      return true;
    case Type::kNormal:
      NOTREACHED();
  }
}

}  // namespace

LayoutBoxModelObject::LayoutBoxModelObject(ContainerNode* node)
    : LayoutObject(node) {}

LayoutBoxModelObject::~LayoutBoxModelObject() = default;

void LayoutBoxModelObject::WillBeDestroyed(const ComputedStyle* style) {
  NOT_DESTROYED();

  LayoutObject::WillBeDestroyed(style);

  if (HasLayer())
    DestroyLayer();

  if (GetFrameView()) {
    SetIsBackgroundAttachmentFixedObject(false);
  }

  // Our layer should have been destroyed and cleared by now
  DCHECK(!HasLayer());
  DCHECK(!Layer());
}

void LayoutBoxModelObject::StyleWillChange(
    StyleDifference diff,
    const ComputedStyle* old_style,
    const ComputedStyle& new_style,
    StyleChangeContext& style_change_context) {
  NOT_DESTROYED();
  if (old_style) {
    // Change of stacked/stacking context status may cause change of this or
    // descendant PaintLayer's PaintingContainer, so we need to eagerly
    // invalidate the current PaintingContainer chain which may have painted
    // cached subsequences containing this object or descendant objects.
    if (IsStacked(*old_style) != IsStacked(new_style) ||
        IsStackingContext(*old_style) != IsStackingContext(new_style)) {
      ObjectPaintInvalidator(*this).SlowSetPaintingLayerNeedsRepaint();
    }

    style_change_context.did_prevent_spanner_descendants =
        IsInsideMulticol() && ShouldPreventColumnSpannerDescendants();
  }

  LayoutObject::StyleWillChange(diff, old_style, new_style,
                                style_change_context);
}

DISABLE_CFI_PERF
void LayoutBoxModelObject::StyleDidChange(
    StyleDifference diff,
    const ComputedStyle* old_style,
    const ComputedStyle& new_style,
    const StyleChangeContext& style_change_context) {
  NOT_DESTROYED();
  bool had_transform_related_property = HasTransformRelatedProperty();
  bool had_filter_inducing_property = HasFilterInducingProperty();
  bool had_non_initial_backdrop_filter = HasNonInitialBackdropFilter();
  bool had_layer = HasLayer();
  bool layer_was_self_painting = had_layer && Layer()->IsSelfPaintingLayer();
  bool could_contain_fixed = CanContainFixedPositionObjects();
  bool could_contain_absolute = CanContainAbsolutePositionObjects();

  LayoutObject::StyleDidChange(diff, old_style, new_style,
                               style_change_context);
  UpdateFromStyle();

  // When an out-of-flow-positioned element changes its display between block
  // and inline-block, then an incremental layout on the element's containing
  // block lays out the element through LayoutPositionedObjects, which skips
  // laying out the element's parent.
  // The element's parent needs to relayout so that it calls LayoutBlockFlow::
  // setStaticInlinePositionForChild with the out-of-flow-positioned child, so
  // that when it's laid out, its LayoutBox::computePositionedLogicalWidth/
  // Height takes into account its new inline/block position rather than its old
  // block/inline position.
  // Position changes and other types of display changes are handled elsewhere.
  if (old_style && IsOutOfFlowPositioned() && Parent() &&
      (new_style.GetPosition() == old_style->GetPosition()) &&
      (new_style.IsOriginalDisplayInlineType() !=
       old_style->IsOriginalDisplayInlineType())) {
    Parent()->SetNeedsLayout(layout_invalidation_reason::kChildChanged,
                             kMarkContainerChain);
  }

  if (Layer() && old_style->HasStickyConstrainedPosition()) {
    // Clear our sticky constraints if we are no longer sticky.
    if (!new_style.HasStickyConstrainedPosition()) {
      ClearStickyConstraints(kPhysicalAxesBoth);
    } else {
      // When still sticky, clear out axes that no longer exist.
      const PhysicalAxes old_axes = StickyConstrainedAxes(*old_style);
      const PhysicalAxes new_axes = StickyConstrainedAxes(new_style);
      if (const PhysicalAxes remove_axes = old_axes ^ (old_axes & new_axes)) {
        ClearStickyConstraints(remove_axes);
      }
    }
  }

  if (new_style.GetTextEmphasisMark() != TextEmphasisMark::kNone) {
    View()->SetContainsAnnotations();
  }

  PaintLayerType type = LayerTypeRequired();
  if (type != kNoPaintLayer) {
    if (!Layer()) {
      // In order to update this object properly, we need to lay it out again.
      // However, if we have never laid it out, don't mark it for layout. If
      // this is a new object, it may not yet have been inserted into the tree,
      // and if we mark it for layout then, we risk upsetting the tree
      // insertion machinery.
      if (EverHadLayout())
        SetChildNeedsLayout();

      CreateLayerAfterStyleChange();
    }
  } else if (Layer()) {
    Layer()->UpdateFilters(diff, old_style, new_style);
    Layer()->UpdateBackdropFilters(old_style, new_style);
    Layer()->UpdateClipPath(old_style, new_style);
    Layer()->UpdateOffsetPath(old_style, new_style);
    // Calls DestroyLayer() which clears the layer.
    Layer()->RemoveOnlyThisLayerAfterStyleChange(old_style);
    if (EverHadLayout())
      SetChildNeedsLayout();
    if (had_transform_related_property || had_filter_inducing_property ||
        had_non_initial_backdrop_filter) {
      SetNeedsLayoutAndIntrinsicWidthsRecalcAndFullPaintInvalidation(
          layout_invalidation_reason::kStyleChange);
    }
  }

  bool can_contain_fixed = CanContainFixedPositionObjects();
  bool can_contain_absolute = CanContainAbsolutePositionObjects();

  if (old_style && (could_contain_fixed != can_contain_fixed ||
                    could_contain_absolute != can_contain_absolute)) {
    // If out of flow element containment changed, then we need to force a
    // subtree paint property update, since the children elements may now be
    // referencing a different container.
    AddSubtreePaintPropertyUpdateReason(
        SubtreePaintPropertyUpdateReason::kContainerChainMayChange);
  } else if (had_layer == HasLayer() &&
             (had_transform_related_property != HasTransformRelatedProperty() ||
              had_filter_inducing_property != HasFilterInducingProperty() ||
              had_non_initial_backdrop_filter !=
                  HasNonInitialBackdropFilter())) {
    // This affects whether to create transform, filter, or effect nodes. Note
    // that if the HasLayer() value changed, then all of this was already set in
    // CreateLayerAfterStyleChange() or DestroyLayer().
    SetNeedsPaintPropertyUpdate();
  }

  if (old_style && Parent()) {
    LayoutBox* container = InclusiveContainingBox();

    if ((could_contain_fixed && !can_contain_fixed) ||
        (could_contain_absolute && !can_contain_absolute)) {
      // Clear our positioned objects list. Our absolute and fixed positioned
      // descendants will be inserted into our containing block's positioned
      // objects list during layout.
      container->RemovePositionedObjects(nullptr);
    }
    if (!could_contain_absolute && can_contain_absolute) {
      // Remove our absolute positioned descendants from their current
      // containing block.
      // They will be inserted into our positioned objects list during layout.
      if (LayoutBox* absolute_container =
              container->ContainingBoxForAbsolutePosition()) {
        absolute_container->RemovePositionedObjects(this);
      }
    }
    if (!could_contain_fixed && can_contain_fixed) {
      // Remove our fixed positioned descendants from their current containing
      // block.
      // They will be inserted into our positioned objects list during layout.
      if (LayoutBox* fixed_container =
              container->ContainingBoxForFixedPosition()) {
        fixed_container->RemovePositionedObjects(this);
      }
    }

    bool should_prevent_now =
        IsInsideMulticol() && ShouldPreventColumnSpannerDescendants();
    if (style_change_context.did_prevent_spanner_descendants !=
        should_prevent_now) {
      // Certain styles (transforms, filters, formatting context roots, etc.)
      // prevent column spanners inside. If such styles have now been set, we
      // need to turn now-invalid spanners into regular block-level elements
      // that participate in the fragmentation context. If such styles have now
      // been removed, we need to turn regular block-level elements into
      // now-valid spanners. See
      // https://drafts.csswg.org/css-multicol-1/#spanning-columns
      MarkColumnSpannerCandidatesForLayoutIfNeeded();
    }
  }

  if (Layer()) {
    // The previous PaintingContainer chain was marked for repaint via
    // |LayoutBoxModelObject::StyleWillChange| but changes to stacking can
    // change the PaintingContainer so we need to ensure the new
    // PaintingContainer is also marked for repaint.
    if (old_style && (IsStacked() != IsStacked(*old_style) ||
                      IsStackingContext() != IsStackingContext(*old_style))) {
      ObjectPaintInvalidator(*this).SlowSetPaintingLayerNeedsRepaint();
    }

    Layer()->StyleDidChange(diff, old_style);
    if (had_layer && Layer()->IsSelfPaintingLayer() != layer_was_self_painting)
      SetChildNeedsLayout();
  }

  // The used style for body background may change due to computed style change
  // on the document element because of change of BackgroundTransfersToView()
  // which depends on the document element style.
  if (IsDocumentElement()) {
    if (const HTMLBodyElement* body = GetDocument().FirstBodyElement()) {
      if (auto* body_object =
              DynamicTo<LayoutBoxModelObject>(body->GetLayoutObject())) {
        bool new_body_background_transfers =
            body_object->BackgroundTransfersToView(&new_style);
        bool old_body_background_transfers =
            old_style && body_object->BackgroundTransfersToView(old_style);
        if (new_body_background_transfers != old_body_background_transfers &&
            body_object->Style().HasBackground()) {
          body_object->SetBackgroundNeedsFullPaintInvalidation();
        }
      }
    }
  }

  if (old_style &&
      (old_style->BackfaceVisibility() != new_style.BackfaceVisibility() ||
       old_style->HasLayoutContainmentForOverscrollContainer() !=
           new_style.HasLayoutContainmentForOverscrollContainer())) {
    SetNeedsPaintPropertyUpdate();
  }

  // We can't squash across a layout containment boundary. So, if the
  // containment changes, we need to update the compositing inputs.
  if (old_style &&
      ShouldApplyLayoutContainment(*old_style) !=
          ShouldApplyLayoutContainment() &&
      Layer()) {
    Layer()->SetNeedsCompositingInputsUpdate();
  }

  if (Element* element = DynamicTo<Element>(GetNode())) {
    if (NeedsAnchorPositionScrollData(*element, new_style)) {
      element->EnsureAnchorPositionScrollData();
    } else {
      element->RemoveAnchorPositionScrollData();
    }
  }

  // The backdrop-filter effect is clipped by the element's border radii, so we
  // need to update properties when the border radii change.
  if (HasNonInitialBackdropFilter() && diff.border_radius_changed) {
    SetNeedsPaintPropertyUpdate();
  }
}

bool LayoutBoxModelObject::DoesAncestryAllowColumnSpanner() const {
  NOT_DESTROYED();
  DCHECK(IsInsideMulticol());
  for (const LayoutObject* ancestor = Parent(); ancestor;
       ancestor = ancestor->Parent()) {
    if (ancestor->IsMulticolContainer()) {
      return true;
    }
    if (const auto* box_model_object =
            DynamicTo<LayoutBoxModelObject>(ancestor)) {
      if (box_model_object->ShouldPreventColumnSpannerDescendants()) {
        return false;
      }
    }
  }
  return false;
}

bool LayoutBoxModelObject::ShouldPreventColumnSpannerDescendants() const {
  NOT_DESTROYED();
  if (IsSelfValidColumnSpanner()) {
    // No spanners inside spanners in the same multicol context.
    return true;
  }

  // Anything that can contain fixed-positioned boxes (such transforms, filters,
  // and other types of layout containment) may not contain spanners, since they
  // insist on being in the containing block chain for everything inside, which
  // will easily conflict with a spanners's need to have the multicol container
  // as its direct containing block. Note that even non-atomic inlines may
  // establish filters.
  if (CanContainFixedPositionObjects()) {
    return true;
  }

  if (!IsA<LayoutBox>(this)) {
    // Apart from the above, nothing else prevents non-atomic inlines from
    // containing spanners.
    return false;
  }

  const auto* block_flow = DynamicTo<LayoutBlockFlow>(this);
  if (!block_flow) {
    // Needs to be in a block-flow container, and not e.g. a table.
    return true;
  }

  // The ancestor needs to participate in the block formatting context
  // established by the multicol container (so that there are no formatting
  // contexts in-between). The ancestor also needs to actually participate in
  // the fragmentation context (i.e. not be monolithic). Otherwise we must
  // prevent spanners inside.
  if (block_flow->IsMonolithic() || block_flow->CreatesNewFormattingContext()) {
    return true;
  }
  DCHECK(!IsColumnSpanAll());
  return false;
}

void LayoutBoxModelObject::MarkColumnSpannerCandidatesForLayoutIfNeeded() {
  NOT_DESTROYED();
  // This function examines relevant descendants, and its ancestry, but not
  // itself. It assumes that it has just changed whether it allows spanners
  // inside or not.
  DCHECK(IsInsideMulticol());

  if (IsMulticolContainer() || IsSelfValidColumnSpanner()) {
    return;
  }

  // First check if we really are inside multicol, and that nothing on the way
  // prevents descendants from becoming spanners.
  if (!DoesAncestryAllowColumnSpanner()) {
    return;
  }

  // Look for spanner descendants, and mark them for layout.
  for (LayoutObject* descendant = NextInPreOrder(this); descendant;) {
    if (auto* box = DynamicTo<LayoutBox>(descendant)) {
      if (box->IsSelfValidColumnSpanner()) {
        box->MarkParentForSpannerOrOutOfFlowPositionedChange();
        descendant = descendant->NextInPreOrderAfterChildren(this);
        continue;
      }
      if (box->ShouldPreventColumnSpannerDescendants()) {
        descendant = descendant->NextInPreOrderAfterChildren(this);
        continue;
      }
    }
    descendant = descendant->NextInPreOrder(this);
  }
}

void LayoutBoxModelObject::CreateLayerAfterStyleChange() {
  NOT_DESTROYED();
  DCHECK(!HasLayer() && !Layer());
  FragmentData& first_fragment = GetMutableForPainting().FirstFragment();
  first_fragment.EnsureId();
  first_fragment.SetLayer(MakeGarbageCollected<PaintLayer>(this));
  SetHasLayer(true);
  Layer()->InsertOnlyThisLayerAfterStyleChange();
  // Creating a layer may affect existence of the LocalBorderBoxProperties, so
  // we need to ensure that we update paint properties.
  SetNeedsPaintPropertyUpdate();
}

void LayoutBoxModelObject::DestroyLayer() {
  NOT_DESTROYED();
  DCHECK(HasLayer() && Layer());
  SetHasLayer(false);
  GetMutableForPainting().FirstFragment().SetLayer(nullptr);
  // Removing a layer may affect existence of the LocalBorderBoxProperties, so
  // we need to ensure that we update paint properties.
  SetNeedsPaintPropertyUpdate();
}

bool LayoutBoxModelObject::HasSelfPaintingLayer() const {
  NOT_DESTROYED();
  return Layer() && Layer()->IsSelfPaintingLayer();
}

PaintLayerScrollableArea* LayoutBoxModelObject::GetScrollableArea() const {
  NOT_DESTROYED();
  return Layer() ? Layer()->GetScrollableArea() : nullptr;
}

void LayoutBoxModelObject::AddOutlineRectsForNormalChildren(
    OutlineRectCollector& collector,
    const PhysicalOffset& additional_offset,
    OutlineType include_block_overflows) const {
  NOT_DESTROYED();
  for (LayoutObject* child = SlowFirstChild(); child;
       child = child->NextSibling()) {
    // Outlines of out-of-flow positioned descendants are handled in
    // LayoutBlock::AddOutlineRects().
    if (child->IsOutOfFlowPositioned())
      continue;

    AddOutlineRectsForDescendant(*child, collector, additional_offset,
                                 include_block_overflows);
  }
}

void LayoutBoxModelObject::AddOutlineRectsForDescendant(
    const LayoutObject& descendant,
    OutlineRectCollector& collector,
    const PhysicalOffset& additional_offset,
    OutlineType include_block_overflows) const {
  NOT_DESTROYED();
  if (descendant.IsText()) {
    return;
  }

  if (descendant.HasLayer()) {
    std::unique_ptr<OutlineRectCollector> descendant_collector =
        collector.ForDescendantCollector();
    descendant.AddOutlineRects(*descendant_collector, nullptr, PhysicalOffset(),
                               include_block_overflows);
    collector.Combine(descendant_collector.get(), descendant, this,
                      additional_offset);
    return;
  }

  if (descendant.IsBox()) {
    descendant.AddOutlineRects(
        collector, nullptr,
        additional_offset + To<LayoutBox>(descendant).PhysicalLocation(),
        include_block_overflows);
    return;
  }

  if (descendant.IsLayoutInline()) {
    // As an optimization, an ancestor has added rects for its line boxes
    // covering descendants' line boxes, so descendants don't need to add line
    // boxes again. For example, if the parent is a LayoutBlock, it adds rects
    // for its RootOutlineBoxes which cover the line boxes of this LayoutInline.
    // So the LayoutInline needs to add rects for children and continuations
    // only.
    To<LayoutInline>(descendant)
        .AddOutlineRectsForNormalChildren(collector, additional_offset,
                                          include_block_overflows);
    return;
  }

  descendant.AddOutlineRects(collector, nullptr, additional_offset,
                             include_block_overflows);
}

bool LayoutBoxModelObject::ShouldBeHandledAsInline(
    const ComputedStyle& style) const {
  NOT_DESTROYED();
  if (style.IsInBlockifyingDisplay()) {
    return false;
  }
  if (style.IsDisplayInlineType()) {
    return true;
  }
  // Table-internal display types create anonymous inline or block <table>s
  // depending on the parent. But if an element with a table-internal display
  // type creates a domain-specific LayoutObject such as LayoutImage, such
  // anonymous <table> is not created, and the LayoutObject should adjust
  // IsInline flag for inlinifying.
  return style.IsInInlinifyingDisplay() && !IsTablePart();
}

void LayoutBoxModelObject::ImageChanged(WrappedImagePtr image,
                                        CanDeferInvalidation) {
  NOT_DESTROYED();
  for (const FillLayer* layer = &Style().MaskLayers(); layer;
       layer = layer->NextForUsedValue()) {
    if (layer->GetImage() && image == layer->GetImage()->Data()) {
      // Since an invalid <mask> reference does not yield a paint property
      // (see CSSMaskPainter), we need to update paint properties when such a
      // reference changes.
      SetNeedsPaintPropertyUpdate();
      SetShouldDoFullPaintInvalidationWithoutLayoutChange(
          PaintInvalidationReason::kImage);
      break;
    }
  }
}

void LayoutBoxModelObject::UpdateFromStyle() {
  NOT_DESTROYED();
  const ComputedStyle& style = Style();
  SetHasBoxDecorationBackground(style.HasBoxDecorationBackground());
  SetInline(ShouldBeHandledAsInline(style));
  SetPositionState(ToPositionedState(style.GetPosition()));
  SetIsHorizontalWritingMode(style.IsHorizontalWritingMode());

  const bool is_fixed_container = ComputeIsFixedContainer(style);
  SetCanContainFixedPositionObjects(is_fixed_container);
  SetCanContainAbsolutePositionObjects(
      ComputeIsAbsoluteContainer(style, is_fixed_container));
  SetIsBackgroundAttachmentFixedObject(
      !BackgroundTransfersToView() &&
      Style().HasFixedAttachmentBackgroundImage());
}

void LayoutBoxModelObject::UpdateCanCompositeBackgroundAttachmentFixed(
    bool enable_composited_background_attachment_fixed) {
  NOT_DESTROYED();
  SetCanCompositeBackgroundAttachmentFixed(
      enable_composited_background_attachment_fixed &&
      ComputeCanCompositeBackgroundAttachmentFixed());
}

PhysicalRect LayoutBoxModelObject::VisualOverflowRectIncludingFilters() const {
  NOT_DESTROYED();
  return ApplyFiltersToRect(VisualOverflowRect());
}

PhysicalRect LayoutBoxModelObject::ApplyFiltersToRect(
    const PhysicalRect& rect) const {
  NOT_DESTROYED();
  if (!HasReflection() && !Style().HasFilter()) {
    return rect;
  }
  gfx::RectF float_rect(rect);
  if (auto* layer = Layer()) {
    const gfx::RectF filter_reference_box = layer->FilterReferenceBox();
    if (!filter_reference_box.size().IsZero()) {
      float_rect.UnionEvenIfEmpty(filter_reference_box);
    }
    float_rect = layer->MapRectForFilter(float_rect);
  } else {
    CHECK(IsSVGChild());
    float_rect = svg_layout_support::ApplyFiltersToRect(*this, float_rect);
  }
  return PhysicalRect::EnclosingRect(float_rect);
}

LayoutBox* LayoutBoxModelObject::StickyContainer() const {
  NOT_DESTROYED();
  return ContainingBox();
}

StickyConstraintsData LayoutBoxModelObject::ComputeStickyPositionConstraints(
    const PaintLayer& scroll_container_layer,
    PhysicalAxes scroll_axes) const {
  NOT_DESTROYED();
  DCHECK(Style().HasStickyConstrainedPosition());

  bool is_fixed_to_view = false;
  {
    // Walk up layout / paint layer tree to find if a fixed to view element
    // exists between this element and `scroll_container_layer`.
    const PaintLayer* walk = Layer();
    while (walk && walk != &scroll_container_layer && !is_fixed_to_view) {
      walk = walk->ContainingScrollContainerLayer(&is_fixed_to_view);
    }
    // We should reach `scroll_container_layer` unless we hit a fixed to view
    // ancestor (in which case we stop early).
    CHECK(walk == &scroll_container_layer || is_fixed_to_view);
  }

  // Skip anonymous containing blocks except for anonymous fieldset content box.
  LayoutBox* sticky_container = StickyContainer();
  while (sticky_container->IsAnonymous()) {
    if (sticky_container->Parent() &&
        sticky_container->Parent()->IsFieldset()) {
      break;
    }
    sticky_container = sticky_container->ContainingBox();
  }

  const auto* scroll_container = scroll_container_layer.GetLayoutBox();
  DCHECK(scroll_container);
  const PhysicalOffset scroll_container_border_offset =
      scroll_container->BorderOutsets().Offset();

  MapCoordinatesFlags flags = {
      MapCoordinatesMode::kIgnoreTransforms,
      MapCoordinatesMode::kIgnoreScrollOffset,
      MapCoordinatesMode::kIgnoreStickyOffset,
      MapCoordinatesMode::kIgnoreScrollOriginAndOffset};

  // Compute the sticky-container rect.
  PhysicalRect scroll_container_relative_containing_block_rect;
  {
    if (sticky_container == scroll_container) {
      scroll_container_relative_containing_block_rect =
          sticky_container->ScrollableOverflowRect();
    } else {
      PhysicalRect local_rect = sticky_container->PhysicalPaddingBoxRect();
      scroll_container_relative_containing_block_rect =
          sticky_container->LocalToAncestorRect(local_rect, scroll_container,
                                                flags);
    }

    // Make relative to the padding-box instead of border-box.
    scroll_container_relative_containing_block_rect.Move(
        -scroll_container_border_offset);

    // This is removing the padding of the containing block's overflow rect to
    // get the flow box rectangle and removing the margin of the sticky element
    // to ensure that space between the sticky element and its containing flow
    // box. It is an open issue whether the margin should collapse. See
    // https://www.w3.org/TR/css-position-3/#sticky-pos
    scroll_container_relative_containing_block_rect.Contract(
        sticky_container->PaddingOutsets());
    if (!RuntimeEnabledFeatures::LayoutIgnoreMarginsForStickyEnabled()) {
      // Sticky positioned element ignore any override logical width on the
      // containing block, as they don't call
      // containingBlockLogicalWidthForContent.
      // It's unclear whether this is totally fine.
      // Compute the container-relative area within which the sticky element is
      // allowed to move.
      LayoutUnit max_width = sticky_container->ContentLogicalWidth();
      scroll_container_relative_containing_block_rect.ContractEdges(
          MinimumValueForLength(Style().MarginTop(), max_width),
          MinimumValueForLength(Style().MarginRight(), max_width),
          MinimumValueForLength(Style().MarginBottom(), max_width),
          MinimumValueForLength(Style().MarginLeft(), max_width));
    }
  }

  const LayoutObject* container = Container();

  // Compute the sticky-box rect.
  PhysicalRect sticky_box_rect;
  PhysicalRect scroll_container_relative_sticky_box_rect;
  {
    if (IsLayoutInline()) {
      sticky_box_rect = To<LayoutInline>(this)->PhysicalLinesBoundingBox();
    } else {
      const LayoutBox& box = To<LayoutBox>(*this);
      sticky_box_rect =
          PhysicalRect(box.PhysicalLocation(), box.StitchedSize());
    }

    scroll_container_relative_sticky_box_rect = container->LocalToAncestorRect(
        sticky_box_rect, scroll_container, flags);

    // Make relative to the padding-box instead of border-box.
    scroll_container_relative_sticky_box_rect.Move(
        -scroll_container_border_offset);
  }

  // To correctly compute the offsets, the constraints need to be able to
  // find any nested sticky elements between themselves and their
  // sticky-container, and between the sticky-container and their
  // scroll-container.
  //
  // Store the endpoints of the half-open ranges [container, sticky_container)
  // and [sticky_container, scroll_container) so the nearest sticky ancestors
  // can be recomputed on demand.
  const PhysicalRect constraining_rect =
      scroll_container->ComputeStickyConstrainingRect();

  auto compute_axis_data =
      [&](PhysicalAxis axis, const Length& min_length, const Length& max_length,
          LayoutUnit available_size, LayoutUnit sticky_box_size,
          bool is_flipped) -> StickyPositionScrollingConstraints::PerAxisData* {
    const PhysicalAxes axes = axis == PhysicalAxis::kHorizontal
                                  ? kPhysicalAxesHorizontal
                                  : kPhysicalAxesVertical;
    if (!(axes & scroll_axes)) {
      return nullptr;
    }
    std::optional<LayoutUnit> min_inset;
    std::optional<LayoutUnit> max_inset;
    std::optional<LayoutUnit> min_inset_for_get_computed_style;
    std::optional<LayoutUnit> max_inset_for_get_computed_style;

    if (!min_length.IsAuto()) {
      min_inset = min_inset_for_get_computed_style =
          MinimumValueForLength(min_length, available_size);
    }
    if (!max_length.IsAuto()) {
      max_inset = max_inset_for_get_computed_style =
          MinimumValueForLength(max_length, available_size);
    }

    // Reduce the end inset if there is not enough space to honor both insets.
    if (min_inset && max_inset) {
      const LayoutUnit free_space =
          available_size - sticky_box_size - *min_inset - *max_inset;
      if (free_space < LayoutUnit()) {
        if (is_flipped) {
          *min_inset += free_space;
        } else {
          *max_inset += free_space;
        }
      }
    }

    return MakeGarbageCollected<
        StickyPositionScrollingConstraints::PerAxisData>(
        axis, scroll_container_relative_containing_block_rect,
        scroll_container_relative_sticky_box_rect, constraining_rect, container,
        sticky_container, &scroll_container_layer, is_fixed_to_view, min_inset,
        max_inset, min_inset_for_get_computed_style,
        max_inset_for_get_computed_style);
  };

  const auto& style = Style();
  const WritingDirectionMode sticky_container_writing_direction =
      sticky_container->Style().GetWritingDirection();

  return StickyConstraintsData{
      compute_axis_data(PhysicalAxis::kHorizontal, style.Left(), style.Right(),
                        constraining_rect.size.width, sticky_box_rect.Width(),
                        sticky_container_writing_direction.IsFlippedX()),
      compute_axis_data(PhysicalAxis::kVertical, style.Top(), style.Bottom(),
                        constraining_rect.size.height, sticky_box_rect.Height(),
                        sticky_container_writing_direction.IsFlippedY())};
}

void LayoutBoxModelObject::SetStickyConstraints(
    StickyConstraintsData constraints) {
  NOT_DESTROYED();

  if (GetMutableForPainting().FirstFragment().SetStickyConstraints(
          constraints)) {
    SetNeedsPaintPropertyUpdate();
  }
}

void LayoutBoxModelObject::ClearStickyConstraints(PhysicalAxes axes_to_clear) {
  NOT_DESTROYED();
  if (GetMutableForPainting().FirstFragment().ClearStickyConstraints(
          axes_to_clear)) {
    SetNeedsPaintPropertyUpdate();
  }
}

PhysicalAxes LayoutBoxModelObject::StickyConstrainedAxes(
    const ComputedStyle& style) {
  if (style.GetPosition() != EPosition::kSticky) {
    return kPhysicalAxesNone;
  }
  PhysicalAxes axes = kPhysicalAxesNone;
  if (!style.Top().IsAuto() || !style.Bottom().IsAuto()) {
    axes |= kPhysicalAxesVertical;
  }
  if (!style.Left().IsAuto() || !style.Right().IsAuto()) {
    axes |= kPhysicalAxesHorizontal;
  }
  // TODO(crbug.com/481019005): When disabled, this forces both sticky axes to
  // propagate upwards if either axis is active. This preserves existing
  // compositor behavior and can be removed once the compositor supports
  // multiple scroll container parents.
  if (!RuntimeEnabledFeatures::SingleAxisScrollContainersEnabled() && axes) {
    axes = kPhysicalAxesBoth;
  }
  return axes;
}

PhysicalOffset LayoutBoxModelObject::StickyPositionOffset() const {
  NOT_DESTROYED();
  // TODO(chrishtr): StickyPositionOffset depends data updated after layout at
  // present, but there are callsites within Layout for it.
  return StickyConstraints().StickyOffset();
}

PhysicalOffset LayoutBoxModelObject::OffsetFromContainerInternal(
    const LayoutObject* container,
    MapCoordinatesFlags mode) const {
  NOT_DESTROYED();
  PhysicalOffset offset;
  if (IsStickyPositioned() &&
      !mode.Has(MapCoordinatesMode::kIgnoreStickyOffset)) {
    offset += StickyPositionOffset();
  }
  return offset + LayoutObject::OffsetFromContainerInternal(container, mode);
}

PhysicalOffset LayoutBoxModelObject::AdjustedPositionRelativeTo(
    const PhysicalOffset& start_point,
    const Element* offset_parent) const {
  NOT_DESTROYED();
  // If the element is the HTML body element or doesn't have a parent
  // return 0 and stop this algorithm.
  if (IsBody() || !Parent())
    return PhysicalOffset();

  PhysicalOffset reference_point = start_point;

  // If the offsetParent is null, return the distance between the canvas origin
  // and the left/top border edge of the element and stop this algorithm.
  if (!offset_parent)
    return reference_point;

  if (const LayoutBoxModelObject* offset_parent_object =
          offset_parent->GetLayoutBoxModelObject()) {
    if (!IsOutOfFlowPositioned()) {
      if (IsStickyPositioned()) {
        reference_point += StickyPositionOffset();
      }

      // Note that we may fail to find |offsetParent| while walking the
      // container chain, if |offsetParent| is an inline split into
      // continuations: <body style="display:inline;" id="offsetParent">
      // <div id="this">
      // This is why we have to do a nullptr check here.
      for (const LayoutObject* current = Container();
           current && current->GetNode() != offset_parent;
           current = current->Container()) {
        // FIXME: What are we supposed to do inside SVG content?
        if (current->IsBox()) {
          reference_point += To<LayoutBox>(current)->PhysicalLocation();
        }
      }

      if (offset_parent_object->IsBox() && offset_parent_object->IsBody() &&
          !offset_parent_object->IsPositioned()) {
        reference_point +=
            To<LayoutBox>(offset_parent_object)->PhysicalLocation();
      }
    } else if (IsBox() &&
               To<LayoutBox>(this)->NeedsAnchorPositionScrollAdjustment())
        [[unlikely]] {
      reference_point +=
          To<LayoutBox>(this)->AnchorPositionScrollTranslationOffset();
    }

    if (const auto* inline_parent =
            DynamicTo<LayoutInline>(offset_parent_object)) {
      reference_point -= inline_parent->FirstLineBoxTopLeft();
    }

    if (const auto* box_parent = DynamicTo<LayoutBox>(offset_parent_object)) {
      if (!box_parent->IsBody()) {
        reference_point -= box_parent->BorderOutsets().Offset();
      }
    }
  }

  return reference_point;
}

PhysicalBoxStrut LayoutBoxModelObject::ComputedPaddingOutsets() const {
  NOT_DESTROYED();

  const ComputedStyle& style = Style();
  if (!style.MayHavePadding()) {
    return PhysicalBoxStrut();
  }

  const LayoutUnit percentage_size =
      (style.PaddingTop().HasPercent() || style.PaddingRight().HasPercent() ||
       style.PaddingBottom().HasPercent() || style.PaddingLeft().HasPercent())
          ? ContainingBlockLogicalWidthForContent()
          : LayoutUnit();
  return {MinimumValueForLength(style.PaddingTop(), percentage_size),
          MinimumValueForLength(style.PaddingRight(), percentage_size),
          MinimumValueForLength(style.PaddingBottom(), percentage_size),
          MinimumValueForLength(style.PaddingLeft(), percentage_size)};
}

LayoutUnit LayoutBoxModelObject::ContainingBlockLogicalWidthForContent() const {
  NOT_DESTROYED();
  return ContainingBox()->ContentLogicalWidth();
}

LogicalRect LayoutBoxModelObject::LocalCaretRectForEmptyElement(
    LayoutUnit inline_size,
    LayoutUnit text_indent_offset,
    CaretShape caret_shape) const {
  NOT_DESTROYED();
  DCHECK(!SlowFirstChild() || SlowFirstChild()->IsPseudoElement());

  const SimpleFontData* font_data = Style().GetFont()->PrimaryFont();
  const Node* node = GetNode();

  // Caret-shape only applies to text or elements that accept text input.
  if (!node || !IsEditable(*node) || !font_data) {
    caret_shape = CaretShape::kBar;
  }

  // FIXME: This does not take into account either :first-line or :first-letter
  // However, as soon as some content is entered, the line boxes will be
  // constructed and this kludge is not called any more. So only the caret size
  // of an empty :first-line'd block is wrong. I think we can live with that.
  const ComputedStyle& current_style = FirstLineStyle();

  enum CaretAlignment { kAlignLeft, kAlignRight, kAlignCenter };

  CaretAlignment alignment = kAlignLeft;

  ETextAlign reference_align = current_style.GetTextAlign();
  const ComputedStyle* reference_style = &current_style;

  if (reference_align == ETextAlign::kMatchParent) {
    if (!Parent()) {
      reference_align = ETextAlign::kStart;
    } else {
      reference_align = Parent()->Style().GetTextAlign();
      reference_style = &Parent()->Style();
    }
  }

  switch (reference_align) {
    case ETextAlign::kLeft:
    case ETextAlign::kWebkitLeft:
      break;
    case ETextAlign::kCenter:
    case ETextAlign::kWebkitCenter:
      alignment = kAlignCenter;
      break;
    case ETextAlign::kRight:
    case ETextAlign::kWebkitRight:
      alignment = kAlignRight;
      break;
    case ETextAlign::kJustify:
    case ETextAlign::kStart:
      if (!reference_style->IsLeftToRightDirection()) {
        alignment = kAlignRight;
      }
      break;
    case ETextAlign::kEnd:
      if (reference_style->IsLeftToRightDirection()) {
        alignment = kAlignRight;
      }
      break;
    case ETextAlign::kMatchParent:
      // Already handled above by resolving to parent's alignment
      break;
  }

  const LayoutUnit line_height = current_style.ComputedLineHeightAsFixed();

  // `bar_caret_width` is used for both "bar" and "underscore" carets.
  const LayoutUnit bar_caret_width = GetFrameView()->BarCaretWidth();
  const LayoutUnit bar_caret_height =
      font_data ? LayoutUnit(font_data->GetFontMetrics().Height())
                : line_height;

  const LogicalSize caret_size = ([&]() -> LogicalSize {
    switch (caret_shape) {
      case CaretShape::kBar:
        return {bar_caret_width, bar_caret_height};
      case CaretShape::kBlock:
        return {LayoutUnit(font_data->GetFontMetrics().ZeroWidth()),
                bar_caret_height};
      case CaretShape::kUnderscore:
        return {LayoutUnit(font_data->GetFontMetrics().ZeroWidth()),
                bar_caret_width};
    }
  })();

  const BoxStrut border_padding =
      (BorderOutsets() + PaddingOutsets())
          .ConvertToLogical(
              {current_style.GetWritingMode(), TextDirection::kLtr});

  const LayoutUnit max_x = inline_size - border_padding.inline_end;
  LayoutUnit x = border_padding.inline_start;
  switch (alignment) {
    case kAlignLeft:
      if (current_style.IsLeftToRightDirection())
        x += text_indent_offset;
      break;
    case kAlignCenter:
      x = (x + max_x) / 2;
      if (current_style.IsLeftToRightDirection())
        x += text_indent_offset / 2;
      else
        x -= text_indent_offset / 2;
      break;
    case kAlignRight:
      x = max_x - caret_size.inline_size;
      if (!current_style.IsLeftToRightDirection())
        x -= text_indent_offset;
      break;
  }
  x = std::min(x, (max_x - caret_size.inline_size).ClampNegativeToZero());

  const LayoutUnit free_space = line_height - bar_caret_height;
  switch (caret_shape) {
    case CaretShape::kBar:
    case CaretShape::kBlock:
      return {LogicalOffset(x, border_padding.block_start + (free_space / 2)),
              caret_size};
    case CaretShape::kUnderscore:
      return {LogicalOffset(x, border_padding.block_start + (free_space / 2) +
                                   bar_caret_height),
              caret_size};
  }
}

void LayoutBoxModelObject::MoveChildTo(
    LayoutBoxModelObject* to_box_model_object,
    LayoutObject* child,
    LayoutObject* before_child) {
  NOT_DESTROYED();
  DCHECK_EQ(this, child->Parent());
  DCHECK(!before_child || to_box_model_object == before_child->Parent());

  to_box_model_object->AddChild(VirtualChildren()->RemoveChildNode(this, child),
                                before_child);
}

void LayoutBoxModelObject::MoveChildrenTo(
    LayoutBoxModelObject* to_box_model_object,
    LayoutObject* start_child,
    LayoutObject* end_child,
    LayoutObject* before_child) {
  NOT_DESTROYED();

  DCHECK(!before_child || to_box_model_object == before_child->Parent());
  for (LayoutObject* child = start_child; child && child != end_child;) {
    // Save our next sibling as moveChildTo will clear it.
    LayoutObject* next_sibling = child->NextSibling();
    MoveChildTo(to_box_model_object, child, before_child);
    child = next_sibling;
  }
}

LayoutObject* LayoutBoxModelObject::SplitAnonymousBoxesAroundChild(
    LayoutObject* before_child) {
  NOT_DESTROYED();
  LayoutBox* box_at_top_of_new_branch = nullptr;

  while (before_child->Parent() != this) {
    auto* box_to_split = To<LayoutBox>(before_child->Parent());
    if (box_to_split->SlowFirstChild() != before_child &&
        box_to_split->IsAnonymous()) {
      // We have to split the parent box into two boxes and move children
      // from |beforeChild| to end into the new post box.
      LayoutBox* post_box = CreateAnonymousBoxToSplit(box_to_split);
      post_box->SetChildrenInline(box_to_split->ChildrenInline());
      auto* parent_box = To<LayoutBoxModelObject>(box_to_split->Parent());
      // We need to invalidate the |parentBox| before inserting the new node
      // so that the table paint invalidation logic knows the structure is
      // dirty.
      MarkBoxForRelayoutAfterSplit(parent_box);
      parent_box->VirtualChildren()->InsertChildNode(
          parent_box, post_box, box_to_split->NextSibling());
      box_to_split->MoveChildrenTo(post_box, before_child, nullptr);

      LayoutObject* child = post_box->SlowFirstChild();
      DCHECK(child);
      if (child && !child->NextSibling())
        CollapseLoneAnonymousBlockChild(post_box, child);
      child = box_to_split->SlowFirstChild();
      DCHECK(child);
      if (child && !child->NextSibling())
        CollapseLoneAnonymousBlockChild(box_to_split, child);

      MarkBoxForRelayoutAfterSplit(box_to_split);
      MarkBoxForRelayoutAfterSplit(post_box);
      box_at_top_of_new_branch = post_box;

      before_child = post_box;
    } else {
      before_child = box_to_split;
    }
  }

  if (box_at_top_of_new_branch) {
    MarkBoxForRelayoutAfterSplit(this);
  }

  DCHECK_EQ(before_child->Parent(), this);
  return before_child;
}

LayoutBox* LayoutBoxModelObject::CreateAnonymousBoxToSplit(
    const LayoutBox* box_to_split) const {
  NOT_DESTROYED();
  return box_to_split->CreateAnonymousBoxWithSameTypeAs(this);
}

void LayoutBoxModelObject::AttemptToMerge(LayoutBoxModelObject* prev,
                                          LayoutBoxModelObject* next) {
  if (!prev || !prev->IsAnonymous()) {
    return;
  }

  if (!next || !next->IsAnonymous()) {
    return;
  }

  DCHECK_EQ(prev->NextSibling(), next);

  DCHECK_EQ(prev->CanMergeWith(*next), next->CanMergeWith(*prev));
  if (!prev->CanMergeWith(*next)) {
    return;
  }

  LayoutBoxModelObject* last_child =
      DynamicTo<LayoutBoxModelObject>(prev->SlowLastChild());
  LayoutBoxModelObject* first_child =
      DynamicTo<LayoutBoxModelObject>(next->SlowFirstChild());

  // Shift all the children of `next` into `prev`, and destroy the
  // (now empty) sibling.
  next->MoveAllChildrenTo(prev);
  next->Destroy();

  // We now need to recurse, as there may be multiple levels of anonymous
  // objects which need to be stitched together.
  AttemptToMerge(last_child, first_child);
}

bool LayoutBoxModelObject::BackgroundTransfersToView(
    const ComputedStyle* document_element_style) const {
  NOT_DESTROYED();
  // In our painter implementation, ViewPainter instead of the painter of the
  // layout object of the document element paints the view background.
  if (IsDocumentElement())
    return true;

  // http://www.w3.org/TR/css3-background/#body-background
  // If the document element is <html> with no background, and a <body> child
  // element exists, the <body> element's background transfers to the document
  // element which in turn transfers to the view in our painter implementation.
  if (!IsBody())
    return false;

  Element* document_element = GetDocument().documentElement();
  if (!IsA<HTMLHtmlElement>(document_element))
    return false;

  if (!document_element_style)
    document_element_style = document_element->GetComputedStyle();
  DCHECK(document_element_style);
  if (document_element_style->HasBackground())
    return false;
  if (GetNode() != GetDocument().FirstBodyElement())
    return false;
  if (document_element_style->ShouldApplyAnyContainment(*document_element))
    return false;
  if (Style().ShouldApplyAnyContainment(*To<Element>(GetNode()))) {
    return false;
  }
  return true;
}

}  // namespace blink
