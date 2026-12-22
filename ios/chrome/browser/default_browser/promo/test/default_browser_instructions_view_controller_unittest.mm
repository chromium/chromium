// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/default_browser/promo/ui/default_browser_instructions_view_controller.h"

#import "base/i18n/test/scoped_rtl_for_testing.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/common/ui/button_stack/button_stack_constants.h"
#import "ios/chrome/common/ui/instruction_view/instruction_view.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/public/provider/chrome/browser/lottie/lottie_animation_api.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "ui/base/device_form_factor.h"
#import "ui/base/l10n/l10n_util.h"

using DefaultBrowserInstructionsViewControllerTest = PlatformTest;

namespace {

UIView* GetAnimationSubview(UIView* view) {
  return chrome_test_util::FindViewById(
      view, kDefaultBrowserInstructionsViewAnimationViewId);
}

UIView* GetDarkAnimationSubview(UIView* view) {
  return chrome_test_util::FindViewById(
      view, kDefaultBrowserInstructionsViewDarkAnimationViewId);
}

bool HasTitle(UIView* view) {
  return chrome_test_util::FindLabelWithText(
             view, l10n_util::GetNSString(
                       IDS_IOS_DEFAULT_BROWSER_VIDEO_PROMO_TITLE_TEXT)) != nil;
}

bool HasSubTitle(UIView* view) {
  int subtitle_id =
      IsDefaultAppsDestinationAvailable()
          ? IDS_IOS_DEFAULT_BROWSER_VIDEO_PROMO_DEFAULT_APPS_SUBTITLE_TEXT
          : IDS_IOS_DEFAULT_BROWSER_VIDEO_PROMO_SUBTITLE_TEXT;
  return chrome_test_util::FindLabelWithText(
             view, l10n_util::GetNSString(subtitle_id)) != nil;
}

bool HasInstructionSteps(UIView* view) {
  return chrome_test_util::FindViewByClass<InstructionView>(view) != nil;
}

bool HasPrimaryActionButton(UIView* view) {
  UIView* button = chrome_test_util::FindViewById(
      view, kButtonStackPrimaryActionAccessibilityIdentifier);
  return button && !button.hidden;
}

bool HasSecondaryActionButton(UIView* view) {
  UIView* button = chrome_test_util::FindViewById(
      view, kButtonStackSecondaryActionAccessibilityIdentifier);
  return button && !button.hidden;
}

bool HasTertiaryActionButton(UIView* view) {
  UIView* button = chrome_test_util::FindViewById(
      view, kButtonStackTertiaryActionAccessibilityIdentifier);
  return button && !button.hidden;
}

}  // namespace

// Test view creation with subtitle.
TEST_F(DefaultBrowserInstructionsViewControllerTest,
       CreateViewWithSubtitleTest) {
  DefaultBrowserInstructionsViewController* instructionsViewController =
      [[DefaultBrowserInstructionsViewController alloc]
          initWithDismissButton:NO
                       hasSteps:NO
                      titleText:nil];
  UIView* view = instructionsViewController.view;
  ASSERT_NE(instructionsViewController, nil);
  EXPECT_TRUE(HasTitle(view));
  EXPECT_TRUE(HasSubTitle(view));
  EXPECT_FALSE(HasInstructionSteps(view));
  EXPECT_TRUE(HasPrimaryActionButton(view));
  EXPECT_FALSE(HasSecondaryActionButton(view));
  EXPECT_FALSE(HasTertiaryActionButton(view));
}

// Test view creation with instruction steps.
TEST_F(DefaultBrowserInstructionsViewControllerTest, CreateViewWithStepsTest) {
  DefaultBrowserInstructionsViewController* instructionsViewController =
      [[DefaultBrowserInstructionsViewController alloc]
          initWithDismissButton:NO
                       hasSteps:YES
                      titleText:nil];
  UIView* view = instructionsViewController.view;
  ASSERT_NE(instructionsViewController, nil);
  EXPECT_TRUE(HasTitle(view));
  EXPECT_FALSE(HasSubTitle(view));
  EXPECT_TRUE(HasInstructionSteps(view));
  EXPECT_TRUE(HasPrimaryActionButton(view));
  EXPECT_FALSE(HasSecondaryActionButton(view));
  EXPECT_FALSE(HasTertiaryActionButton(view));
}

// Test view creation with secondary button.
TEST_F(DefaultBrowserInstructionsViewControllerTest,
       CreateViewWithSecondaryButtonTest) {
  DefaultBrowserInstructionsViewController* instructionsViewController =
      [[DefaultBrowserInstructionsViewController alloc]
          initWithDismissButton:YES
                       hasSteps:NO
                      titleText:nil];
  UIView* view = instructionsViewController.view;
  ASSERT_NE(instructionsViewController, nil);
  EXPECT_TRUE(HasTitle(view));
  EXPECT_TRUE(HasSubTitle(view));
  EXPECT_FALSE(HasInstructionSteps(view));
  EXPECT_TRUE(HasPrimaryActionButton(view));
  EXPECT_TRUE(HasSecondaryActionButton(view));
  EXPECT_FALSE(HasTertiaryActionButton(view));
}

// Tests that the animation uses dynamic colors instead of a separate dark mode
// animation.
TEST_F(DefaultBrowserInstructionsViewControllerTest, AnimationViewTest) {
  DefaultBrowserInstructionsViewController* instructionsViewController =
      [[DefaultBrowserInstructionsViewController alloc]
          initWithDismissButton:YES
                       hasSteps:NO
                      titleText:nil];
  UIView* view = instructionsViewController.view;
  ASSERT_NE(instructionsViewController, nil);

  UIView* animationView = GetAnimationSubview(view);
  ASSERT_NE(animationView, nil);
  EXPECT_FALSE(animationView.hidden);
  EXPECT_EQ(GetDarkAnimationSubview(view), nil);
}

// Tests that the RTL Default Apps destination animation uses dynamic colors
// instead of a separate dark mode animation.
TEST_F(DefaultBrowserInstructionsViewControllerTest,
       RtlDefaultAppsDestinationAnimationUsesDynamicColors) {
  if (!IsDefaultAppsDestinationAvailable()) {
    GTEST_SKIP() << "Requires iOS 18.3+ for the Default Apps destination.";
  }
  base::i18n::ScopedRTLForTesting scoped_rtl(/*rtl=*/true);
  DefaultBrowserInstructionsViewController* instructions_view_controller =
      [[DefaultBrowserInstructionsViewController alloc]
          initWithDismissButton:YES
                       hasSteps:NO
                      titleText:nil];
  UIView* view = instructions_view_controller.view;
  ASSERT_NE(instructions_view_controller, nil);

  UIView* animation_view = GetAnimationSubview(view);
  ASSERT_NE(animation_view, nil);
  EXPECT_FALSE(animation_view.hidden);
  EXPECT_EQ(GetDarkAnimationSubview(view), nil);
}

// Tests that the RTL Default Browser App destination animation still uses a
// separate dark mode animation on iPhone.
TEST_F(DefaultBrowserInstructionsViewControllerTest,
       RtlDefaultBrowserAppDestinationAnimationUsesDarkModeAnimation) {
  if (IsDefaultAppsDestinationAvailable()) {
    GTEST_SKIP() << "iOS 18.3+ uses the Default Apps destination.";
  }
  if (ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_TABLET) {
    GTEST_SKIP() << "The iPad animations use dynamic colors.";
  }
  base::i18n::ScopedRTLForTesting scoped_rtl(/*rtl=*/true);
  DefaultBrowserInstructionsViewController* instructions_view_controller =
      [[DefaultBrowserInstructionsViewController alloc]
          initWithDismissButton:YES
                       hasSteps:NO
                      titleText:nil];
  UIView* view = instructions_view_controller.view;
  ASSERT_NE(instructions_view_controller, nil);

  EXPECT_NE(GetAnimationSubview(view), nil);
  EXPECT_NE(GetDarkAnimationSubview(view), nil);
}

// Tests that at an accessibility Dynamic Type size, the animation hides and
// the title moves up to leave room for the scrollable content, and that the
// animation is shown again at the default size.
TEST_F(DefaultBrowserInstructionsViewControllerTest,
       HidesAnimationAtAccessibilityDynamicType) {
  ScopedKeyWindow scoped_key_window;
  UIWindow* window = scoped_key_window.Get();
  window.frame = CGRectMake(0, 0, 393, 852);
  window.traitOverrides.userInterfaceStyle = UIUserInterfaceStyleLight;
  window.traitOverrides.preferredContentSizeCategory =
      UIContentSizeCategoryAccessibilityExtraExtraExtraLarge;

  DefaultBrowserInstructionsViewController* view_controller =
      [[DefaultBrowserInstructionsViewController alloc]
          initWithDismissButton:YES
                       hasSteps:YES
                      titleText:nil];
  window.rootViewController = view_controller;
  [window layoutIfNeeded];

  // The animation should hide at accessibility text sizes so the title and
  // steps remain readable inside the scroll view.
  UIView* animation_view = GetAnimationSubview(view_controller.view);
  ASSERT_NE(animation_view, nil);
  EXPECT_TRUE(animation_view.hidden);

  // The title should move up into the space previously occupied by the
  // animation.
  UILabel* title_label = chrome_test_util::FindLabelWithText(
      view_controller.view,
      l10n_util::GetNSString(IDS_IOS_DEFAULT_BROWSER_VIDEO_PROMO_TITLE_TEXT));
  ASSERT_NE(title_label, nil);
  CGRect title_frame = [title_label convertRect:title_label.bounds
                                         toView:view_controller.view];
  EXPECT_LT(CGRectGetMinY(title_frame),
            CGRectGetMidY(view_controller.view.bounds));

  // Switching back to the default content size category should show the
  // animation again.
  window.traitOverrides.preferredContentSizeCategory =
      UIContentSizeCategoryLarge;
  [window layoutIfNeeded];
  EXPECT_FALSE(animation_view.hidden);
}
