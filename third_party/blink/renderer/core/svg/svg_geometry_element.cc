/*
 * Copyright (C) 2013 Samsung Electronics. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "third_party/blink/renderer/core/svg/svg_geometry_element.h"

#include <cmath>
#include <limits>

#include "third_party/blink/renderer/bindings/core/v8/v8_dom_point_init.h"
#include "third_party/blink/renderer/core/css/css_identifier_value.h"
#include "third_party/blink/renderer/core/css/css_numeric_literal_value.h"
#include "third_party/blink/renderer/core/css/css_primitive_value.h"
#include "third_party/blink/renderer/core/geometry/dom_point.h"
#include "third_party/blink/renderer/core/layout/svg/layout_svg_path.h"
#include "third_party/blink/renderer/core/layout/svg/layout_svg_shape.h"
#include "third_party/blink/renderer/core/layout/svg/svg_layout_support.h"
#include "third_party/blink/renderer/core/svg/svg_animated_number.h"
#include "third_party/blink/renderer/core/svg/svg_length_functions.h"
#include "third_party/blink/renderer/core/svg/svg_point_tear_off.h"
#include "third_party/blink/renderer/core/svg/svg_zoom_migration.h"
#include "third_party/blink/renderer/core/svg_names.h"
#include "third_party/blink/renderer/platform/geometry/path_builder.h"
#include "third_party/blink/renderer/platform/geometry/stroke_data.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/transforms/affine_transform.h"

namespace blink {

class SVGAnimatedPathLength final : public SVGAnimatedNumber {
 public:
  explicit SVGAnimatedPathLength(SVGGeometryElement* context_element)
      : SVGAnimatedNumber(
            context_element,
            svg_names::kPathLengthAttr,
            MakeGarbageCollected<SVGNumber>(),
            RuntimeEnabledFeatures::SvgPathLengthCssPropertyEnabled()
                ? CSSPropertyID::kPathLength
                : CSSPropertyID::kInvalid) {}

  const CSSValue* CssValue() const final;

  SVGParsingError AttributeChanged(const String& value) override {
    return UpdateBaseValueFromAttribute(
        *BaseValue(), value, [](const SVGNumber& base_value) {
          return base_value.Value() < 0 ? SVGParseStatus::kNegativeValue
                                        : SVGParseStatus::kNoError;
        });
  }
};

const CSSValue* SVGAnimatedPathLength::CssValue() const {
  DCHECK(HasPresentationAttributeMapping());
  // The initial value is 'none'. We can still get negative values via
  // animation or the IDL attribute - treat those as 'none' as well. Values
  // originating from animation probably ought to be clamped to the valid
  // range.
  if (CurrentValue()->Value() < 0 || !IsSpecified() ||
      (!RuntimeEnabledFeatures::SvgLengthNegativeValueHandlingEnabled() &&
       !HasValidContentAttribute())) {
    return CSSIdentifierValue::Create(CSSValueID::kNone);
  }
  return CSSNumericLiteralValue::Create(CurrentValue()->Value(),
                                        CSSPrimitiveValue::UnitType::kPixels);
}

SVGGeometryElement::SVGGeometryElement(const QualifiedName& tag_name,
                                       Document& document,
                                       ConstructionType construction_type)
    : SVGGraphicsElement(tag_name, document, construction_type) {}

SVGAnimatedNumber& SVGGeometryElement::EnsurePathLength() const {
  if (!path_length_) {
    path_length_ = MakeGarbageCollected<SVGAnimatedPathLength>(
        const_cast<SVGGeometryElement*>(this));
  }
  return *path_length_;
}

SVGAnimatedNumber* SVGGeometryElement::pathLength() const {
  return &EnsurePathLength();
}

void SVGGeometryElement::SvgAttributeChanged(
    const SvgAttributeChangedParams& params) {
  const QualifiedName& attr_name = params.name;
  if (attr_name == svg_names::kPathLengthAttr) {
    CHECK(path_length_);
    if (RuntimeEnabledFeatures::SvgPathLengthCssPropertyEnabled()) {
      UpdatePresentationAttributeStyle(*path_length_);
      return;
    }
    if (LayoutObject* layout_object = GetLayoutObject()) {
      MarkForLayoutAndParentResourceInvalidation(*layout_object);
    }
    return;
  }

  SVGGraphicsElement::SvgAttributeChanged(params);
}

void SVGGeometryElement::Trace(Visitor* visitor) const {
  visitor->Trace(path_length_);
  SVGGraphicsElement::Trace(visitor);
}

bool SVGGeometryElement::isPointInFill(const DOMPointInit* point) const {
  // If either of the x or y properties on point are infinite or NaN, then the
  // method must return false.
  if (!std::isfinite(point->x()) || !std::isfinite(point->y())) {
    return false;
  }
  GetDocument().UpdateStyleAndLayoutForNode(this,
                                            DocumentUpdateReason::kJavaScript);

  // FIXME: Eventually we should support isPointInFill for display:none
  // elements.
  const LayoutObject* layout_object = GetLayoutObject();
  if (!layout_object)
    return false;
  const ComputedStyle& style = layout_object->Style();

  // Path::Contains will reject points with a non-finite component.
  gfx::PointF local_point(ClampTo<float>(point->x()),
                          ClampTo<float>(point->y()));
  local_point = NoopWillBeScalePoint(local_point, style.EffectiveZoom());
  return AsPath().Contains(local_point, style.FillRule());
}

bool SVGGeometryElement::isPointInStroke(const DOMPointInit* point) const {
  // If either of the x or y properties on point are infinite or NaN, then the
  // method must return false.
  if (!std::isfinite(point->x()) || !std::isfinite(point->y())) {
    return false;
  }
  GetDocument().UpdateStyleAndLayoutForNode(this,
                                            DocumentUpdateReason::kJavaScript);

  // FIXME: Eventually we should support isPointInStroke for display:none
  // elements.
  const LayoutObject* layout_object = GetLayoutObject();
  if (!layout_object)
    return false;
  const auto& layout_shape = To<LayoutSVGShape>(*layout_object);
  const ComputedStyle& style = layout_shape.Style();

  PathBuilder path = AsMutablePath();
  gfx::PointF local_point(ClampTo<float>(point->x()),
                          ClampTo<float>(point->y()));
  local_point = NoopWillBeScalePoint(local_point, style.EffectiveZoom());

  AffineTransform root_transform;
  if (layout_shape.HasNonScalingStroke()) {
    const AffineTransform transform =
        layout_shape.ComputeNonScalingStrokeTransform(
            LayoutSVGShape::NonScalingStrokeTransformMode::kClearTranslation);
    path.Transform(transform);
    local_point = transform.MapPoint(local_point);

    if (RuntimeEnabledFeatures::SvgNewZoomEnabled()) {
      root_transform = transform;
    } else {
      // Un-scale to get back to the root-transform (cheaper than re-computing
      // the root transform from scratch).
      root_transform.Scale(style.EffectiveZoom()).PreConcat(transform);
    }
  } else {
    root_transform = layout_shape.ComputeRootTransform();
  }

  StrokeData stroke_data;
  svg_layout_support::ApplyStrokeStyleToStrokeData(
      stroke_data, style, layout_shape, PathLengthScaleFactor());

  // Path::StrokeContains will reject points with a non-finite component.
  return path.Finalize().StrokeContains(local_point, stroke_data,
                                        root_transform);
}

Path SVGGeometryElement::ToClipPath(
    const AffineTransform* clip_transform) const {
  PathBuilder path = AsMutablePath();
  path.Transform(CalculateTransform(SVGElement::kIncludeMotionTransform));
  if (clip_transform) {
    path.Transform(*clip_transform);
  }

  path.SetWindRule(ComputedStyleRef().ClipRule());
  return path.Finalize();
}

float SVGGeometryElement::getTotalLength(ExceptionState& exception_state) {
  GetDocument().UpdateStyleAndLayoutForNode(this,
                                            DocumentUpdateReason::kJavaScript);

  if (!GetLayoutObject()) {
    // Even if no layout object is available, we may still be able to compute
    // length using styles.
    if (!EnsureComputedStyle()) {
      exception_state.ThrowDOMException(
          DOMExceptionCode::kInvalidStateError,
          "This element is non-rendered element.");
      return 0;
    }
  }

  const ComputedStyle& style = ComputedStyleRef();
  return NoopWillBeInvScaleScalar(AsPath().length(), style.EffectiveZoom());
}

SVGPointTearOff* SVGGeometryElement::getPointAtLength(
    float length,
    ExceptionState& exception_state) {
  GetDocument().UpdateStyleAndLayoutForNode(this,
                                            DocumentUpdateReason::kJavaScript);

  if (!EnsureComputedStyle()) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kInvalidStateError,
        "The element is in an inactive document.");
    return nullptr;
  }

  const Path path = AsPath();
  if (path.IsEmpty()) {
    exception_state.ThrowDOMException(DOMExceptionCode::kInvalidStateError,
                                      "The element's path is empty.");
    return nullptr;
  }

  const ComputedStyle& style = ComputedStyleRef();
  if (length < 0) {
    length = 0;
  } else {
    length = NoopWillBeScaleScalar(length, style.EffectiveZoom());
    float computed_length = path.length();
    if (length > computed_length)
      length = computed_length;
  }
  gfx::PointF point = path.PointAtLength(length);
  point = NoopWillBeInvScalePoint(point, style.EffectiveZoom());
  return SVGPointTearOff::CreateDetached(point);
}

float SVGGeometryElement::ComputePathLength() const {
  return AsPath().length();
}

float SVGGeometryElement::AuthorPathLength() const {
  if (RuntimeEnabledFeatures::SvgPathLengthCssPropertyEnabled()) {
    const ComputedStyle* style =
        const_cast<SVGGeometryElement*>(this)->EnsureComputedStyle();
    if (!style || style->PathLength().IsNone()) {
      return std::numeric_limits<float>::quiet_NaN();
    }
    // path-length cannot be a percentage, so the dimension is unused. This
    // also divides out the effective zoom to keep the author value stable.
    return ValueForLength(style->PathLength(), *style, /*dimension=*/0);
  }
  // Read from the animated SVG attribute directly.
  if (!path_length_ || !path_length_->IsSpecified() ||
      (!RuntimeEnabledFeatures::SvgLengthNegativeValueHandlingEnabled() &&
       !path_length_->HasValidContentAttribute())) {
    return std::numeric_limits<float>::quiet_NaN();
  }
  float author_path_length = path_length_->CurrentValue()->Value();
  // https://svgwg.org/svg2-draft/paths.html#PathLengthAttribute
  // "A negative value is an error"
  if (author_path_length < 0) {
    return std::numeric_limits<float>::quiet_NaN();
  }
  return author_path_length;
}

float SVGGeometryElement::PathLengthScaleFactor() const {
  float author_path_length = AuthorPathLength();
  if (std::isnan(author_path_length))
    return 1;
  return PathLengthScaleFactor(ComputePathLength(), author_path_length);
}

float SVGGeometryElement::PathLengthScaleFactor(float computed_path_length,
                                                float author_path_length) {
  DCHECK(!std::isnan(author_path_length));
  // If the computed path length is zero, then the scale factor will
  // always be zero except if the author path length is also zero - in
  // which case performing the division would yield a NaN. Avoid the
  // division in this case and always return zero.
  if (!computed_path_length)
    return 0;
  // "A value of zero is valid and must be treated as a scaling factor
  //  of infinity. A value of zero scaled infinitely must remain zero,
  //  while any value greater than zero must become +Infinity."
  // However, since 0 * Infinity is not zero (but rather NaN) per
  // IEEE, we need to make sure to clamp the result below - avoiding
  // the actual Infinity (and using max()) instead.
  return ClampTo<float>(computed_path_length / std::fabs(author_path_length));
}

void SVGGeometryElement::GeometryPresentationAttributeChanged(
    const SVGAnimatedPropertyBase& property) {
  UpdatePresentationAttributeStyle(property);
  GeometryAttributeChanged();
}

void SVGGeometryElement::GeometryAttributeChanged() {
  if (auto* layout_object = To<LayoutSVGShape>(GetLayoutObject())) {
    layout_object->SetNeedsShapeUpdate();
    MarkForLayoutAndParentResourceInvalidation(*layout_object);
  } else {
    NotifyIncomingReferences([](SVGElement& element) {
      DCHECK(element.GetLayoutObject());
      MarkForLayoutAndParentResourceInvalidation(*element.GetLayoutObject());
    });
  }
  NotifyResourceClients();
}

LayoutObject* SVGGeometryElement::CreateLayoutObject(const ComputedStyle&) {
  // By default, any subclass is expected to do path-based drawing.
  return MakeGarbageCollected<LayoutSVGPath>(this);
}

SVGAnimatedPropertyBase* SVGGeometryElement::PropertyFromAttribute(
    const QualifiedName& attribute_name) const {
  if (attribute_name == svg_names::kPathLengthAttr) {
    return &EnsurePathLength();
  } else {
    return SVGGraphicsElement::PropertyFromAttribute(attribute_name);
  }
}

void SVGGeometryElement::SynchronizeAllSVGAttributes() const {
  if (path_length_) {
    SVGAnimatedPropertyBase* attrs[]{path_length_.Get()};
    SynchronizeListOfSVGAttributes(attrs);
  }
  SVGGraphicsElement::SynchronizeAllSVGAttributes();
}

void SVGGeometryElement::CollectExtraStyleForPresentationAttribute(
    HeapVector<CSSPropertyValue, 8>& style) {
  if (RuntimeEnabledFeatures::SvgPathLengthCssPropertyEnabled() &&
      path_length_) {
    AddAnimatedPropertyToPresentationAttributeStyle(*path_length_, style);
  }
  SVGGraphicsElement::CollectExtraStyleForPresentationAttribute(style);
}

}  // namespace blink
