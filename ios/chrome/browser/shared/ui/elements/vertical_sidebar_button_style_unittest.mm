// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/ui/elements/vertical_sidebar_button_style.h"

#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

namespace {

// Tolerance of color component comparisons, for the colors' float precision.
constexpr CGFloat kColorTolerance = 0.001;

using VerticalSidebarButtonStyleTest = PlatformTest;

// Tests that the button is the sidebar's button size, shows its symbol, and
// colors it by its enabled state.
TEST_F(VerticalSidebarButtonStyleTest, ShowsSymbolColoredByEnabledState) {
  UIButton* button = CreateVerticalSidebarButton(SymbolSearch);
  UIWindow* window =
      [[UIWindow alloc] initWithFrame:CGRectMake(0, 0, 100, 100)];
  [window addSubview:button];
  [window layoutIfNeeded];
  EXPECT_EQ(kVerticalSidebarButtonSize, CGRectGetWidth(button.bounds));
  EXPECT_EQ(kVerticalSidebarButtonSize, CGRectGetHeight(button.bounds));
  EXPECT_TRUE(CGSizeEqualToSize(
      SymbolWithPointSize(SymbolSearch, kVerticalSidebarSymbolPointSize).size,
      button.configuration.image.size));

  UITraitCollection* traits = window.traitCollection;
  [button updateConfiguration];
  [window layoutIfNeeded];
  EXPECT_TRUE(chrome_test_util::IsSameDynamicColor(
      button.configuration.baseForegroundColor, VerticalSidebarSymbolColor()));
  EXPECT_FALSE(button.configuration.imageColorTransformer);

  button.enabled = NO;
  [button updateConfiguration];
  [window layoutIfNeeded];
  UIConfigurationColorTransformer disabled_transformer =
      button.configuration.imageColorTransformer;
  ASSERT_TRUE(disabled_transformer);
  EXPECT_TRUE(chrome_test_util::IsSameDynamicColor(
      disabled_transformer(UIColor.clearColor),
      VerticalSidebarDisabledSymbolColor()));
  EXPECT_NSEQ(
      [VerticalSidebarDisabledSymbolColor()
          resolvedColorWithTraitCollection:traits],
      [button.imageView.tintColor resolvedColorWithTraitCollection:traits]);

  button.enabled = YES;
  [button updateConfiguration];
  [window layoutIfNeeded];
  EXPECT_TRUE(chrome_test_util::IsSameDynamicColor(
      button.configuration.baseForegroundColor, VerticalSidebarSymbolColor()));
  EXPECT_FALSE(button.configuration.imageColorTransformer);

  // Highlighting keeps the enabled color and full opacity, leaving press
  // feedback to the sidebar's interactive glass pill.
  button.highlighted = YES;
  [button updateConfiguration];
  [window layoutIfNeeded];
  UIConfigurationColorTransformer highlighted_transformer =
      button.configuration.imageColorTransformer;
  ASSERT_TRUE(highlighted_transformer);
  EXPECT_TRUE(chrome_test_util::IsSameDynamicColor(
      highlighted_transformer(UIColor.clearColor),
      VerticalSidebarSymbolColor()));
  EXPECT_NSEQ(
      [VerticalSidebarSymbolColor() resolvedColorWithTraitCollection:traits],
      [button.imageView.tintColor resolvedColorWithTraitCollection:traits]);
  EXPECT_EQ(1.0, button.imageView.alpha);
  EXPECT_EQ(1.0, button.alpha);

  button.highlighted = NO;
  [button updateConfiguration];
  [window layoutIfNeeded];
  EXPECT_FALSE(button.configuration.imageColorTransformer);
}

// Tests that the symbol color is black in light mode, white in dark mode, and
// the design's light gray when disabled in light mode.
TEST_F(VerticalSidebarButtonStyleTest,
       SymbolColorsMatchDesignInLightAndDarkMode) {
  UITraitCollection* light = [UITraitCollection
      traitCollectionWithUserInterfaceStyle:UIUserInterfaceStyleLight];
  UITraitCollection* dark = [UITraitCollection
      traitCollectionWithUserInterfaceStyle:UIUserInterfaceStyleDark];
  CGFloat white = 0;
  CGFloat alpha = 0;
  ASSERT_TRUE([[VerticalSidebarSymbolColor()
      resolvedColorWithTraitCollection:light] getWhite:&white alpha:&alpha]);
  EXPECT_NEAR(0, white, kColorTolerance);
  EXPECT_NEAR(1, alpha, kColorTolerance);
  ASSERT_TRUE([[VerticalSidebarSymbolColor()
      resolvedColorWithTraitCollection:dark] getWhite:&white alpha:&alpha]);
  EXPECT_NEAR(1, white, kColorTolerance);
  EXPECT_NEAR(1, alpha, kColorTolerance);
  ASSERT_TRUE([[VerticalSidebarDisabledSymbolColor()
      resolvedColorWithTraitCollection:light] getWhite:&white alpha:&alpha]);
  EXPECT_NEAR(0, white, kColorTolerance);
  EXPECT_NEAR(0.22, alpha, kColorTolerance);
}

}  // namespace
