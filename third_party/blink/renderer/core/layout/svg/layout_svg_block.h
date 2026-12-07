/*
 * Copyright (C) 2006 Apple Computer, Inc.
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

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_SVG_LAYOUT_SVG_BLOCK_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_SVG_LAYOUT_SVG_BLOCK_H_

#include "third_party/blink/renderer/core/layout/layout_block_flow.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"

namespace blink {

class SVGElement;

// A common class of SVG objects that delegate layout, paint, etc. tasks to
// LayoutBlockFlow. It has two coordinate spaces:
// - local SVG coordinate space: similar to LayoutSVGModelObject, the space
//   that localSVGTransform() applies.
// - local HTML coordinate space: defined by frameRect() as if the local SVG
//   coordinate space created a containing block. Like other LayoutBlockFlow
//   objects, LayoutSVGBlock's frameRect() is also in physical coordinates with
//   flipped blocks direction in the "containing block".
class LayoutSVGBlock : public LayoutBlockFlow {
 public:
  explicit LayoutSVGBlock(ContainerNode*);

  // These mapping functions map coordinates in HTML spaces.
  void MapLocalToAncestor(const LayoutBoxModelObject* ancestor,
                          TransformState&,
                          MapCoordinatesFlags) const final;
  void MapAncestorToLocal(const LayoutBoxModelObject* ancestor,
                          TransformState&,
                          MapCoordinatesFlags) const final;

  AffineTransform LocalSVGTransform() const final {
    NOT_DESTROYED();
    return local_transform_;
  }
  void SetNeedsTransformUpdate() override {
    NOT_DESTROYED();
    needs_transform_update_ = true;
  }

  PaintLayerType LayerTypeRequired() const override {
    NOT_DESTROYED();
    return kNoPaintLayer;
  }

  SVGElement* GetElement() const;

 protected:
  void WillBeDestroyed(const ComputedStyle*) override;
  void InsertedIntoTree() override;
  void WillBeRemovedFromTree() override;

  bool MapToVisualRectInAncestorSpaceInternal(
      const LayoutBoxModelObject* ancestor,
      TransformState&,
      VisualRectFlags) const final;

  AffineTransform local_transform_;
  // True if `local_transform_` is not up-to-date.
  bool needs_transform_update_ : 1 = true;
  // The transform applied to the object depends on the reference box (i.e
  // translate(50%, 50%) or similar).
  bool transform_uses_reference_box_ : 1 = false;

  bool IsSVG() const final {
    NOT_DESTROYED();
    return true;
  }

  // Per CSS Contain (https://drafts.csswg.org/css-contain-2/#contain-applies)
  // and https://github.com/w3c/csswg-drafts/issues/2987, containment only
  // applies to <svg> elements with an associated CSS layout box
  // (LayoutSVGRoot), not to other SVG elements like <text> or <foreignObject>.
  bool IsEligibleForPaintOrLayoutContainment() const final {
    NOT_DESTROYED();
    return !RuntimeEnabledFeatures::DisplayLockLayoutObjectEligibilityEnabled();
  }
  bool IsEligibleForSizeContainment() const final {
    NOT_DESTROYED();
    return !RuntimeEnabledFeatures::DisplayLockLayoutObjectEligibilityEnabled();
  }

  bool CheckForImplicitTransformChange(const SVGLayoutInfo&,
                                       bool bbox_changed) const;
  void UpdateTransformBeforeLayout();
  bool UpdateTransformAfterLayout(const SVGLayoutInfo&, bool bounds_changed);
  void StyleDidChange(StyleDifference,
                      const ComputedStyle* old_style,
                      const ComputedStyle& new_style,
                      const StyleChangeContext&) override;
  bool ShouldBeHandledAsFloating(const ComputedStyle&) const override {
    NOT_DESTROYED();
    return false;
  }

 private:
  // LayoutSVGBlock subclasses should use GetElement() instead.
  void GetNode() const = delete;
};

}  // namespace blink
#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_SVG_LAYOUT_SVG_BLOCK_H_
