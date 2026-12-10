/*
 * Copyright (C) 2006 Alexander Kellett <lypanov@kde.org>
 * Copyright (C) 2006 Apple Computer, Inc.
 * Copyright (C) 2007 Nikolas Zimmermann <zimmermann@kde.org>
 * Copyright (C) 2007, 2008, 2009 Rob Buis <buis@kde.org>
 * Copyright (C) 2009 Google, Inc.
 * Copyright (C) 2009 Dirk Schulze <krit@webkit.org>
 * Copyright (C) 2010 Patrick Gansterer <paroga@paroga.com>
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

#include "third_party/blink/renderer/core/layout/svg/layout_svg_image.h"

#include "third_party/blink/renderer/core/layout/geometry/physical_rect.h"
#include "third_party/blink/renderer/core/layout/hit_test_location.h"
#include "third_party/blink/renderer/core/layout/hit_test_result.h"
#include "third_party/blink/renderer/core/layout/layout_image_resource.h"
#include "third_party/blink/renderer/core/layout/layout_object_inlines.h"
#include "third_party/blink/renderer/core/layout/layout_replaced.h"
#include "third_party/blink/renderer/core/layout/natural_sizing_info.h"
#include "third_party/blink/renderer/core/layout/pointer_events_hit_rules.h"
#include "third_party/blink/renderer/core/layout/svg/layout_svg_resource_container.h"
#include "third_party/blink/renderer/core/layout/svg/svg_layout_info.h"
#include "third_party/blink/renderer/core/layout/svg/svg_layout_support.h"
#include "third_party/blink/renderer/core/layout/svg/svg_resources.h"
#include "third_party/blink/renderer/core/layout/svg/transform_helper.h"
#include "third_party/blink/renderer/core/layout/svg/transformed_hit_test_location.h"
#include "third_party/blink/renderer/core/paint/clip_path_clipper.h"
#include "third_party/blink/renderer/core/paint/svg_image_painter.h"
#include "third_party/blink/renderer/core/svg/svg_image_element.h"
#include "third_party/blink/renderer/core/svg/svg_length_functions.h"
#include "third_party/blink/renderer/platform/graphics/paint/paint_record.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"

namespace blink {

LayoutSVGImage::LayoutSVGImage(SVGImageElement* impl)
    : LayoutSVGModelObject(impl),
      image_resource_(MakeGarbageCollected<LayoutImageResource>()) {
  image_resource_->Initialize(this);
}

LayoutSVGImage::~LayoutSVGImage() = default;

void LayoutSVGImage::Trace(Visitor* visitor) const {
  visitor->Trace(image_resource_);
  LayoutSVGModelObject::Trace(visitor);
}

void LayoutSVGImage::StyleDidChange(
    StyleDifference diff,
    const ComputedStyle* old_style,
    const ComputedStyle& new_style,
    const StyleChangeContext& style_change_context) {
  NOT_DESTROYED();
  transform_helper::UpdateOffsetPath(*GetElement(), old_style);
  transform_uses_reference_box_ =
      transform_helper::DependsOnReferenceBox(new_style);

  if (old_style && EverHadLayout()) {
    bool length_attribute_changed = old_style->X() != new_style.X() ||
                                    old_style->Y() != new_style.Y() ||
                                    old_style->Width() != new_style.Width() ||
                                    old_style->Height() != new_style.Height();
    if (length_attribute_changed) {
      LayoutSVGResourceContainer::MarkForLayoutAndParentResourceInvalidation(
          *this);
    }
  }

  LayoutSVGModelObject::StyleDidChange(diff, old_style, new_style,
                                       style_change_context);
}

void LayoutSVGImage::WillBeDestroyed(const ComputedStyle* style) {
  NOT_DESTROYED();
  image_resource_->Shutdown();

  LayoutSVGModelObject::WillBeDestroyed(style);
}

gfx::SizeF LayoutSVGImage::CalculateObjectSize() const {
  NOT_DESTROYED();

  const SVGViewportResolver viewport_resolver(*this);
  gfx::Vector2dF style_size = VectorForLengthPair(
      Style().Width(), Style().Height(), viewport_resolver, Style());
  // TODO(https://crbug.com/313072): This needs a bit of work to support
  // intrinsic keywords, calc-size(), etc. values for width and height.
  bool width_is_auto = style_size.x() < 0 || Style().Width().IsAuto();
  bool height_is_auto = style_size.y() < 0 || Style().Height().IsAuto();
  if (!width_is_auto && !height_is_auto)
    return gfx::SizeF(style_size.x(), style_size.y());

  const gfx::SizeF kDefaultObjectSize(LayoutReplaced::kDefaultWidth,
                                      LayoutReplaced::kDefaultHeight);
  if (!image_resource_->HasImage() || image_resource_->ErrorOccurred()) {
    return gfx::SizeF(style_size.x(), style_size.y());
  }
  NaturalSizingInfo sizing_info = image_resource_->GetNaturalDimensions(1);

  const gfx::SizeF concrete_object_size =
      ConcreteObjectSize(sizing_info, kDefaultObjectSize);
  if (width_is_auto && height_is_auto) {
    return concrete_object_size;
  }

  const bool has_intrinsic_ratio = !sizing_info.aspect_ratio.IsEmpty();
  if (height_is_auto) {
    if (has_intrinsic_ratio) {
      return gfx::SizeF(
          style_size.x(),
          ResolveHeightForRatio(style_size.x(), sizing_info.aspect_ratio));
    }
    return gfx::SizeF(style_size.x(), concrete_object_size.height());
  }

  DCHECK(width_is_auto);
  if (has_intrinsic_ratio) {
    return gfx::SizeF(
        ResolveWidthForRatio(style_size.y(), sizing_info.aspect_ratio),
        style_size.y());
  }
  return gfx::SizeF(concrete_object_size.width(), style_size.y());
}

gfx::SizeF LayoutSVGImage::CalculateNormalizedObjectSize() const {
  NOT_DESTROYED();
  const gfx::SizeF size = CalculateObjectSize();
  // A zero width or height disables rendering, and collapses the bounding
  // box to empty.
  if (size.IsEmpty() &&
      RuntimeEnabledFeatures::SvgEmptyBBoxForNonRenderedEnabled()) {
    return gfx::SizeF();
  }
  return size;
}

bool LayoutSVGImage::UpdateBoundingBox() {
  NOT_DESTROYED();
  const gfx::RectF old_object_bounding_box = object_bounding_box_;

  object_bounding_box_ = gfx::RectF(CalculateNormalizedObjectSize());
  if (!object_bounding_box_.IsEmpty() ||
      !RuntimeEnabledFeatures::SvgEmptyBBoxForNonRenderedEnabled()) {
    const SVGViewportResolver viewport_resolver(*this);
    const ComputedStyle& style = Style();
    object_bounding_box_.set_origin(
        PointForLengthPair(style.X(), style.Y(), viewport_resolver, style));
  }

  return old_object_bounding_box != object_bounding_box_;
}

SVGLayoutResult LayoutSVGImage::UpdateSVGLayout(
    const SVGLayoutInfo& layout_info) {
  NOT_DESTROYED();
  DCHECK(NeedsLayout());

  bool bounds_changed = UpdateBoundingBox();
  if (UpdateAfterSVGLayout(layout_info, bounds_changed)) {
    bounds_changed = true;
  }

  const bool has_viewport_dependence =
      (transform_uses_reference_box_ &&
       Style().TransformBox() == ETransformBox::kViewBox) ||
      Style().Width().HasPercent() || Style().Height().HasPercent() ||
      Style().X().HasPercent() || Style().Y().HasPercent();

  DCHECK(!needs_transform_update_);
  ClearNeedsLayout();
  return SVGLayoutResult(bounds_changed, has_viewport_dependence);
}

bool LayoutSVGImage::UpdateAfterSVGLayout(const SVGLayoutInfo& layout_info,
                                          bool bounds_changed) {
  if (bounds_changed) {
    SetShouldDoFullPaintInvalidation(PaintInvalidationReason::kSVGResource);

    // Invalidate all resources of this client if our reference box changed.
    if (EverHadLayout())
      SVGResourceInvalidator(*this).InvalidateEffects();
  }
  if (!needs_transform_update_ && transform_uses_reference_box_) {
    needs_transform_update_ =
        CheckForImplicitTransformChange(layout_info, bounds_changed);
    if (needs_transform_update_)
      SetNeedsPaintPropertyUpdate();
  }
  if (needs_transform_update_) {
    local_transform_ =
        transform_helper::ComputeTransformIncludingMotion(*GetElement());
    needs_transform_update_ = false;
    return true;
  }
  return false;
}

void LayoutSVGImage::Paint(const PaintInfo& paint_info) const {
  NOT_DESTROYED();
  SVGImagePainter(*this).Paint(paint_info);
}

bool LayoutSVGImage::NodeAtPoint(HitTestResult& result,
                                 const HitTestLocation& hit_test_location,
                                 const PhysicalOffset& accumulated_offset,
                                 HitTestPhase phase) {
  NOT_DESTROYED();
  DCHECK_EQ(accumulated_offset, PhysicalOffset());
  // We only draw in the foreground phase, so we only hit-test then.
  if (phase != HitTestPhase::kForeground)
    return false;

  const ComputedStyle& style = Style();
  PointerEventsHitRules hit_rules(PointerEventsHitRules::kSvgImageHitTesting,
                                  result.GetHitTestRequest(),
                                  style.UsedPointerEvents());
  if (hit_rules.require_visible &&
      style.Visibility() != EVisibility::kVisible) {
    return false;
  }

  TransformedHitTestLocation local_location(hit_test_location, *this);
  if (!local_location)
    return false;
  // Like PaintLayer::HitTestLayer, occlusion tests skip the exact clip-path
  // test, which can miss painted area for rect-based locations. Unlike HTML,
  // SVG children have no clip rect from the clip-path bounds, so the whole
  // unclipped area occludes.
  if (HasClipPath() && !result.GetHitTestRequest().IsHitTestVisualOverflow() &&
      !ClipPathClipper::HitTest(*this, *local_location)) {
    return false;
  }

  bool is_visual_overflow =
      result.GetHitTestRequest().IsHitTestVisualOverflow();
  if (is_visual_overflow || hit_rules.can_hit_fill ||
      hit_rules.can_hit_bounding_box) {
    gfx::RectF bounds = object_bounding_box_;
    if (is_visual_overflow) [[unlikely]] {
      bounds = svg_layout_support::ApplyFiltersToRect(*this, bounds);
    }
    if (local_location->Intersects(bounds)) {
      UpdateHitTestResult(result, PhysicalOffset::FromPointFRound(
                                      local_location->TransformedPoint()));
      if (result.AddNodeToListBasedTestResult(
              GetElement(), *local_location,
              PhysicalRect::EnclosingRect(bounds)) == kStopHitTesting) {
        return true;
      }
    }
  }
  return false;
}

void LayoutSVGImage::ImageChanged(WrappedImagePtr, CanDeferInvalidation defer) {
  NOT_DESTROYED();
  // Notify parent resources that we've changed. This also invalidates
  // references from resources (filters) that may have a cached
  // representation of this image/layout object.
  LayoutSVGResourceContainer::MarkForLayoutAndParentResourceInvalidation(*this,
                                                                         false);

  if (CalculateNormalizedObjectSize() != object_bounding_box_.size()) {
    SetNeedsLayout(layout_invalidation_reason::kSizeChanged);
  }

  SetShouldDoFullPaintInvalidationWithoutLayoutChange(
      PaintInvalidationReason::kImage);
}

}  // namespace blink
