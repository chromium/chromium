/*
 * Copyright (C) 2006 Apple Computer, Inc.
 * Copyright (C) 2007 Nikolas Zimmermann <zimmermann@kde.org>
 * Copyright (C) Research In Motion Limited 2010. All rights reserved.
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
 */

#include "third_party/blink/renderer/core/layout/svg/layout_svg_block.h"

#include "third_party/blink/renderer/core/layout/geometry/transform_state.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/layout/svg/layout_svg_resource_container.h"
#include "third_party/blink/renderer/core/layout/svg/layout_svg_root.h"
#include "third_party/blink/renderer/core/layout/svg/svg_layout_info.h"
#include "third_party/blink/renderer/core/layout/svg/svg_layout_support.h"
#include "third_party/blink/renderer/core/layout/svg/svg_resources.h"
#include "third_party/blink/renderer/core/layout/svg/transform_helper.h"
#include "third_party/blink/renderer/core/paint/compositing/compositing_reason_finder.h"
#include "third_party/blink/renderer/core/style/shadow_list.h"
#include "third_party/blink/renderer/core/svg/svg_element.h"

namespace blink {

LayoutSVGBlock::LayoutSVGBlock(ContainerNode* node) : LayoutBlockFlow(node) {
  DCHECK(IsA<SVGElement>(node));
}

SVGElement* LayoutSVGBlock::GetElement() const {
  NOT_DESTROYED();
  return To<SVGElement>(LayoutObject::GetNode());
}

void LayoutSVGBlock::WillBeDestroyed(const ComputedStyle* style) {
  NOT_DESTROYED();
  svg_resources::ClearEffects(*this, style);
  LayoutBlockFlow::WillBeDestroyed(style);
}

void LayoutSVGBlock::InsertedIntoTree() {
  NOT_DESTROYED();
  LayoutBlockFlow::InsertedIntoTree();
  LayoutSVGResourceContainer::MarkForLayoutAndParentResourceInvalidation(*this,
                                                                         false);
  if (Style().HasSVGEffect()) {
    SetNeedsPaintPropertyUpdate();
  }
}

void LayoutSVGBlock::WillBeRemovedFromTree() {
  NOT_DESTROYED();
  LayoutSVGResourceContainer::MarkForLayoutAndParentResourceInvalidation(*this,
                                                                         false);
  if (Style().HasSVGEffect()) {
    SetNeedsPaintPropertyUpdate();
  }
  LayoutBlockFlow::WillBeRemovedFromTree();
}

bool LayoutSVGBlock::CheckForImplicitTransformChange(
    const SVGLayoutInfo& layout_info,
    bool bbox_changed) const {
  NOT_DESTROYED();
  // If the transform is relative to the reference box, check relevant
  // conditions to see if we need to recompute the transform.
  switch (Style().TransformBox()) {
    case ETransformBox::kViewBox:
      return layout_info.viewport_changed;
    case ETransformBox::kFillBox:
    case ETransformBox::kContentBox:
    case ETransformBox::kStrokeBox:
    case ETransformBox::kBorderBox:
      return bbox_changed;
  }
  NOTREACHED();
}

void LayoutSVGBlock::UpdateTransformBeforeLayout() {
  if (!needs_transform_update_) {
    return;
  }
  local_transform_ = transform_helper::ComputeTransformIncludingMotion(
      *GetElement(), gfx::RectF());
}

bool LayoutSVGBlock::UpdateTransformAfterLayout(
    const SVGLayoutInfo& layout_info,
    bool bounds_changed) {
  NOT_DESTROYED();
  // If our transform depends on the reference box, we need to check if it needs
  // to be updated.
  if (!needs_transform_update_ && transform_uses_reference_box_) {
    needs_transform_update_ =
        CheckForImplicitTransformChange(layout_info, bounds_changed);
    if (needs_transform_update_)
      SetNeedsPaintPropertyUpdate();
  }
  if (!needs_transform_update_)
    return false;
  const gfx::RectF reference_box = transform_helper::ComputeReferenceBox(*this);
  local_transform_ = transform_helper::ComputeTransformIncludingMotion(
      *GetElement(), reference_box);
  needs_transform_update_ = false;
  return true;
}

void LayoutSVGBlock::StyleDidChange(
    StyleDifference diff,
    const ComputedStyle* old_style,
    const ComputedStyle& new_style,
    const StyleChangeContext& style_change_context) {
  NOT_DESTROYED();
  LayoutBlockFlow::StyleDidChange(diff, old_style, new_style,
                                  style_change_context);

  // |HasTransformRelatedProperty| is used for compositing so ensure it was
  // correctly set by the call to |StyleDidChange|.
  DCHECK_EQ(HasTransformRelatedProperty(),
            new_style.HasTransformRelatedPropertyForSVG());

  transform_helper::UpdateOffsetPath(*GetElement(), old_style);
  transform_uses_reference_box_ =
      transform_helper::DependsOnReferenceBox(new_style);

  if (diff.NeedsFullLayout()) {
    if (diff.transform_changed) {
      SetNeedsTransformUpdate();
    }
  }

  if (old_style && old_style->EffectiveZoom() != new_style.EffectiveZoom()) {
    // `LayoutSVGForeignObject::LocalToSVGParentTransform` and
    // `CompositorAnimations::CanStartTransformAnimationOnCompositorForSVG` have
    // a dependency on zoom which is used for the transform paint property.
    SetNeedsPaintPropertyUpdate();
  }

  svg_resources::UpdateEffects(*this, diff, old_style);

  if (!Parent())
    return;

  if (diff.blend_mode_changed) {
    DCHECK(IsBlendingAllowed());
    Parent()->DescendantIsolationRequirementsChanged(
        new_style.HasBlendMode() ? kDescendantIsolationRequired
                                 : kDescendantIsolationNeedsUpdate);
  }

  if ((new_style.HasCurrentTransformRelatedAnimation() &&
       !old_style->HasCurrentTransformRelatedAnimation()) ||
      (new_style.HasNonIdentityTransformOperation() &&
       !old_style->HasNonIdentityTransformOperation())) {
    Parent()->SetSVGDescendantMayHaveTransformRelatedOperations();
  }

  if (diff.HasDifference())
    LayoutSVGResourceContainer::StyleChanged(*this, diff);
}

void LayoutSVGBlock::MapLocalToAncestor(const LayoutBoxModelObject* ancestor,
                                        TransformState& transform_state,
                                        MapCoordinatesFlags flags) const {
  NOT_DESTROYED();
  if (this == ancestor) {
    return;
  }
  // Convert from local HTML coordinates to local SVG coordinates.
  transform_state.Move(PhysicalLocation());
  // Apply other mappings on local SVG coordinates.
  svg_layout_support::MapLocalToAncestor(*this, ancestor, transform_state,
                                         flags);
}

void LayoutSVGBlock::MapAncestorToLocal(const LayoutBoxModelObject* ancestor,
                                        TransformState& transform_state,
                                        MapCoordinatesFlags flags) const {
  NOT_DESTROYED();
  if (this == ancestor) {
    return;
  }
  // Map to local SVG coordinates.
  svg_layout_support::MapAncestorToLocal(*this, ancestor, transform_state,
                                         flags);
  // Convert from local SVG coordinates to local HTML coordinates.
  transform_state.Move(PhysicalLocation());
}

bool LayoutSVGBlock::MapToVisualRectInAncestorSpaceInternal(
    const LayoutBoxModelObject* ancestor,
    TransformState& transform_state,
    VisualRectFlags visual_rect_flags) const {
  NOT_DESTROYED();
  transform_state.Flatten();
  PhysicalRect rect = PhysicalRect::FastAndLossyFromRectF(
      transform_state.LastPlanarQuad().BoundingBox());
  // Convert from local HTML coordinates to local SVG coordinates.
  rect.Move(PhysicalLocation());
  // Apply other mappings on local SVG coordinates.
  bool retval = svg_layout_support::MapToVisualRectInAncestorSpace(
      *this, ancestor, gfx::RectF(rect), rect, visual_rect_flags);
  transform_state.SetQuad(gfx::QuadF(gfx::RectF(rect)));
  return retval;
}

}  // namespace blink
