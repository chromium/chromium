/*
 * Copyright (C) 2011 Andreas Kling (kling@webkit.org)
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE COMPUTER, INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE COMPUTER, INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 */

#include "third_party/blink/renderer/core/css/css_value.h"

#include "third_party/blink/renderer/core/css/css_alpha_color_value.h"
#include "third_party/blink/renderer/core/css/css_alternate_value.h"
#include "third_party/blink/renderer/core/css/css_axis_value.h"
#include "third_party/blink/renderer/core/css/css_basic_shape_values.h"
#include "third_party/blink/renderer/core/css/css_border_image_slice_value.h"
#include "third_party/blink/renderer/core/css/css_bracketed_value_list.h"
#include "third_party/blink/renderer/core/css/css_color.h"
#include "third_party/blink/renderer/core/css/css_color_mix_value.h"
#include "third_party/blink/renderer/core/css/css_content_distribution_value.h"
#include "third_party/blink/renderer/core/css/css_contrast_color_value.h"
#include "third_party/blink/renderer/core/css/css_counter_content_value.h"
#include "third_party/blink/renderer/core/css/css_counter_value.h"
#include "third_party/blink/renderer/core/css/css_crossfade_value.h"
#include "third_party/blink/renderer/core/css/css_cursor_image_value.h"
#include "third_party/blink/renderer/core/css/css_custom_ident_value.h"
#include "third_party/blink/renderer/core/css/css_cyclic_variable_value.h"
#include "third_party/blink/renderer/core/css/css_dynamic_range_limit_mix_value.h"
#include "third_party/blink/renderer/core/css/css_flip_revert_value.h"
#include "third_party/blink/renderer/core/css/css_font_face_src_value.h"
#include "third_party/blink/renderer/core/css/css_font_family_value.h"
#include "third_party/blink/renderer/core/css/css_font_feature_value.h"
#include "third_party/blink/renderer/core/css/css_font_style_range_value.h"
#include "third_party/blink/renderer/core/css/css_font_variation_value.h"
#include "third_party/blink/renderer/core/css/css_function_value.h"
#include "third_party/blink/renderer/core/css/css_gradient_value.h"
#include "third_party/blink/renderer/core/css/css_grid_auto_repeat_value.h"
#include "third_party/blink/renderer/core/css/css_grid_integer_repeat_value.h"
#include "third_party/blink/renderer/core/css/css_grid_template_areas_value.h"
#include "third_party/blink/renderer/core/css/css_identifier_value.h"
#include "third_party/blink/renderer/core/css/css_image_set_option_value.h"
#include "third_party/blink/renderer/core/css/css_image_set_type_value.h"
#include "third_party/blink/renderer/core/css/css_image_set_value.h"
#include "third_party/blink/renderer/core/css/css_image_value.h"
#include "third_party/blink/renderer/core/css/css_inherited_value.h"
#include "third_party/blink/renderer/core/css/css_initial_color_value.h"
#include "third_party/blink/renderer/core/css/css_initial_value.h"
#include "third_party/blink/renderer/core/css/css_invalid_variable_value.h"
#include "third_party/blink/renderer/core/css/css_keyframe_shorthand_value.h"
#include "third_party/blink/renderer/core/css/css_layout_function_value.h"
#include "third_party/blink/renderer/core/css/css_light_dark_value_pair.h"
#include "third_party/blink/renderer/core/css/css_math_function_value.h"
#include "third_party/blink/renderer/core/css/css_mixin_parameter_value.h"
#include "third_party/blink/renderer/core/css/css_numeric_literal_value.h"
#include "third_party/blink/renderer/core/css/css_paint_value.h"
#include "third_party/blink/renderer/core/css/css_palette_mix_value.h"
#include "third_party/blink/renderer/core/css/css_param_value.h"
#include "third_party/blink/renderer/core/css/css_path_value.h"
#include "third_party/blink/renderer/core/css/css_pending_substitution_value.h"
#include "third_party/blink/renderer/core/css/css_pending_system_font_value.h"
#include "third_party/blink/renderer/core/css/css_primitive_value.h"
#include "third_party/blink/renderer/core/css/css_progress_value.h"
#include "third_party/blink/renderer/core/css/css_property_name.h"
#include "third_party/blink/renderer/core/css/css_quad_value.h"
#include "third_party/blink/renderer/core/css/css_ratio_value.h"
#include "third_party/blink/renderer/core/css/css_ray_value.h"
#include "third_party/blink/renderer/core/css/css_reflect_value.h"
#include "third_party/blink/renderer/core/css/css_relative_color_value.h"
#include "third_party/blink/renderer/core/css/css_repeat_style_value.h"
#include "third_party/blink/renderer/core/css/css_repeat_value.h"
#include "third_party/blink/renderer/core/css/css_revert_layer_value.h"
#include "third_party/blink/renderer/core/css/css_revert_rule_value.h"
#include "third_party/blink/renderer/core/css/css_revert_value.h"
#include "third_party/blink/renderer/core/css/css_scoped_keyword_value.h"
#include "third_party/blink/renderer/core/css/css_scroll_value.h"
#include "third_party/blink/renderer/core/css/css_shadow_value.h"
#include "third_party/blink/renderer/core/css/css_shape_value.h"
#include "third_party/blink/renderer/core/css/css_string_value.h"
#include "third_party/blink/renderer/core/css/css_superellipse_value.h"
#include "third_party/blink/renderer/core/css/css_symbols_value.h"
#include "third_party/blink/renderer/core/css/css_timing_function_value.h"
#include "third_party/blink/renderer/core/css/css_trigger_attachment_value.h"
#include "third_party/blink/renderer/core/css/css_unicode_range_value.h"
#include "third_party/blink/renderer/core/css/css_unparsed_declaration_value.h"
#include "third_party/blink/renderer/core/css/css_unresolved_color_value.h"
#include "third_party/blink/renderer/core/css/css_unset_value.h"
#include "third_party/blink/renderer/core/css/css_uri_value.h"
#include "third_party/blink/renderer/core/css/css_url_pattern_value.h"
#include "third_party/blink/renderer/core/css/css_value_list.h"
#include "third_party/blink/renderer/core/css/css_value_pair.h"
#include "third_party/blink/renderer/core/css/css_view_value.h"
#include "third_party/blink/renderer/platform/geometry/length.h"
#include "third_party/blink/renderer/platform/wtf/hash_functions.h"
#include "third_party/blink/renderer/platform/wtf/size_assertions.h"

namespace blink {

struct SameSizeAsCSSValue final : public GarbageCollected<SameSizeAsCSSValue> {
  char bitfields[sizeof(uint32_t)];
};
ASSERT_SIZE(CSSValue, SameSizeAsCSSValue);

CSSValue* CSSValue::Create(const Length& value, float zoom) {
  switch (value.GetType()) {
    case Length::kAuto:
    case Length::kMinContent:
    case Length::kMaxContent:
    case Length::kStretch:
    case Length::kFitContent:
    case Length::kShrinkContent:
    case Length::kContent:
      return CSSIdentifierValue::Create(value);
    case Length::kPercent:
    case Length::kFixed:
    case Length::kCalculated:
    case Length::kFlex:
      return CSSPrimitiveValue::CreateFromLength(value, zoom);
    case Length::kMinIntrinsic:
    case Length::kNone:
    case Length::kOverlapJoin:
      NOTREACHED();
  }
}

bool CSSValue::HasFailedOrCanceledSubresources(ResourceFetcher* fetcher) const {
  if (IsValueList()) {
    return To<CSSValueList>(this)->HasFailedOrCanceledSubresources(fetcher);
  }
  if (GetClassType() == kFontFaceSrcClass) {
    return To<CSSFontFaceSrcValue>(this)->HasFailedOrCanceledSubresources(
        fetcher);
  }
  if (GetClassType() == kImageClass) {
    return To<CSSImageValue>(this)->HasFailedOrCanceledSubresources(fetcher);
  }
  if (GetClassType() == kCrossfadeClass) {
    return To<cssvalue::CSSCrossfadeValue>(this)
        ->HasFailedOrCanceledSubresources(fetcher);
  }
  if (GetClassType() == kImageSetClass) {
    return To<CSSImageSetValue>(this)->HasFailedOrCanceledSubresources(fetcher);
  }

  return false;
}

bool CSSValue::MayContainUrl() const {
  if (const auto* value_list = DynamicTo<CSSValueList>(this)) {
    return value_list->MayContainUrl();
  }
  if (const auto* image_set = DynamicTo<CSSImageSetOptionValue>(this)) {
    return image_set->GetImage().MayContainUrl();
  }
  if (const auto* cursor_image =
          DynamicTo<cssvalue::CSSCursorImageValue>(this)) {
    return cursor_image->ImageValue().MayContainUrl();
  }
  if (const auto* crossfade = DynamicTo<cssvalue::CSSCrossfadeValue>(this)) {
    for (const auto& [image, percentage] :
         crossfade->GetImagesAndPercentages()) {
      if (image->MayContainUrl()) {
        return true;
      }
    }
    return false;
  }
  if (const auto* pair = DynamicTo<CSSLightDarkValuePair>(this)) {
    return pair->First().MayContainUrl() || pair->Second().MayContainUrl();
  }
  if (const auto* reflect = DynamicTo<cssvalue::CSSReflectValue>(this)) {
    const CSSValue* mask = reflect->Mask();
    return mask && mask->MayContainUrl();
  }
  return IsImageValue() || IsURIValue();
}

void CSSValue::ReResolveUrl(const Document& document) const {
  // TODO(fs): Should handle all values that can contain URLs.
  if (IsImageValue()) {
    To<CSSImageValue>(*this).ReResolveURL(document);
    return;
  }
  if (IsURIValue()) {
    To<cssvalue::CSSURIValue>(*this).ReResolveUrl(document);
    return;
  }
  if (IsValueList()) {
    To<CSSValueList>(*this).ReResolveUrl(document);
    return;
  }
}

template <class ChildClassType>
inline static bool CompareCSSValues(const CSSValue& first,
                                    const CSSValue& second) {
  return static_cast<const ChildClassType&>(first).Equals(
      static_cast<const ChildClassType&>(second));
}

bool CSSValue::operator==(const CSSValue& other) const {
  if (class_type_ == other.class_type_) {
    switch (GetClassType()) {
      case kAxisClass:
        return CompareCSSValues<cssvalue::CSSAxisValue>(*this, other);
      case kBasicShapeCircleClass:
        return CompareCSSValues<cssvalue::CSSBasicShapeCircleValue>(*this,
                                                                    other);
      case kBasicShapeEllipseClass:
        return CompareCSSValues<cssvalue::CSSBasicShapeEllipseValue>(*this,
                                                                     other);
      case kBasicShapePolygonClass:
        return CompareCSSValues<cssvalue::CSSBasicShapePolygonValue>(*this,
                                                                     other);
      case kBasicShapeInsetClass:
        return CompareCSSValues<cssvalue::CSSBasicShapeInsetValue>(*this,
                                                                   other);
      case kBasicShapeRectClass:
        return CompareCSSValues<cssvalue::CSSBasicShapeRectValue>(*this, other);
      case kBasicShapeXYWHClass:
        return CompareCSSValues<cssvalue::CSSBasicShapeXYWHValue>(*this, other);
      case kBorderImageSliceClass:
        return CompareCSSValues<cssvalue::CSSBorderImageSliceValue>(*this,
                                                                    other);
      case kAlphaColorClass:
        return CompareCSSValues<cssvalue::CSSAlphaColorValue>(*this, other);
      case kColorClass:
        return CompareCSSValues<cssvalue::CSSColor>(*this, other);
      case kColorMixClass:
        return CompareCSSValues<cssvalue::CSSColorMixValue>(*this, other);
      case kContrastColorClass:
        return CompareCSSValues<cssvalue::CSSContrastColorValue>(*this, other);
      case kUnresolvedColorClass:
        return CompareCSSValues<cssvalue::CSSUnresolvedColorValue>(*this,
                                                                   other);
      case kCounterClass:
        return CompareCSSValues<cssvalue::CSSCounterValue>(*this, other);
      case kCounterContentClass:
        return CompareCSSValues<cssvalue::CSSCounterContentValue>(*this, other);
      case kCursorImageClass:
        return CompareCSSValues<cssvalue::CSSCursorImageValue>(*this, other);
      case kDynamicRangeLimitMixClass:
        return CompareCSSValues<cssvalue::CSSDynamicRangeLimitMixValue>(*this,
                                                                        other);
      case kFontFaceSrcClass:
        return CompareCSSValues<CSSFontFaceSrcValue>(*this, other);
      case kFontFamilyClass:
        return CompareCSSValues<CSSFontFamilyValue>(*this, other);
      case kFontFeatureClass:
        return CompareCSSValues<cssvalue::CSSFontFeatureValue>(*this, other);
      case kFontStyleRangeClass:
        return CompareCSSValues<cssvalue::CSSFontStyleRangeValue>(*this, other);
      case kFontVariationClass:
        return CompareCSSValues<cssvalue::CSSFontVariationValue>(*this, other);
      case kAlternateClass:
        return CompareCSSValues<cssvalue::CSSAlternateValue>(*this, other);
      case kFunctionClass:
        return CompareCSSValues<CSSFunctionValue>(*this, other);
      case kLayoutFunctionClass:
        return CompareCSSValues<cssvalue::CSSLayoutFunctionValue>(*this, other);
      case kLinearGradientClass:
        return CompareCSSValues<cssvalue::CSSLinearGradientValue>(*this, other);
      case kRadialGradientClass:
        return CompareCSSValues<cssvalue::CSSRadialGradientValue>(*this, other);
      case kConicGradientClass:
        return CompareCSSValues<cssvalue::CSSConicGradientValue>(*this, other);
      case kCrossfadeClass:
        return CompareCSSValues<cssvalue::CSSCrossfadeValue>(*this, other);
      case kConstantGradientClass:
        return CompareCSSValues<cssvalue::CSSConstantGradientValue>(*this,
                                                                    other);
      case kColorImageClass:
        return CompareCSSValues<cssvalue::CSSColorImageValue>(*this, other);
      case kPaintClass:
        return CompareCSSValues<CSSPaintValue>(*this, other);
      case kCustomIdentClass:
        return CompareCSSValues<CSSCustomIdentValue>(*this, other);
      case kImageClass:
        return CompareCSSValues<CSSImageValue>(*this, other);
      case kInheritedClass:
        return CompareCSSValues<CSSInheritedValue>(*this, other);
      case kInitialClass:
        return CompareCSSValues<CSSInitialValue>(*this, other);
      case kUnsetClass:
        return CompareCSSValues<cssvalue::CSSUnsetValue>(*this, other);
      case kRevertClass:
        return CompareCSSValues<cssvalue::CSSRevertValue>(*this, other);
      case kRevertLayerClass:
        return CompareCSSValues<cssvalue::CSSRevertLayerValue>(*this, other);
      case kRevertRuleClass:
        return CompareCSSValues<cssvalue::CSSRevertRuleValue>(*this, other);
      case kGridAutoRepeatClass:
        return CompareCSSValues<cssvalue::CSSGridAutoRepeatValue>(*this, other);
      case kGridIntegerRepeatClass:
        return CompareCSSValues<cssvalue::CSSGridIntegerRepeatValue>(*this,
                                                                     other);
      case kGridLineNamesClass:
        return CompareCSSValues<cssvalue::CSSBracketedValueList>(*this, other);
      case kGridTemplateAreasClass:
        return CompareCSSValues<cssvalue::CSSGridTemplateAreasValue>(*this,
                                                                     other);
      case kBasicShapePathClass:
        return CompareCSSValues<cssvalue::CSSPathValue>(*this, other);
      case kBasicShapeShapeClass:
        return CompareCSSValues<cssvalue::CSSShapeValue>(*this, other);
      case kSuperellipseClass:
        return CompareCSSValues<cssvalue::CSSSuperellipseValue>(*this, other);
      case kNumericLiteralClass:
        return CompareCSSValues<CSSNumericLiteralValue>(*this, other);
      case kMathFunctionClass:
        return CompareCSSValues<CSSMathFunctionValue>(*this, other);
      case kRayClass:
        return CompareCSSValues<cssvalue::CSSRayValue>(*this, other);
      case kIdentifierClass:
        return CompareCSSValues<CSSIdentifierValue>(*this, other);
      case kScopedKeywordClass:
        return CompareCSSValues<cssvalue::CSSScopedKeywordValue>(*this, other);
      case kKeyframeShorthandClass:
        return CompareCSSValues<CSSKeyframeShorthandValue>(*this, other);
      case kInitialColorValueClass:
        return CompareCSSValues<CSSInitialColorValue>(*this, other);
      case kQuadClass:
        return CompareCSSValues<CSSQuadValue>(*this, other);
      case kReflectClass:
        return CompareCSSValues<cssvalue::CSSReflectValue>(*this, other);
      case kShadowClass:
        return CompareCSSValues<CSSShadowValue>(*this, other);
      case kStringClass:
        return CompareCSSValues<CSSStringValue>(*this, other);
      case kSymbolsClass:
        return CompareCSSValues<cssvalue::CSSSymbolsValue>(*this, other);
      case kProgressClass:
        return CompareCSSValues<cssvalue::CSSProgressValue>(*this, other);
      case kLinearTimingFunctionClass:
        return CompareCSSValues<cssvalue::CSSLinearTimingFunctionValue>(*this,
                                                                        other);
      case kCubicBezierTimingFunctionClass:
        return CompareCSSValues<cssvalue::CSSCubicBezierTimingFunctionValue>(
            *this, other);
      case kStepsTimingFunctionClass:
        return CompareCSSValues<cssvalue::CSSStepsTimingFunctionValue>(*this,
                                                                       other);
      case kUnicodeRangeClass:
        return CompareCSSValues<cssvalue::CSSUnicodeRangeValue>(*this, other);
      case kURIClass:
        return CompareCSSValues<cssvalue::CSSURIValue>(*this, other);
      case kURLPatternClass:
        return CompareCSSValues<CSSURLPatternValue>(*this, other);
      case kValueListClass:
        return CompareCSSValues<CSSValueList>(*this, other);
      case kValuePairClass:
        return CompareCSSValues<CSSValuePair>(*this, other);
      case kImageSetTypeClass:
        return CompareCSSValues<CSSImageSetTypeValue>(*this, other);
      case kImageSetOptionClass:
        return CompareCSSValues<CSSImageSetOptionValue>(*this, other);
      case kImageSetClass:
        return CompareCSSValues<CSSImageSetValue>(*this, other);
      case kCSSContentDistributionClass:
        return CompareCSSValues<cssvalue::CSSContentDistributionValue>(*this,
                                                                       other);
      case kUnparsedDeclarationClass:
        return CompareCSSValues<CSSUnparsedDeclarationValue>(*this, other);
      case kPendingSubstitutionValueClass:
        return CompareCSSValues<cssvalue::CSSPendingSubstitutionValue>(*this,
                                                                       other);
      case kPendingSystemFontValueClass:
        return CompareCSSValues<cssvalue::CSSPendingSystemFontValue>(*this,
                                                                     other);
      case kInvalidVariableValueClass:
        return CompareCSSValues<CSSInvalidVariableValue>(*this, other);
      case kCyclicVariableValueClass:
        return CompareCSSValues<CSSCyclicVariableValue>(*this, other);
      case kFlipRevertClass:
        return CompareCSSValues<cssvalue::CSSFlipRevertValue>(*this, other);
      case kLightDarkValuePairClass:
        return CompareCSSValues<CSSLightDarkValuePair>(*this, other);
      case kParamClass:
        return CompareCSSValues<CSSParamValue>(*this, other);
      case kScrollClass:
        return CompareCSSValues<cssvalue::CSSScrollValue>(*this, other);
      case kTriggerAttachmentClass:
        return CompareCSSValues<cssvalue::CSSTriggerAttachmentValue>(*this,
                                                                     other);
      case kViewClass:
        return CompareCSSValues<cssvalue::CSSViewValue>(*this, other);
      case kRatioClass:
        return CompareCSSValues<cssvalue::CSSRatioValue>(*this, other);
      case kPaletteMixClass:
        return CompareCSSValues<cssvalue::CSSPaletteMixValue>(*this, other);
      case kRepeatStyleClass:
        return CompareCSSValues<CSSRepeatStyleValue>(*this, other);
      case kRelativeColorClass:
        return CompareCSSValues<cssvalue::CSSRelativeColorValue>(*this, other);
      case kRepeatClass:
        return CompareCSSValues<cssvalue::CSSRepeatValue>(*this, other);
      case kMixinParameterValueClass:
        return CompareCSSValues<CSSMixinParameterValue>(*this, other);
    }
    NOTREACHED();
  }
  return false;
}

String CSSValue::CssText() const {
  switch (GetClassType()) {
    case kAxisClass:
      return To<cssvalue::CSSAxisValue>(this)->CustomCSSText();
    case kBasicShapeCircleClass:
      return To<cssvalue::CSSBasicShapeCircleValue>(this)->CustomCSSText();
    case kBasicShapeEllipseClass:
      return To<cssvalue::CSSBasicShapeEllipseValue>(this)->CustomCSSText();
    case kBasicShapePolygonClass:
      return To<cssvalue::CSSBasicShapePolygonValue>(this)->CustomCSSText();
    case kBasicShapeInsetClass:
      return To<cssvalue::CSSBasicShapeInsetValue>(this)->CustomCSSText();
    case kBasicShapeRectClass:
      return To<cssvalue::CSSBasicShapeRectValue>(this)->CustomCSSText();
    case kBasicShapeXYWHClass:
      return To<cssvalue::CSSBasicShapeXYWHValue>(this)->CustomCSSText();
    case kBorderImageSliceClass:
      return To<cssvalue::CSSBorderImageSliceValue>(this)->CustomCSSText();
    case kAlphaColorClass:
      return To<cssvalue::CSSAlphaColorValue>(this)->CustomCSSText();
    case kColorClass:
      return To<cssvalue::CSSColor>(this)->CustomCSSText();
    case kColorMixClass:
      return To<cssvalue::CSSColorMixValue>(this)->CustomCSSText();
    case kContrastColorClass:
      return To<cssvalue::CSSContrastColorValue>(this)->CustomCSSText();
    case kUnresolvedColorClass:
      return To<cssvalue::CSSUnresolvedColorValue>(this)->CustomCSSText();
    case kCounterClass:
      return To<cssvalue::CSSCounterValue>(this)->CustomCSSText();
    case kCounterContentClass:
      return To<cssvalue::CSSCounterContentValue>(this)->CustomCSSText();
    case kCursorImageClass:
      return To<cssvalue::CSSCursorImageValue>(this)->CustomCSSText();
    case kDynamicRangeLimitMixClass:
      return To<cssvalue::CSSDynamicRangeLimitMixValue>(this)->CustomCSSText();
    case kFontFaceSrcClass:
      return To<CSSFontFaceSrcValue>(this)->CustomCSSText();
    case kFontFamilyClass:
      return To<CSSFontFamilyValue>(this)->CustomCSSText();
    case kFontFeatureClass:
      return To<cssvalue::CSSFontFeatureValue>(this)->CustomCSSText();
    case kFontStyleRangeClass:
      return To<cssvalue::CSSFontStyleRangeValue>(this)->CustomCSSText();
    case kFontVariationClass:
      return To<cssvalue::CSSFontVariationValue>(this)->CustomCSSText();
    case kAlternateClass:
      return To<cssvalue::CSSAlternateValue>(this)->CustomCSSText();
    case kFunctionClass:
      return To<CSSFunctionValue>(this)->CustomCSSText();
    case kLayoutFunctionClass:
      return To<cssvalue::CSSLayoutFunctionValue>(this)->CustomCSSText();
    case kLinearGradientClass:
      return To<cssvalue::CSSLinearGradientValue>(this)->CustomCSSText();
    case kRadialGradientClass:
      return To<cssvalue::CSSRadialGradientValue>(this)->CustomCSSText();
    case kConicGradientClass:
      return To<cssvalue::CSSConicGradientValue>(this)->CustomCSSText();
    case kConstantGradientClass:
      return To<cssvalue::CSSConstantGradientValue>(this)->CustomCSSText();
    case kColorImageClass:
      return To<cssvalue::CSSColorImageValue>(this)->CustomCSSText();
    case kCrossfadeClass:
      return To<cssvalue::CSSCrossfadeValue>(this)->CustomCSSText();
    case kPaintClass:
      return To<CSSPaintValue>(this)->CustomCSSText();
    case kCustomIdentClass:
      return To<CSSCustomIdentValue>(this)->CustomCSSText();
    case kImageClass:
      return To<CSSImageValue>(this)->CustomCSSText();
    case kInheritedClass:
      return To<CSSInheritedValue>(this)->CustomCSSText();
    case kUnsetClass:
      return To<cssvalue::CSSUnsetValue>(this)->CustomCSSText();
    case kRevertClass:
      return To<cssvalue::CSSRevertValue>(this)->CustomCSSText();
    case kRevertLayerClass:
      return To<cssvalue::CSSRevertLayerValue>(this)->CustomCSSText();
    case kRevertRuleClass:
      return To<cssvalue::CSSRevertRuleValue>(this)->CustomCSSText();
    case kInitialClass:
      return To<CSSInitialValue>(this)->CustomCSSText();
    case kGridAutoRepeatClass:
      return To<cssvalue::CSSGridAutoRepeatValue>(this)->CustomCSSText();
    case kGridIntegerRepeatClass:
      return To<cssvalue::CSSGridIntegerRepeatValue>(this)->CustomCSSText();
    case kGridLineNamesClass:
      return To<cssvalue::CSSBracketedValueList>(this)->CustomCSSText();
    case kGridTemplateAreasClass:
      return To<cssvalue::CSSGridTemplateAreasValue>(this)->CustomCSSText();
    case kBasicShapePathClass:
      return To<cssvalue::CSSPathValue>(this)->CustomCSSText();
    case kBasicShapeShapeClass:
      return To<cssvalue::CSSShapeValue>(this)->CustomCSSText();
    case kSuperellipseClass:
      return To<cssvalue::CSSSuperellipseValue>(this)->CustomCSSText();
    case kNumericLiteralClass:
      return To<CSSNumericLiteralValue>(this)->CustomCSSText();
    case kMathFunctionClass:
      return To<CSSMathFunctionValue>(this)->CustomCSSText();
    case kRayClass:
      return To<cssvalue::CSSRayValue>(this)->CustomCSSText();
    case kIdentifierClass:
      return To<CSSIdentifierValue>(this)->CustomCSSText();
    case kScopedKeywordClass:
      return To<cssvalue::CSSScopedKeywordValue>(this)->CustomCSSText();
    case kKeyframeShorthandClass:
      return To<CSSKeyframeShorthandValue>(this)->CustomCSSText();
    case kInitialColorValueClass:
      return To<CSSInitialColorValue>(this)->CustomCSSText();
    case kQuadClass:
      return To<CSSQuadValue>(this)->CustomCSSText();
    case kReflectClass:
      return To<cssvalue::CSSReflectValue>(this)->CustomCSSText();
    case kShadowClass:
      return To<CSSShadowValue>(this)->CustomCSSText();
    case kStringClass:
      return To<CSSStringValue>(this)->CustomCSSText();
    case kSymbolsClass:
      return To<cssvalue::CSSSymbolsValue>(this)->CustomCSSText();
    case kProgressClass:
      return To<cssvalue::CSSProgressValue>(this)->CustomCSSText();
    case kLinearTimingFunctionClass:
      return To<cssvalue::CSSLinearTimingFunctionValue>(this)->CustomCSSText();
    case kCubicBezierTimingFunctionClass:
      return To<cssvalue::CSSCubicBezierTimingFunctionValue>(this)
          ->CustomCSSText();
    case kStepsTimingFunctionClass:
      return To<cssvalue::CSSStepsTimingFunctionValue>(this)->CustomCSSText();
    case kUnicodeRangeClass:
      return To<cssvalue::CSSUnicodeRangeValue>(this)->CustomCSSText();
    case kURIClass:
      return To<cssvalue::CSSURIValue>(this)->CustomCSSText();
    case kURLPatternClass:
      return To<CSSURLPatternValue>(this)->CustomCSSText();
    case kValuePairClass:
      return To<CSSValuePair>(this)->CustomCSSText();
    case kValueListClass:
      return To<CSSValueList>(this)->CustomCSSText();
    case kImageSetTypeClass:
      return To<CSSImageSetTypeValue>(this)->CustomCSSText();
    case kImageSetOptionClass:
      return To<CSSImageSetOptionValue>(this)->CustomCSSText();
    case kImageSetClass:
      return To<CSSImageSetValue>(this)->CustomCSSText();
    case kCSSContentDistributionClass:
      return To<cssvalue::CSSContentDistributionValue>(this)->CustomCSSText();
    case kUnparsedDeclarationClass:
      return To<CSSUnparsedDeclarationValue>(this)->CustomCSSText();
    case kPendingSubstitutionValueClass:
      return To<cssvalue::CSSPendingSubstitutionValue>(this)->CustomCSSText();
    case kPendingSystemFontValueClass:
      return To<cssvalue::CSSPendingSystemFontValue>(this)->CustomCSSText();
    case kInvalidVariableValueClass:
      return To<CSSInvalidVariableValue>(this)->CustomCSSText();
    case kCyclicVariableValueClass:
      return To<CSSCyclicVariableValue>(this)->CustomCSSText();
    case kFlipRevertClass:
      return To<cssvalue::CSSFlipRevertValue>(this)->CustomCSSText();
    case kLightDarkValuePairClass:
      return To<CSSLightDarkValuePair>(this)->CustomCSSText();
    case kParamClass:
      return To<CSSParamValue>(this)->CustomCSSText();
    case kScrollClass:
      return To<cssvalue::CSSScrollValue>(this)->CustomCSSText();
    case kViewClass:
      return To<cssvalue::CSSViewValue>(this)->CustomCSSText();
    case kRatioClass:
      return To<cssvalue::CSSRatioValue>(this)->CustomCSSText();
    case kPaletteMixClass:
      return To<cssvalue::CSSPaletteMixValue>(this)->CustomCSSText();
    case kRepeatStyleClass:
      return To<CSSRepeatStyleValue>(this)->CustomCSSText();
    case kRelativeColorClass:
      return To<cssvalue::CSSRelativeColorValue>(this)->CustomCSSText();
    case kRepeatClass:
      return To<cssvalue::CSSRepeatValue>(this)->CustomCSSText();
    case kTriggerAttachmentClass:
      return To<cssvalue::CSSTriggerAttachmentValue>(this)->CustomCSSText();
    case kMixinParameterValueClass:
      return To<CSSMixinParameterValue>(this)->CustomCSSText();
  }
  NOTREACHED();
}

// static
String CSSValue::CssTextOrEmptyString(const CSSValue* value) {
  return value ? value->CssText() : String();
}

uint32_t CSSValue::Hash() const {
  switch (GetClassType()) {
    case kColorClass:
      return HashInts(GetClassType(),
                      To<cssvalue::CSSColor>(this)->CustomHash());
    case kCSSContentDistributionClass:
      return HashInts(
          GetClassType(),
          To<cssvalue::CSSContentDistributionValue>(this)->CustomHash());
    case kCustomIdentClass:
      return HashInts(GetClassType(),
                      To<CSSCustomIdentValue>(this)->CustomHash());
    case kIdentifierClass:
      return HashInts(GetClassType(),
                      To<CSSIdentifierValue>(this)->CustomHash());
    case kNumericLiteralClass:
      return HashInts(GetClassType(),
                      To<CSSNumericLiteralValue>(this)->CustomHash());
    case kBasicShapePathClass:
      return HashInts(GetClassType(),
                      To<cssvalue::CSSPathValue>(this)->CustomHash());
    case kStringClass:
      return HashInts(GetClassType(), To<CSSStringValue>(this)->CustomHash());
    case kUnparsedDeclarationClass:
      return HashInts(GetClassType(),
                      To<CSSUnparsedDeclarationValue>(this)->CustomHash());
    case kValueListClass:
      return HashInts(GetClassType(), To<CSSValueList>(this)->CustomHash());
    case kValuePairClass:
      return HashInts(GetClassType(), To<CSSValuePair>(this)->CustomHash());
    case kSuperellipseClass:
      return HashInts(GetClassType(),
                      To<cssvalue::CSSSuperellipseValue>(this)->CustomHash());
    // These don't have any values.
    case kInheritedClass:
    case kInitialClass:
    case kUnsetClass:
    case kRevertClass:
    case kRevertLayerClass:
    case kRevertRuleClass:
    case kMixinParameterValueClass:
      return HashInt(GetClassType());
    case kMathFunctionClass:
    case kScopedKeywordClass:
    case kAlphaColorClass:
    case kColorMixClass:
    case kContrastColorClass:
    case kCounterClass:
    case kCounterContentClass:
    case kSymbolsClass:
    case kQuadClass:
    case kURIClass:
    case kURLPatternClass:
    case kLightDarkValuePairClass:
    case kScrollClass:
    case kViewClass:
    case kRatioClass:
    case kRelativeColorClass:
    case kBasicShapeCircleClass:
    case kBasicShapeEllipseClass:
    case kBasicShapePolygonClass:
    case kBasicShapeInsetClass:
    case kBasicShapeRectClass:
    case kBasicShapeXYWHClass:
    case kImageClass:
    case kCursorImageClass:
    case kCrossfadeClass:
    case kPaintClass:
    case kLinearGradientClass:
    case kRadialGradientClass:
    case kConicGradientClass:
    case kConstantGradientClass:
    case kColorImageClass:
    case kProgressClass:
    case kLinearTimingFunctionClass:
    case kCubicBezierTimingFunctionClass:
    case kStepsTimingFunctionClass:
    case kBorderImageSliceClass:
    case kDynamicRangeLimitMixClass:
    case kFontFeatureClass:
    case kFontFaceSrcClass:
    case kFontFamilyClass:
    case kFontStyleRangeClass:
    case kFontVariationClass:
    case kAlternateClass:
    case kReflectClass:
    case kShadowClass:
    case kBasicShapeShapeClass:
    case kUnicodeRangeClass:
    case kGridTemplateAreasClass:
    case kPaletteMixClass:
    case kParamClass:
    case kRayClass:
    case kPendingSubstitutionValueClass:
    case kPendingSystemFontValueClass:
    case kInvalidVariableValueClass:
    case kCyclicVariableValueClass:
    case kFlipRevertClass:
    case kLayoutFunctionClass:
    case kKeyframeShorthandClass:
    case kInitialColorValueClass:
    case kImageSetOptionClass:
    case kImageSetTypeClass:
    case kRepeatStyleClass:
    case kFunctionClass:
    case kImageSetClass:
    case kGridLineNamesClass:
    case kGridAutoRepeatClass:
    case kGridIntegerRepeatClass:
    case kAxisClass:
    case kRepeatClass:
    case kUnresolvedColorClass:
    case kTriggerAttachmentClass:
      // For rare or complicated CSSValue types, we simply use the pointer value
      // as hash; it will definitely give false negatives, but those are fine.
      // The lower 32 bits should be fine, as we live inside a 4G Oilpan cage
      // anyway.
      return static_cast<unsigned>(reinterpret_cast<uintptr_t>(this));
  }
}

const CSSValue& CSSValue::PopulateWithTreeScope(
    const TreeScope* tree_scope) const {
  switch (GetClassType()) {
    case kScopedKeywordClass:
      return To<cssvalue::CSSScopedKeywordValue>(this)->PopulateWithTreeScope(
          tree_scope);
    case kCounterContentClass:
      return To<cssvalue::CSSCounterContentValue>(this)->PopulateWithTreeScope(
          tree_scope);
    case kCustomIdentClass:
      return To<CSSCustomIdentValue>(this)->PopulateWithTreeScope(tree_scope);
    case kMathFunctionClass:
      return To<CSSMathFunctionValue>(this)->PopulateWithTreeScope(tree_scope);
    case kValueListClass:
      return To<CSSValueList>(this)->PopulateWithTreeScope(tree_scope);
    case kCursorImageClass:
      return To<cssvalue::CSSCursorImageValue>(this)->PopulateWithTreeScope(
          tree_scope);
    case kTriggerAttachmentClass:
      return To<cssvalue::CSSTriggerAttachmentValue>(this)
          ->PopulateWithTreeScope(tree_scope);
    default:
      NOTREACHED();
  }
}

void CSSValue::Trace(Visitor* visitor) const {
  switch (GetClassType()) {
    case kAxisClass:
      To<cssvalue::CSSAxisValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kBasicShapeCircleClass:
      To<cssvalue::CSSBasicShapeCircleValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kBasicShapeEllipseClass:
      To<cssvalue::CSSBasicShapeEllipseValue>(this)->TraceAfterDispatch(
          visitor);
      return;
    case kBasicShapePolygonClass:
      To<cssvalue::CSSBasicShapePolygonValue>(this)->TraceAfterDispatch(
          visitor);
      return;
    case kBasicShapeInsetClass:
      To<cssvalue::CSSBasicShapeInsetValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kBasicShapeRectClass:
      To<cssvalue::CSSBasicShapeRectValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kBasicShapeXYWHClass:
      To<cssvalue::CSSBasicShapeXYWHValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kBorderImageSliceClass:
      To<cssvalue::CSSBorderImageSliceValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kAlphaColorClass:
      To<cssvalue::CSSAlphaColorValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kColorClass:
      To<cssvalue::CSSColor>(this)->TraceAfterDispatch(visitor);
      return;
    case kColorMixClass:
      To<cssvalue::CSSColorMixValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kContrastColorClass:
      To<cssvalue::CSSContrastColorValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kUnresolvedColorClass:
      To<cssvalue::CSSUnresolvedColorValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kCounterClass:
      To<cssvalue::CSSCounterValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kCounterContentClass:
      To<cssvalue::CSSCounterContentValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kCursorImageClass:
      To<cssvalue::CSSCursorImageValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kDynamicRangeLimitMixClass:
      To<cssvalue::CSSDynamicRangeLimitMixValue>(this)->TraceAfterDispatch(
          visitor);
      return;
    case kFontFaceSrcClass:
      To<CSSFontFaceSrcValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kFontFamilyClass:
      To<CSSFontFamilyValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kFontFeatureClass:
      To<cssvalue::CSSFontFeatureValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kFontStyleRangeClass:
      To<cssvalue::CSSFontStyleRangeValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kFontVariationClass:
      To<cssvalue::CSSFontVariationValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kAlternateClass:
      To<cssvalue::CSSAlternateValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kFunctionClass:
      To<CSSFunctionValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kLayoutFunctionClass:
      To<cssvalue::CSSLayoutFunctionValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kLinearGradientClass:
      To<cssvalue::CSSLinearGradientValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kRadialGradientClass:
      To<cssvalue::CSSRadialGradientValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kConicGradientClass:
      To<cssvalue::CSSConicGradientValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kConstantGradientClass:
      To<cssvalue::CSSConstantGradientValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kColorImageClass:
      To<cssvalue::CSSColorImageValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kCrossfadeClass:
      To<cssvalue::CSSCrossfadeValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kPaintClass:
      To<CSSPaintValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kCustomIdentClass:
      To<CSSCustomIdentValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kImageClass:
      To<CSSImageValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kInheritedClass:
      To<CSSInheritedValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kInitialClass:
      To<CSSInitialValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kUnsetClass:
      To<cssvalue::CSSUnsetValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kRevertClass:
      To<cssvalue::CSSRevertValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kRevertLayerClass:
      To<cssvalue::CSSRevertLayerValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kRevertRuleClass:
      To<cssvalue::CSSRevertRuleValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kGridAutoRepeatClass:
      To<cssvalue::CSSGridAutoRepeatValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kGridIntegerRepeatClass:
      To<cssvalue::CSSGridIntegerRepeatValue>(this)->TraceAfterDispatch(
          visitor);
      return;
    case kGridLineNamesClass:
      To<cssvalue::CSSBracketedValueList>(this)->TraceAfterDispatch(visitor);
      return;
    case kGridTemplateAreasClass:
      To<cssvalue::CSSGridTemplateAreasValue>(this)->TraceAfterDispatch(
          visitor);
      return;
    case kBasicShapePathClass:
      To<cssvalue::CSSPathValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kBasicShapeShapeClass:
      To<cssvalue::CSSShapeValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kSuperellipseClass:
      To<cssvalue::CSSSuperellipseValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kNumericLiteralClass:
      To<CSSNumericLiteralValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kMathFunctionClass:
      To<CSSMathFunctionValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kRayClass:
      To<cssvalue::CSSRayValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kIdentifierClass:
      To<CSSIdentifierValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kScopedKeywordClass:
      To<cssvalue::CSSScopedKeywordValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kKeyframeShorthandClass:
      To<CSSKeyframeShorthandValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kInitialColorValueClass:
      To<CSSInitialColorValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kQuadClass:
      To<CSSQuadValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kReflectClass:
      To<cssvalue::CSSReflectValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kShadowClass:
      To<CSSShadowValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kStringClass:
      To<CSSStringValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kSymbolsClass:
      To<cssvalue::CSSSymbolsValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kProgressClass:
      To<cssvalue::CSSProgressValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kLinearTimingFunctionClass:
      To<cssvalue::CSSLinearTimingFunctionValue>(this)->TraceAfterDispatch(
          visitor);
      return;
    case kCubicBezierTimingFunctionClass:
      To<cssvalue::CSSCubicBezierTimingFunctionValue>(this)->TraceAfterDispatch(
          visitor);
      return;
    case kStepsTimingFunctionClass:
      To<cssvalue::CSSStepsTimingFunctionValue>(this)->TraceAfterDispatch(
          visitor);
      return;
    case kUnicodeRangeClass:
      To<cssvalue::CSSUnicodeRangeValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kURIClass:
      To<cssvalue::CSSURIValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kURLPatternClass:
      To<CSSURLPatternValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kValueListClass:
      To<CSSValueList>(this)->TraceAfterDispatch(visitor);
      return;
    case kValuePairClass:
      To<CSSValuePair>(this)->TraceAfterDispatch(visitor);
      return;
    case kImageSetTypeClass:
      To<CSSImageSetTypeValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kImageSetOptionClass:
      To<CSSImageSetOptionValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kImageSetClass:
      To<CSSImageSetValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kCSSContentDistributionClass:
      To<cssvalue::CSSContentDistributionValue>(this)->TraceAfterDispatch(
          visitor);
      return;
    case kUnparsedDeclarationClass:
      To<CSSUnparsedDeclarationValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kPendingSubstitutionValueClass:
      To<cssvalue::CSSPendingSubstitutionValue>(this)->TraceAfterDispatch(
          visitor);
      return;
    case kPendingSystemFontValueClass:
      To<cssvalue::CSSPendingSystemFontValue>(this)->TraceAfterDispatch(
          visitor);
      return;
    case kInvalidVariableValueClass:
      To<CSSInvalidVariableValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kCyclicVariableValueClass:
      To<CSSCyclicVariableValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kFlipRevertClass:
      To<cssvalue::CSSFlipRevertValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kLightDarkValuePairClass:
      To<CSSLightDarkValuePair>(this)->TraceAfterDispatch(visitor);
      return;
    case kParamClass:
      To<CSSParamValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kScrollClass:
      To<cssvalue::CSSScrollValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kViewClass:
      To<cssvalue::CSSViewValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kRatioClass:
      To<cssvalue::CSSRatioValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kPaletteMixClass:
      To<cssvalue::CSSPaletteMixValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kRepeatStyleClass:
      To<CSSRepeatStyleValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kRelativeColorClass:
      To<cssvalue::CSSRelativeColorValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kRepeatClass:
      To<cssvalue::CSSRepeatValue>(this)->TraceAfterDispatch(visitor);
      return;
    case kTriggerAttachmentClass:
      To<cssvalue::CSSTriggerAttachmentValue>(this)->TraceAfterDispatch(
          visitor);
      return;
    case kMixinParameterValueClass:
      To<CSSMixinParameterValue>(this)->TraceAfterDispatch(visitor);
      return;
  }
  NOTREACHED();
}

#if DCHECK_IS_ON()
String CSSValue::ClassTypeToString() const {
  switch (GetClassType()) {
    case kNumericLiteralClass:
      return "NumericLiteralClass";
    case kMathFunctionClass:
      return "MathFunctionClass";
    case kIdentifierClass:
      return "IdentifierClass";
    case kScopedKeywordClass:
      return "ScopedKeywordClass";
    case kAlphaColorClass:
      return "AlphaColorClass";
    case kColorClass:
      return "ColorClass";
    case kColorMixClass:
      return "ColorMixClass";
    case kContrastColorClass:
      return "ContrastColorClass";
    case kUnresolvedColorClass:
      return "UnresolvedColorClass";
    case kCounterClass:
      return "CounterClass";
    case kCounterContentClass:
      return "CounterContentClass";
    case kQuadClass:
      return "QuadClass";
    case kCustomIdentClass:
      return "CustomIdentClass";
    case kStringClass:
      return "StringClass";
    case kSymbolsClass:
      return "SymbolsClass";
    case kURIClass:
      return "URIClass";
    case kURLPatternClass:
      return "URLPatternClass";
    case kValuePairClass:
      return "ValuePairClass";
    case kLightDarkValuePairClass:
      return "LightDarkValuePairClass";
    case kParamClass:
      return "ParamClass";
    case kScrollClass:
      return "ScrollClass";
    case kViewClass:
      return "ViewClass";
    case kRatioClass:
      return "RatioClass";
    case kBasicShapeCircleClass:
      return "BasicShapeCircleClass";
    case kBasicShapeEllipseClass:
      return "BasicShapeEllipseClass";
    case kBasicShapePolygonClass:
      return "BasicShapePolygonClass";
    case kBasicShapeInsetClass:
      return "BasicShapeInsetClass";
    case kBasicShapeRectClass:
      return "BasicShapeRectClass";
    case kBasicShapeXYWHClass:
      return "BasicShapeXYWHClass";
    case kImageClass:
      return "ImageClass";
    case kCursorImageClass:
      return "CursorImageClass";
    case kCrossfadeClass:
      return "CrossfadeClass";
    case kPaintClass:
      return "PaintClass";
    case kLinearGradientClass:
      return "LinearGradientClass";
    case kRadialGradientClass:
      return "RadialGradientClass";
    case kConicGradientClass:
      return "ConicGradientClass";
    case kConstantGradientClass:
      return "ConstantGradientClass";
    case kColorImageClass:
      return "ColorImageClass";
    case kProgressClass:
      return "kProgressTypeClass";
    case kLinearTimingFunctionClass:
      return "LinearTimingFunctionClass";
    case kCubicBezierTimingFunctionClass:
      return "CubicBezierTimingFunctionClass";
    case kStepsTimingFunctionClass:
      return "StepsTimingFunctionClass";
    case kBorderImageSliceClass:
      return "BorderImageSliceClass";
    case kFontFeatureClass:
      return "FontFeatureClass";
    case kFontFaceSrcClass:
      return "FontFaceSrcClass";
    case kFontFamilyClass:
      return "FontFamilyClass";
    case kFontStyleRangeClass:
      return "FontStyleRangeClass";
    case kFontVariationClass:
      return "FontVariationClass";
    case kAlternateClass:
      return "AlternateClass";
    case kInheritedClass:
      return "InheritedClass";
    case kInitialClass:
      return "InitialClass";
    case kUnsetClass:
      return "UnsetClass";
    case kRevertClass:
      return "RevertClass";
    case kRevertLayerClass:
      return "RevertLayerClass";
    case kRevertRuleClass:
      return "RevertRuleClass";
    case kReflectClass:
      return "ReflectClass";
    case kShadowClass:
      return "ShadowClass";
    case kUnicodeRangeClass:
      return "UnicodeRangeClass";
    case kGridTemplateAreasClass:
      return "GridTemplateAreasClass";
    case kBasicShapePathClass:
      return "PathClass";
    case kRayClass:
      return "RayClass";
    case kBasicShapeShapeClass:
      return "ShapeClass";
    case kSuperellipseClass:
      return "SuperellipseClass";
    case kUnparsedDeclarationClass:
      return "UnparsedDeclarationClass";
    case kPendingSubstitutionValueClass:
      return "PendingSubstitutionValueClass";
    case kPendingSystemFontValueClass:
      return "PendingSystemFontValueClass";
    case kInvalidVariableValueClass:
      return "InvalidVariableValueClass";
    case kCyclicVariableValueClass:
      return "CyclicVariableValueClass";
    case kFlipRevertClass:
      return "FlipRevertClass";
    case kLayoutFunctionClass:
      return "LayoutFunctionClass";
    case kCSSContentDistributionClass:
      return "CSSContentDistributionClass";
    case kKeyframeShorthandClass:
      return "KeyframeShorthandClass";
    case kInitialColorValueClass:
      return "InitialColorValueClass";
    case kImageSetOptionClass:
      return "ImageSetOptionClass";
    case kImageSetTypeClass:
      return "ImageSetTypeClass";
    case kValueListClass:
      return "ValueListClass";
    case kFunctionClass:
      return "FunctionClass";
    case kImageSetClass:
      return "ImageSetClass";
    case kGridLineNamesClass:
      return "GridLineNamesClass";
    case kGridAutoRepeatClass:
      return "GridAutoRepeatClass";
    case kGridIntegerRepeatClass:
      return "GridIntegerRepeatClass";
    case kRepeatClass:
      return "RepeatClass";
    case kAxisClass:
      return "AxisClass";
    case kRelativeColorClass:
      return "kRelativeColorClass";
    case kDynamicRangeLimitMixClass:
      return "kDynamicRangeLimitMixClass";
    case kPaletteMixClass:
      return "kPaletteMixClass";
    case kRepeatStyleClass:
      return "kRepeatStyleClass";
    case kTriggerAttachmentClass:
      return "kTriggerAttachmentClass";
    case kMixinParameterValueClass:
      return "MixinParameterValueClass";
  }
  NOTREACHED();
}
#endif

bool CSSValue::IsComputationallyIndependent() const {
  DCHECK(!IsCSSWideKeyword());

  if (const auto* variable_reference_value =
          DynamicTo<CSSUnparsedDeclarationValue>(this)) {
    return !variable_reference_value->VariableDataValue()
                ->NeedsVariableResolution();
  }

  if (const auto* value_list = DynamicTo<CSSValueList>(this)) {
    for (const CSSValue* inner_value : *value_list) {
      if (!inner_value->IsComputationallyIndependent()) {
        return false;
      }
    }
    return true;
  }

  if (const auto* primitive_value = DynamicTo<CSSPrimitiveValue>(this)) {
    return primitive_value->IsComputationallyIndependent();
  }

  if (const auto* value_pair = DynamicTo<CSSValuePair>(this)) {
    return value_pair->First().IsComputationallyIndependent() &&
           value_pair->Second().IsComputationallyIndependent();
  }

  switch (GetClassType()) {
    case kAlphaColorClass:
      return To<cssvalue::CSSAlphaColorValue>(this)
          ->IsComputationallyIndependent();
    case kColorMixClass:
      return To<cssvalue::CSSColorMixValue>(this)
          ->IsComputationallyIndependent();
    case kRelativeColorClass:
      return To<cssvalue::CSSRelativeColorValue>(this)
          ->IsComputationallyIndependent();
    case kUnresolvedColorClass:
      return To<cssvalue::CSSUnresolvedColorValue>(this)
          ->IsComputationallyIndependent();
    default:
      // TODO(timloh): Image values can also contain lengths.
      return true;
  }
}

bool CSSValue::HasRandomFunctions() const {
  switch (GetClassType()) {
    case kMathFunctionClass:
      return To<CSSMathFunctionValue>(this)->HasRandomFunctions();
    case kCursorImageClass:
      return To<cssvalue::CSSCursorImageValue>(this)->HasRandomFunctions();
    case kUnresolvedColorClass:
      return To<cssvalue::CSSUnresolvedColorValue>(this)->HasRandomFunctions();
    case kColorMixClass:
      return To<cssvalue::CSSColorMixValue>(this)->HasRandomFunctions();
    case kRelativeColorClass:
      return To<cssvalue::CSSRelativeColorValue>(this)->HasRandomFunctions();
    case kAlphaColorClass:
      return To<cssvalue::CSSAlphaColorValue>(this)->HasRandomFunctions();
    case kContrastColorClass:
      return To<cssvalue::CSSContrastColorValue>(this)->HasRandomFunctions();
    case kPaletteMixClass:
      return To<cssvalue::CSSPaletteMixValue>(this)->HasRandomFunctions();
    case kValueListClass:
    case kAxisClass:
    case kFunctionClass:
    case kGridLineNamesClass:
      return To<CSSValueList>(this)->HasRandomFunctions();
    case kRepeatClass:
      return To<cssvalue::CSSRepeatValue>(this)->HasRandomFunctions();
    case kValuePairClass:
    case kLightDarkValuePairClass:
      return To<CSSValuePair>(this)->HasRandomFunctions();
    case kParamClass:
      return To<CSSParamValue>(this)->HasRandomFunctions();
    case kGridIntegerRepeatClass:
      return To<cssvalue::CSSGridIntegerRepeatValue>(this)
          ->HasRandomFunctions();
    case kFontFeatureClass:
      return To<cssvalue::CSSFontFeatureValue>(this)->HasRandomFunctions();
    case kFontStyleRangeClass:
      return To<cssvalue::CSSFontStyleRangeValue>(this)->HasRandomFunctions();
    case kFontVariationClass:
      return To<cssvalue::CSSFontVariationValue>(this)->HasRandomFunctions();
    case kLayoutFunctionClass:
      return To<cssvalue::CSSLayoutFunctionValue>(this)->HasRandomFunctions();
    case kAlternateClass:
      return To<cssvalue::CSSAlternateValue>(this)->HasRandomFunctions();
    case kTriggerAttachmentClass:
      return To<cssvalue::CSSTriggerAttachmentValue>(this)
          ->HasRandomFunctions();
    case kSuperellipseClass:
      return To<cssvalue::CSSSuperellipseValue>(this)->HasRandomFunctions();
    case kPaintClass:
      return To<CSSPaintValue>(this)->HasRandomFunctions();
    case kCounterClass:
      return To<cssvalue::CSSCounterValue>(this)->HasRandomFunctions();
    case kCounterContentClass:
      return To<cssvalue::CSSCounterContentValue>(this)->HasRandomFunctions();
    case kQuadClass:
      return To<CSSQuadValue>(this)->HasRandomFunctions();
    case kScrollClass:
      return To<cssvalue::CSSScrollValue>(this)->HasRandomFunctions();
    case kViewClass:
      return To<cssvalue::CSSViewValue>(this)->HasRandomFunctions();
    case kRatioClass:
      return To<cssvalue::CSSRatioValue>(this)->HasRandomFunctions();
    case kCrossfadeClass:
      return To<cssvalue::CSSCrossfadeValue>(this)->HasRandomFunctions();
    case kBorderImageSliceClass:
      return To<cssvalue::CSSBorderImageSliceValue>(this)->HasRandomFunctions();
    case kReflectClass:
      return To<cssvalue::CSSReflectValue>(this)->HasRandomFunctions();
    case kImageSetOptionClass:
      return To<CSSImageSetOptionValue>(this)->HasRandomFunctions();
    case kImageSetClass:
      return To<CSSImageSetValue>(this)->HasRandomFunctions();
    case kRepeatStyleClass:
      return To<CSSRepeatStyleValue>(this)->HasRandomFunctions();
    case kDynamicRangeLimitMixClass:
      return To<cssvalue::CSSDynamicRangeLimitMixValue>(this)
          ->HasRandomFunctions();
    case kBasicShapeCircleClass:
      return To<cssvalue::CSSBasicShapeCircleValue>(this)->HasRandomFunctions();
    case kBasicShapeEllipseClass:
      return To<cssvalue::CSSBasicShapeEllipseValue>(this)
          ->HasRandomFunctions();
    case kBasicShapePolygonClass:
      return To<cssvalue::CSSBasicShapePolygonValue>(this)
          ->HasRandomFunctions();
    case kBasicShapeInsetClass:
      return To<cssvalue::CSSBasicShapeInsetValue>(this)->HasRandomFunctions();
    case kBasicShapeRectClass:
      return To<cssvalue::CSSBasicShapeRectValue>(this)->HasRandomFunctions();
    case kBasicShapeXYWHClass:
      return To<cssvalue::CSSBasicShapeXYWHValue>(this)->HasRandomFunctions();
    case kBasicShapeShapeClass:
      return To<cssvalue::CSSShapeValue>(this)->HasRandomFunctions();
    case kLinearGradientClass:
      return To<cssvalue::CSSLinearGradientValue>(this)->HasRandomFunctions();
    case kRadialGradientClass:
      return To<cssvalue::CSSRadialGradientValue>(this)->HasRandomFunctions();
    case kConicGradientClass:
      return To<cssvalue::CSSConicGradientValue>(this)->HasRandomFunctions();
    case kConstantGradientClass:
      return To<cssvalue::CSSConstantGradientValue>(this)->HasRandomFunctions();
    case kColorImageClass:
      return To<cssvalue::CSSColorImageValue>(this)->HasRandomFunctions();
    case kStepsTimingFunctionClass:
      return To<cssvalue::CSSStepsTimingFunctionValue>(this)
          ->HasRandomFunctions();
    case kShadowClass:
      return To<CSSShadowValue>(this)->HasRandomFunctions();
    case kRayClass:
      return To<cssvalue::CSSRayValue>(this)->HasRandomFunctions();
    case kUnparsedDeclarationClass:
      return To<CSSUnparsedDeclarationValue>(this)->HasRandomFunctions();

    case kInheritedClass:
    case kInitialClass:
    case kUnsetClass:
    case kRevertClass:
    case kRevertLayerClass:
    case kRevertRuleClass:
    case kURIClass:
    case kURLPatternClass:
    case kColorClass:
    case kStringClass:
    case kBasicShapePathClass:
    case kCSSContentDistributionClass:
    case kImageClass:
    case kProgressClass:
    case kLinearTimingFunctionClass:
    case kCubicBezierTimingFunctionClass:
    case kFontFaceSrcClass:
    case kFontFamilyClass:
    case kUnicodeRangeClass:
    case kGridTemplateAreasClass:
    case kPendingSubstitutionValueClass:
    case kPendingSystemFontValueClass:
    case kInvalidVariableValueClass:
    case kCyclicVariableValueClass:
    case kFlipRevertClass:
    case kKeyframeShorthandClass:
    case kMixinParameterValueClass:
    case kInitialColorValueClass:
    case kImageSetTypeClass:
    case kGridAutoRepeatClass:
    case kScopedKeywordClass:
    case kNumericLiteralClass:
    case kSymbolsClass:
    case kIdentifierClass:
    case kCustomIdentClass:
      return false;
  }
  NOTREACHED();
}

}  // namespace blink
