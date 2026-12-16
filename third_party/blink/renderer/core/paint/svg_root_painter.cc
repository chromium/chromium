// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/paint/svg_root_painter.h"

#include <optional>

#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/layout/svg/layout_svg_foreign_object.h"
#include "third_party/blink/renderer/core/layout/svg/layout_svg_root.h"
#include "third_party/blink/renderer/core/paint/paint_auto_dark_mode.h"
#include "third_party/blink/renderer/core/paint/paint_info.h"
#include "third_party/blink/renderer/core/paint/paint_layer.h"
#include "third_party/blink/renderer/core/paint/paint_layer_painter.h"
#include "third_party/blink/renderer/core/svg/svg_svg_element.h"
#include "third_party/blink/renderer/platform/graphics/graphics_context.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"

namespace blink {

gfx::Rect SVGRootPainter::PixelSnappedSize(
    const PhysicalOffset& paint_offset) const {
  return ToPixelSnappedRect(
      PhysicalRect(paint_offset, layout_svg_root_.StitchedSize()));
}

AffineTransform SVGRootPainter::TransformToPixelSnappedBorderBox(
    const PhysicalOffset& paint_offset) const {
  const gfx::Rect snapped_size = PixelSnappedSize(paint_offset);
  AffineTransform paint_offset_to_border_box =
      AffineTransform::Translation(snapped_size.x(), snapped_size.y());
  const PhysicalSize size = layout_svg_root_.StitchedSize();
  if (!size.IsEmpty()) {
    // Apply scale adjustment if the SVG root is the document root - i.e it is
    // not an inline SVG.
    if (layout_svg_root_.IsDocumentElement()) {
      paint_offset_to_border_box.Scale(
          snapped_size.width() / size.width.ToFloat(),
          snapped_size.height() / size.height.ToFloat());
    } else if (RuntimeEnabledFeatures::
                   SvgInlineRootPixelSnappingScaleAdjustmentEnabled()) {
      // If snapping shrunk the box, scale it to avoid overflowing and getting
      // clipped.
      if (size.width > snapped_size.width() ||
          size.height > snapped_size.height()) {
        // Scale uniformly to fit in the snapped box.
        const float scale_x = snapped_size.width() / size.width.ToFloat();
        const float scale_y = snapped_size.height() / size.height.ToFloat();
        const float uniform_scale = std::min(scale_x, scale_y);
        PhysicalSize scaled_size = size;
        scaled_size.Scale(uniform_scale);
        // If scaling uniformly introduces too large of an error, then scale
        // non-uniformly.
        if (snapped_size.width() - scaled_size.width > 1 ||
            snapped_size.height() - scaled_size.height > 1) {
          paint_offset_to_border_box.Scale(scale_x, scale_y);
        } else {
          paint_offset_to_border_box.Scale(uniform_scale);
        }
      }
    }
  }
  paint_offset_to_border_box.PreConcat(
      layout_svg_root_.LocalToBorderBoxTransform());
  return paint_offset_to_border_box;
}

void SVGRootPainter::PaintReplaced(const PaintInfo& paint_info,
                                   const PhysicalOffset& paint_offset) {
  // An empty viewport disables rendering.
  const gfx::Rect snapped_size = PixelSnappedSize(paint_offset);
  if (snapped_size.IsEmpty()) {
    return;
  }

  // An empty viewBox also disables rendering.
  // (http://www.w3.org/TR/SVG/coords.html#ViewBoxAttribute)
  auto* svg = To<SVGSVGElement>(layout_svg_root_.GetNode());
  DCHECK(svg);
  if (svg->HasEmptyViewBox())
    return;

  if (paint_info.DescendantPaintingBlocked()) {
    return;
  }

  std::optional<GraphicsContext::ScopedAutoDarkModeState> dark_mode_state;
  if (RuntimeEnabledFeatures::AutoDarkModeSVGSizeThresholdEnabled() &&
      layout_svg_root_.Style().ForceDark()) {
    // Only treat icon/separator-sized SVG documents as candidates for dark
    // mode inversion. Larger SVGs are likely content (illustrations/photos)
    // and should not be force-darkened. This mirrors the size-based image
    // classification used for bitmaps (kMaxImageLength). SVGs can be nested,
    // so pause this SVG's dark mode state while painting its children; the
    // scoper restores the outer state when it goes out of scope. This lets an
    // icon-sized SVG embedded inside a larger (paused) SVG re-enable inversion
    // for itself.
    const bool pause_dark_mode =
        ImageClassifierHelper::GetSVGDocumentType(*layout_svg_root_.GetFrame(),
                                                  snapped_size) !=
        DarkModeFilter::ImageType::kIcon;
    dark_mode_state.emplace(paint_info.context, pause_dark_mode);
  }

  // The descendants of an SVG root only have one `FragmentData`, which belongs
  // to the first fragment of the SVG root (see
  // `PrePaintTreeWalk::WalkChildren()`). Only pass on the `FragmentData`
  // override when painting another fragment (e.g. in a repeated table header),
  // so that descendants can tell that case apart in O(1) (see
  // `SVGModelObjectPainter::IsPaintingNonFirstFragmentOfSVGRoot()`).
  //
  // TODO(crbug.com/434108536): Remove this once the physical fragments of SVG
  // descendants are cloned along with a repeated SVG root.
  PaintInfo children_paint_info(paint_info);
  if (paint_info.FragmentDataOverride() == &layout_svg_root_.FirstFragment()) {
    children_paint_info.SetFragmentDataOverride(nullptr);
  }

  for (LayoutObject* child = layout_svg_root_.FirstChild(); child;
       child = child->NextSibling()) {
    if (auto* foreign_object = DynamicTo<LayoutSVGForeignObject>(child)) {
      PaintLayerPainter(*foreign_object->Layer())
          .PaintLayerForReplacedNormalFlowStackingContext(children_paint_info);
    } else {
      child->Paint(children_paint_info);
    }
  }
}

}  // namespace blink
