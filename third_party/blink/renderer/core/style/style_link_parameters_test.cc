// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/style/style_link_parameters.h"

#include <utility>

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/core/css/css_variable_data.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver.h"
#include "third_party/blink/renderer/core/css/style_color.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/graphics/color.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

namespace blink {

namespace {

CSSVariableData* CreateVariableData(const char* text) {
  return CSSVariableData::Create(
      String(text),
      /*is_animation_tainted=*/false,
      /*is_attr_tainted=*/false,
      static_cast<VariableDataFeatures>(VariableDataFeature::kNone));
}

const StyleLinkParameters* CreateParameters(
    const StyleLinkParameters::Parameter* parameter) {
  StyleLinkParameters::ParameterVector parameters;
  parameters.push_back(parameter);
  return MakeGarbageCollected<StyleLinkParameters>(std::move(parameters));
}

class StyleLinkParametersTest : public PageTestBase {
 protected:
  const ComputedStyle* CreateStyleWithColor(Color color) {
    ComputedStyleBuilder builder(
        GetDocument().GetStyleResolver().InitialStyleForElement());
    builder.SetColor(StyleColor(color));
    return builder.TakeStyle();
  }
};

TEST_F(StyleLinkParametersTest, ResolveCachesLinkParameterListByCurrentColor) {
  const ComputedStyle* red_style =
      CreateStyleWithColor(Color::FromRGB(255, 0, 0));
  const ComputedStyle* other_red_style =
      CreateStyleWithColor(Color::FromRGB(255, 0, 0));
  const ComputedStyle* blue_style =
      CreateStyleWithColor(Color::FromRGB(0, 0, 255));

  StyleLinkParameters::ParameterVector fixed_color_vector;
  fixed_color_vector.push_back(StyleLinkParameters::CreateUntypedParameter(
      AtomicString("--a"), CreateVariableData("1")));
  fixed_color_vector.push_back(StyleLinkParameters::CreateColorParameter(
      AtomicString("color"), StyleColor(Color::FromRGB(0, 0, 255)),
      CreateVariableData("blue")));
  const StyleLinkParameters* fixed_color_params =
      MakeGarbageCollected<StyleLinkParameters>(std::move(fixed_color_vector));

  EXPECT_EQ(fixed_color_params->Resolve(*red_style),
            fixed_color_params->Resolve(*blue_style));

  const StyleLinkParameters* currentcolor_params =
      CreateParameters(StyleLinkParameters::CreateColorParameter(
          AtomicString("color"), StyleColor::CurrentColor(),
          /*specified_value=*/nullptr));

  const LinkParameterList* resolved_red =
      currentcolor_params->Resolve(*red_style);
  // A distinct ComputedStyle with the same color should still hit the cache.
  EXPECT_EQ(resolved_red, currentcolor_params->Resolve(*other_red_style));
  EXPECT_NE(resolved_red, currentcolor_params->Resolve(*blue_style));
}

TEST_F(StyleLinkParametersTest,
       EqualityComparesValuesAndIgnoresCachedLinkParameterList) {
  auto create_mixed_params = []() -> const StyleLinkParameters* {
    StyleLinkParameters::ParameterVector parameters;
    parameters.push_back(StyleLinkParameters::CreateUntypedParameter(
        AtomicString("--a"), CreateVariableData("1")));
    parameters.push_back(StyleLinkParameters::CreateColorParameter(
        AtomicString("color"), StyleColor(Color::FromRGB(0, 0, 255)),
        CreateVariableData("blue")));
    parameters.push_back(StyleLinkParameters::CreateIgnoredParameter(
        AtomicString("color"), CreateVariableData("10px")));
    return MakeGarbageCollected<StyleLinkParameters>(std::move(parameters));
  };

  const StyleLinkParameters* a = create_mixed_params();
  const StyleLinkParameters* b = create_mixed_params();
  // Populating the resolution cache on one instance must not affect equality.
  const ComputedStyle* red_style =
      CreateStyleWithColor(Color::FromRGB(255, 0, 0));
  a->Resolve(*red_style);
  EXPECT_EQ(*a, *b);
}

TEST_F(StyleLinkParametersTest,
       EqualityDistinguishesParameterTypesAndColorValues) {
  const StyleLinkParameters* implicit_currentcolor =
      CreateParameters(StyleLinkParameters::CreateColorParameter(
          AtomicString("color"), StyleColor::CurrentColor(),
          /*specified_value=*/nullptr));
  const StyleLinkParameters* explicit_currentcolor =
      CreateParameters(StyleLinkParameters::CreateColorParameter(
          AtomicString("color"), StyleColor::CurrentColor(),
          CreateVariableData("currentcolor")));
  EXPECT_NE(*implicit_currentcolor, *explicit_currentcolor);

  CSSVariableData* light_dark = CreateVariableData("light-dark(red, blue)");
  const StyleLinkParameters* resolved_light =
      CreateParameters(StyleLinkParameters::CreateColorParameter(
          AtomicString("color"), StyleColor(Color::FromRGB(255, 0, 0)),
          light_dark));
  const StyleLinkParameters* resolved_dark =
      CreateParameters(StyleLinkParameters::CreateColorParameter(
          AtomicString("color"), StyleColor(Color::FromRGB(0, 0, 255)),
          light_dark));
  EXPECT_NE(*resolved_light, *resolved_dark);

  const StyleLinkParameters* untyped =
      CreateParameters(StyleLinkParameters::CreateUntypedParameter(
          AtomicString("--x"), CreateVariableData("10px")));
  const StyleLinkParameters* ignored =
      CreateParameters(StyleLinkParameters::CreateIgnoredParameter(
          AtomicString("--x"), CreateVariableData("10px")));
  EXPECT_NE(*untyped, *ignored);
}

}  // namespace

}  // namespace blink
