// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/css/font_face_cache.h"

#include <array>
#include <memory>
#include <string>
#include <utility>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "services/network/public/cpp/resource_request.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/resource_load_info_notifier_wrapper.h"
#include "third_party/blink/public/platform/web_url_error.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_font_face_descriptors.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_arraybuffer_arraybufferview_string.h"
#include "third_party/blink/renderer/core/css/cascade_layered.h"
#include "third_party/blink/renderer/core/css/css_font_face.h"
#include "third_party/blink/renderer/core/css/css_font_face_source.h"
#include "third_party/blink/renderer/core/css/css_font_face_src_value.h"
#include "third_party/blink/renderer/core/css/css_font_family_value.h"
#include "third_party/blink/renderer/core/css/css_font_selector.h"
#include "third_party/blink/renderer/core/css/css_font_style_range_value.h"
#include "third_party/blink/renderer/core/css/css_identifier_value.h"
#include "third_party/blink/renderer/core/css/css_numeric_literal_value.h"
#include "third_party/blink/renderer/core/css/css_property_value_set.h"
#include "third_party/blink/renderer/core/css/css_segmented_font_face.h"
#include "third_party/blink/renderer/core/css/css_value_list.h"
#include "third_party/blink/renderer/core/css/font_face.h"
#include "third_party/blink/renderer/core/css/font_face_set_document.h"
#include "third_party/blink/renderer/core/css/parser/css_parser.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/css/style_rule.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/loader/empty_clients.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/fonts/generic_font_family_settings.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_error.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_fetcher.h"
#include "third_party/blink/renderer/platform/loader/fetch/url_loader/url_loader.h"
#include "third_party/blink/renderer/platform/loader/fetch/url_loader/url_loader_client.h"
#include "third_party/blink/renderer/platform/scheduler/test/fake_task_runner.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/text/case_folding_hash.h"

namespace blink {

class FontFaceCacheTest : public PageTestBase {
 protected:
  FontFaceCacheTest() = default;
  ~FontFaceCacheTest() override = default;

  void SetUp() override;

  void ClearCache();
  void AppendTestFaceForCapabilities(const CSSValue& stretch,
                                     const CSSValue& style,
                                     const CSSValue& weight);
  void AppendTestFaceForCapabilities(const CSSValue& stretch,
                                     const CSSValue& style,
                                     const CSSPrimitiveValue& start_weight,
                                     const CSSPrimitiveValue& end_weight);
  FontDescription FontDescriptionForRequest(FontSelectionValue stretch,
                                            FontSelectionValue style,
                                            FontSelectionValue weight);

  Persistent<FontFaceCache> cache_;

 protected:
  const AtomicString kFontNameForTesting{"Arial"};
};

void FontFaceCacheTest::SetUp() {
  PageTestBase::SetUp();
  cache_ = MakeGarbageCollected<FontFaceCache>();
  ClearCache();
}

void FontFaceCacheTest::ClearCache() {
  cache_->ClearAll();
}

void FontFaceCacheTest::AppendTestFaceForCapabilities(const CSSValue& stretch,
                                                      const CSSValue& style,
                                                      const CSSValue& weight) {
  CSSFontFamilyValue* family_name =
      CSSFontFamilyValue::Create(kFontNameForTesting);
  auto* src = CSSFontFaceSrcValue::CreateLocal(kFontNameForTesting);
  CSSValueList* src_value_list = CSSValueList::CreateCommaSeparated();
  src_value_list->Append(*src);
  CSSPropertyValue properties[] = {
      CSSPropertyValue(CSSPropertyName(CSSPropertyID::kFontFamily),
                       *family_name),
      CSSPropertyValue(CSSPropertyName(CSSPropertyID::kSrc), *src_value_list)};
  auto* font_face_descriptor =
      MakeGarbageCollected<MutableCSSPropertyValueSet>(properties);

  font_face_descriptor->SetProperty(CSSPropertyID::kFontStretch, stretch);
  font_face_descriptor->SetProperty(CSSPropertyID::kFontStyle, style);
  font_face_descriptor->SetProperty(CSSPropertyID::kFontWeight, weight);

  auto* style_rule_font_face =
      MakeGarbageCollected<StyleRuleFontFace>(font_face_descriptor);
  CascadeLayered<const StyleRuleFontFace> layered_style_rule_font_face(
      style_rule_font_face,
      /*layer=*/nullptr);
  FontFace* font_face = FontFace::Create(
      &GetDocument(), layered_style_rule_font_face, false /* is_user_style */);
  CHECK(font_face);
  cache_->Add(style_rule_font_face, font_face);
}

void FontFaceCacheTest::AppendTestFaceForCapabilities(
    const CSSValue& stretch,
    const CSSValue& style,
    const CSSPrimitiveValue& start_weight,
    const CSSPrimitiveValue& end_weight) {
  CSSValueList* weight_list = CSSValueList::CreateSpaceSeparated();
  weight_list->Append(start_weight);
  weight_list->Append(end_weight);
  AppendTestFaceForCapabilities(stretch, style, *weight_list);
}

FontDescription FontFaceCacheTest::FontDescriptionForRequest(
    FontSelectionValue stretch,
    FontSelectionValue style,
    FontSelectionValue weight) {
  FontDescription description;
  description.SetFamily(FontFamily(
      kFontNameForTesting, FontFamily::InferredTypeFor(kFontNameForTesting)));
  description.SetStretch(stretch);
  description.SetStyle(style);
  description.SetWeight(weight);
  return description;
}

TEST_F(FontFaceCacheTest, Instantiate) {
  CSSIdentifierValue* stretch_value_expanded =
      CSSIdentifierValue::Create(CSSValueID::kUltraExpanded);
  CSSIdentifierValue* stretch_value_condensed =
      CSSIdentifierValue::Create(CSSValueID::kCondensed);
  CSSPrimitiveValue* weight_value = CSSNumericLiteralValue::Create(
      kBoldWeightValue, CSSPrimitiveValue::UnitType::kNumber);
  CSSIdentifierValue* style_value =
      CSSIdentifierValue::Create(CSSValueID::kItalic);

  AppendTestFaceForCapabilities(*stretch_value_expanded, *style_value,
                                *weight_value);
  AppendTestFaceForCapabilities(*stretch_value_condensed, *style_value,
                                *weight_value);
  ASSERT_EQ(cache_->GetNumSegmentedFacesForTesting(), 2ul);
}

TEST_F(FontFaceCacheTest, SimpleWidthMatch) {
  CSSIdentifierValue* stretch_value_expanded =
      CSSIdentifierValue::Create(CSSValueID::kUltraExpanded);
  CSSIdentifierValue* stretch_value_condensed =
      CSSIdentifierValue::Create(CSSValueID::kCondensed);
  CSSPrimitiveValue* weight_value = CSSNumericLiteralValue::Create(
      kNormalWeightValue, CSSPrimitiveValue::UnitType::kNumber);
  CSSIdentifierValue* style_value =
      CSSIdentifierValue::Create(CSSValueID::kNormal);
  AppendTestFaceForCapabilities(*stretch_value_expanded, *style_value,
                                *weight_value);
  AppendTestFaceForCapabilities(*stretch_value_condensed, *style_value,
                                *weight_value);
  ASSERT_EQ(cache_->GetNumSegmentedFacesForTesting(), 2ul);

  const FontDescription& description_condensed = FontDescriptionForRequest(
      kCondensedWidthValue, kNormalSlopeValue, kNormalWeightValue);
  CSSSegmentedFontFace* result =
      cache_->Get(description_condensed, kFontNameForTesting);
  ASSERT_TRUE(result);

  FontSelectionCapabilities result_capabilities =
      result->GetFontSelectionCapabilities();
  ASSERT_EQ(result_capabilities.width,
            FontSelectionRange({kCondensedWidthValue, kCondensedWidthValue}));
  ASSERT_EQ(result_capabilities.weight,
            FontSelectionRange({kNormalWeightValue, kNormalWeightValue}));
  ASSERT_EQ(result_capabilities.slope,
            FontSelectionRange({kNormalSlopeValue, kNormalSlopeValue}));
}

TEST_F(FontFaceCacheTest, SimpleWeightMatch) {
  CSSIdentifierValue* stretch_value =
      CSSIdentifierValue::Create(CSSValueID::kNormal);
  CSSIdentifierValue* style_value =
      CSSIdentifierValue::Create(CSSValueID::kNormal);
  CSSPrimitiveValue* weight_value_black =
      CSSNumericLiteralValue::Create(900, CSSPrimitiveValue::UnitType::kNumber);
  AppendTestFaceForCapabilities(*stretch_value, *style_value,
                                *weight_value_black);
  CSSPrimitiveValue* weight_value_thin =
      CSSNumericLiteralValue::Create(100, CSSPrimitiveValue::UnitType::kNumber);
  AppendTestFaceForCapabilities(*stretch_value, *style_value,
                                *weight_value_thin);
  ASSERT_EQ(cache_->GetNumSegmentedFacesForTesting(), 2ul);

  const FontDescription& description_bold = FontDescriptionForRequest(
      kNormalWidthValue, kNormalSlopeValue, kBoldWeightValue);
  CSSSegmentedFontFace* result =
      cache_->Get(description_bold, kFontNameForTesting);
  ASSERT_TRUE(result);
  FontSelectionCapabilities result_capabilities =
      result->GetFontSelectionCapabilities();
  ASSERT_EQ(result_capabilities.width,
            FontSelectionRange({kNormalWidthValue, kNormalWidthValue}));
  ASSERT_EQ(
      result_capabilities.weight,
      FontSelectionRange({FontSelectionValue(900), FontSelectionValue(900)}));
  ASSERT_EQ(result_capabilities.slope,
            FontSelectionRange({kNormalSlopeValue, kNormalSlopeValue}));
}

// For each capability, we can either not have it at all, have two of them, or
// have only one of them.
static HeapVector<Member<CSSValue>> AvailableCapabilitiesChoices(
    size_t choice,
    base::span<CSSValue*> available_values) {
  HeapVector<Member<CSSValue>> available_ones;
  switch (choice) {
    case 0:
      available_ones.push_back(available_values[0]);
      available_ones.push_back(available_values[1]);
      break;
    case 1:
      available_ones.push_back(available_values[0]);
      break;
    case 2:
      available_ones.push_back(available_values[1]);
      break;
  }
  return available_ones;
}

FontSelectionRange ExpectedRangeForChoice(
    FontSelectionValue request,
    size_t choice,
    const Vector<FontSelectionValue>& choices) {
  switch (choice) {
    case 0:
      // Both are available, the request can be matched.
      return FontSelectionRange(request, request);
    case 1:
      return FontSelectionRange(choices[0], choices[0]);
    case 2:
      return FontSelectionRange(choices[1], choices[1]);
    default:
      return FontSelectionRange(FontSelectionValue(0), FontSelectionValue(0));
  }
}

// Flaky; https://crbug.com/871812
TEST_F(FontFaceCacheTest, DISABLED_MatchCombinations) {
  CSSValue* widths[] = {CSSIdentifierValue::Create(CSSValueID::kCondensed),
                        CSSIdentifierValue::Create(CSSValueID::kExpanded)};
  CSSValue* slopes[] = {CSSIdentifierValue::Create(CSSValueID::kNormal),
                        CSSIdentifierValue::Create(CSSValueID::kItalic)};
  CSSValue* weights[] = {
      CSSNumericLiteralValue::Create(100, CSSPrimitiveValue::UnitType::kNumber),
      CSSNumericLiteralValue::Create(900,
                                     CSSPrimitiveValue::UnitType::kNumber)};

  Vector<FontSelectionValue> width_choices = {kCondensedWidthValue,
                                              kExpandedWidthValue};
  Vector<FontSelectionValue> slope_choices = {kNormalSlopeValue,
                                              kItalicSlopeValue};
  Vector<FontSelectionValue> weight_choices = {FontSelectionValue(100),
                                               FontSelectionValue(900)};

  Vector<FontDescription> test_descriptions;
  for (FontSelectionValue width_choice : width_choices) {
    for (FontSelectionValue slope_choice : slope_choices) {
      for (FontSelectionValue weight_choice : weight_choices) {
        test_descriptions.push_back(FontDescriptionForRequest(
            width_choice, slope_choice, weight_choice));
      }
    }
  }

  for (size_t width_choice : {0, 1, 2}) {
    for (size_t slope_choice : {0, 1, 2}) {
      for (size_t weight_choice : {0, 1, 2}) {
        ClearCache();
        for (CSSValue* width :
             AvailableCapabilitiesChoices(width_choice, widths)) {
          for (CSSValue* slope :
               AvailableCapabilitiesChoices(slope_choice, slopes)) {
            for (CSSValue* weight :
                 AvailableCapabilitiesChoices(weight_choice, weights)) {
              AppendTestFaceForCapabilities(*width, *slope, *weight);
            }
          }
        }
        for (FontDescription& test_description : test_descriptions) {
          CSSSegmentedFontFace* result =
              cache_->Get(test_description, kFontNameForTesting);
          ASSERT_TRUE(result);
          FontSelectionCapabilities result_capabilities =
              result->GetFontSelectionCapabilities();
          ASSERT_EQ(result_capabilities.width,
                    ExpectedRangeForChoice(test_description.Stretch(),
                                           width_choice, width_choices));
          ASSERT_EQ(result_capabilities.slope,
                    ExpectedRangeForChoice(test_description.Style(),
                                           slope_choice, slope_choices));
          ASSERT_EQ(result_capabilities.weight,
                    ExpectedRangeForChoice(test_description.Weight(),
                                           weight_choice, weight_choices));
        }
      }
    }
  }
}

TEST_F(FontFaceCacheTest, WidthRangeMatching) {
  CSSIdentifierValue* stretch_value =
      CSSIdentifierValue::Create(CSSValueID::kNormal);
  CSSIdentifierValue* style_value =
      CSSIdentifierValue::Create(CSSValueID::kNormal);
  CSSPrimitiveValue* weight_value_from =
      CSSNumericLiteralValue::Create(700, CSSPrimitiveValue::UnitType::kNumber);
  CSSPrimitiveValue* weight_value_to =
      CSSNumericLiteralValue::Create(800, CSSPrimitiveValue::UnitType::kNumber);
  CSSValueList* weight_list = CSSValueList::CreateSpaceSeparated();
  weight_list->Append(*weight_value_from);
  weight_list->Append(*weight_value_to);
  AppendTestFaceForCapabilities(*stretch_value, *style_value, *weight_list);

  CSSPrimitiveValue* second_weight_value_from =
      CSSNumericLiteralValue::Create(100, CSSPrimitiveValue::UnitType::kNumber);
  CSSPrimitiveValue* second_weight_value_to =
      CSSNumericLiteralValue::Create(200, CSSPrimitiveValue::UnitType::kNumber);
  CSSValueList* second_weight_list = CSSValueList::CreateSpaceSeparated();
  second_weight_list->Append(*second_weight_value_from);
  second_weight_list->Append(*second_weight_value_to);
  AppendTestFaceForCapabilities(*stretch_value, *style_value,
                                *second_weight_list);

  ASSERT_EQ(cache_->GetNumSegmentedFacesForTesting(), 2ul);

  const FontDescription& description_bold = FontDescriptionForRequest(
      kNormalWidthValue, kNormalSlopeValue, kBoldWeightValue);
  CSSSegmentedFontFace* result =
      cache_->Get(description_bold, kFontNameForTesting);
  ASSERT_TRUE(result);
  FontSelectionCapabilities result_capabilities =
      result->GetFontSelectionCapabilities();
  ASSERT_EQ(result_capabilities.width,
            FontSelectionRange({kNormalWidthValue, kNormalWidthValue}));
  ASSERT_EQ(
      result_capabilities.weight,
      FontSelectionRange({FontSelectionValue(700), FontSelectionValue(800)}));
  ASSERT_EQ(result_capabilities.slope,
            FontSelectionRange({kNormalSlopeValue, kNormalSlopeValue}));
}

TEST_F(FontFaceCacheTest, WidthRangeMatchingBetween400500) {
  // Two font faces equally far away from a requested font weight of 450.

  CSSIdentifierValue* stretch_value =
      CSSIdentifierValue::Create(CSSValueID::kNormal);
  CSSIdentifierValue* style_value =
      CSSIdentifierValue::Create(CSSValueID::kNormal);

  auto weight_values_lower = std::to_array<CSSPrimitiveValue*>({
      CSSNumericLiteralValue::Create(600, CSSPrimitiveValue::UnitType::kNumber),
      CSSNumericLiteralValue::Create(415, CSSPrimitiveValue::UnitType::kNumber),
      CSSNumericLiteralValue::Create(475, CSSPrimitiveValue::UnitType::kNumber),
  });

  auto weight_values_upper = std::to_array<CSSPrimitiveValue*>({
      CSSNumericLiteralValue::Create(610, CSSPrimitiveValue::UnitType::kNumber),
      CSSNumericLiteralValue::Create(425, CSSPrimitiveValue::UnitType::kNumber),
      CSSNumericLiteralValue::Create(485, CSSPrimitiveValue::UnitType::kNumber),
  });

  // From https://drafts.csswg.org/css-fonts-4/#font-style-matching: "If the
  // desired weight is inclusively between 400 and 500, weights greater than or
  // equal to the target weight are checked in ascending order until 500 is hit
  // and checked, followed by weights less than the target weight in descending
  // order, followed by weights greater than 500, until a match is found."

  // So, the heavy font should be matched last, after the thin font, and after
  // the font that is slightly bolder than 450.
  AppendTestFaceForCapabilities(*stretch_value, *style_value,
                                *(weight_values_lower[0]),
                                *(weight_values_upper[0]));

  ASSERT_EQ(cache_->GetNumSegmentedFacesForTesting(), 1ul);

  FontSelectionValue test_weight(450);

  const FontDescription& description_expanded = FontDescriptionForRequest(
      kNormalWidthValue, kNormalSlopeValue, test_weight);
  CSSSegmentedFontFace* result =
      cache_->Get(description_expanded, kFontNameForTesting);
  ASSERT_TRUE(result);
  ASSERT_EQ(result->GetFontSelectionCapabilities().weight.minimum,
            FontSelectionValue(600));

  AppendTestFaceForCapabilities(*stretch_value, *style_value,
                                *(weight_values_lower[1]),
                                *(weight_values_upper[1]));
  ASSERT_EQ(cache_->GetNumSegmentedFacesForTesting(), 2ul);

  result = cache_->Get(description_expanded, kFontNameForTesting);
  ASSERT_TRUE(result);
  ASSERT_EQ(result->GetFontSelectionCapabilities().weight.minimum,
            FontSelectionValue(415));

  AppendTestFaceForCapabilities(*stretch_value, *style_value,
                                *(weight_values_lower[2]),
                                *(weight_values_upper[2]));
  ASSERT_EQ(cache_->GetNumSegmentedFacesForTesting(), 3ul);

  result = cache_->Get(description_expanded, kFontNameForTesting);
  ASSERT_TRUE(result);
  ASSERT_EQ(result->GetFontSelectionCapabilities().weight.minimum,
            FontSelectionValue(475));
}

TEST_F(FontFaceCacheTest, StretchRangeMatching) {
  CSSPrimitiveValue* stretch_value_from = CSSNumericLiteralValue::Create(
      65, CSSPrimitiveValue::UnitType::kPercentage);
  CSSPrimitiveValue* stretch_value_to = CSSNumericLiteralValue::Create(
      70, CSSPrimitiveValue::UnitType::kPercentage);
  CSSIdentifierValue* style_value =
      CSSIdentifierValue::Create(CSSValueID::kNormal);
  CSSPrimitiveValue* weight_value =
      CSSNumericLiteralValue::Create(400, CSSPrimitiveValue::UnitType::kNumber);
  CSSValueList* stretch_list = CSSValueList::CreateSpaceSeparated();
  stretch_list->Append(*stretch_value_from);
  stretch_list->Append(*stretch_value_to);
  AppendTestFaceForCapabilities(*stretch_list, *style_value, *weight_value);

  const float kStretchFrom = 110;
  const float kStretchTo = 120;
  CSSPrimitiveValue* second_stretch_value_from = CSSNumericLiteralValue::Create(
      kStretchFrom, CSSPrimitiveValue::UnitType::kPercentage);
  CSSPrimitiveValue* second_stretch_value_to = CSSNumericLiteralValue::Create(
      kStretchTo, CSSPrimitiveValue::UnitType::kPercentage);
  CSSValueList* second_stretch_list = CSSValueList::CreateSpaceSeparated();
  second_stretch_list->Append(*second_stretch_value_from);
  second_stretch_list->Append(*second_stretch_value_to);
  AppendTestFaceForCapabilities(*second_stretch_list, *style_value,
                                *weight_value);

  ASSERT_EQ(cache_->GetNumSegmentedFacesForTesting(), 2ul);

  const FontDescription& description_expanded = FontDescriptionForRequest(
      FontSelectionValue(105), kNormalSlopeValue, kNormalWeightValue);
  CSSSegmentedFontFace* result =
      cache_->Get(description_expanded, kFontNameForTesting);
  ASSERT_TRUE(result);
  FontSelectionCapabilities result_capabilities =
      result->GetFontSelectionCapabilities();
  ASSERT_EQ(result_capabilities.width,
            FontSelectionRange({FontSelectionValue(kStretchFrom),
                                FontSelectionValue(kStretchTo)}));
  ASSERT_EQ(result_capabilities.weight,
            FontSelectionRange({kNormalWeightValue, kNormalWeightValue}));
  ASSERT_EQ(result_capabilities.slope,
            FontSelectionRange({kNormalSlopeValue, kNormalSlopeValue}));
}

TEST_F(FontFaceCacheTest, ObliqueRangeMatching) {
  CSSIdentifierValue* stretch_value =
      CSSIdentifierValue::Create(CSSValueID::kNormal);
  CSSPrimitiveValue* weight_value =
      CSSNumericLiteralValue::Create(400, CSSPrimitiveValue::UnitType::kNumber);

  CSSIdentifierValue* oblique_keyword_value =
      CSSIdentifierValue::Create(CSSValueID::kOblique);

  CSSValueList* oblique_range = CSSValueList::CreateCommaSeparated();
  CSSPrimitiveValue* oblique_from =
      CSSNumericLiteralValue::Create(30, CSSPrimitiveValue::UnitType::kNumber);
  CSSPrimitiveValue* oblique_to =
      CSSNumericLiteralValue::Create(35, CSSPrimitiveValue::UnitType::kNumber);
  oblique_range->Append(*oblique_from);
  oblique_range->Append(*oblique_to);
  auto* oblique_value = MakeGarbageCollected<cssvalue::CSSFontStyleRangeValue>(
      *oblique_keyword_value, *oblique_range);

  AppendTestFaceForCapabilities(*stretch_value, *oblique_value, *weight_value);

  CSSValueList* oblique_range_second = CSSValueList::CreateCommaSeparated();
  CSSPrimitiveValue* oblique_from_second =
      CSSNumericLiteralValue::Create(5, CSSPrimitiveValue::UnitType::kNumber);
  CSSPrimitiveValue* oblique_to_second =
      CSSNumericLiteralValue::Create(10, CSSPrimitiveValue::UnitType::kNumber);
  oblique_range_second->Append(*oblique_from_second);
  oblique_range_second->Append(*oblique_to_second);
  auto* oblique_value_second =
      MakeGarbageCollected<cssvalue::CSSFontStyleRangeValue>(
          *oblique_keyword_value, *oblique_range_second);

  AppendTestFaceForCapabilities(*stretch_value, *oblique_value_second,
                                *weight_value);

  ASSERT_EQ(cache_->GetNumSegmentedFacesForTesting(), 2ul);

  const FontDescription& description_italic = FontDescriptionForRequest(
      kNormalWidthValue, kItalicSlopeValue, kNormalWeightValue);
  CSSSegmentedFontFace* result =
      cache_->Get(description_italic, kFontNameForTesting);
  ASSERT_TRUE(result);
  FontSelectionCapabilities result_capabilities =
      result->GetFontSelectionCapabilities();
  ASSERT_EQ(result_capabilities.width,
            FontSelectionRange({kNormalWidthValue, kNormalWidthValue}));
  ASSERT_EQ(result_capabilities.weight,
            FontSelectionRange({kNormalWeightValue, kNormalWeightValue}));
  ASSERT_EQ(
      result_capabilities.slope,
      FontSelectionRange({FontSelectionValue(30), FontSelectionValue(35)}));
}

TEST_F(FontFaceCacheTest, CaseInsensitiveFamilySurrogateCollision) {
  auto add_family = [&](const AtomicString& family) {
    CSSFontFamilyValue* family_name = CSSFontFamilyValue::Create(family);
    auto* src = CSSFontFaceSrcValue::CreateLocal(kFontNameForTesting);
    CSSValueList* src_value_list = CSSValueList::CreateCommaSeparated();
    src_value_list->Append(*src);
    CSSPropertyValue properties[] = {
        CSSPropertyValue(CSSPropertyName(CSSPropertyID::kFontFamily),
                         *family_name),
        CSSPropertyValue(CSSPropertyName(CSSPropertyID::kSrc),
                         *src_value_list)};
    auto* descriptor =
        MakeGarbageCollected<MutableCSSPropertyValueSet>(properties);
    auto* rule = MakeGarbageCollected<StyleRuleFontFace>(descriptor);
    CascadeLayered<const StyleRuleFontFace> layered_rule(rule,
                                                         /*layer=*/nullptr);
    FontFace* face =
        FontFace::Create(&GetDocument(), layered_rule, /*is_user_style=*/false);
    ASSERT_NE(face, nullptr);
    cache_->Add(rule, face);
  };

  auto lookup_family = [&](const AtomicString& family) {
    FontDescription description;
    description.SetFamily(FontFamily(family, FontFamily::Type::kFamilyName));
    return cache_->Get(description, family);
  };

  constexpr UChar kFamilyA[] = {0xD801, 0xD801, 0xDC01, 0xD801,
                                0xDC01, 0xDC02, 0xEFE1, 0xE001};
  constexpr UChar kFamilyB[] = {0xD801, 0xDC01, 0xD801, 0xDC01,
                                0xD801, 0xDC02, 0xE223, 0xE001};
  const AtomicString family_a{base::span(kFamilyA)};
  const AtomicString family_b{base::span(kFamilyB)};
  ASSERT_EQ(DeprecatedCaseFoldingHash::GetHash(family_a.Impl()),
            DeprecatedCaseFoldingHash::GetHash(family_b.Impl()));

  add_family(family_a);
  add_family(family_b);

  CSSSegmentedFontFace* seg_a = lookup_family(family_a);
  CSSSegmentedFontFace* seg_b = lookup_family(family_b);
  ASSERT_NE(seg_a, nullptr);
  ASSERT_NE(seg_b, nullptr);
  EXPECT_NE(seg_a, seg_b);

  // Valid 16-bit case-folded family names containing supplementary characters
  // still resolve to the same entry.
  constexpr UChar kSigmaUpper[] = {0x03A3, 0xD801, 0xDC29};
  constexpr UChar kSigmaLower[] = {0x03C3, 0xD801, 0xDC29};
  const AtomicString sigma_upper{base::span(kSigmaUpper)};
  const AtomicString sigma_lower{base::span(kSigmaLower)};
  add_family(sigma_upper);
  CSSSegmentedFontFace* seg_upper = lookup_family(sigma_upper);
  CSSSegmentedFontFace* seg_lower = lookup_family(sigma_lower);
  ASSERT_NE(seg_upper, nullptr);
  EXPECT_EQ(seg_upper, seg_lower);
}

namespace {

class FontCacheNotificationTestClient : public EmptyLocalFrameClient {
 public:
  void DidObserveSubresourceLoad(
      const SubresourceLoadMetrics& subresource_load_metrics) override {
    last_subresource_load_metrics_ = subresource_load_metrics;
    did_observe_count_++;
  }

  const std::optional<SubresourceLoadMetrics>& LastSubresourceLoadMetrics()
      const {
    return last_subresource_load_metrics_;
  }
  size_t DidObserveCount() const { return did_observe_count_; }

 private:
  std::optional<SubresourceLoadMetrics> last_subresource_load_metrics_;
  size_t did_observe_count_ = 0;
};

class FakeLocalFontFaceSource : public CSSFontFaceSource {
 public:
  explicit FakeLocalFontFaceSource(
      const AtomicString& font_name = AtomicString("TestLocalFont"))
      : font_name_(font_name) {}

  bool IsLocalFont() const override { return true; }
  const AtomicString& GetLocalFontName() const override { return font_name_; }
  bool IsLocalNonBlocking() const override { return true; }
  bool IsLocalFontAvailable(const FontDescription&) const override {
    return is_available_;
  }
  void SetAvailable(bool available) { is_available_ = available; }

  const SimpleFontData* CreateFontData(
      const FontDescription&,
      const FontSelectionCapabilities&) override {
    return nullptr;
  }

 private:
  AtomicString font_name_;
  bool is_available_ = true;
};

class FakeRemoteFontFaceSource : public CSSFontFaceSource {
 public:
  bool IsLocalFont() const override { return false; }
  bool IsLocalNonBlocking() const override { return true; }
  bool IsLocalFontAvailable(const FontDescription&) const override {
    return true;
  }

  const SimpleFontData* CreateFontData(
      const FontDescription&,
      const FontSelectionCapabilities&) override {
    return nullptr;
  }
};

class CSSFontFaceFontCacheNotificationTest : public PageTestBase {
 protected:
  void SetUp() override {
    client_ = MakeGarbageCollected<FontCacheNotificationTestClient>();
    PageTestBase::SetupPageWithClients(nullptr, client_);
    cache_ = MakeGarbageCollected<FontFaceCache>();
  }

  FontFace* CreateTestFontFace(bool add_to_cache = true) {
    CSSFontFamilyValue* family_name =
        CSSFontFamilyValue::Create(AtomicString("TestFamily"));
    CSSValueList* src_value_list = CSSValueList::CreateCommaSeparated();
    CSSPropertyValue properties[] = {
        CSSPropertyValue(CSSPropertyName(CSSPropertyID::kFontFamily),
                         *family_name),
        CSSPropertyValue(CSSPropertyName(CSSPropertyID::kSrc),
                         *src_value_list)};
    auto* font_face_descriptor =
        MakeGarbageCollected<MutableCSSPropertyValueSet>(properties);
    auto* style_rule_font_face =
        MakeGarbageCollected<StyleRuleFontFace>(font_face_descriptor);
    CascadeLayered<const StyleRuleFontFace> layered_style_rule_font_face(
        style_rule_font_face, nullptr);
    FontFace* font_face =
        FontFace::Create(&GetDocument(), layered_style_rule_font_face,
                         false /* is_user_style */);
    CHECK(font_face);
    if (add_to_cache) {
      cache_->Add(style_rule_font_face, font_face);
    }
    return font_face;
  }

  uint32_t GetLocalFontCacheLoadCount() const {
    return GetDocument()
        .Fetcher()
        ->GetSubresourceLoadMetricsForTesting()
        .number_of_subresource_loads_from_local_font_cache;
  }

  Persistent<FontCacheNotificationTestClient> client_;
  Persistent<FontFaceCache> cache_;
};

}  // namespace

TEST_F(CSSFontFaceFontCacheNotificationTest,
       LocalFontUpdatesSubresourceMetrics) {
  FontFace* font_face = CreateTestFontFace();
  CSSFontFace* css_font_face = font_face->CssFontFace();

  auto* local_source = MakeGarbageCollected<FakeLocalFontFaceSource>();
  css_font_face->AddSource(local_source);

  FontDescription font_description;
  css_font_face->Load(font_description);

  EXPECT_EQ(GetLocalFontCacheLoadCount(), 1u);
  EXPECT_EQ(client_->LastSubresourceLoadMetrics(),
            SubresourceLoadMetrics{
                .number_of_subresource_loads_from_local_font_cache = 1u});
  EXPECT_EQ(client_->DidObserveCount(), 1u);
  EXPECT_EQ(font_face->LoadStatus(), FontFace::kLoaded);

  // Subsequent attempts to load when already loaded do not trigger extra
  // notifications.
  EXPECT_TRUE(css_font_face->MaybeLoadFont(font_description, "TestFamily"));
  EXPECT_EQ(GetLocalFontCacheLoadCount(), 1u);
  EXPECT_EQ(client_->DidObserveCount(), 1u);
}

TEST_F(CSSFontFaceFontCacheNotificationTest,
       DeduplicatesSameLocalFontNameAcrossFontFaces) {
  FontFace* font_face1 = CreateTestFontFace();
  font_face1->CssFontFace()->AddSource(
      MakeGarbageCollected<FakeLocalFontFaceSource>(
          AtomicString("Google Sans")));

  FontFace* font_face2 = CreateTestFontFace();
  font_face2->CssFontFace()->AddSource(
      MakeGarbageCollected<FakeLocalFontFaceSource>(
          AtomicString("Google Sans")));

  FontFace* font_face3 = CreateTestFontFace();
  font_face3->CssFontFace()->AddSource(
      MakeGarbageCollected<FakeLocalFontFaceSource>(AtomicString("Roboto")));

  FontDescription font_description;
  font_face1->CssFontFace()->Load(font_description);
  EXPECT_EQ(GetLocalFontCacheLoadCount(), 1u);
  EXPECT_EQ(client_->DidObserveCount(), 1u);

  // Loading another @font-face rule with the same local font name ("Google
  // Sans") should be deduplicated within the document.
  font_face2->CssFontFace()->Load(font_description);
  EXPECT_EQ(GetLocalFontCacheLoadCount(), 1u);
  EXPECT_EQ(client_->DidObserveCount(), 1u);

  // Loading a distinct local font name ("Roboto") increments the count to 2.
  font_face3->CssFontFace()->Load(font_description);
  EXPECT_EQ(GetLocalFontCacheLoadCount(), 2u);
  EXPECT_EQ(client_->DidObserveCount(), 2u);
}

TEST_F(CSSFontFaceFontCacheNotificationTest,
       UnattachedFontFaceUpdatesMetricsWhenLoaded) {
  // Simulate JS FontFace API (`new FontFace(...); font.load()`) before adding
  // to document.fonts (`segmented_font_faces_` is empty).
  FontFace* font_face = CreateTestFontFace(/*add_to_cache=*/false);
  CSSFontFace* css_font_face = font_face->CssFontFace();

  auto* local_source = MakeGarbageCollected<FakeLocalFontFaceSource>(
      AtomicString("UnattachedLocalFont"));
  css_font_face->AddSource(local_source);

  FontDescription font_description;
  css_font_face->Load(font_description);

  EXPECT_EQ(font_face->LoadStatus(), FontFace::kLoaded);
  EXPECT_EQ(GetLocalFontCacheLoadCount(), 1u);
  EXPECT_EQ(client_->DidObserveCount(), 1u);
}

TEST_F(CSSFontFaceFontCacheNotificationTest,
       RemoteFontDoesNotUpdateLocalFontCacheMetrics) {
  FontFace* font_face = CreateTestFontFace();
  CSSFontFace* css_font_face = font_face->CssFontFace();

  auto* remote_source = MakeGarbageCollected<FakeRemoteFontFaceSource>();
  css_font_face->AddSource(remote_source);

  FontDescription font_description;
  css_font_face->Load(font_description);

  EXPECT_EQ(GetLocalFontCacheLoadCount(), 0u);
  EXPECT_EQ(client_->DidObserveCount(), 0u);
}

TEST_F(CSSFontFaceFontCacheNotificationTest,
       UnavailableLocalFontFallsBackToRemote) {
  FontFace* font_face = CreateTestFontFace();
  CSSFontFace* css_font_face = font_face->CssFontFace();

  auto* local_source = MakeGarbageCollected<FakeLocalFontFaceSource>();
  local_source->SetAvailable(false);
  auto* remote_source = MakeGarbageCollected<FakeRemoteFontFaceSource>();

  css_font_face->AddSource(local_source);
  css_font_face->AddSource(remote_source);

  FontDescription font_description;
  css_font_face->Load(font_description);

  // Local font was unavailable, fell back to remote font; no font cache
  // metric should be recorded.
  EXPECT_EQ(GetLocalFontCacheLoadCount(), 0u);
  EXPECT_EQ(client_->DidObserveCount(), 0u);
}

TEST_F(CSSFontFaceFontCacheNotificationTest,
       UnavailableLocalFontFallsBackToAvailableLocalFont) {
  FontFace* font_face = CreateTestFontFace();
  CSSFontFace* css_font_face = font_face->CssFontFace();

  auto* unavailable_local_source =
      MakeGarbageCollected<FakeLocalFontFaceSource>(
          AtomicString("UnavailableFont"));
  unavailable_local_source->SetAvailable(false);
  auto* available_local_source = MakeGarbageCollected<FakeLocalFontFaceSource>(
      AtomicString("AvailableFallbackFont"));
  available_local_source->SetAvailable(true);

  css_font_face->AddSource(unavailable_local_source);
  css_font_face->AddSource(available_local_source);

  FontDescription font_description;
  css_font_face->Load(font_description);

  EXPECT_EQ(GetLocalFontCacheLoadCount(), 1u);
  EXPECT_EQ(client_->DidObserveCount(), 1u);
  EXPECT_EQ(font_face->LoadStatus(), FontFace::kLoaded);
}

TEST_F(CSSFontFaceFontCacheNotificationTest,
       UnavailableLocalFontErrorDoesNotUpdateMetrics) {
  FontFace* font_face = CreateTestFontFace();
  CSSFontFace* css_font_face = font_face->CssFontFace();

  auto* unavailable_local_source =
      MakeGarbageCollected<FakeLocalFontFaceSource>();
  unavailable_local_source->SetAvailable(false);
  css_font_face->AddSource(unavailable_local_source);

  FontDescription font_description;
  css_font_face->Load(font_description);

  EXPECT_EQ(font_face->LoadStatus(), FontFace::kError);
  EXPECT_EQ(GetLocalFontCacheLoadCount(), 0u);
  EXPECT_EQ(client_->DidObserveCount(), 0u);
}

// Verifies that updating a FontFace's family or weight (including renaming into
// an existing family or using an empty family name) removes the old stored
// entry and invalidates FontSelectionQueryCache for the previous family.
TEST_F(FontFaceCacheTest, RemoveFontFaceAfterFamilyAndWeightUpdate) {
  FontFaceSetDocument* font_face_set = FontFaceSetDocument::From(GetDocument());
  FontFaceCache* cache =
      GetDocument().GetStyleEngine().GetFontSelector()->GetFontFaceCache();
  ASSERT_TRUE(cache);

  const AtomicString family_a("FamilyA");
  const AtomicString family_b("FamilyB");
  const AtomicString family_c("FamilyC");

  auto* source =
      MakeGarbageCollected<V8UnionArrayBufferOrArrayBufferViewOrString>(
          String("local(Arial)"));
  auto* descriptors = FontFaceDescriptors::Create();
  FontFace* face_a = FontFace::Create(GetDocument().GetExecutionContext(),
                                      family_a, source, descriptors);
  FontFace* face_b = FontFace::Create(GetDocument().GetExecutionContext(),
                                      family_b, source, descriptors);
  FontFace* face_empty = FontFace::Create(GetDocument().GetExecutionContext(),
                                          g_empty_atom, source, descriptors);

  font_face_set->addForBinding(nullptr, face_a, ASSERT_NO_EXCEPTION);
  font_face_set->addForBinding(nullptr, face_b, ASSERT_NO_EXCEPTION);
  font_face_set->addForBinding(nullptr, face_empty, ASSERT_NO_EXCEPTION);

  auto make_desc = [&](const AtomicString& family) {
    FontDescription desc = FontDescriptionForRequest(
        kNormalWidthValue, kNormalSlopeValue, kNormalWeightValue);
    desc.SetFamily(FontFamily(family, FontFamily::Type::kFamilyName));
    return desc;
  };
  const FontDescription desc_a = make_desc(family_a);
  const FontDescription desc_b = make_desc(family_b);
  const FontDescription desc_c = make_desc(family_c);
  const FontDescription desc_empty = make_desc(g_empty_atom);

  // Populate FontSelectionQueryCache for all families, including empty "".
  ASSERT_NE(cache->Get(desc_a, family_a), nullptr);
  ASSERT_NE(cache->Get(desc_b, family_b), nullptr);
  ASSERT_NE(cache->Get(desc_empty, g_empty_atom), nullptr);

  // Renaming face_a into an already-existing family ("FamilyB") must remove it
  // from "FamilyA" and invalidate "FamilyA"'s cached query entry.
  face_a->setFamily(GetDocument().GetExecutionContext(), family_b,
                    ASSERT_NO_EXCEPTION);
  EXPECT_EQ(cache->Get(desc_a, family_a), nullptr);
  ASSERT_NE(cache->Get(desc_b, family_b), nullptr);

  // Renaming face_b to a brand-new family ("FamilyC") and updating weight must
  // keep "FamilyB" (via face_a) and expose "FamilyC".
  face_b->setFamily(GetDocument().GetExecutionContext(), family_c,
                    ASSERT_NO_EXCEPTION);
  face_b->setWeight(GetDocument().GetExecutionContext(), String("700"),
                    ASSERT_NO_EXCEPTION);
  ASSERT_NE(cache->Get(desc_b, family_b), nullptr);
  ASSERT_NE(cache->Get(desc_c, family_c), nullptr);

  // Deleting all faces (including the empty-string family) must leave the cache
  // and query entries completely empty.
  EXPECT_TRUE(
      font_face_set->deleteForBinding(nullptr, face_a, ASSERT_NO_EXCEPTION));
  EXPECT_TRUE(
      font_face_set->deleteForBinding(nullptr, face_b, ASSERT_NO_EXCEPTION));
  EXPECT_TRUE(font_face_set->deleteForBinding(nullptr, face_empty,
                                              ASSERT_NO_EXCEPTION));
  EXPECT_FALSE(
      font_face_set->deleteForBinding(nullptr, face_a, ASSERT_NO_EXCEPTION));
  EXPECT_EQ(cache->GetNumSegmentedFacesForTesting(), 0u);
  EXPECT_EQ(cache->Get(desc_b, family_b), nullptr);
  EXPECT_EQ(cache->Get(desc_c, family_c), nullptr);
  EXPECT_EQ(cache->Get(desc_empty, g_empty_atom), nullptr);
}

// Verifies basic add, lookup, and removal on the legacy path when the
// FontFaceCacheStoredKeys kill switch is disabled.
TEST_F(FontFaceCacheTest, AddAndRemoveWithStoredKeysDisabled) {
  ScopedFontFaceCacheStoredKeysForTest disable_stored_keys(false);

  FontFaceSetDocument* font_face_set = FontFaceSetDocument::From(GetDocument());
  FontFaceCache* cache =
      GetDocument().GetStyleEngine().GetFontSelector()->GetFontFaceCache();
  ASSERT_TRUE(cache);

  const AtomicString legacy_family("LegacyFamily");

  auto* source =
      MakeGarbageCollected<V8UnionArrayBufferOrArrayBufferViewOrString>(
          String("local(Arial)"));
  auto* descriptors = FontFaceDescriptors::Create();
  FontFace* face = FontFace::Create(GetDocument().GetExecutionContext(),
                                    legacy_family, source, descriptors);

  font_face_set->addForBinding(nullptr, face, ASSERT_NO_EXCEPTION);
  FontDescription desc = FontDescriptionForRequest(
      kNormalWidthValue, kNormalSlopeValue, kNormalWeightValue);
  desc.SetFamily(FontFamily(legacy_family, FontFamily::Type::kFamilyName));
  ASSERT_NE(cache->Get(desc, legacy_family), nullptr);

  EXPECT_TRUE(
      font_face_set->deleteForBinding(nullptr, face, ASSERT_NO_EXCEPTION));
  EXPECT_EQ(cache->GetNumSegmentedFacesForTesting(), 0u);
  EXPECT_EQ(cache->Get(desc, legacy_family), nullptr);
}

namespace {

// URLLoader that intercepts requests matching `intercept_scheme` to invoke a
// test callback and fail synchronously.
class SyncFailingSchemeURLLoader final : public URLLoader {
 public:
  SyncFailingSchemeURLLoader(std::string intercept_scheme,
                             base::RepeatingClosure on_intercept)
      : intercept_scheme_(std::move(intercept_scheme)),
        on_intercept_(std::move(on_intercept)) {}

  void LoadAsynchronously(std::unique_ptr<network::ResourceRequest> request,
                          scoped_refptr<const SecurityOrigin> top_frame_origin,
                          bool no_mime_sniffing,
                          std::unique_ptr<ResourceLoadInfoNotifierWrapper>
                              resource_load_info_notifier_wrapper,
                          CodeCacheHost* code_cache_host,
                          bool should_fetch_code_cache,
                          URLLoaderClient* client) override {
    if (request->url.SchemeIs(intercept_scheme_)) {
      if (on_intercept_) {
        on_intercept_.Run();
      }
      client->DidFail(
          WebURLError(ResourceError::CancelledError(KURL(request->url))),
          base::TimeTicks::Now(), 0, 0, 0);
    }
  }

  void Freeze(LoaderFreezeMode mode) override {}

  void DidChangePriority(WebURLRequest::Priority new_priority,
                         int intra_priority_value) override {}

  scoped_refptr<base::SingleThreadTaskRunner> GetTaskRunnerForBodyLoader()
      override {
    return base::MakeRefCounted<scheduler::FakeTaskRunner>();
  }

 private:
  std::string intercept_scheme_;
  base::RepeatingClosure on_intercept_;
};

class ReentrantFontLoadFrameClient final : public EmptyLocalFrameClient {
 public:
  void SetOnFontLoad(base::RepeatingClosure callback) {
    on_font_load_ = std::move(callback);
  }

  std::unique_ptr<URLLoader> CreateURLLoaderForTesting() override {
    return std::make_unique<SyncFailingSchemeURLLoader>("foo", on_font_load_);
  }

 private:
  base::RepeatingClosure on_font_load_;
};

class FontFaceCacheReentrantMutationTest : public PageTestBase {
 protected:
  void SetUp() override {
    client_ = MakeGarbageCollected<ReentrantFontLoadFrameClient>();
    PageTestBase::SetupPageWithClients(nullptr, client_);
    GetDocument().GetSettings()->GetGenericFontFamilySettings().Update(
        GenericFontFamily::kStandard, AtomicString("TestStandardFont"));
    GetDocument().GetStyleEngine().UpdateGenericFontFamilySettings();
    UpdateAllLifecyclePhasesForTest();
  }

  FontFace* CreateJsFontFace(const char* family,
                             const char* src,
                             const char* weight = nullptr,
                             const char* unicode_range = nullptr) {
    auto* source =
        MakeGarbageCollected<V8UnionArrayBufferOrArrayBufferViewOrString>(
            String(src));
    auto* descriptors = FontFaceDescriptors::Create();
    if (weight) {
      descriptors->setWeight(weight);
    }
    if (unicode_range) {
      descriptors->setUnicodeRange(unicode_range);
    }
    return FontFace::Create(GetDocument().GetExecutionContext(),
                            AtomicString(family), source, descriptors);
  }

  StyleRuleFontFace* CreateStyleRuleFontFace(const char* family,
                                             const char* weight_css) {
    auto* properties =
        MakeGarbageCollected<MutableCSSPropertyValueSet>(kHTMLStandardMode);
    properties->SetProperty(CSSPropertyID::kFontFamily,
                            *CSSFontFamilyValue::Create(AtomicString(family)));
    auto* src_list = CSSValueList::CreateCommaSeparated();
    src_list->Append(*CSSFontFaceSrcValue::CreateLocal(AtomicString("x")));
    properties->SetProperty(CSSPropertyID::kSrc, *src_list);
    const CSSValue* parsed_weight = CSSParser::ParseFontFaceDescriptor(
        CSSPropertyID::kFontWeight, String(weight_css),
        StrictCSSParserContext(SecureContextMode::kSecureContext));
    CHECK(parsed_weight);
    properties->SetProperty(CSSPropertyID::kFontWeight, *parsed_weight);
    return MakeGarbageCollected<StyleRuleFontFace>(properties);
  }

  Persistent<ReentrantFontLoadFrameClient> client_;
};

}  // namespace

using FontFaceCacheReentrantMutationDeathTest =
    FontFaceCacheReentrantMutationTest;

// Regression test for https://crbug.com/591913150: verifies that removing or
// clearing FontFaces uses stored keys without re-evaluating descriptors or
// starting deferred font loads.
TEST_F(FontFaceCacheReentrantMutationTest, RemovalSkipsDescriptorEvaluation) {
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ASSERT_TRUE(script_state);
  ScriptState::Scope scope(script_state);
  FontFaceSet* fonts = FontFaceSetDocument::From(GetDocument());
  FontFaceCache* cache =
      GetDocument().GetStyleEngine().GetFontSelector()->GetFontFaceCache();

  base::ScopedClosureRunner clear_callback(base::BindLambdaForTesting(
      [&]() { client_->SetOnFontLoad(base::RepeatingClosure()); }));

  auto lookup_family = [&](FontFaceCache* target_cache, const char* family) {
    AtomicString family_atom(family);
    FontDescription desc;
    desc.SetFamily(FontFamily(family_atom, FontFamily::Type::kFamilyName));
    return target_cache->Get(desc, family_atom);
  };

  int intercept_count = 0;
  client_->SetOnFontLoad(
      base::BindLambdaForTesting([&]() { intercept_count++; }));

  FontFace* target_delete =
      CreateJsFontFace("target_delete", "local(x)", "calc(400 * sign(1ch))");
  FontFace* target_clear =
      CreateJsFontFace("target_clear", "local(x)", "calc(400 * sign(1ch))");
  fonts->addForBinding(script_state, target_delete, ASSERT_NO_EXCEPTION);
  fonts->addForBinding(script_state, target_clear, ASSERT_NO_EXCEPTION);

  StyleRuleFontFace* rule1 =
      CreateStyleRuleFontFace("css_target_1", "calc(400 * sign(1ch))");
  FontFace* css_face1 = FontFace::Create(
      &GetDocument(), CascadeLayered<const StyleRuleFontFace>(rule1, nullptr),
      /*is_user_style=*/false);
  ASSERT_TRUE(css_face1);
  cache->Add(rule1, css_face1);

  StyleRuleFontFace* rule2 =
      CreateStyleRuleFontFace("css_target_2", "calc(400 * sign(1ch))");
  FontFace* css_face2 = FontFace::Create(
      &GetDocument(), CascadeLayered<const StyleRuleFontFace>(rule2, nullptr),
      /*is_user_style=*/false);
  ASSERT_TRUE(css_face2);
  cache->Add(rule2, css_face2);

  FontFace* trigger_remove =
      CreateJsFontFace("TestStandardFont", "url(foo:remove)", nullptr, "U+30");
  fonts->addForBinding(script_state, trigger_remove, ASSERT_NO_EXCEPTION);

  EXPECT_TRUE(fonts->deleteForBinding(script_state, target_delete,
                                      ASSERT_NO_EXCEPTION));
  EXPECT_EQ(lookup_family(cache, "target_delete"), nullptr);
  cache->Remove(rule1);
  EXPECT_EQ(cache->Get(rule1), nullptr);
  EXPECT_EQ(lookup_family(cache, "css_target_1"), nullptr);
  EXPECT_TRUE(cache->ClearCSSConnected());
  EXPECT_EQ(cache->Get(rule2), nullptr);
  EXPECT_EQ(lookup_family(cache, "css_target_2"), nullptr);
  fonts->clearForBinding(script_state, ASSERT_NO_EXCEPTION);
  EXPECT_EQ(lookup_family(cache, "target_clear"), nullptr);
  EXPECT_EQ(intercept_count, 0);
}

// Verifies that re-entrant mutations to FontFaceCache or FontFaceSet during
// descriptor evaluation in AddFontFace() / addForBinding() hit a CHECK failure.
TEST_F(FontFaceCacheReentrantMutationDeathTest,
       ReentrantMutationDuringAddCrashes) {
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ASSERT_TRUE(script_state);
  ScriptState::Scope scope(script_state);
  FontFaceSet* fonts = FontFaceSetDocument::From(GetDocument());
  FontFaceCache* cache =
      GetDocument().GetStyleEngine().GetFontSelector()->GetFontFaceCache();

  base::ScopedClosureRunner clear_callback(base::BindLambdaForTesting(
      [&]() { client_->SetOnFontLoad(base::RepeatingClosure()); }));

  FontFace* trigger_add =
      CreateJsFontFace("TestStandardFont", "url(foo:add)", nullptr, "U+30");
  fonts->addForBinding(script_state, trigger_add, ASSERT_NO_EXCEPTION);

  FontFace* target_add =
      CreateJsFontFace("target_add", "local(x)", "calc(400 * sign(1ch))");

  client_->SetOnFontLoad(base::BindLambdaForTesting([&]() {
    cache->AddFontFace(CreateJsFontFace("reentrant", "local(x)"),
                       /*css_connected=*/false);
  }));
  EXPECT_CHECK_DEATH_WITH(
      cache->AddFontFace(target_add, /*css_connected=*/false),
      "mutation_forbidden_count_");

  client_->SetOnFontLoad(
      base::BindLambdaForTesting([&]() { cache->ClearAll(); }));
  EXPECT_CHECK_DEATH_WITH(
      cache->AddFontFace(target_add, /*css_connected=*/false),
      "mutation_forbidden_count_");

  client_->SetOnFontLoad(base::BindLambdaForTesting([&]() {
    fonts->addForBinding(script_state,
                         CreateJsFontFace("reentrant", "local(x)"),
                         ASSERT_NO_EXCEPTION);
  }));
  EXPECT_CHECK_DEATH_WITH(
      fonts->addForBinding(script_state, target_add, ASSERT_NO_EXCEPTION),
      "mutation_forbidden_count_");
}

// Verifies that re-entrant mutations to FontFaceSet during
// AddFontFacesToFontFaceCache() hit a CHECK failure.
TEST_F(FontFaceCacheReentrantMutationDeathTest,
       ReentrantSetMutationDuringRebuildCrashes) {
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ASSERT_TRUE(script_state);
  ScriptState::Scope scope(script_state);
  FontFaceSet* fonts = FontFaceSetDocument::From(GetDocument());

  base::ScopedClosureRunner clear_callback(base::BindLambdaForTesting(
      [&]() { client_->SetOnFontLoad(base::RepeatingClosure()); }));

  FontFace* target_add =
      CreateJsFontFace("target_add", "local(x)", "calc(400 * sign(1ch))");
  FontFace* pending_to_delete =
      CreateJsFontFace("pending_to_delete", "local(x)");
  fonts->addForBinding(script_state, target_add, ASSERT_NO_EXCEPTION);
  fonts->addForBinding(script_state, pending_to_delete, ASSERT_NO_EXCEPTION);

  FontFace* trigger_rebuild =
      CreateJsFontFace("TestStandardFont", "url(foo:rebuild)", nullptr, "U+30");
  fonts->addForBinding(script_state, trigger_rebuild, ASSERT_NO_EXCEPTION);

  client_->SetOnFontLoad(base::BindLambdaForTesting([&]() {
    fonts->deleteForBinding(script_state, pending_to_delete,
                            ASSERT_NO_EXCEPTION);
  }));

  auto* rebuilt_cache = MakeGarbageCollected<FontFaceCache>();
  EXPECT_CHECK_DEATH_WITH(fonts->AddFontFacesToFontFaceCache(rebuilt_cache),
                          "mutation_forbidden_count_");
}

// Verifies that FontFaceList allows nested read-only iteration while forbidding
// re-entrant Insert() or Erase() calls until the outermost iteration finishes.
TEST_F(FontFaceCacheReentrantMutationDeathTest,
       FontFaceListForbidsMutationDuringIteration) {
  auto* list = MakeGarbageCollected<FontFaceList>();
  FontFace* face1 = CreateJsFontFace("face1", "local(x)");
  FontFace* face2 = CreateJsFontFace("face2", "local(x)");
  list->Insert(face1, /*css_connected=*/false);

  // Nested read-only iterations are allowed and keep the guard active.
  bool did_run_nested = false;
  list->ForEach([&](const Member<FontFace>&) {
    list->ForEachReverse(
        [&](const Member<FontFace>&) { did_run_nested = true; });
  });
  EXPECT_TRUE(did_run_nested);

  EXPECT_CHECK_DEATH_WITH(list->ForEach([&](const Member<FontFace>&) {
    list->Insert(face2, /*css_connected=*/false);
  }),
                          "iteration_count_");

  EXPECT_CHECK_DEATH_WITH(list->ForEachReverse([&](const Member<FontFace>&) {
    list->Erase(face1);
  }),
                          "iteration_count_");

  EXPECT_CHECK_DEATH_WITH(list->ForEach([&](const Member<FontFace>&) {
    list->ForEachUntilTrue([](const Member<FontFace>&) { return true; });
    list->Erase(face1);
  }),
                          "iteration_count_");

  // Once iteration finishes, Insert() and Erase() succeed.
  list->Insert(face2, /*css_connected=*/false);
  EXPECT_TRUE(list->Erase(face1));
  EXPECT_TRUE(list->Erase(face2));
}

namespace {

// CSSFontFaceSource whose hooks run test callbacks to simulate re-entrant
// mutations to CSSFontFace::sources_.
class CallbackFontFaceSource final : public CSSFontFaceSource {
 public:
  void SetOnCreateFontData(base::RepeatingClosure callback) {
    on_create_font_data_ = std::move(callback);
  }
  void SetOnSetDisplay(base::RepeatingClosure callback) {
    on_set_display_ = std::move(callback);
  }
  void SetOnUpdatePeriod(base::RepeatingClosure callback) {
    on_update_period_ = std::move(callback);
  }

  bool IsLocalNonBlocking() const override { return true; }

  void SetDisplay(FontDisplay) override {
    if (on_set_display_) {
      on_set_display_.Run();
    }
  }

  bool UpdatePeriod() override {
    if (on_update_period_) {
      on_update_period_.Run();
    }
    return false;
  }

 private:
  const SimpleFontData* CreateFontData(
      const FontDescription&,
      const FontSelectionCapabilities&) override {
    if (on_create_font_data_) {
      on_create_font_data_.Run();
    }
    return nullptr;
  }

  base::RepeatingClosure on_create_font_data_;
  base::RepeatingClosure on_set_display_;
  base::RepeatingClosure on_update_period_;
};

}  // namespace

// Verifies that mutating CSSFontFace::sources_ re-entrantly during
// GetFontData(), SetDisplay(), or UpdatePeriod() hits a CHECK failure.
TEST_F(FontFaceCacheReentrantMutationDeathTest,
       CSSFontFaceForbidsSourcesMutationDuringIteration) {
  FontFace* face = CreateJsFontFace("test_sources", "local(x)");
  auto* source = MakeGarbageCollected<CallbackFontFaceSource>();
  auto* css_font_face =
      MakeGarbageCollected<CSSFontFace>(face, HeapVector<UnicodeRange>());
  css_font_face->AddSource(source);

  FontDescription font_description;

  source->SetOnCreateFontData(base::BindLambdaForTesting([&]() {
    css_font_face->AddSource(MakeGarbageCollected<CallbackFontFaceSource>());
  }));
  EXPECT_CHECK_DEATH_WITH(css_font_face->GetFontData(font_description),
                          "sources_iteration_count_");
  source->SetOnCreateFontData(base::RepeatingClosure());

  source->SetOnSetDisplay(base::BindLambdaForTesting([&]() {
    css_font_face->AddSource(MakeGarbageCollected<CallbackFontFaceSource>());
  }));
  EXPECT_CHECK_DEATH_WITH(css_font_face->SetDisplay(FontDisplay::kSwap),
                          "sources_iteration_count_");
  source->SetOnSetDisplay(base::RepeatingClosure());

  source->SetOnUpdatePeriod(base::BindLambdaForTesting([&]() {
    css_font_face->AddSource(MakeGarbageCollected<CallbackFontFaceSource>());
  }));
  EXPECT_CHECK_DEATH_WITH(css_font_face->UpdatePeriod(),
                          "sources_iteration_count_");
}

// Verifies that CSSFontFace::GetFontData() evaluates descriptors before
// iterating `sources_`, so if descriptor evaluation synchronously empties
// `sources_` via FontLoaded(), GetFontData() returns nullptr cleanly instead of
// popping an empty deque.
TEST_F(FontFaceCacheReentrantMutationTest,
       CSSFontFaceGetFontDataHandlesSourcesClearedDuringDescriptorEval) {
  class FailingSource final : public CSSFontFaceSource {
   public:
    bool IsValid() const override { return false; }
    bool IsInFailurePeriod() const override { return is_in_failure_period_; }
    void SetInFailurePeriod(bool value) { is_in_failure_period_ = value; }

   private:
    const SimpleFontData* CreateFontData(
        const FontDescription&,
        const FontSelectionCapabilities&) override {
      return nullptr;
    }

    bool is_in_failure_period_ = false;
  };

  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ASSERT_TRUE(script_state);
  ScriptState::Scope scope(script_state);
  FontFaceSet* fonts = FontFaceSetDocument::From(GetDocument());

  base::ScopedClosureRunner clear_callback(base::BindLambdaForTesting(
      [&]() { client_->SetOnFontLoad(base::RepeatingClosure()); }));

  FontFace* target =
      CreateJsFontFace("target_get_data", "local(x)", "calc(400 * sign(1ch))");
  auto* failing_source = MakeGarbageCollected<FailingSource>();
  auto* css_font_face =
      MakeGarbageCollected<CSSFontFace>(target, HeapVector<UnicodeRange>());
  css_font_face->AddSource(failing_source);
  css_font_face->DidBeginLoad();

  FontFace* trigger =
      CreateJsFontFace("TestStandardFont", "url(foo:getdata)", nullptr, "U+30");
  fonts->addForBinding(script_state, trigger, ASSERT_NO_EXCEPTION);

  // During `1ch` descriptor evaluation in GetFontData(), simulate synchronous
  // load failure clearing `sources_` via FontLoaded().
  bool did_clear = false;
  client_->SetOnFontLoad(base::BindLambdaForTesting([&]() {
    if (did_clear) {
      return;
    }
    did_clear = true;
    failing_source->SetInFailurePeriod(true);
    css_font_face->FontLoaded(failing_source);
  }));

  FontDescription font_description;
  EXPECT_EQ(css_font_face->GetFontData(font_description), nullptr);
  EXPECT_TRUE(did_clear);
  EXPECT_FALSE(css_font_face->IsValid());
}

// Verifies that nested FontFaceCache::MutationForbiddenScope scopes allow
// Get() lookups (which lazily populate the query cache) while keeping cache
// mutations forbidden until the outermost scope exits.
TEST_F(FontFaceCacheReentrantMutationDeathTest,
       MutationForbiddenScopeCoversNestedScopes) {
  auto* cache = MakeGarbageCollected<FontFaceCache>();
  FontFace* face1 = CreateJsFontFace("guard_family_1", "local(x)");
  FontFace* face2 = CreateJsFontFace("guard_family_2", "local(x)");
  cache->AddFontFace(face1, /*css_connected=*/false);

  FontDescription desc;
  const AtomicString family1("guard_family_1");
  desc.SetFamily(FontFamily(family1, FontFamily::Type::kFamilyName));

  {
    FontFaceCache::MutationForbiddenScope outer_guard(cache);
    // Nested Get() (which lazily populates the query cache and enters
    // MutationForbiddenScope) is allowed and must not clear the outer guard
    // when it returns.
    EXPECT_NE(cache->Get(desc, family1), nullptr);
    EXPECT_CHECK_DEATH_WITH(cache->AddFontFace(face2, /*css_connected=*/false),
                            "mutation_forbidden_count_");
    EXPECT_CHECK_DEATH_WITH(
        cache->RemoveFontFace(face1, /*css_connected=*/false),
        "mutation_forbidden_count_");
    EXPECT_CHECK_DEATH_WITH(cache->ClearAll(), "mutation_forbidden_count_");
  }

  // Once the outer guard exits, mutations succeed.
  cache->AddFontFace(face2, /*css_connected=*/false);
  EXPECT_TRUE(cache->RemoveFontFace(face1, /*css_connected=*/false));
  cache->ClearAll();
}

}  // namespace blink
