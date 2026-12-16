// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_quick_actions_view_controller.h"

#import <UIKit/UIKit.h>

#import "base/strings/string_number_conversions.h"
#import "base/test/scoped_feature_list.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_constants.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_feature.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "ui/base/l10n/l10n_util_mac.h"

namespace {

using chrome_test_util::FindViewByClass;
using chrome_test_util::FindViewById;
using l10n_util::GetNSString;

// Test fixture for `NewTabPageQuickActionsViewController`.
class NewTabPageQuickActionsViewControllerTest : public PlatformTest {
 protected:
  NewTabPageQuickActionsViewController* CreateAndConfigureViewController() {
    NewTabPageQuickActionsViewController* view_controller =
        [[NewTabPageQuickActionsViewController alloc] init];
    [view_controller setAIMTitle:@"AI Mode"
                            icon:[[UIImage alloc] init]
              accessibilityLabel:@"AI Mode"];
    return view_controller;
  }
};

// Tests that the incognito button is visible by default and hidden when
// `setIncognitoAllowed:NO` is called after loading the view.
TEST_F(NewTabPageQuickActionsViewControllerTest,
       HidesIncognitoButtonWhenIncognitoDisallowed) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kAimButtonRefactor);

  NewTabPageQuickActionsViewController* view_controller =
      CreateAndConfigureViewController();
  [view_controller loadViewIfNeeded];

  UIButton* aim_button = FindViewById<UIButton>(view_controller.view,
                                                kNTPAIMQuickActionIdentifier);
  UIButton* incognito_button = FindViewById<UIButton>(
      view_controller.view, kNTPIncognitoQuickActionIdentifier);
  ASSERT_NE(nil, aim_button);
  ASSERT_NE(nil, incognito_button);
  EXPECT_FALSE(aim_button.hidden);
  EXPECT_FALSE(incognito_button.hidden);

  // Disabling incognito dynamically hides only the incognito button.
  [view_controller setIncognitoAllowed:NO];
  EXPECT_FALSE(aim_button.hidden);
  EXPECT_TRUE(incognito_button.hidden);

  // Re-enabling incognito shows the button again.
  [view_controller setIncognitoAllowed:YES];
  EXPECT_FALSE(aim_button.hidden);
  EXPECT_FALSE(incognito_button.hidden);
}

// Tests that calling `setIncognitoAllowed:NO` before `viewDidLoad` keeps the
// incognito button hidden in multi-chip `kAimButtonRefactor` arms as well.
TEST_F(NewTabPageQuickActionsViewControllerTest,
       HidesIncognitoButtonBeforeViewLoadsInMultiChipArm) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kAimButtonRefactor,
      {{kAimButtonRefactorArmParam,
        base::NumberToString(static_cast<int>(
            AimButtonRefactorArm::kImageGenerationQuickAction))}});

  NewTabPageQuickActionsViewController* view_controller =
      CreateAndConfigureViewController();
  [view_controller setIncognitoAllowed:NO];
  [view_controller setAIMImageGenerationAllowed:YES attachImagesAllowed:YES];
  [view_controller loadViewIfNeeded];

  UIButton* aim_button = FindViewById<UIButton>(view_controller.view,
                                                kNTPAIMQuickActionIdentifier);
  UIButton* image_gen_button = FindViewById<UIButton>(
      view_controller.view, kNTPAIMImageGenerationQuickActionIdentifier);
  UIButton* incognito_button = FindViewById<UIButton>(
      view_controller.view, kNTPIncognitoQuickActionIdentifier);
  ASSERT_NE(nil, aim_button);
  ASSERT_NE(nil, image_gen_button);
  ASSERT_NE(nil, incognito_button);

  EXPECT_FALSE(aim_button.hidden);
  EXPECT_FALSE(image_gen_button.hidden);
  EXPECT_TRUE(incognito_button.hidden);
}

// Tests that dynamically toggling `setIncognitoAllowed:` in Split Toolbar
// multi-chip mode updates visibility and stack distribution without Auto Layout
// conflicts.
TEST_F(NewTabPageQuickActionsViewControllerTest,
       UpdatesStackDistributionInSplitToolbarMultiChipArm) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kAimButtonRefactor,
      {{kAimButtonRefactorArmParam,
        base::NumberToString(static_cast<int>(
            AimButtonRefactorArm::kImageGenerationQuickAction))}});

  NewTabPageQuickActionsViewController* view_controller =
      CreateAndConfigureViewController();
  view_controller.traitOverrides.horizontalSizeClass =
      UIUserInterfaceSizeClassCompact;
  view_controller.traitOverrides.verticalSizeClass =
      UIUserInterfaceSizeClassRegular;
  [view_controller setAIMImageGenerationAllowed:YES attachImagesAllowed:YES];
  [view_controller loadViewIfNeeded];

  UIView* container = [[UIView alloc] initWithFrame:CGRectMake(0, 0, 390, 100)];
  view_controller.view.translatesAutoresizingMaskIntoConstraints = NO;
  [container addSubview:view_controller.view];
  [NSLayoutConstraint activateConstraints:@[
    [view_controller.view.leadingAnchor
        constraintEqualToAnchor:container.leadingAnchor],
    [view_controller.view.trailingAnchor
        constraintEqualToAnchor:container.trailingAnchor],
    [view_controller.view.topAnchor
        constraintEqualToAnchor:container.topAnchor],
  ]];
  [container layoutIfNeeded];

  UIStackView* stack_view = FindViewByClass<UIStackView>(view_controller.view);
  UIButton* aim_button = FindViewById<UIButton>(view_controller.view,
                                                kNTPAIMQuickActionIdentifier);
  UIButton* image_gen_button = FindViewById<UIButton>(
      view_controller.view, kNTPAIMImageGenerationQuickActionIdentifier);
  UIButton* incognito_button = FindViewById<UIButton>(
      view_controller.view, kNTPIncognitoQuickActionIdentifier);
  ASSERT_NE(nil, stack_view);
  ASSERT_NE(nil, aim_button);
  ASSERT_NE(nil, image_gen_button);
  ASSERT_NE(nil, incognito_button);

  EXPECT_EQ(UIStackViewDistributionFill, stack_view.distribution);
  EXPECT_FALSE(incognito_button.hidden);

  [view_controller setIncognitoAllowed:NO];
  [container layoutIfNeeded];
  EXPECT_TRUE(incognito_button.hidden);
  EXPECT_FALSE(aim_button.hidden);
  EXPECT_FALSE(image_gen_button.hidden);
  EXPECT_EQ(UIStackViewDistributionFillEqually, stack_view.distribution);
  EXPECT_GT(aim_button.frame.size.width, 0.0);

  [view_controller setIncognitoAllowed:YES];
  [container layoutIfNeeded];
  EXPECT_FALSE(incognito_button.hidden);
  EXPECT_EQ(UIStackViewDistributionFill, stack_view.distribution);
  EXPECT_GT(incognito_button.frame.size.width, 0.0);
}

// Tests that with `kAimButtonRefactor` in the `kGenerateAndAttachQuickActions`
// arm, the attach image button uses the truncated title when three or more
// buttons are visible in regular width and reverts to the full title when fewer
// than three buttons are visible.
TEST_F(NewTabPageQuickActionsViewControllerTest,
       UsesTruncatedAttachImageTitleWithThreeVisibleButtons) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kAimButtonRefactor,
      {{kAimButtonRefactorArmParam,
        base::NumberToString(static_cast<int>(
            AimButtonRefactorArm::kGenerateAndAttachQuickActions))}});

  NewTabPageQuickActionsViewController* view_controller =
      CreateAndConfigureViewController();
  id<UITraitOverrides> trait_overrides = view_controller.traitOverrides;
  trait_overrides.horizontalSizeClass = UIUserInterfaceSizeClassRegular;
  trait_overrides.verticalSizeClass = UIUserInterfaceSizeClassRegular;
  [view_controller setAIMImageGenerationAllowed:YES attachImagesAllowed:YES];
  [view_controller loadViewIfNeeded];

  UIButton* attach_image_button = FindViewById<UIButton>(
      view_controller.view, kNTPAIMAttachImageQuickActionIdentifier);
  ASSERT_NE(nil, attach_image_button);
  EXPECT_FALSE(attach_image_button.hidden);
  EXPECT_NSEQ(GetNSString(IDS_IOS_NTP_QUICK_ACTIONS_ADD_TRUNCATED),
              attach_image_button.configuration.attributedTitle.string);
  EXPECT_NSEQ(GetNSString(IDS_IOS_ACCNAME_NTP_ATTACH_IMAGE),
              attach_image_button.accessibilityLabel);

  // Hiding image generation leaves two visible buttons, restoring the full
  // title.
  [view_controller setAIMImageGenerationAllowed:NO attachImagesAllowed:YES];
  EXPECT_FALSE(attach_image_button.hidden);
  EXPECT_NSEQ(GetNSString(IDS_IOS_NTP_QUICK_ACTIONS_ADD),
              attach_image_button.configuration.attributedTitle.string);

  // Re-enabling image generation restores three visible buttons and the
  // truncated title.
  [view_controller setAIMImageGenerationAllowed:YES attachImagesAllowed:YES];
  EXPECT_NSEQ(GetNSString(IDS_IOS_NTP_QUICK_ACTIONS_ADD_TRUNCATED),
              attach_image_button.configuration.attributedTitle.string);
}

// Tests that with `kAimButtonRefactor` in the `kGenerateAndAttachQuickActions`
// arm and Split Toolbar mode, trailing buttons keep their titles hidden when
// three buttons are visible while the AI Mode button remains titled, and
// dropping to two visible buttons shows the full attach image title.
TEST_F(NewTabPageQuickActionsViewControllerTest,
       KeepsAttachImageTitleHiddenInSplitToolbarWithThreeVisibleButtons) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kAimButtonRefactor,
      {{kAimButtonRefactorArmParam,
        base::NumberToString(static_cast<int>(
            AimButtonRefactorArm::kGenerateAndAttachQuickActions))}});

  NewTabPageQuickActionsViewController* view_controller =
      CreateAndConfigureViewController();
  id<UITraitOverrides> trait_overrides = view_controller.traitOverrides;
  trait_overrides.horizontalSizeClass = UIUserInterfaceSizeClassCompact;
  trait_overrides.verticalSizeClass = UIUserInterfaceSizeClassRegular;
  [view_controller setAIMImageGenerationAllowed:YES attachImagesAllowed:YES];
  [view_controller loadViewIfNeeded];

  UIView* view = view_controller.view;
  UIButton* aim_button =
      FindViewById<UIButton>(view, kNTPAIMQuickActionIdentifier);
  UIButton* attach_image_button =
      FindViewById<UIButton>(view, kNTPAIMAttachImageQuickActionIdentifier);
  UIButton* image_gen_button =
      FindViewById<UIButton>(view, kNTPAIMImageGenerationQuickActionIdentifier);
  ASSERT_NE(nil, aim_button);
  ASSERT_NE(nil, attach_image_button);
  ASSERT_NE(nil, image_gen_button);

  EXPECT_NSEQ(@"AI Mode", aim_button.configuration.attributedTitle.string);
  EXPECT_EQ(nil, attach_image_button.configuration.attributedTitle);
  EXPECT_EQ(nil, image_gen_button.configuration.attributedTitle);

  // Transitioning from Split Toolbar mode to regular width reveals the
  // truncated title while three buttons remain visible.
  trait_overrides.horizontalSizeClass = UIUserInterfaceSizeClassRegular;
  [view_controller updateTraitsIfNeeded];
  EXPECT_NSEQ(GetNSString(IDS_IOS_NTP_QUICK_ACTIONS_ADD_TRUNCATED),
              attach_image_button.configuration.attributedTitle.string);

  // Transitioning back to Split Toolbar mode hides trailing button titles
  // again.
  trait_overrides.horizontalSizeClass = UIUserInterfaceSizeClassCompact;
  [view_controller updateTraitsIfNeeded];
  EXPECT_EQ(nil, attach_image_button.configuration.attributedTitle);
  EXPECT_EQ(nil, image_gen_button.configuration.attributedTitle);

  // With only two visible buttons in Split Toolbar mode, titles are shown and
  // the attach image button uses its full title.
  [view_controller setAIMImageGenerationAllowed:NO attachImagesAllowed:YES];
  EXPECT_NSEQ(GetNSString(IDS_IOS_NTP_QUICK_ACTIONS_ADD),
              attach_image_button.configuration.attributedTitle.string);
}

}  // namespace
