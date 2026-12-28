// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_layout_css_helper.h"

#include <string_view>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/i18n/rtl.h"
#include "base/memory/ref_counted_memory.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/profiles/profile_view_utils.h"
#include "chrome/browser/ui/views/chrome_typography.h"
#include "chrome/browser/ui/views/location_bar/icon_label_bubble_view.h"
#include "ui/base/pointer/touch_ui_controller.h"
#include "ui/gfx/animation/animation.h"
#include "ui/views/style/typography_provider.h"

namespace {

constexpr char kPathPrefix[] = "layout_constants";
constexpr char kPathV0[] = "layout_constants_v0.css";
constexpr int kAvatarChipIconLabelSpacing = 6;

std::string_view LayoutConstantToCssVarName(LayoutConstant layout_constant) {
  using enum LayoutConstant;
  switch (layout_constant) {
    case kAppMenuProfileRowAvatarIconSize:
      return "--app-menu-profile-row-avatar-icon-size";
    case kAppMenuMaximumCharacterLength:
      return "--app-menu-maximum-character-length";
    case kAppMenuButtonImageLabelPadding:
      return "--app-menu-button-image-label-padding";
    case kBookmarkBarHeight:
      return "--bookmark-bar-height";
    case kBookmarkBarButtonHeight:
      return "--bookmark-bar-button-height";
    case kBookmarkBarButtonPadding:
      return "--bookmark-bar-button-padding";
    case kBookmarkBarButtonImageLabelPadding:
      return "--bookmark-bar-button-image-label-padding";
    case kDownloadIconSize:
      return "--download-icon-size";
    case kLocationBarBubbleFontVerticalPadding:
      return "--location-bar-bubble-font-vertical-padding";
    case kLocationBarBubbleAnchorVerticalInset:
      return "--location-bar-bubble-anchor-vertical-inset";
    case kLocationBarChildInteriorPadding:
      return "--location-bar-child-interior-padding";
    case kLocationBarChildInternalSpacing:
      return "--location-bar-child-internal-spacing";
    case kLocationBarChildCornerRadius:
      return "--location-bar-child-corner-radius";
    case kLocationBarChipIconSize:
      return "--location-bar-chip-icon-size";
    case kLocationBarChipPadding:
      return "--location-bar-chip-padding";
    case kLocationBarElementPadding:
      return "--location-bar-element-padding";
    case kLocationBarHeight:
      return "--location-bar-height";
    case kLocationBarPageInfoIconVerticalPadding:
      return "--location-bar-page-info-icon-vertical-padding";
    case kLocationBarPageInfoIconLabelExtraTrailingPadding:
      return "--location-bar-page-info-icon-label-extra-trailing-padding";
    case kLocationBarPageInfoIconDangerousLeadingPadding:
      return "--location-bar-page-info-icon-dangerous-leading-padding";
    case kLocationBarPageInfoIconDangerousTrailingPadding:
      return "--location-bar-page-info-icon-dangerous-trailing-padding";
    case kLocationBarLeadingDecorationEdgePadding:
      return "--location-bar-leading-decoration-edge-padding";
    case kLocationBarLeadingDecorationInnerPadding:
      return "--location-bar-leading-decoration-inner-padding";
    case kLocationBarInputIconIndent:
      return "--location-bar-input-icon-indent";
    case kLocationBarInputTextIndent:
      return "--location-bar-input-text-indent";
    case kLocationBarKeywordInputIconIndent:
      return "--location-bar-keyword-input-icon-indent";
    case kLocationBarKeywordInputTextIndent:
      return "--location-bar-keyword-input-text-indent";
    case kLocationBarTrailingDecorationEdgePadding:
      return "--location-bar-trailing-decoration-edge-padding";
    case kLocationBarTrailingDecorationAimEdgePadding:
      return "--location-bar-trailing-decoration-aim-edge-padding";
    case kLocationBarTrailingDecorationInnerPadding:
      return "--location-bar-trailing-decoration-inner-padding";
    case kLocationBarIconSize:
      return "--location-bar-icon-size";
    case kLocationBarIconLabelBubbleSpaceBesideSeparator:
      return "--location-bar-icon-label-bubble-space-beside-separator";
    case kLocationBarIconLabelBubbleSeparatorWidth:
      return "--location-bar-icon-label-bubble-separator-width";
    case kLocationBarLeadingIconSize:
      return "--location-bar-leading-icon-size";
    case kLocationBarTrailingIconSize:
      return "--location-bar-trailing-icon-size";
    case kLocationBarMargin:
      return "--location-bar-margin";
    case kMainBackgroundRegionCornerRadius:
      return "--main-background-region-corner-radius";
    case kNewTabButtonLeadingMargin:
      return "--new-tab-button-leading-margin";
    case kPageInfoIconSize:
      return "--page-info-icon-size";
    case kStarRatingIconSize:
      return "--star-rating-icon-size";
    case kTabAfterTitlePadding:
      return "--tab-after-title-padding";
    case kTabAlertIndicatorCaptureIconWidth:
      return "--tab-alert-indicator-capture-icon-width";
    case kTabAlertIndicatorIconWidth:
      return "--tab-alert-indicator-icon-width";
    case kTabCloseButtonSize:
      return "--tab-close-button-size";
    case kTabHeight:
      return "--tab-height";
    case kTabStripHeight:
      return "--tab-strip-height";
    case kTabStripPadding:
      return "--tab-strip-padding";
    case kTabSeparatorHeight:
      return "--tab-separator-height";
    case kTabPreTitlePadding:
      return "--tab-pre-title-padding";
    case kTabVerticalPadding:
      return "--tab-vertical-padding";
    case kTabHorizontalPadding:
      return "--tab-horizontal-padding";
    case kTabStackDistance:
      return "--tab-stack-distance";
    case kTabstripToolbarOverlap:
      return "--tabstrip-toolbar-overlap";
    case kToolbarButtonHeight:
      return "--toolbar-button-height";
    case kToolbarButtonIconSize:
      return "--toolbar-button-icon-size";
    case kToolbarDividerCornerRadius:
      return "--toolbar-divider-corner-radius";
    case kToolbarDividerHeight:
      return "--toolbar-divider-height";
    case kToolbarDividerSpacing:
      return "--toolbar-divider-spacing";
    case kToolbarDividerWidth:
      return "--toolbar-divider-width";
    case kToolbarElementPadding:
      return "--toolbar-element-padding";
    case kToolbarIconDefaultMargin:
      return "--toolbar-icon-default-margin";
    case kToolbarButtonRefreshExpandedMargin:
      return "--toolbar-button-refresh-expanded-margin";
    case kToolbarCornerRadius:
      return "--toolbar-corner-radius";
    case kSidePanelInset:
      return "--toolbar-height-side-panel-inset";
    case kVerticalTabCornerRadius:
      return "--vertical-tab-corner-radius";
    case kVerticalTabHeight:
      return "--vertical-tab-height";
    case kVerticalTabPinnedHeight:
      return "--vertical-tab-pinned-height";
    case kVerticalTabMinWidth:
      return "--vertical-tab-min-width";
    case kVerticalTabPinnedBorderThickness:
      return "--vertical-tab-pinned-border-thickness";
    case kVerticalTabStripHorizontalPadding:
      return "--vertical-tab-strip-horizontal-padding";
    case kVerticalTabStripUncollapsedVerticalPadding:
      return "--vertical-tab-strip-uncollapsed-vertical-padding";
    case kVerticalTabStripCollapsedVerticalPadding:
      return "--vertical-tab-strip-collapsed-vertical-padding";
    case kVerticalTabStripComboButtonIconSize:
      return "--vertical-tab-strip-combo-button-icon-size";
    case kVerticalTabStripButtonIconSize:
      return "--vertical-tab-strip-button-icon-size";
    case kVerticalTabStripTopButtonPadding:
      return "--vertical-tab-strip-top-button-padding";
    case kVerticalTabStripFlatEdgeButtonPadding:
      return "--vertical-tab-strip-flat-edge-button-padding";
    case kVerticalTabStripTopButtonContainerHeight:
      return "--vertical-tab-strip-top-button-container-height";
    case kVerticalTabStripNewTabButtonSize:
      return "--vertical-tab-strip-new-tab-button-size";
    case kVerticalTabStripCollapseButtonSize:
      return "--vertical-tab-strip-collapse-button-size";
    case kVerticalTabStripTopContainerButtonSize:
      return "--vertical-tab-strip-top-container-button-size";
    case kWebAppMenuButtonSize:
      return "--web-app-menu-button-size";
    case kWebAppPageActionIconSize:
      return "--web-app-page-action-icon-size";
  }
  NOTREACHED();
}

}  // namespace

// static
std::string WebUIToolbarLayoutCssHelper::GenerateLayoutConstantsCss() {
  std::string css_string;
  // At the time of this update, actual usage was about 5.9KiB.
  css_string.reserve(8 * 1024);

  // Add some boolean flags.
  css_string.append(
      "@property --touch-mode {\n"
      "  syntax: \"<number>\";\n"
      "  inherits: true;\n"
      "  initial-value: 0;\n"
      "}\n");

  // `:host` serves a `<link>` in a shadow root (toolbar, contextual tasks).
  // `:root` serves a `<link>` in a document `<head>` (the omnibox popup).
  // Neither matches in the other context.
  css_string.append(":host,:root{");

  if (ui::TouchUiController::Get()->touch_ui()) {
    css_string.append("--touch-mode: 1;");
  } else {
    css_string.append("--touch-mode: 0;");
  }

  // Add LayoutConstant values.
  for (int layout_constant_num = 0;
       layout_constant_num <= static_cast<int>(LayoutConstant::kLast);
       ++layout_constant_num) {
    LayoutConstant layout_constant =
        static_cast<LayoutConstant>(layout_constant_num);
    base::StrAppend(
        &css_string,
        {LayoutConstantToCssVarName(layout_constant), ":",
         base::NumberToString(GetLayoutConstant(layout_constant)), "px;"});
  }

  // Add insets.
  AddInsets("--location-bar-page-action-icon-padding",
            GetLayoutInsets(LOCATION_BAR_PAGE_ACTION_ICON_PADDING), css_string);

  AddInsets("--location-bar-page-info-icon-padding",
            GetLayoutInsets(LOCATION_BAR_PAGE_INFO_ICON_PADDING), css_string);

  AddInsets("--location-bar-icon-interior-padding",
            GetLayoutInsets(LOCATION_BAR_ICON_INTERIOR_PADDING), css_string);

  AddInsets("--app-menu-chip-padding",
            GetLayoutInsets(BROWSER_APP_MENU_CHIP_PADDING), css_string);

  AddInsets("--avatar-chip-padding", GetLayoutInsets(AVATAR_CHIP_PADDING),
            css_string);
  AddInsets("--toolbar-button-padding", GetLayoutInsets(TOOLBAR_BUTTON),
            css_string);
  AddInsets("--toolbar-interior-margin",
            GetLayoutInsets(TOOLBAR_INTERIOR_MARGIN), css_string);
  base::StrAppend(&css_string,
                  {"--avatar-chip-icon-label-spacing:",
                   base::NumberToString(kAvatarChipIconLabelSpacing), "px;"});
  const int avatar_size =
      GetLayoutConstant(LayoutConstant::kToolbarButtonIconSize);
  const int ring_delta = kAvatarRingGapDip + GetAvatarRingThickness(avatar_size);
  base::StrAppend(
      &css_string,
      {"--avatar-ring-delta:", base::NumberToString(ring_delta), "px;"});

  // Add fonts.
  const auto& typography_provider = views::TypographyProvider::Get();
  AddFontVariables("--omnibox-primary", CONTEXT_OMNIBOX_PRIMARY,
                   views::style::STYLE_PRIMARY, typography_provider,
                   css_string);
  AddFontVariables("--omnibox-primary-body-3-emphasis", CONTEXT_OMNIBOX_PRIMARY,
                   views::style::STYLE_BODY_3_EMPHASIS, typography_provider,
                   css_string);
  AddFontVariables("--omnibox-chip", CONTEXT_OMNIBOX_PRIMARY,
                   views::style::STYLE_BODY_4_EMPHASIS, typography_provider,
                   css_string);
  // Keeps <location-icon> security/status chip labels readable to at least 10
  // characters in narrow windows. Computed from TypographyProvider's
  // GetExpectedTextWidth(10) rather than CSS `10ch` (which measures the '0'
  // glyph advance width and is wider than average characters) to match native
  // LocationIconView::GetMinimumSizeForPreferredSize() exactly.
  const int location_icon_min_label_width =
      typography_provider
          .GetFont(CONTEXT_OMNIBOX_PRIMARY, views::style::STYLE_BODY_4_EMPHASIS)
          .GetExpectedTextWidth(10);
  base::StrAppend(&css_string,
                  {"--location-icon-min-label-width:",
                   base::NumberToString(location_icon_min_label_width), "px;"});
  AddFontVariables("--permission-chip", views::style::CONTEXT_BUTTON_MD,
                   views::style::STYLE_PRIMARY, typography_provider,
                   css_string);
  AddFontVariables("--toolbar-button", CONTEXT_TOOLBAR_BUTTON,
                   views::style::STYLE_PRIMARY, typography_provider,
                   css_string);
  AddFontVariables("--glic-button", views::style::CONTEXT_BUTTON_MD,
                   views::style::STYLE_BODY_3_EMPHASIS, typography_provider,
                   css_string);
  AddFontVariables("--drag-template", views::style::CONTEXT_BUTTON,
                   views::style::STYLE_PRIMARY, typography_provider,
                   css_string);

  // Add durations.
  base::StrAppend(&css_string,
                  {"--duration-selected-keyword-separator-fade-in: ",
                   base::NumberToString(
                       IconLabelBubbleView::kIconLabelBubbleFadeInDurationMs),
                   "ms;"});

  base::StrAppend(&css_string,
                  {"--duration-selected-keyword-separator-fade-out: ",
                   base::NumberToString(
                       IconLabelBubbleView::kIconLabelBubbleFadeOutDurationMs),
                   "ms;"});

  css_string.push_back('}');

  return css_string;
}

// static
bool WebUIToolbarLayoutCssHelper::ShouldHandleRequest(const std::string& path) {
  // We expect URLs of form layout_constants[version suffix].css. This form
  // is used because query params don't play well with
  // LocalResourceLoaderConfig.
  return base::StartsWith(path, kPathPrefix) && base::EndsWith(path, ".css");
}

// static
void WebUIToolbarLayoutCssHelper::HandleRequest(
    const std::string& path,
    content::WebUIDataSource::GotDataCallback callback) {
  std::move(callback).Run(base::MakeRefCounted<base::RefCountedString>(
      GenerateLayoutConstantsCss()));
}

// static
void WebUIToolbarLayoutCssHelper::SetAsRequestFilter(
    content::WebUIDataSource* source) {
  source->SetRequestFilter(
      base::BindRepeating(&WebUIToolbarLayoutCssHelper::ShouldHandleRequest),
      base::BindRepeating(&WebUIToolbarLayoutCssHelper::HandleRequest));
}

// static
void WebUIToolbarLayoutCssHelper::PopulateLocalResourceLoaderConfig(
    blink::mojom::LocalResourceLoaderConfig* config,
    const url::Origin& origin) {
  std::string layout_css = GenerateLayoutConstantsCss();
  auto& source = config->sources[origin];
  if (source.is_null()) {
    source = blink::mojom::LocalResourceSource::New();
  }

  source->path_to_resource_map[kPathV0] =
      blink::mojom::LocalResourceValue::NewResponseBody(std::move(layout_css));
}

// static
std::string WebUIToolbarLayoutCssHelper::EscapeCssFontName(
    std::string_view in) {
  // References here: CSS3 Syntax 4.3.5 and 3.3
  std::string out;
  out.reserve(in.size());
  for (char c : in) {
    if (c == '"') {
      out += "\\\"";
    } else if (c == '\\') {
      out += "\\\\";
    } else if (c < 32) {
      // CSS pre-processing and parsing will change the meanings of CR, LF,
      // CR-LF and FF; but for simplicity we just escape everything before
      // space.
      out += '\\';
      base::AppendHexEncodedByte(c, out);
      out += ' ';
    } else {
      out += c;
    }
  }
  return out;
}

// static
void WebUIToolbarLayoutCssHelper::AddFontVariables(
    std::string_view prefix,
    int context,
    int style,
    const views::TypographyProvider& typography_provider,
    std::string& out) {
  const gfx::FontList& font_list = typography_provider.GetFont(context, style);

  std::vector<std::string> escaped_font_names;
  for (const gfx::Font& font : font_list.GetFonts()) {
    std::string_view font_name = font.GetFontName();
    // Convert internal Mac font name back to CSS name.
    if (font_name == ".AppleSystemUIFont") {
      font_name = "system-ui";
    }
    escaped_font_names.push_back(
        base::StrCat({"\"", EscapeCssFontName(font_name), "\""}));
  }

  std::string font_family_css = base::JoinString(escaped_font_names, ",");

  base::StrAppend(
      &out,
      // clang-format off
      {prefix, "-font-family:", font_family_css, ";",
       prefix, "-font-size:",
       base::NumberToString(font_list.GetFontSize()), "px;",
       prefix, "-font-weight:",
       base::NumberToString(static_cast<int>(font_list.GetFontWeight())), ";",
       prefix, "-line-height:",
       base::NumberToString(typography_provider.GetLineHeight(context, style)),
       "px;"});
  // clang-format on
}

// static
void WebUIToolbarLayoutCssHelper::AddInsets(std::string_view prefix,
                                            const gfx::Insets& insets,
                                            std::string& css_string) {
  base::StrAppend(&css_string,
                  {prefix, "-top:", base::NumberToString(insets.top()), "px;"});
  base::StrAppend(
      &css_string,
      {prefix, "-bottom:", base::NumberToString(insets.bottom()), "px;"});
  // Output logical -start and -end variables so WebUI stylesheets can use
  // logical CSS rules without relying on physical -left or -right variables,
  // correctly accommodating both LTR and RTL layouts.
  base::StrAppend(&css_string,
                  {prefix, "-start:",
                   base::NumberToString(base::i18n::IsRTL() ? insets.right()
                                                            : insets.left()),
                   "px;"});
  base::StrAppend(&css_string,
                  {prefix, "-end:",
                   base::NumberToString(base::i18n::IsRTL() ? insets.left()
                                                            : insets.right()),
                   "px;"});
}
