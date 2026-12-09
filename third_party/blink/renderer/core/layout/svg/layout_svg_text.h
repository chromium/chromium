// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_SVG_LAYOUT_SVG_TEXT_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_SVG_LAYOUT_SVG_TEXT_H_

#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/layout/svg/layout_svg_block.h"

namespace blink {

// The LayoutNG representation of SVG <text>.
class LayoutSVGText final : public LayoutSVGBlock {
 public:
  explicit LayoutSVGText(Element* element);

  void SubtreeStructureChanged(LayoutInvalidationReasonForTracing);
  // This is called whenever a text layout attribute on the <text> or a
  // descendant <tspan> is changed.
  void SetNeedsPositioningValuesUpdate();
  void SetNeedsTextMetricsUpdate();
  bool NeedsTextMetricsUpdate() const;

  bool IsObjectBoundingBoxValid() const;

  // These two functions return a LayoutSVGText or nullptr.
  static LayoutSVGText* LocateLayoutSVGTextAncestor(LayoutObject*);
  static const LayoutSVGText* LocateLayoutSVGTextAncestor(const LayoutObject*);

  static void NotifySubtreeStructureChanged(LayoutObject*,
                                            LayoutInvalidationReasonForTracing);

 private:
  // LayoutObject override:
  SVGLayoutResult UpdateSVGLayout(const SVGLayoutInfo&) override;
  // Update `bounding_box_`, `decorated_bounds_` and `visual_bounds_` after
  // layout. Returns true if any of them changed.
  bool UpdateCachedBounds(const gfx::RectF& old_object_bounds);
  // Update LayoutObject state after layout has completed. Returns true if
  // boundaries needs to be propagated (because of a change to the transform).
  bool UpdateAfterSVGLayout(const SVGLayoutInfo&, bool bounds_changed);

  const char* GetName() const override;
  bool IsSVGText() const final {
    NOT_DESTROYED();
    return true;
  }
  bool IsChildAllowed(LayoutObject* child, const ComputedStyle&) const override;
  void AddChild(LayoutObject* child, LayoutObject* before_child) override;
  void RemoveChild(LayoutObject* child) override;
  gfx::RectF ObjectBoundingBox() const override;
  gfx::RectF StrokeBoundingBox() const override;
  gfx::RectF DecoratedBoundingBox() const override;
  gfx::RectF VisualRectInLocalSVGCoordinates() const override;
  void QuadsInAncestorInternal(Vector<gfx::QuadF>&,
                               const LayoutBoxModelObject* ancestor,
                               MapCoordinatesFlags,
                               BoxQuadType) const override;
  gfx::RectF LocalBoundingBoxRectForAccessibility(
      IncludeDescendants include_descendants) const override;
  void StyleDidChange(StyleDifference,
                      const ComputedStyle* old_style,
                      const ComputedStyle& new_style,
                      const StyleChangeContext&) override;
  void WillBeDestroyed(const ComputedStyle*) override;
  bool NodeAtPoint(HitTestResult& result,
                   const HitTestLocation& hit_test_location,
                   const PhysicalOffset& accumulated_offset,
                   HitTestPhase phase) override;
  PositionWithAffinity PositionForPoint(
      const PhysicalOffset& point_in_contents) const override;

  // LayoutBox override:
  bool CreatesNewFormattingContext() const override;
  void UpdateFromStyle() override;

  // LayoutBlock override:
  void Paint(const PaintInfo&) const override;

  void UpdateFont();
  void UpdateTransformAffectsVectorEffect();
  void InvalidateDescendantObjectBoundingBoxes();

  // `bounding_box_` is mutable for on-demand computation in a const method.
  mutable gfx::RectF bounding_box_;
  gfx::RectF decorated_bounds_;
  gfx::RectF visual_bounds_;
  mutable bool needs_update_bounding_box_ : 1 = true;

  bool needs_text_metrics_update_ : 1 = true;
};

template <>
struct DowncastTraits<LayoutSVGText> {
  static bool AllowFrom(const LayoutObject& object) {
    return object.IsSVGText();
  }
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_SVG_LAYOUT_SVG_TEXT_H_
