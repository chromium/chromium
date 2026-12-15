// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/paint/border_shape_painter.h"

#include "third_party/blink/renderer/core/layout/geometry/physical_rect.h"
#include "third_party/blink/renderer/core/paint/border_shape_utils.h"
#include "third_party/blink/renderer/core/paint/box_border_painter.h"
#include "third_party/blink/renderer/core/paint/paint_auto_dark_mode.h"
#include "third_party/blink/renderer/core/style/border_edge.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/core/style/shadow_list.h"
#include "third_party/blink/renderer/core/style/style_border_shape.h"
#include "third_party/blink/renderer/platform/geometry/stroke_data.h"
#include "third_party/blink/renderer/platform/graphics/graphics_context.h"
#include "third_party/blink/renderer/platform/graphics/graphics_context_state_saver.h"
#include "third_party/blink/renderer/platform/graphics/graphics_context_types.h"
#include "third_party/blink/renderer/platform/graphics/styled_stroke_data.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/text/writing_mode_utils.h"
#include "third_party/blink/renderer/platform/transforms/affine_transform.h"
#include "third_party/skia/include/core/SkPathBuilder.h"
#include "third_party/skia/include/pathops/SkPathOps.h"
#include "ui/gfx/geometry/outsets_f.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/vector2d_f.h"

namespace blink {
namespace {

// The default miter limit of 4.0 is suitable for shapes containing curves or
// arcs (such as shape() and path() with curved segments) to prevent huge miter
// spikes at sharp cusps. For purely linear polygon shapes, however, we use a
// large finite miter limit so acute polygon corners remain sharp miters
// rather than being cut off into bevels.
// Note: using an infinite or maximum float miter limit is not supported
// by Skia, as squaring it during internal miter length calculations causes
// floating-point overflow and fails internal finiteness validation checks.
constexpr float kBorderShapePolygonMiterLimit = 1e10f;

Path OuterPathWithoutStroke(const ComputedStyle& style,
                            const PhysicalRect& outer_reference_rect) {
  CHECK(style.HasBorderShape());

  const StyleBorderShape& border_shape = *style.BorderShape();
  return border_shape.OuterShape().GetPath(gfx::RectF(outer_reference_rect),
                                           style.EffectiveZoom(), 1);
}

StrokeData GetStrokeData(const StyleBorderShape& border_shape,
                         const Path& path,
                         float thickness,
                         StrokeData stroke_data = StrokeData()) {
  stroke_data.SetThickness(thickness);

  // The default miter limit of 4.0 is suitable for shapes containing curves or
  // arcs (such as shape() and path() with curved segments) to prevent huge
  // miter spikes at sharp cusps. For purely linear polygon shapes, however, we
  // use a large finite miter limit so acute polygon corners remain sharp miters
  // rather than being cut off into bevels.
  const uint32_t segment_masks = path.GetSkPath().getSegmentMasks();
  if ((segment_masks & ~SkPath::kLine_SegmentMask) == 0) {
    stroke_data.SetMiterLimit(kBorderShapePolygonMiterLimit);
  }

  // If the shape is a polygon with CSS `round <length>`, set line join to round
  // to handle floating-point noise micro-segments and prevent bevel flattening.
  // Note: When line join is round (kRoundJoin), Skia renders rounded joins and
  // completely ignores the miter limit value.
  const BasicShape& outer_shape = border_shape.OuterShape();
  if (outer_shape.GetType() == BasicShape::kBasicShapePolygonType &&
      To<BasicShapePolygon>(outer_shape).HasRoundingRadius()) {
    stroke_data.SetLineJoin(kRoundJoin);
  }

  return stroke_data;
}

}  // namespace

Path BorderShapePainter::OuterPath(const ComputedStyle& style,
                                   const PhysicalRect& outer_reference_rect) {
  CHECK(style.HasBorderShape());
  Path outer_path = OuterPathWithoutStroke(style, outer_reference_rect);
  if (style.BorderShape()->HasSeparateInnerShape()) {
    return outer_path;
  }

  // A stroke thickness of 0 renders a hairline path, but we want to render
  // nothing.
  DerivedStroke derived_stroke = RelevantSideForBorderShape(style);
  if (!derived_stroke.thickness) {
    return outer_path;
  }

  // Add stroke to the outer path, if we don't have an inner one.
  StrokeData stroke_data =
      GetStrokeData(*style.BorderShape(), outer_path, derived_stroke.thickness);
  SkOpBuilder builder;
  builder.add(outer_path.GetSkPath(), SkPathOp::kUnion_SkPathOp);
  Path stroke_path = outer_path.StrokePath(stroke_data, AffineTransform());
  builder.add(stroke_path.GetSkPath(), SkPathOp::kUnion_SkPathOp);
  SkPath result;
  return builder.resolve(&result) ? Path(result) : outer_path;
}

Path BorderShapePainter::InnerPath(const ComputedStyle& style,
                                   const PhysicalRect& inner_reference_rect) {
  CHECK(style.HasBorderShape());

  const StyleBorderShape& border_shape = *style.BorderShape();
  Path inner_path = border_shape.InnerShape().GetPath(
      gfx::RectF(inner_reference_rect), style.EffectiveZoom(), 1);

  if (border_shape.HasSeparateInnerShape()) {
    return inner_path;
  }

  // For single-shape border-shape, the border is drawn as a stroke centered on
  // the path with the border width as the stroke thickness. The inner edge of
  // the border is therefore at path - border_width/2.
  DerivedStroke derived_stroke = RelevantSideForBorderShape(style);
  if (derived_stroke.thickness <= 0) {
    return inner_path;
  }

  StrokeData stroke_data =
      GetStrokeData(*style.BorderShape(), inner_path, derived_stroke.thickness);
  Path stroke_path = inner_path.StrokePath(stroke_data, AffineTransform());
  SkOpBuilder builder;
  builder.add(inner_path.GetSkPath(), SkPathOp::kUnion_SkPathOp);
  builder.add(stroke_path.GetSkPath(), SkPathOp::kDifference_SkPathOp);
  SkPath result;
  return builder.resolve(&result) ? Path(result) : inner_path;
}

Path BorderShapePainter::OuterPathWithOffset(
    const ComputedStyle& style,
    const PhysicalRect& outer_reference_rect,
    float offset) {
  CHECK(style.HasBorderShape());

  Path base_path = OuterPathWithoutStroke(style, outer_reference_rect);
  float total_offset = offset;

  // Add half the border thickness to reach the outer edge of the border
  if (!style.BorderShape()->HasSeparateInnerShape()) {
    DerivedStroke derived_stroke = RelevantSideForBorderShape(style);
    total_offset += derived_stroke.thickness / 2.0f;
  }

  if (total_offset == 0) {
    return base_path;
  }

  const SkPath& sk_base = base_path.GetSkPath();

  // Ovals
  SkRect oval_bounds;
  if (sk_base.isOval(&oval_bounds)) {
    SkRect outset_bounds = oval_bounds.makeOutset(total_offset, total_offset);
    if (outset_bounds.width() > 0 && outset_bounds.height() > 0) {
      return SkPath::Oval(outset_bounds);
    }
    return Path();
  }

  // RRects
  SkRRect rrect;
  if (sk_base.isRRect(&rrect)) {
    SkRRect outset_rrect;
    rrect.outset(total_offset, total_offset, &outset_rrect);
    if (outset_rrect.rect().width() > 0 && outset_rrect.rect().height() > 0) {
      return SkPath::RRect(outset_rrect);
    }
    return Path();
  }

  // Anything else
  StrokeData stroke_data = GetStrokeData(*style.BorderShape(), base_path,
                                         std::abs(total_offset) * 2);
  Path stroke_path = base_path.StrokePath(stroke_data, AffineTransform());

  SkOpBuilder builder;
  builder.add(sk_base, SkPathOp::kUnion_SkPathOp);

  if (total_offset > 0) {
    // Expand: union the path with its combined stroke
    builder.add(stroke_path.GetSkPath(), SkPathOp::kUnion_SkPathOp);
  } else {
    // Contract: intersect the path with inverted stroke
    builder.add(stroke_path.GetSkPath(), SkPathOp::kDifference_SkPathOp);
  }
  SkPath result;
  return builder.resolve(&result) ? Path(result) : base_path;
}

void FillShapeBand(GraphicsContext& context,
                   const ComputedStyle& style,
                   const PhysicalRect& outer_reference_rect,
                   float outer_extent,
                   float inner_extent,
                   const AutoDarkMode& auto_dark_mode) {
  const Path outer_path = BorderShapePainter::OuterPathWithOffset(
      style, outer_reference_rect, outer_extent);
  const Path inner_path = BorderShapePainter::OuterPathWithOffset(
      style, outer_reference_rect, inner_extent);
  SkPathBuilder builder(SkPathFillType::kEvenOdd);
  builder.addPath(outer_path.GetSkPath());
  builder.addPath(inner_path.GetSkPath());
  context.FillPath(Path(builder.detach()), auto_dark_mode);
}

void PaintDottedOrDashedShapeBand(GraphicsContext& context,
                                  const ComputedStyle& style,
                                  const PhysicalRect& outer_reference_rect,
                                  const Path& center_path,
                                  float width,
                                  const Color& color,
                                  EBorderStyle border_style,
                                  float outer_extent,
                                  float inner_extent,
                                  const AutoDarkMode& auto_dark_mode) {
  const StrokeStyle stroke_style =
      border_style == EBorderStyle::kDashed ? kDashedStroke : kDottedStroke;
  StyledStrokeData styled_stroke;
  styled_stroke.SetStyle(stroke_style);
  const int int_width = static_cast<int>(std::round(width));
  // The stroke is clipped to the band; drawing wider than the band ensures
  // dashes/dots fill the clip when width is odd (matches the behavior in
  // ComplexOutlinePainter::PaintDottedOrDashedOutline).
  const bool odd_dashed = (int_width % 2) && StyledStrokeData::StrokeIsDashed(
                                                 int_width, stroke_style);
  styled_stroke.SetThickness(odd_dashed ? width + 2 : width);

  const StrokeData stroke_data = GetStrokeData(
      *style.BorderShape(), center_path, styled_stroke.Thickness(),
      styled_stroke.ConvertToStrokeData({static_cast<int>(center_path.length()),
                                         int_width, center_path.IsClosed()}));

  // Clip to the band so an oversized stroke stays within it.
  GraphicsContextStateSaver saver(context);
  const Path outer_path = BorderShapePainter::OuterPathWithOffset(
      style, outer_reference_rect, outer_extent);
  const Path inner_path = BorderShapePainter::OuterPathWithOffset(
      style, outer_reference_rect, inner_extent);
  SkPathBuilder clip_builder(SkPathFillType::kEvenOdd);
  clip_builder.addPath(outer_path.GetSkPath());
  clip_builder.addPath(inner_path.GetSkPath());
  context.ClipPath(clip_builder.detach(), kAntiAliased);

  context.SetStrokeColor(color);
  context.SetStroke(stroke_data);
  context.StrokePath(center_path, auto_dark_mode);
}

void PaintDoubleShapeBand(GraphicsContext& context,
                          const ComputedStyle& style,
                          const PhysicalRect& outer_reference_rect,
                          float width,
                          const Color& color,
                          float outer_extent,
                          float inner_extent,
                          const AutoDarkMode& auto_dark_mode) {
  context.SetFillColor(color);
  const int int_width = static_cast<int>(std::round(width));
  const BorderEdge edge(int_width, color, EBorderStyle::kDouble);
  const int outer_stripe =
      edge.GetDoubleBorderStripeWidth(BorderEdge::kDoubleBorderStripeOuter);
  const int inner_stripe =
      edge.GetDoubleBorderStripeWidth(BorderEdge::kDoubleBorderStripeInner);
  if (outer_stripe <= 0 || inner_stripe >= int_width) {
    FillShapeBand(context, style, outer_reference_rect, outer_extent,
                  inner_extent, auto_dark_mode);
    return;
  }
  FillShapeBand(context, style, outer_reference_rect, outer_extent,
                outer_extent - outer_stripe, auto_dark_mode);
  FillShapeBand(context, style, outer_reference_rect,
                outer_extent - inner_stripe, inner_extent, auto_dark_mode);
}

// Shared implementation for Paint() and PaintBorderArea().
static void PaintBorderShape(GraphicsContext& context,
                             const ComputedStyle& style,
                             const StyleBorderShape& border_shape,
                             const PhysicalRect& outer_reference_rect,
                             const PhysicalRect& inner_reference_rect,
                             const Color& color,
                             float stroke_thickness,
                             EBorderStyle border_style) {
  const Path outer_path = OuterPathWithoutStroke(style, outer_reference_rect);

  const AutoDarkMode auto_dark_mode(
      PaintAutoDarkMode(style, DarkModeFilter::ElementRole::kBorder));
  context.SetShouldAntialias(true);

  // When two <basic-shape> values are given, the border is rendered as the
  // shape between the two paths.
  if (border_shape.HasSeparateInnerShape()) {
    SkOpBuilder builder;
    builder.add(outer_path.GetSkPath(), SkPathOp::kUnion_SkPathOp);
    const Path inner_path =
        BorderShapePainter::InnerPath(style, inner_reference_rect);
    builder.add(inner_path.GetSkPath(), SkPathOp::kDifference_SkPathOp);
    SkPath result;
    builder.resolve(&result);
    Path fill_path(result);
    context.SetFillColor(color);
    context.FillPath(fill_path, auto_dark_mode);
    return;
  }

  // A stroke thickness of 0 renders a hairline path, but we want to render
  // nothing.
  if (!stroke_thickness) {
    return;
  }

  // When only a single <basic-shape> is given, the border is rendered as a
  // stroke with the relevant side’s computed border width and style.
  if (RuntimeEnabledFeatures::BorderShapeRenderingAdjustmentsEnabled()) {
    switch (border_style) {
      case EBorderStyle::kDotted:
      case EBorderStyle::kDashed:
        PaintDottedOrDashedShapeBand(
            context, style, outer_reference_rect, outer_path, stroke_thickness,
            color, border_style, 0, -stroke_thickness, auto_dark_mode);
        return;
      case EBorderStyle::kDouble:
        PaintDoubleShapeBand(context, style, outer_reference_rect,
                             stroke_thickness, color, 0, -stroke_thickness,
                             auto_dark_mode);
        return;
      default:
        break;
    }
  }
  StrokeData stroke_data =
      GetStrokeData(*style.BorderShape(), outer_path, stroke_thickness);
  context.SetStrokeColor(color);
  context.SetStroke(stroke_data);
  context.StrokePath(outer_path, auto_dark_mode);
}

bool BorderShapePainter::Paint(GraphicsContext& context,
                               const ComputedStyle& style,
                               const PhysicalRect& outer_reference_rect,
                               const PhysicalRect& inner_reference_rect) {
  const StyleBorderShape* border_shape = style.BorderShape();
  if (!border_shape) {
    return false;
  }

  DerivedStroke derived_stroke = RelevantSideForBorderShape(style);
  PaintBorderShape(context, style, *border_shape, outer_reference_rect,
                   inner_reference_rect, derived_stroke.color,
                   derived_stroke.thickness, derived_stroke.style);
  return true;
}

// static
void BorderShapePainter::PaintBorderArea(
    GraphicsContext& context,
    const ComputedStyle& style,
    const PhysicalRect& outer_reference_rect,
    const PhysicalRect& inner_reference_rect) {
  const StyleBorderShape* border_shape = style.BorderShape();
  CHECK(border_shape);

  // Dark mode color inversion is harmless here because the result is used as
  // a DstIn mask where only the alpha channel matters, not the RGB values.
  DerivedStroke derived_stroke = RelevantSideForBorderShape(style);
  float thickness =
      border_shape->HasSeparateInnerShape() ? 0 : derived_stroke.thickness;
  PaintBorderShape(context, style, *border_shape, outer_reference_rect,
                   inner_reference_rect, Color::kBlack, thickness,
                   derived_stroke.style);
}

void BorderShapePainter::PaintOutline(GraphicsContext& context,
                                      const ComputedStyle& style,
                                      const PhysicalRect& outer_reference_rect,
                                      int outline_width,
                                      int outline_offset) {
  CHECK(style.HasBorderShape());
  CHECK_GT(outline_width, 0);

  const BorderEdge edge(
      outline_width, style.VisitedDependentColor(GetCSSPropertyOutlineColor()),
      style.OutlineStyle());
  if (!edge.ShouldRender()) {
    return;
  }

  const AutoDarkMode auto_dark_mode(
      PaintAutoDarkMode(style, DarkModeFilter::ElementRole::kBorder));

  context.SetShouldAntialias(true);

  switch (edge.BorderStyle()) {
    case EBorderStyle::kNone:
    case EBorderStyle::kHidden:
      return;

    case EBorderStyle::kSolid:
      context.SetFillColor(edge.GetColor());
      FillShapeBand(context, style, outer_reference_rect,
                    outline_offset + outline_width, outline_offset,
                    auto_dark_mode);
      return;

    case EBorderStyle::kDouble:
      PaintDoubleShapeBand(context, style, outer_reference_rect, outline_width,
                           edge.GetColor(), outline_offset + outline_width,
                           outline_offset, auto_dark_mode);
      return;

    case EBorderStyle::kDotted:
    case EBorderStyle::kDashed: {
      const float center_extent = outline_offset + outline_width / 2.0f;
      const Path center_path =
          OuterPathWithOffset(style, outer_reference_rect, center_extent);
      PaintDottedOrDashedShapeBand(
          context, style, outer_reference_rect, center_path, outline_width,
          edge.GetColor(), edge.BorderStyle(), outline_offset + outline_width,
          outline_offset, auto_dark_mode);
      return;
    }

    case EBorderStyle::kInset:
    case EBorderStyle::kOutset: {
      // For an arbitrary border-shape the only well-defined split of the
      // outline is between its outer and inner halves, so fill the whole band
      // with the softened inset/outset shade rather than falling back to the
      // rectangular painter that ignores border-shape.
      const bool is_inset = edge.BorderStyle() == EBorderStyle::kInset;
      context.SetFillColor(BoxBorderPainter::CalculateInsetOutsetColor(
          is_inset, edge.GetColor()));
      FillShapeBand(context, style, outer_reference_rect,
                    outline_offset + outline_width, outline_offset,
                    auto_dark_mode);
      return;
    }

    case EBorderStyle::kGroove:
    case EBorderStyle::kRidge: {
      const bool groove = edge.BorderStyle() == EBorderStyle::kGroove;
      const float half = outline_width / 2.0f;
      context.SetFillColor(
          BoxBorderPainter::CalculateInsetOutsetColor(groove, edge.GetColor()));
      FillShapeBand(context, style, outer_reference_rect,
                    outline_offset + outline_width,
                    outline_offset + outline_width - half, auto_dark_mode);
      context.SetFillColor(BoxBorderPainter::CalculateInsetOutsetColor(
          !groove, edge.GetColor()));
      FillShapeBand(context, style, outer_reference_rect, outline_offset + half,
                    outline_offset, auto_dark_mode);
      return;
    }
  }
  NOTREACHED();
}

// static
PhysicalBoxStrut BorderShapePainter::VisualOutsets(
    const ComputedStyle& style,
    const PhysicalRect& border_rect,
    const PhysicalRect& outer_reference_rect,
    const PhysicalRect& inner_reference_rect) {
  CHECK(style.HasBorderShape());

  const gfx::RectF border_gfx = gfx::RectF(border_rect);

  // Border path visual bounds: where the border stroke/fill draws.
  const Path outer_path = OuterPath(style, outer_reference_rect);
  gfx::RectF visual_bounds = outer_path.BoundingRect();
  const Path inner_path = InnerPath(style, inner_reference_rect);
  visual_bounds.Union(inner_path.BoundingRect());

  PhysicalBoxStrut outsets = PhysicalBoxStrut::Enclosing(gfx::OutsetsF::TLBR(
      std::max(0.0f, border_gfx.y() - visual_bounds.y()),
      std::max(0.0f, border_gfx.x() - visual_bounds.x()),
      std::max(0.0f, visual_bounds.bottom() - border_gfx.bottom()),
      std::max(0.0f, visual_bounds.right() - border_gfx.right())));

  // Box-shadow visual bounds. BoxDecorationOutsets() uses (spread + sigma_3)
  // for shadows, but for border-shape the shadow path is built via:
  //   OuterPathWithOffset(style, outer_reference_rect, spread)
  // giving a total visual extent of (spread + sigma_3). Replicate the
  // exact path the painter builds so the overflow bounds match the pixels
  // actually drawn.
  if (const ShadowList* box_shadow = style.BoxShadow()) {
    for (const ShadowData& shadow : box_shadow->Shadows()) {
      if (shadow.Style() == ShadowStyle::kInset) {
        continue;
      }
      const float spread = shadow.Spread();
      // 3 * sigma is how Skia computes the box blur extent.
      // See ShadowData::RectOutsets().
      const float sigma_3 = std::ceil(3.0f * shadow.BlurAsSigma());

      const Path shadow_path =
          OuterPathWithOffset(style, outer_reference_rect, spread);

      // The draw looper blurs shadow_path by sigma_3, then offsets by (X, Y).
      gfx::RectF shadow_visual_rect = shadow_path.BoundingRect();
      shadow_visual_rect.Outset(sigma_3);
      shadow_visual_rect.Offset(shadow.X(), shadow.Y());

      outsets.Unite(PhysicalBoxStrut::Enclosing(gfx::OutsetsF::TLBR(
          std::max(0.0f, border_gfx.y() - shadow_visual_rect.y()),
          std::max(0.0f, border_gfx.x() - shadow_visual_rect.x()),
          std::max(0.0f, shadow_visual_rect.bottom() - border_gfx.bottom()),
          std::max(0.0f, shadow_visual_rect.right() - border_gfx.right()))));
    }
  }

  // Outline visual bounds.
  if (style.HasOutline() && !style.OutlineStyleIsAuto() &&
      style.OutlineWidth() > 0) {
    const float outline_extent = static_cast<float>(style.OutlineOffset()) +
                                 static_cast<float>(style.OutlineWidth());
    const Path outline_path =
        OuterPathWithOffset(style, outer_reference_rect, outline_extent);
    const gfx::RectF outline_visual_rect = outline_path.BoundingRect();

    outsets.Unite(PhysicalBoxStrut::Enclosing(gfx::OutsetsF::TLBR(
        std::max(0.0f, border_gfx.y() - outline_visual_rect.y()),
        std::max(0.0f, border_gfx.x() - outline_visual_rect.x()),
        std::max(0.0f, outline_visual_rect.bottom() - border_gfx.bottom()),
        std::max(0.0f, outline_visual_rect.right() - border_gfx.right()))));
  }

  return outsets;
}

}  // namespace blink
