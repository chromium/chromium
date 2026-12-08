/*
 * Copyright (C) 2004, 2005, 2007 Nikolas Zimmermann <zimmermann@kde.org>
 * Copyright (C) 2004, 2005, 2007 Rob Buis <buis@kde.org>
 * Copyright (C) 2009 Google, Inc.  All rights reserved.
 * Copyright (C) 2009 Apple Inc. All rights reserved.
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

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_SVG_LAYOUT_SVG_CONTAINER_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_SVG_LAYOUT_SVG_CONTAINER_H_

#include "base/check_op.h"
#include "third_party/blink/renderer/core/layout/svg/layout_svg_model_object.h"
#include "third_party/blink/renderer/core/layout/svg/svg_content_container.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"

namespace blink {

class SVGElement;
enum class SVGTransformChange;

class LayoutSVGContainer : public LayoutSVGModelObject {
 public:
  explicit LayoutSVGContainer(SVGElement*);
  ~LayoutSVGContainer() override;
  void Trace(Visitor*) const override;

  // If you have a LayoutSVGContainer, use firstChild or lastChild instead.
  void SlowFirstChild() const = delete;
  void SlowLastChild() const = delete;

  LayoutObject* FirstChild() const {
    NOT_DESTROYED();
    DCHECK_EQ(&content_.Children(), VirtualChildren());
    return content_.Children().FirstChild();
  }
  LayoutObject* LastChild() const {
    NOT_DESTROYED();
    DCHECK_EQ(&content_.Children(), VirtualChildren());
    return content_.Children().LastChild();
  }

  void Paint(const PaintInfo&) const override;
  void StyleDidChange(StyleDifference,
                      const ComputedStyle* old_style,
                      const ComputedStyle& new_style,
                      const StyleChangeContext&) override;
  void SetNeedsTransformUpdate() override;
  bool IsObjectBoundingBoxValid() const {
    NOT_DESTROYED();
    return content_.ObjectBoundingBoxValid();
  }

  bool HasNonIsolatedBlendingDescendants() const final;

  // Whether this container itself (excluding descendants) depends on the
  // viewport dimensions. Computed during UpdateSVGLayout().
  bool SelfHasViewportDependence() const {
    NOT_DESTROYED();
    return self_has_viewport_dependence_;
  }

  const char* GetName() const override {
    NOT_DESTROYED();
    return "LayoutSVGContainer";
  }

  gfx::RectF ObjectBoundingBox() const final {
    NOT_DESTROYED();
    return content_.ObjectBoundingBox();
  }

  gfx::RectF ComputeContentVisualOverflowRect(
      SVGContentContainer::OverflowRectOption option) const {
    NOT_DESTROYED();
    return content_.ComputeVisualOverflowRect(option);
  }

 protected:
  LayoutObjectChildList* VirtualChildren() final {
    NOT_DESTROYED();
    return &content_.Children();
  }
  const LayoutObjectChildList* VirtualChildren() const final {
    NOT_DESTROYED();
    return &content_.Children();
  }
  SVGContentContainer& Content() {
    NOT_DESTROYED();
    return content_;
  }
  const SVGContentContainer& Content() const {
    NOT_DESTROYED();
    return content_;
  }

  bool IsSVGContainer() const final {
    NOT_DESTROYED();
    return true;
  }
  SVGLayoutResult UpdateSVGLayout(const SVGLayoutInfo&) override;
  // Update LayoutObject state after layout has completed. Returns true if
  // boundaries needs to be propagated (because of a change to the transform).
  bool UpdateAfterSVGLayout(const SVGLayoutInfo&,
                            SVGTransformChange transform_change,
                            bool bbox_changed);

  void SetTransformUsesReferenceBox(bool transform_uses_reference_box) {
    NOT_DESTROYED();
    transform_uses_reference_box_ = transform_uses_reference_box;
  }

  void AddChild(LayoutObject* child,
                LayoutObject* before_child = nullptr) final;
  void RemoveChild(LayoutObject*) final;

  gfx::RectF StrokeBoundingBox() const final {
    NOT_DESTROYED();
    return content_.ComputeStrokeBoundingBox();
  }

  gfx::RectF DecoratedBoundingBox() const final {
    NOT_DESTROYED();
    return content_.DecoratedBoundingBox();
  }

  bool NodeAtPoint(HitTestResult&,
                   const HitTestLocation&,
                   const PhysicalOffset& accumulated_offset,
                   HitTestPhase) override;

  // Called during layout to update the local transform.
  virtual SVGTransformChange UpdateLocalTransform(
      const gfx::RectF& reference_box);

  void DescendantIsolationRequirementsChanged(DescendantIsolationState) final;

 private:
  SVGContentContainer content_;
  // True if the local transform of this object is not up-to-date.
  bool needs_transform_update_ : 1 = true;
  // The transform applied to the object depends on the reference box (i.e
  // translate(50%, 50%) or similar).
  bool transform_uses_reference_box_ : 1 = false;
  // True if any descendants that are not isolated uses a non-default
  // blend-mode (not source-over/"normal").
  mutable bool has_non_isolated_blending_descendants_ : 1 = false;
  // True if the above flag is not up-to-date.
  mutable bool has_non_isolated_blending_descendants_dirty_ : 1 = false;
  // True if this object depends on the size of the viewport.
  bool self_has_viewport_dependence_ : 1 = false;
};

template <>
struct DowncastTraits<LayoutSVGContainer> {
  static bool AllowFrom(const LayoutObject& object) {
    return object.IsSVGContainer();
  }
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_SVG_LAYOUT_SVG_CONTAINER_H_
