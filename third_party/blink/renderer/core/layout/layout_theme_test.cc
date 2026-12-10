// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/layout/layout_theme.h"

#include <memory>

#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/core/css/properties/longhands.h"
#include "third_party/blink/renderer/core/css/style_color.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/page/focus_controller.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/core/testing/color_scheme_helper.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/graphics/color.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/web_test_support.h"
#include "ui/color/color_provider.h"
#include "ui/color/color_provider_utils.h"

namespace blink {

class LayoutThemeTest : public PageTestBase {
 protected:
  void SetHtmlInnerHTML(const char* html_content);
};

void LayoutThemeTest::SetHtmlInnerHTML(const char* html_content) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(
      String::FromUtf8(html_content));
  UpdateAllLifecyclePhasesForTest();
}

inline Color OutlineColor(Element* element) {
  return element->GetComputedStyle()->VisitedDependentColor(
      GetCSSPropertyOutlineColor());
}

inline EBorderStyle OutlineStyle(Element* element) {
  return element->GetComputedStyle()->OutlineStyle();
}

TEST_F(LayoutThemeTest, ChangeFocusRingColor) {
  SetHtmlInnerHTML("<span id=span tabIndex=0>Span</span>");

  Element* span = GetElementById("span");
  EXPECT_NE(nullptr, span);
  EXPECT_NE(nullptr, span->GetLayoutObject());

  Color custom_color = Color::FromRGB(123, 145, 167);

  // Checking unfocused style.
  EXPECT_EQ(EBorderStyle::kNone, OutlineStyle(span));
  EXPECT_NE(custom_color, OutlineColor(span));

  // Do focus.
  GetDocument().GetPage()->GetFocusController().SetActive(true);
  GetDocument().GetPage()->GetFocusController().SetFocused(true);
  span->Focus();
  UpdateAllLifecyclePhasesForTest();

  // Checking focused style.
  EXPECT_NE(EBorderStyle::kNone, OutlineStyle(span));
  EXPECT_NE(custom_color, OutlineColor(span));

  // Change focus ring color.
  LayoutTheme::GetTheme().SetCustomFocusRingColor(custom_color);
  UpdateAllLifecyclePhasesForTest();

  // Check that the focus ring color is updated.
  EXPECT_NE(EBorderStyle::kNone, OutlineStyle(span));
  EXPECT_EQ(custom_color, OutlineColor(span));
}

TEST_F(LayoutThemeTest, AppearanceDoesNotAdjustDisplayOfNonWidgets) {
  ScopedAppearanceDisplayAdjustmentForWidgetsOnlyForTest scoped_feature(true);
  SetHtmlInnerHTML(R"HTML(
    <style>
      #span, #anchor { appearance: button; display: inline; }
      #item { appearance: auto; display: list-item; }
    </style>
    <span id=span>span</span>
    <a id=anchor>anchor</a>
    <div id=item>item</div>
  )HTML");

  EXPECT_EQ(EDisplay::kInline,
            GetElementById("span")->GetComputedStyle()->Display());
  EXPECT_EQ(EDisplay::kInline,
            GetElementById("anchor")->GetComputedStyle()->Display());
  EXPECT_EQ(EDisplay::kListItem,
            GetElementById("item")->GetComputedStyle()->Display());
}

TEST_F(LayoutThemeTest, AppearanceAdjustsDisplayOfWidgets) {
  ScopedAppearanceDisplayAdjustmentForWidgetsOnlyForTest scoped_feature(true);
  SetHtmlInnerHTML(R"HTML(
    <style>
      #inline_button { display: inline; }
      /* 'border' makes the effective appearance 'none'. */
      #cell_button { display: table-cell; border: none; }
    </style>
    <button id=inline_button>button</button>
    <button id=cell_button>button</button>
  )HTML");

  EXPECT_EQ(EDisplay::kInlineBlock,
            GetElementById("inline_button")->GetComputedStyle()->Display());
  EXPECT_EQ(EDisplay::kInlineBlock,
            GetElementById("cell_button")->GetComputedStyle()->Display());
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(LayoutThemeTest, HighlightOpacityInForcedColors) {
  ScopedWebTestMode web_test_mode(false);
  const auto color_provider =
      ui::CreateEmulatedForcedColorsColorProvider(/*dark_mode=*/false);
  const ColorThemeInfo theme_info{.color_provider = color_provider.get(),
                                  .in_forced_colors = true};
  EXPECT_TRUE(LayoutTheme::GetTheme()
                  .SystemColor(CSSValueID::kHighlight, theme_info)
                  .IsOpaque());
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN)
TEST_F(LayoutThemeTest, SelectedItemSystemColors) {
  ScopedWebTestMode web_test_mode(false);
  const auto& theme = LayoutTheme::GetTheme();
  for (bool dark_mode : {false, true}) {
    SCOPED_TRACE(dark_mode);
    const auto color_provider =
        ui::CreateEmulatedForcedColorsColorProvider(dark_mode);
    for (auto color_scheme : {mojom::blink::ColorScheme::kLight,
                              mojom::blink::ColorScheme::kDark}) {
      SCOPED_TRACE(static_cast<int>(color_scheme));
      const ColorThemeInfo theme_info{.color_provider = color_provider.get(),
                                      .color_scheme = color_scheme,
                                      .in_forced_colors = true};
      // In high contrast (forced colors) mode on Windows, we expect
      // SelectedItem and Highlight to match exactly (as Windows only provides
      // a single system color that should be used for both).
      EXPECT_EQ(theme.SystemColor(CSSValueID::kHighlight, theme_info),
                theme.SystemColor(CSSValueID::kSelecteditem, theme_info));
      EXPECT_EQ(theme.SystemColor(CSSValueID::kHighlighttext, theme_info),
                theme.SystemColor(CSSValueID::kSelecteditemtext, theme_info));
    }
  }
}
#endif  // BUILDFLAG(IS_WIN)

// The expectations in the tests below are relying on LayoutThemeDefault.
// LayoutThemeMac doesn't inherit from that class.
#if !BUILDFLAG(IS_MAC)
TEST_F(LayoutThemeTest, FocusRingColorWithColorScheme) {
  const Color custom_color(0x10, 0x10, 0x10);
  LayoutTheme::GetTheme().SetCustomFocusRingColor(custom_color);

  EXPECT_EQ(custom_color, LayoutTheme::GetTheme().FocusRingColor(
                              mojom::blink::ColorScheme::kLight));
  EXPECT_EQ(Color(0xEE, 0xEE, 0xEE), LayoutTheme::GetTheme().FocusRingColor(
                                         mojom::blink::ColorScheme::kDark));

  ScopedFocusRingRespectExplicitOutlineColorInDarkModeForTest scoped_feature(
      false);
  EXPECT_EQ(custom_color, LayoutTheme::GetTheme().FocusRingColor(
                              mojom::blink::ColorScheme::kDark));
}

TEST_F(LayoutThemeTest, SystemColorWithColorScheme) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      #dark {
        color: buttonface;
        color-scheme: light dark;
      }
    </style>
    <div id="dark"></div>
  )HTML");

  Element* dark_element = GetElementById("dark");
  ASSERT_TRUE(dark_element);

  const ComputedStyle* style = dark_element->GetComputedStyle();
  EXPECT_EQ(mojom::blink::ColorScheme::kLight, style->UsedColorScheme());
  EXPECT_EQ(Color(0xef, 0xef, 0xef),
            style->VisitedDependentColor(GetCSSPropertyColor()));

  // Change color scheme to dark.
  ColorSchemeHelper color_scheme_helper(GetDocument());
  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kDark);
  UpdateAllLifecyclePhasesForTest();

  style = dark_element->GetComputedStyle();
  EXPECT_EQ(mojom::blink::ColorScheme::kDark, style->UsedColorScheme());
  EXPECT_EQ(Color(0x6b, 0x6b, 0x6b),
            style->VisitedDependentColor(GetCSSPropertyColor()));
}

TEST_F(LayoutThemeTest, SetSelectionColors) {
  LayoutTheme::GetTheme().SetSelectionColors(Color::kBlack, Color::kBlack,
                                             Color::kBlack, Color::kBlack);
  EXPECT_EQ(Color::kBlack,
            LayoutTheme::GetTheme().ActiveSelectionForegroundColor(
                mojom::blink::ColorScheme::kLight));
  {
    // Enabling MobileLayoutTheme switches which instance is returned from
    // LayoutTheme::GetTheme(). Devtools expect SetSelectionColors() to affect
    // both LayoutTheme instances.
    ScopedMobileLayoutThemeForTest scope(true);
    EXPECT_EQ(Color::kBlack,
              LayoutTheme::GetTheme().ActiveSelectionForegroundColor(
                  mojom::blink::ColorScheme::kLight));

    LayoutTheme::GetTheme().SetSelectionColors(Color::kWhite, Color::kWhite,
                                               Color::kWhite, Color::kWhite);
    EXPECT_EQ(Color::kWhite,
              LayoutTheme::GetTheme().ActiveSelectionForegroundColor(
                  mojom::blink::ColorScheme::kLight));
  }
  EXPECT_EQ(Color::kWhite,
            LayoutTheme::GetTheme().ActiveSelectionForegroundColor(
                mojom::blink::ColorScheme::kLight));
}

TEST_F(LayoutThemeTest, SetSelectionColorsNoInvalidation) {
  LayoutTheme::GetTheme().SetSelectionColors(Color::kWhite, Color::kWhite,
                                             Color::kWhite, Color::kWhite);

  SetHtmlInnerHTML("<body>");
  EXPECT_EQ(GetDocument().documentElement()->GetStyleChangeType(),
            StyleChangeType::kNoStyleChange);
  EXPECT_EQ(Color::kWhite,
            LayoutTheme::GetTheme().ActiveSelectionForegroundColor(
                mojom::blink::ColorScheme::kLight));

  // Setting selection colors to the same values should not cause style
  // recalculation.
  LayoutTheme::GetTheme().SetSelectionColors(Color::kWhite, Color::kWhite,
                                             Color::kWhite, Color::kWhite);
  EXPECT_EQ(GetDocument().documentElement()->GetStyleChangeType(),
            StyleChangeType::kNoStyleChange);
}
#endif  // !BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_ANDROID)
TEST_F(LayoutThemeTest, AndroidSelectionColor) {
  EXPECT_EQ(Color::FromRGBA32(0xFF000000),
            LayoutTheme::GetTheme().ActiveSelectionForegroundColor(
                mojom::blink::ColorScheme::kLight));
  EXPECT_EQ(Color::FromRGBA32(0x6633b5e5),
            LayoutTheme::GetTheme().ActiveSelectionBackgroundColor(
                mojom::blink::ColorScheme::kLight));
}
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace blink
