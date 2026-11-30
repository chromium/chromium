// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/buttons/buttons_constants.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/buttons/legacy_toolbar_button.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/buttons/toolbar_button_visibility_configuration.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/buttons/toolbar_component_options.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/buttons/toolbar_configuration.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/public/toolbar_type.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "testing/platform_test.h"
#import "ui/base/device_form_factor.h"

namespace {

// The size of the symbol image.
const CGFloat kSymbolToolbarPointSize = 24;

}  // namespace

class ToolbarButtonTest : public PlatformTest {
 public:
  void SetUp() override {
    image_loader_ = ^UIImage* {
      return SymbolWithPointSize(SymbolMenu, kSymbolToolbarPointSize);
    };
    iph_highlighted_image_loader_ = ^UIImage* {
      return SymbolWithPointSize(SymbolBack, kSymbolToolbarPointSize);
    };

    ToolbarType type;
    if (ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_TABLET) {
      type = ToolbarType::kPrimary;
    } else {
      type = ToolbarType::kSecondary;
    }
    visibility_configuration_ =
        [[ToolbarButtonVisibilityConfiguration alloc] initWithType:type];

    toolbar_button_ =
        [[LegacyToolbarButton alloc] initWithImageLoader:image_loader_];
    ForceLoadImage(toolbar_button_);

    toolbar_button_highlight_image_ = [[LegacyToolbarButton alloc]
              initWithImageLoader:image_loader_
        IPHHighlightedImageLoader:iph_highlighted_image_loader_];
    ForceLoadImage(toolbar_button_highlight_image_);

    PlatformTest::SetUp();
  }

  void TearDown() override { PlatformTest::TearDown(); }

  // Workaround way to force the image to load from the image loader block.
  void ForceLoadImage(LegacyToolbarButton* toolbar_button) {
    toolbar_button.visibilityMask =
        visibility_configuration_.toolsMenuButtonVisibility;
    [toolbar_button updateHiddenInCurrentSizeClass];
  }

 protected:
  LegacyToolbarButton* toolbar_button_;
  LegacyToolbarButton* toolbar_button_highlight_image_;

  ToolbarButtonVisibilityConfiguration* visibility_configuration_;

  ToolbarButtonImageLoader image_loader_;
  ToolbarButtonImageLoader iph_highlighted_image_loader_;
};

// Checks that setting IPH highlight property on a button that doesn't have
// highlighted image will do nothing.
TEST_F(ToolbarButtonTest, ToolbarButtonCorrectImageWithNoHighlight) {
  EXPECT_EQ(toolbar_button_.currentImage, image_loader_());

  toolbar_button_.iphHighlighted = YES;
  EXPECT_EQ(toolbar_button_.currentImage, image_loader_());
}

// Checks that setting IPH highlight property on a button that has highlighted
// image will change the button image.
TEST_F(ToolbarButtonTest, ToolbarButtonCorrectImageWithHighlight) {
  EXPECT_EQ(toolbar_button_highlight_image_.currentImage, image_loader_());

  toolbar_button_highlight_image_.iphHighlighted = YES;
  EXPECT_EQ(toolbar_button_highlight_image_.currentImage,
            iph_highlighted_image_loader_());
}

// Checks that setting blue dot property correctly adds or removes the blue dot
// subview.
TEST_F(ToolbarButtonTest, ToolbarButtonBlueDot) {
  EXPECT_FALSE(toolbar_button_.hasBlueDot);
  EXPECT_EQ(chrome_test_util::FindViewById(toolbar_button_,
                                           kToolbarButtonBlueDotViewID),
            nil);

  toolbar_button_.hasBlueDot = YES;
  EXPECT_NE(chrome_test_util::FindViewById(toolbar_button_,
                                           kToolbarButtonBlueDotViewID),
            nil);

  toolbar_button_.hasBlueDot = NO;
  EXPECT_EQ(chrome_test_util::FindViewById(toolbar_button_,
                                           kToolbarButtonBlueDotViewID),
            nil);
}

// Checks that setting blue dot property correctly updates accessibility value.
TEST_F(ToolbarButtonTest, ToolbarButtonAccessibility) {
  NSString* blue_dot_label = @"New";
  toolbar_button_.blueDotAccessibilityLabel = blue_dot_label;
  EXPECT_FALSE(toolbar_button_.hasBlueDot);
  EXPECT_EQ(toolbar_button_.accessibilityValue, nil);

  toolbar_button_.hasBlueDot = YES;
  EXPECT_TRUE(
      [toolbar_button_.accessibilityValue isEqualToString:blue_dot_label]);

  toolbar_button_.hasBlueDot = NO;
  EXPECT_EQ(toolbar_button_.accessibilityValue, nil);
}

// Checks that setting a new image loader block updates the image, when the
// image was already loaded.
TEST_F(ToolbarButtonTest, SetImageLoader_LoadedImage) {
  // Prepare the other image loader block.
  UIImage* other_image =
      SymbolWithPointSize(SymbolMailFill, kSymbolToolbarPointSize);
  __block bool called = false;
  auto other_image_loader = ^UIImage* {
    called = true;
    return other_image;
  };
  EXPECT_EQ(toolbar_button_.currentImage, image_loader_());
  EXPECT_NE(toolbar_button_.currentImage, other_image);
  EXPECT_FALSE(called);

  // Set the other image loader.
  [toolbar_button_ setImageLoader:other_image_loader];

  // Check that the other image loader has been called and `currentImage` is the
  // other image.
  EXPECT_TRUE(called);
  EXPECT_EQ(toolbar_button_.currentImage, other_image);
}

// Checks that setting a new image loader block doesn't update the image at
// first, but loads correctly the new image when requested.
TEST_F(ToolbarButtonTest, SetImageLoader_NotLoadedImage) {
  // Create a new button, whose image has not been loaded yet.
  UIImage* image = SymbolWithPointSize(SymbolMenu, kSymbolToolbarPointSize);
  toolbar_button_ = [[LegacyToolbarButton alloc] initWithImageLoader:^UIImage* {
    return image;
  }];
  // Prepare the other image loader block.
  UIImage* other_image =
      SymbolWithPointSize(SymbolMailFill, kSymbolToolbarPointSize);
  __block bool called = false;
  auto other_image_loader = ^UIImage* {
    called = true;
    return other_image;
  };
  EXPECT_EQ(toolbar_button_.currentImage, nil);
  EXPECT_NE(toolbar_button_.currentImage, other_image);
  EXPECT_FALSE(called);

  // Set the other image loader.
  [toolbar_button_ setImageLoader:other_image_loader];

  // Check that the other image loader has not yet been called and
  // `currentImage` is still nil.
  EXPECT_FALSE(called);
  EXPECT_EQ(toolbar_button_.currentImage, nil);

  // Force load the image.
  ForceLoadImage(toolbar_button_);

  // Check that the other image loader has been called and `currentImage` is the
  // other image.
  EXPECT_TRUE(called);
  EXPECT_EQ(toolbar_button_.currentImage, other_image);
}

// Tests that `locationBarBackgroundColorWithVisibility:` returns the cached
// dynamic color at full visibility (`1.0`), scales alpha for `< 1.0`, and
// resolves dynamically across light and dark `UITraitCollection`s.
TEST_F(ToolbarButtonTest,
       ToolbarConfigurationCachesBaseLocationBarBackgroundColor) {
  ToolbarConfiguration* config =
      [[ToolbarConfiguration alloc] initWithStyle:ToolbarStyle::kNormal];

  UIColor* full_visibility_first =
      [config locationBarBackgroundColorWithVisibility:1.0];
  UIColor* full_visibility_second =
      [config locationBarBackgroundColorWithVisibility:1.0];
  EXPECT_EQ(full_visibility_first, full_visibility_second);

  UIColor* hidden_first = [config locationBarBackgroundColorWithVisibility:0.0];
  UIColor* hidden_second =
      [config locationBarBackgroundColorWithVisibility:0.0];
  EXPECT_EQ(hidden_first, hidden_second);

  CGFloat alpha = -1.0;
  [[config locationBarBackgroundColorWithVisibility:0.25] getRed:nullptr
                                                           green:nullptr
                                                            blue:nullptr
                                                           alpha:&alpha];
  EXPECT_NEAR(0.25, alpha, 0.01);

  UITraitCollection* light_traits = [UITraitCollection
      traitCollectionWithUserInterfaceStyle:UIUserInterfaceStyleLight];
  UITraitCollection* dark_traits = [UITraitCollection
      traitCollectionWithUserInterfaceStyle:UIUserInterfaceStyleDark];
  UIColor* resolved_light =
      [full_visibility_first resolvedColorWithTraitCollection:light_traits];
  UIColor* resolved_dark =
      [full_visibility_first resolvedColorWithTraitCollection:dark_traits];
  EXPECT_FALSE([resolved_light isEqual:resolved_dark]);
}

// Tests that force-hiding a button doesn't release its layout guide when
// another view owns it.
TEST_F(ToolbarButtonTest, ForceHiddenKeepsOtherViewsGuide) {
  LayoutGuideCenter* layout_guide_center = [[LayoutGuideCenter alloc] init];
  toolbar_button_.layoutGuideCenter = layout_guide_center;
  toolbar_button_.guideName = kToolsMenuGuide;
  // Shown, the button takes its guide, then another view takes it.
  toolbar_button_.hiddenInCurrentSizeClass = NO;
  toolbar_button_.hiddenInCurrentState = NO;
  ASSERT_EQ(toolbar_button_,
            [layout_guide_center referencedViewUnderName:kToolsMenuGuide]);
  UIView* other_view = [[UIView alloc] init];
  [layout_guide_center referenceView:other_view underName:kToolsMenuGuide];

  toolbar_button_.forceHidden = YES;
  EXPECT_TRUE(toolbar_button_.hidden);
  EXPECT_EQ(other_view,
            [layout_guide_center referencedViewUnderName:kToolsMenuGuide]);
}

// Tests that a button stays hidden, without taking its layout guide, when it's
// no longer force-hidden but still hidden for its state or size class.
TEST_F(ToolbarButtonTest, UnforcedButtonStaysHiddenForStateOrSizeClass) {
  LayoutGuideCenter* layout_guide_center = [[LayoutGuideCenter alloc] init];
  toolbar_button_.layoutGuideCenter = layout_guide_center;
  toolbar_button_.guideName = kToolsMenuGuide;

  toolbar_button_.forceHidden = YES;
  toolbar_button_.hiddenInCurrentState = YES;
  toolbar_button_.forceHidden = NO;
  EXPECT_TRUE(toolbar_button_.hidden);
  EXPECT_FALSE([layout_guide_center referencedViewUnderName:kToolsMenuGuide]);

  toolbar_button_.forceHidden = YES;
  toolbar_button_.hiddenInCurrentState = NO;
  toolbar_button_.hiddenInCurrentSizeClass = YES;
  toolbar_button_.forceHidden = NO;
  EXPECT_TRUE(toolbar_button_.hidden);
  EXPECT_FALSE([layout_guide_center referencedViewUnderName:kToolsMenuGuide]);
}

// Tests that a button updates its visibility, both ways, when either of its own
// size classes changes, which can come after its toolbar's (e.g. when an iPhone
// Duo unfolds).
TEST_F(ToolbarButtonTest, VisibilityFollowsOwnSizeClassChanges) {
  toolbar_button_.visibilityMask =
      ToolbarComponentVisibilityCompactWidthRegularHeight;
  id<UITraitOverrides> trait_overrides = toolbar_button_.traitOverrides;
  trait_overrides.horizontalSizeClass = UIUserInterfaceSizeClassCompact;
  trait_overrides.verticalSizeClass = UIUserInterfaceSizeClassRegular;
  [toolbar_button_ updateTraitsIfNeeded];
  ASSERT_FALSE(toolbar_button_.hidden);

  trait_overrides.horizontalSizeClass = UIUserInterfaceSizeClassRegular;
  [toolbar_button_ updateTraitsIfNeeded];
  EXPECT_TRUE(toolbar_button_.hidden);

  trait_overrides.horizontalSizeClass = UIUserInterfaceSizeClassCompact;
  [toolbar_button_ updateTraitsIfNeeded];
  EXPECT_FALSE(toolbar_button_.hidden);

  trait_overrides.verticalSizeClass = UIUserInterfaceSizeClassCompact;
  [toolbar_button_ updateTraitsIfNeeded];
  EXPECT_TRUE(toolbar_button_.hidden);

  trait_overrides.verticalSizeClass = UIUserInterfaceSizeClassRegular;
  [toolbar_button_ updateTraitsIfNeeded];
  EXPECT_FALSE(toolbar_button_.hidden);
}
