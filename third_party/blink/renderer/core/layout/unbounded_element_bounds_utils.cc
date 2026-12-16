// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/layout/unbounded_element_bounds_utils.h"

#include <algorithm>
#include <optional>

#include "base/check.h"
#include "third_party/blink/renderer/core/context_features/context_feature_settings.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/layout/geometry/physical_rect.h"
#include "third_party/blink/renderer/core/layout/layout_box.h"
#include "third_party/blink/renderer/core/layout/layout_box_model_object.h"
#include "third_party/blink/renderer/core/layout/layout_inline.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/layout/layout_replaced.h"
#include "third_party/blink/renderer/core/paint/clip_path_clipper.h"
#include "third_party/blink/renderer/core/paint/paint_layer.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/platform/graphics/visual_rect_flags.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/widget/frame_widget.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/geometry/rect_f.h"

namespace blink {

namespace {

// Returns `object`'s bounds without ink overflow, in its own coordinates: its
// border box plus unclipped overflow.
PhysicalRect LocalBoundsWithoutInkOverflow(const LayoutBoxModelObject& object) {
  if (const auto* box = DynamicTo<LayoutBox>(&object)) {
    PhysicalRect rect = box->PhysicalBorderBoxRect();
    // Overflow into an `overflow-clip-margin` is shown and takes input.
    if (!box->ShouldClipOverflowAlongBothAxis() ||
        box->ShouldApplyOverflowClipMargin()) {
      PhysicalRect scrollable = box->ScrollableOverflowRect();
      if (box->HasClipRelatedProperty()) {
        scrollable.Intersect(box->ClippingRect());
      }
      rect.Unite(scrollable);
    }
    // Unclipped `<svg>` content isn't scrollable overflow, but takes input.
    if (box->IsSVGRoot()) {
      PhysicalRect contents =
          To<LayoutReplaced>(box)->ComputeContentsVisualOverflow();
      if (box->HasClipRelatedProperty()) {
        contents.Intersect(box->ClippingRect());
      }
      rect.Unite(contents);
    }
    if (box->HasCSSClip()) {
      rect.Intersect(box->CSSClipRect());
    }
    return rect;
  }
  if (const auto* layout_inline = DynamicTo<LayoutInline>(&object)) {
    return layout_inline->PhysicalLinesBoundingBox();
  }
  return object.VisualOverflowRect();
}

// Returns the object whose container is `root` in the containing block chain
// of `object`, or null if `root` isn't in it.
const LayoutObject* ChildOfRootContaining(const LayoutBox& root,
                                          const LayoutObject& object) {
  const LayoutObject* current = &object;
  LayoutObject::AncestorSkipInfo skip_info(&root);
  while (current) {
    const LayoutObject* container = current->Container(&skip_info);
    if (skip_info.AncestorSkipped() || !container) {
      return nullptr;
    }
    if (container == &root) {
      return current;
    }
    current = container;
  }
  return nullptr;
}

// Expands `visual_bounds` and, if set, `bounds_without_ink_overflow`, both in
// the coordinates of `root`, by those of the descendants of `layer`.
void ExpandBoundsForDescendants(
    const LayoutBoxModelObject& root,
    const PaintLayer& layer,
    PhysicalRect& visual_bounds,
    std::optional<PhysicalRect>& bounds_without_ink_overflow) {
  const auto* root_box = DynamicTo<LayoutBox>(&root);
  for (const PaintLayer* child = layer.FirstChild(); child;
       child = child->NextSibling()) {
    const auto& child_object = child->GetLayoutObject();
    if (child_object.Style().Visibility() == EVisibility::kVisible) {
      // `MapToVisualRectInAncestorSpace` applies clips and scroll offsets for
      // ancestors up to `root`, but does not apply `root`'s own clip or
      // scroll offset. Apply them here if `root` is in `child_object`'s
      // containing block chain.
      const LayoutObject* root_child =
          root_box ? ChildOfRootContaining(*root_box, child_object) : nullptr;
      auto apply_root_clip = [&](PhysicalRect& rect) {
        if (!root_child) {
          return;
        }
        if (root_box->ContainedContentsScroll(*root_child)) {
          rect.Move(-root_box->ScrolledContentOffset());
        }
        if (root_box->HasClipRelatedProperty()) {
          rect.Intersect(root_box->ClippingRect());
        }
      };

      // `MapToVisualRectInAncestorSpace` below already expands `child_rect` for
      // filters when `child_object` is a box, but not when it is an inline.
      // Avoid including filters here for boxes so filters aren't applied twice.
      PhysicalRect child_rect =
          child_object.IsBox()
              ? child_object.VisualOverflowRect()
              : child_object.VisualOverflowRectIncludingFilters();
      if (child_object.MapToVisualRectInAncestorSpace(&root, child_rect)) {
        apply_root_clip(child_rect);
        visual_bounds.Unite(child_rect);
      }

      if (bounds_without_ink_overflow) {
        PhysicalRect rect = LocalBoundsWithoutInkOverflow(child_object);
        // Filters move and expand what is painted, not what takes input.
        if (child_object.MapToVisualRectInAncestorSpace(
                &root, rect, {VisualRectFlag::kIgnoreFilters})) {
          apply_root_clip(rect);
          bounds_without_ink_overflow->Unite(rect);
        }
      }
    }

    ExpandBoundsForDescendants(root, *child, visual_bounds,
                               bounds_without_ink_overflow);
  }
}

}  // namespace

UnboundedElementBounds ComputeUnboundedElementBounds(
    const LayoutObject& object,
    bool include_bounds_without_ink_overflow) {
  CHECK(RuntimeEnabledFeatures::UnboundedElementEnabled());
  UnboundedElementBounds result;
  if (const auto* box_model = DynamicTo<LayoutBoxModelObject>(&object)) {
    PhysicalRect visual_bounds =
        box_model->VisualOverflowRectIncludingFilters();
    std::optional<PhysicalRect> bounds_without_ink_overflow;
    if (include_bounds_without_ink_overflow) {
      bounds_without_ink_overflow = LocalBoundsWithoutInkOverflow(*box_model);
    }
    if (const auto* layer = box_model->Layer()) {
      ExpandBoundsForDescendants(*box_model, *layer, visual_bounds,
                                 bounds_without_ink_overflow);
    }
    // Intersect with the clip-path bounding box so that the browser-side window
    // bounds match the clipped/visible area of the element rather than its
    // unclipped layout size. This prevents size/origin mismatches in the
    // compositor.
    if (auto clip_path_bounds =
            ClipPathClipper::LocalClipPathBoundingBox(object)) {
      const PhysicalRect clip_rect =
          PhysicalRect::EnclosingRect(*clip_path_bounds);
      visual_bounds.Intersect(clip_rect);
      if (bounds_without_ink_overflow) {
        bounds_without_ink_overflow->Intersect(clip_rect);
      }
    }
    result.visual_bounds =
        ToEnclosingRect(object.LocalToAbsoluteRect(visual_bounds));
    if (bounds_without_ink_overflow) {
      result.bounds_without_ink_overflow = ToEnclosingRect(
          object.LocalToAbsoluteRect(*bounds_without_ink_overflow));
    }
  } else {
    result.visual_bounds = object.AbsoluteBoundingBoxRect();
    if (include_bounds_without_ink_overflow) {
      result.bounds_without_ink_overflow = result.visual_bounds;
    }
  }

  std::optional<gfx::Rect> constraining_bounds =
      object.UnboundedFrameConstrainingBounds();
  if (constraining_bounds.has_value()) {
    // This may leave nothing of the bounds without ink overflow.
    if (result.bounds_without_ink_overflow) {
      result.bounds_without_ink_overflow->Intersect(*constraining_bounds);
    }
    gfx::Rect unconstrained = result.visual_bounds;
    result.visual_bounds.Intersect(*constraining_bounds);
    if (result.visual_bounds.IsEmpty()) {
      // Intersect() resets to (0, 0, 0, 0) when completely out of bounds. Pin a
      // 1x1 rect to the nearest allowed edge instead so the surface stays
      // non-empty.
      int max_x =
          std::max(constraining_bounds->x(), constraining_bounds->right() - 1);
      int max_y =
          std::max(constraining_bounds->y(), constraining_bounds->bottom() - 1);
      int clamped_x =
          std::clamp(unconstrained.x(), constraining_bounds->x(), max_x);
      int clamped_y =
          std::clamp(unconstrained.y(), constraining_bounds->y(), max_y);
      result.visual_bounds = gfx::Rect(clamped_x, clamped_y, 1, 1);
    }
  }
  return result;
}

UnboundedSurfaceBounds ComputeUnboundedSurfaceBounds(
    const LayoutObject* object) {
  UnboundedSurfaceBounds result;
  std::optional<gfx::Rect> bounds_without_ink_overflow;
  if (object) {
    const bool privileged =
        ContextFeatureSettings::GetUnboundedElementAuth(
            object->GetDocument().GetExecutionContext()) ==
        ContextFeatureSettings::UnboundedElementAuth::kAllowedPrivileged;
    UnboundedElementBounds absolute_bounds =
        ComputeUnboundedElementBounds(*object, privileged);
    result.bounds = absolute_bounds.visual_bounds;
    bounds_without_ink_overflow = absolute_bounds.bounds_without_ink_overflow;
    if (LocalFrame* frame = object->GetFrame()) {
      // An empty rect has no position to convert, and must stay empty.
      const bool convert_bounds_without_ink_overflow =
          bounds_without_ink_overflow &&
          !bounds_without_ink_overflow->IsEmpty();
      if (auto* view = frame->View()) {
        result.bounds = view->FrameToViewport(result.bounds);
        if (convert_bounds_without_ink_overflow) {
          bounds_without_ink_overflow =
              view->FrameToViewport(*bounds_without_ink_overflow);
        }
      }
      if (auto* widget = frame->GetWidgetForLocalRoot()) {
        result.bounds = gfx::ToRoundedRect(
            widget->BlinkSpaceToDIPs(gfx::RectF(result.bounds)));
        // Enclosing, so that no part of the element lets input through.
        if (convert_bounds_without_ink_overflow) {
          bounds_without_ink_overflow =
              gfx::ToEnclosingRect(widget->BlinkSpaceToDIPs(
                  gfx::RectF(*bounds_without_ink_overflow)));
        }
      }
    }
  }
  // Unbounded elements must have a minimum size of 1x1 to prevent empty-bounds
  // compositor and platform window issues.
  result.bounds.set_width(std::max(1, result.bounds.width()));
  result.bounds.set_height(std::max(1, result.bounds.height()));
  if (bounds_without_ink_overflow) {
    gfx::Rect inner_bounds = *bounds_without_ink_overflow;
    inner_bounds.Intersect(result.bounds);
    if (inner_bounds.IsEmpty()) {
      // Nothing takes input.
      inner_bounds = gfx::Rect(result.bounds.origin(), gfx::Size());
    }
    result.ink_overflow_insets = result.bounds.InsetsFrom(inner_bounds);
  }
  return result;
}

}  // namespace blink
