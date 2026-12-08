/*
 * Copyright (C) 2007 Nikolas Zimmermann <zimmermann@kde.org>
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

#include "third_party/blink/renderer/core/layout/svg/layout_svg_text_path.h"

#include "third_party/blink/renderer/core/layout/svg/svg_layout_support.h"
#include "third_party/blink/renderer/core/svg/svg_animated_length.h"
#include "third_party/blink/renderer/core/svg/svg_animated_path.h"
#include "third_party/blink/renderer/core/svg/svg_length_context.h"
#include "third_party/blink/renderer/core/svg/svg_path_element.h"
#include "third_party/blink/renderer/core/svg/svg_text_path_element.h"
#include "third_party/blink/renderer/platform/geometry/path_builder.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"

namespace blink {

PathPositionMapper::PathPositionMapper(const Path& path,
                                       float computed_path_length,
                                       float start_offset,
                                       bool reverse_direction)
    : position_calculator_(path),
      path_length_(computed_path_length),
      path_start_offset_(start_offset),
      reverse_direction_(reverse_direction) {}

PathPositionMapper::PositionType PathPositionMapper::PointAndNormalAtLength(
    float length,
    PointAndTangent& point_and_tangent) {
  if (length < 0)
    return kBeforePath;
  if (length > path_length_)
    return kAfterPath;
  DCHECK_GE(length, 0);
  DCHECK_LE(length, path_length_);

  // If the 'side' attribute of the 'textPath' element is 'right', the path
  // is conceptually reversed: distances are measured from the path's end,
  // and the tangent points the opposite way.
  // https://svgwg.org/svg2-draft/text.html#TextPathElementSideAttribute
  if (reverse_direction_) {
    point_and_tangent =
        position_calculator_.PointAndNormalAtLength(path_length_ - length);
    point_and_tangent.tangent_in_degrees += 180;
  } else {
    point_and_tangent = position_calculator_.PointAndNormalAtLength(length);
  }
  return kOnPath;
}

LayoutSVGTextPath::LayoutSVGTextPath(Element* element)
    : LayoutSVGInline(element) {}

bool LayoutSVGTextPath::IsChildAllowed(LayoutObject* child,
                                       const ComputedStyle&) const {
  NOT_DESTROYED();
  if (child->IsText())
    return svg_layout_support::IsLayoutableTextNode(*child);

  return child->IsSVGInline() && !child->IsSVGTextPath();
}

std::unique_ptr<PathPositionMapper> LayoutSVGTextPath::LayoutPath() const {
  NOT_DESTROYED();
  const auto& text_path_element = To<SVGTextPathElement>(*GetNode());

  // Check if 'path' attribute is valid and its value is non-empty.
  Path path = text_path_element.path()
                  ->CurrentValue()
                  ->GetStylePath()
                  ->GetUnzoomedPath();
  // The 'path' attribute defines path data inline, not in a separate
  // element, so there's no element with a 'pathLength' attribute to
  // provide an author path length. We use only the computed path length.

  float author_path_length = std::numeric_limits<float>::quiet_NaN();
  // If path attribute was not present or produced an empty/invalid path,
  // fall back to href
  if (path.IsEmpty()) {
    // Use href to reference a path element.
    // TODO(crbug.com/576326793): Invalidate <textPath> when a referenced
    // <path>'s display lock state changes.
    Element* target_element = SVGURIReference::TargetElementFromIRIString(
        text_path_element.HrefString(),
        text_path_element.OriginatingTreeScope());

    const auto* path_element = DynamicTo<SVGPathElement>(target_element);
    if (!path_element) {
      return nullptr;
    }

    PathBuilder path_data = path_element->AsMutablePath();
    if (path_data.IsEmpty()) {
      return nullptr;
    }

    // Spec: The 'transform' attribute on the referenced 'path' ...
    // element represents a supplemental transformation relative to the current
    // user coordinate system for the current 'text' element, including any
    // adjustments to the current user coordinate system due to a possible
    // 'transform' property on the current 'text' element.
    // https://svgwg.org/svg2-draft/text.html#TextPathElement
    path_data.Transform(
        path_element->CalculateTransform(SVGElement::kIncludeMotionTransform));

    path = path_data.Finalize();
    author_path_length = path_element->AuthorPathLength();
  }

  if (path.IsEmpty()) {
    return nullptr;
  }

  const float computed_path_length = path.length();
  const SVGLengthConversionData conversion_data(*this);
  const SVGLength& start_offset =
      *text_path_element.startOffset()->CurrentValue();

  // A percentage 'startOffset' is a fraction of the computed length of the
  // path, and is not affected by 'pathLength':
  //
  //   "'pathLength' has no effect on percentage distance-along-a-path
  //    calculations."
  //   https://svgwg.org/svg2-draft/paths.html#PathLengthAttribute
  //
  // A non-percentage 'startOffset' is measured in author path length units
  // and is scaled by the pathLength scale factor. (PathLengthScaleFactor()
  // handles pathLength="0" so that an offset of 0 stays 0 while a positive
  // offset is pushed past the end of the path.)
  float path_start_offset =
      start_offset.Value(conversion_data, computed_path_length);
  if (!start_offset.IsPercentage() && !std::isnan(author_path_length)) {
    path_start_offset *= SVGGeometryElement::PathLengthScaleFactor(
        computed_path_length, author_path_length);
  }

  const bool reverse_direction =
      RuntimeEnabledFeatures::SVGTextPathSideAttributeEnabled() &&
      text_path_element.side()
              ->CurrentValue()
              ->EnumValue<SVGTextPathSideType>() == SVGTextPathSideType::kRight;

  return std::make_unique<PathPositionMapper>(
      path, computed_path_length, path_start_offset, reverse_direction);
}

}  // namespace blink
