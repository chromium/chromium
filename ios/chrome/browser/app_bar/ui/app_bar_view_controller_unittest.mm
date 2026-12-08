// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/app_bar/ui/app_bar_view_controller.h"

#import <utility>
#import <vector>

#import "base/test/metrics/user_action_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "ios/chrome/browser/app_bar/ui/app_bar_background_view.h"
#import "ios/chrome/browser/app_bar/ui/app_bar_constants.h"
#import "ios/chrome/browser/app_bar/ui/app_bar_consumer.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/layout_state_test_passkey_factory.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/scene_layout_state.h"
#import "ios/chrome/browser/shared/public/commands/actor_overlay_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/util/disabled_buttons_tap_gesture_recognizer.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/grit/ios_strings.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util_mac.h"

@interface AppBarViewController (Testing) <UIContextMenuInteractionDelegate>
- (void)didTapDisabledNavigationButton;
@end

namespace {

using layout_state::LayoutStateTestPassKeyFactory;

// Narrow frame size used to force button title truncation.
constexpr CGRect kNarrowAppBarFrame = {{0, 0}, {100, 50}};
// Enabled and dimmed button opacities.
constexpr CGFloat kEnabledAlpha = 1.0;
constexpr CGFloat kDisabledAlpha = 0.5;

// Configures feature overrides before `base::test::TaskEnvironment` starts
// worker threads and tears them down after they finish.
class AppBarViewControllerFeatureState {
 protected:
  explicit AppBarViewControllerFeatureState(
      std::vector<base::test::FeatureRef> disabled_features) {
    if (!disabled_features.empty()) {
      scoped_feature_list_.InitWithFeatures({}, disabled_features);
    }
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Tests for the AppBarViewController state.
class AppBarViewControllerTest : private AppBarViewControllerFeatureState,
                                 public PlatformTest {
 protected:
  explicit AppBarViewControllerTest(
      std::vector<base::test::FeatureRef> disabled_features = {})
      : AppBarViewControllerFeatureState(std::move(disabled_features)) {}

  void SetUp() override {
    PlatformTest::SetUp();
    layout_state_ = [[SceneLayoutState alloc] init];
    [layout_state_
        setAppBarPosition:AppBarPosition::kBottom
                  passKey:LayoutStateTestPassKeyFactory::CreateSceneKey()];
    view_controller_ = [[AppBarViewController alloc] init];
    view_controller_.layoutState = layout_state_;
    [view_controller_ view];
  }

  void TearDown() override {
    view_controller_ = nil;
    layout_state_ = nil;
    PlatformTest::TearDown();
  }

  base::test::TaskEnvironment task_environment_;
  AppBarViewController* view_controller_;
  SceneLayoutState* layout_state_;

  // Helper to access the private `_openNewTabButton` ivar using KVC.
  UIButton* openNewTabButton() {
    return [view_controller_ valueForKey:@"openNewTabButton"];
  }

  // Helper to access the private `_tabGridButton` ivar using KVC.
  UIButton* tabGridButton() {
    return [view_controller_ valueForKey:@"tabGridButton"];
  }

  // Helper to access the private `_assistantButton` ivar using KVC.
  UIButton* assistantButton() {
    return [view_controller_ valueForKey:@"assistantButton"];
  }

  // Helper to access the private `_assistantHighlightView` ivar using KVC.
  UIView* assistantHighlightView() {
    return [view_controller_ valueForKey:@"assistantHighlightView"];
  }

  // Helper to access the private `_tabGridSymbolView` ivar using KVC.
  UIImageView* tabGridSymbolView() {
    return [view_controller_ valueForKey:@"tabGridSymbolView"];
  }
};

// Tests for the 3-button App Bar layout (button titles and bottom inset).
class AppBarViewControllerThreeButtonTest : public AppBarViewControllerTest {
 protected:
  AppBarViewControllerThreeButtonTest()
      : AppBarViewControllerTest({kFiveButtonAppBarLayout}) {}
};

// Tests that the new tab button shows the menu as primary action when the
// tab groups page is visible in the tab grid.
TEST_F(AppBarViewControllerTest, TestShowsMenuAsPrimaryActionForTabGroupsPage) {
  [view_controller_ setTabGroupsPageVisible:YES];
  EXPECT_TRUE(openNewTabButton().showsMenuAsPrimaryAction);

  [view_controller_ setTabGroupsPageVisible:NO];
  EXPECT_FALSE(openNewTabButton().showsMenuAsPrimaryAction);
}

// Tests that the new tab button shows the menu as primary action when a
// tab group is visible in the tab grid.
TEST_F(AppBarViewControllerTest,
       TestShowsMenuAsPrimaryActionForTabGroupVisible) {
  [view_controller_ setTabGridVisible:YES];
  [view_controller_ setTabGroupVisible:YES];
  EXPECT_TRUE(openNewTabButton().showsMenuAsPrimaryAction);

  [view_controller_ setTabGroupVisible:NO];
  EXPECT_FALSE(openNewTabButton().showsMenuAsPrimaryAction);
}

// Tests that the new tab button does NOT show the menu as primary action when a
// tab group is visible but we are not in the tab grid (e.g. browsing).
TEST_F(AppBarViewControllerTest,
       TestShowsMenuAsPrimaryActionForTabGroupVisibleButGridHidden) {
  [view_controller_ setTabGridVisible:NO];
  [view_controller_ setTabGroupVisible:YES];
  EXPECT_FALSE(openNewTabButton().showsMenuAsPrimaryAction);
}

// Tests that rotation toggles stack view distribution, width constraints, and
// spacers.
TEST_F(AppBarViewControllerTest,
       TestRotationTogglesDistributionConstraintsAndSpacers) {
  [view_controller_ updateForAngle:0];

  UIStackView* stackView = [view_controller_ valueForKey:@"stackView"];
  NSArray<NSLayoutConstraint*>* buttonWidthConstraints =
      [view_controller_ valueForKey:@"buttonWidthConstraints"];
  UIView* spacer1 = [view_controller_ valueForKey:@"_leadingSpacer"];
  UIView* spacer2 = [view_controller_ valueForKey:@"_trailingSpacer"];

  EXPECT_EQ(stackView.distribution, UIStackViewDistributionFillEqually);
  for (NSLayoutConstraint* constraint in buttonWidthConstraints) {
    EXPECT_FALSE(constraint.active);
  }
  EXPECT_TRUE(spacer1.hidden);
  EXPECT_TRUE(spacer2.hidden);

  [view_controller_ updateForAngle:M_PI_2];

  EXPECT_EQ(stackView.distribution, UIStackViewDistributionEqualSpacing);
  for (NSLayoutConstraint* constraint in buttonWidthConstraints) {
    EXPECT_TRUE(constraint.active);
  }
  EXPECT_FALSE(spacer1.hidden);
  EXPECT_FALSE(spacer2.hidden);
}

// Tests that rotation updates the stack view bottom constraint.
TEST_F(AppBarViewControllerThreeButtonTest,
       TestRotationUpdatesStackViewConstraints) {
  [view_controller_ updateForAngle:0];

  NSLayoutConstraint* bottomConstraint =
      [view_controller_ valueForKey:@"stackViewBottomConstraint"];

  EXPECT_EQ(bottomConstraint.constant, 0.0);

  [view_controller_ updateForAngle:M_PI_2];

  EXPECT_EQ(bottomConstraint.constant, 0.0);
}

// Tests that the initial angle update defers layout to the next layout pass,
// while subsequent angle changes lay out synchronously.
TEST_F(AppBarViewControllerTest, TestInitialAngleUpdateDefersLayout) {
  [view_controller_ updateForAngle:0];
  EXPECT_TRUE(view_controller_.view.layer.needsLayout);

  [view_controller_.view layoutIfNeeded];
  [view_controller_ updateForAngle:M_PI_2];
  EXPECT_FALSE(view_controller_.view.layer.needsLayout);
}

// Tests that rotation updates the height constraint dynamically.
TEST_F(AppBarViewControllerTest, TestRotationUpdatesHeightConstraint) {
  [view_controller_ updateForAngle:0];

  NSLayoutConstraint* heightConstraint =
      [view_controller_ valueForKey:@"heightConstraint"];

  EXPECT_EQ(heightConstraint.constant, AppBarHeightPortrait());

  [view_controller_ updateForAngle:M_PI_2];

  EXPECT_EQ(heightConstraint.constant, AppBarHeightLandscape());
}

// Tests that the tab grid button's image color transformer always returns clear
// color.
TEST_F(AppBarViewControllerTest, TestTabGridButtonImageIsClear) {
  UIButton* button = tabGridButton();
  ASSERT_NE(button, nil);

  // Test normal state.
  [button setNeedsUpdateConfiguration];
  [button layoutIfNeeded];

  UIButtonConfiguration* config = button.configuration;
  ASSERT_NE(config, nil);
  ASSERT_NE(config.imageColorTransformer, nil);
  EXPECT_EQ(config.imageColorTransformer(UIColor.whiteColor),
            UIColor.clearColor);

  // Test highlighted state.
  button.highlighted = YES;
  [button setNeedsUpdateConfiguration];
  [button layoutIfNeeded];

  config = button.configuration;
  ASSERT_NE(config, nil);
  ASSERT_NE(config.imageColorTransformer, nil);
  EXPECT_EQ(config.imageColorTransformer(UIColor.whiteColor),
            UIColor.clearColor);

  // Test disabled state.
  button.highlighted = NO;
  button.enabled = NO;
  [button setNeedsUpdateConfiguration];
  [button layoutIfNeeded];

  config = button.configuration;
  ASSERT_NE(config, nil);
  ASSERT_NE(config.imageColorTransformer, nil);
  EXPECT_EQ(config.imageColorTransformer(UIColor.whiteColor),
            UIColor.clearColor);
}

// Tests that the menu property on the new tab button is managed correctly.
TEST_F(AppBarViewControllerTest, TestNewTabButtonMenuManagement) {
  UIMenu* dummyMenu = [UIMenu menuWithTitle:@"Test" children:@[]];

  // Set the menu.
  [view_controller_ setMenu:dummyMenu forButtonType:AppBarButtonTypeNewTab];

  // By default, `showsMenuAsPrimaryAction` is NO, so the button's menu should
  // be nil.
  EXPECT_FALSE(openNewTabButton().showsMenuAsPrimaryAction);
  EXPECT_NSEQ(openNewTabButton().menu, nil);

  // When tab groups page is visible, `showsMenuAsPrimaryAction` is YES, so the
  // button's menu should be set.
  [view_controller_ setTabGroupsPageVisible:YES];
  EXPECT_TRUE(openNewTabButton().showsMenuAsPrimaryAction);
  EXPECT_NSEQ(openNewTabButton().menu, dummyMenu);

  // When tab groups page is hidden again, `showsMenuAsPrimaryAction` is NO, so
  // the button's menu should be nil.
  [view_controller_ setTabGroupsPageVisible:NO];
  EXPECT_FALSE(openNewTabButton().showsMenuAsPrimaryAction);
  EXPECT_NSEQ(openNewTabButton().menu, nil);

  // When tab grid and tab group are visible, `showsMenuAsPrimaryAction` is YES,
  // so the button's menu should be set.
  [view_controller_ setTabGridVisible:YES];
  [view_controller_ setTabGroupVisible:YES];
  EXPECT_TRUE(openNewTabButton().showsMenuAsPrimaryAction);
  EXPECT_NSEQ(openNewTabButton().menu, dummyMenu);

  // When tab group is hidden, `showsMenuAsPrimaryAction` is NO, so the
  // button's menu should be nil.
  [view_controller_ setTabGroupVisible:NO];
  EXPECT_FALSE(openNewTabButton().showsMenuAsPrimaryAction);
  EXPECT_NSEQ(openNewTabButton().menu, nil);
}

// Tests that the assistant button highlight state toggles the custom highlight
// view and does not set the button background color.
TEST_F(AppBarViewControllerTest, TestAssistantButtonHighlightState) {
  UIButton* button = assistantButton();
  ASSERT_NE(button, nil);

  // Initially not highlighted.
  [view_controller_ setAssistantButtonState:AppBarAssistantButtonState::kAsk
                                highlighted:NO
                                    enabled:YES
                                     avatar:nil
                                   signedIn:NO];
  [button setNeedsUpdateConfiguration];
  [button layoutIfNeeded];

  UIView* highlightView = assistantHighlightView();
  // It might be nil if not created yet.
  if (highlightView) {
    EXPECT_EQ(highlightView.alpha, 0.0);
  }
  EXPECT_FALSE(button.accessibilityTraits & UIAccessibilityTraitSelected);

  // Highlighted.
  [view_controller_ setAssistantButtonState:AppBarAssistantButtonState::kAsk
                                highlighted:YES
                                    enabled:YES
                                     avatar:nil
                                   signedIn:NO];
  [button setNeedsUpdateConfiguration];
  [button layoutIfNeeded];

  highlightView = assistantHighlightView();
  ASSERT_NE(highlightView, nil);
  EXPECT_EQ(highlightView.alpha, 1.0);
  EXPECT_FALSE(button.accessibilityTraits & UIAccessibilityTraitSelected);

  // Verify button background color is clearColor, and highlightView is a
  // 36x36 circular subview using the shared circle background color.
  UIButtonConfiguration* config = button.configuration;
  EXPECT_TRUE(config.background.backgroundColor == [UIColor clearColor]);
  EXPECT_EQ(highlightView.superview, button);
  EXPECT_EQ(highlightView.bounds.size.width, 36.0);
  EXPECT_EQ(highlightView.bounds.size.height, 36.0);
  EXPECT_EQ(highlightView.layer.cornerRadius, 18.0);
  EXPECT_TRUE(highlightView.layer.masksToBounds);
  UITraitCollection* light_traits = [UITraitCollection
      traitCollectionWithUserInterfaceStyle:UIUserInterfaceStyleLight];
  UITraitCollection* dark_traits = [UITraitCollection
      traitCollectionWithUserInterfaceStyle:UIUserInterfaceStyleDark];
  EXPECT_NSEQ([highlightView.backgroundColor
                  resolvedColorWithTraitCollection:light_traits],
              [UIColor.blackColor colorWithAlphaComponent:0.07]);
  EXPECT_NSEQ([highlightView.backgroundColor
                  resolvedColorWithTraitCollection:dark_traits],
              [UIColor.blackColor colorWithAlphaComponent:0.25]);

  // Not highlighted again.
  [view_controller_ setAssistantButtonState:AppBarAssistantButtonState::kAsk
                                highlighted:NO
                                    enabled:YES
                                     avatar:nil
                                   signedIn:NO];
  [button setNeedsUpdateConfiguration];
  [button layoutIfNeeded];

  EXPECT_EQ(highlightView.alpha, 0.0);
  EXPECT_FALSE(button.accessibilityTraits & UIAccessibilityTraitSelected);
}

// Tests that the assistant button in `kAccount` state sets the correct image
// and hides the title in the default 5-button layout, while preserving
// accessibility labels and matching avatar size to the symbol.
TEST_F(AppBarViewControllerTest, TestFiveButtonAssistantButtonStates) {
  UIButton* button = assistantButton();
  ASSERT_NE(button, nil);

  // Signed-out account state.
  [view_controller_ setAssistantButtonState:AppBarAssistantButtonState::kAccount
                                highlighted:NO
                                    enabled:YES
                                     avatar:nil
                                   signedIn:NO];
  [button setNeedsUpdateConfiguration];
  [button layoutIfNeeded];
  EXPECT_EQ(button.configuration.title, nil);
  EXPECT_NE(button.configuration.image, nil);
  EXPECT_NSEQ(button.accessibilityLabel,
              l10n_util::GetNSString(IDS_IOS_APP_BAR_SIGN_IN));
  CGSize symbol_size = button.configuration.image.size;

  // Signed-in account state with avatar resized to match symbol dimensions.
  UIGraphicsImageRenderer* renderer =
      [[UIGraphicsImageRenderer alloc] initWithSize:CGSizeMake(10, 10)];
  UIImage* mock_avatar =
      [renderer imageWithActions:^(UIGraphicsImageRendererContext* context){
      }];
  [view_controller_ setAssistantButtonState:AppBarAssistantButtonState::kAccount
                                highlighted:NO
                                    enabled:YES
                                     avatar:mock_avatar
                                   signedIn:YES];
  [button setNeedsUpdateConfiguration];
  [button layoutIfNeeded];
  EXPECT_EQ(button.configuration.title, nil);
  ASSERT_NE(button.configuration.image, nil);
  EXPECT_EQ(button.configuration.image.size.width, symbol_size.width);
  EXPECT_EQ(button.configuration.image.size.height, symbol_size.height);

  // Incognito account accessibility label.
  [view_controller_ setIncognito:YES];
  [button setNeedsUpdateConfiguration];
  [button layoutIfNeeded];
  EXPECT_EQ(button.configuration.title, nil);
  EXPECT_NSEQ(button.accessibilityLabel,
              l10n_util::GetNSString(IDS_IOS_APP_BAR_ACCOUNT));
  [view_controller_ setIncognito:NO];

  // AIM state.
  [view_controller_ setAssistantButtonState:AppBarAssistantButtonState::kAIM
                                highlighted:NO
                                    enabled:YES
                                     avatar:nil
                                   signedIn:NO];
  [button setNeedsUpdateConfiguration];
  [button layoutIfNeeded];
  EXPECT_EQ(button.configuration.title, nil);
  EXPECT_NE(button.configuration.image, nil);
  EXPECT_NSEQ(button.accessibilityLabel,
              l10n_util::GetNSString(IDS_IOS_APP_BAR_ASK_GOOGLE));

  // Lens state.
  [view_controller_ setAssistantButtonState:AppBarAssistantButtonState::kLens
                                highlighted:NO
                                    enabled:YES
                                     avatar:nil
                                   signedIn:NO];
  [button setNeedsUpdateConfiguration];
  [button layoutIfNeeded];
  EXPECT_EQ(button.configuration.title, nil);
  EXPECT_NE(button.configuration.image, nil);
}

// Tests that the assistant button in `kAccount` state sets the correct image
// and title.
TEST_F(AppBarViewControllerThreeButtonTest, TestAssistantButtonStateAccount) {
  UIButton* button = assistantButton();
  ASSERT_NE(button, nil);

  [view_controller_ setAssistantButtonState:AppBarAssistantButtonState::kAccount
                                highlighted:NO
                                    enabled:YES
                                     avatar:nil
                                   signedIn:NO];
  [button setNeedsUpdateConfiguration];
  [button layoutIfNeeded];

  UIButtonConfiguration* config = button.configuration;
  EXPECT_NSEQ(config.title, l10n_util::GetNSString(IDS_IOS_APP_BAR_SIGN_IN));
  EXPECT_NE(config.image, nil);
}

// Tests that the assistant button in `kAccount` state sets the avatar image
// sized to match the reference symbol so its label aligns vertically with the
// other buttons.
TEST_F(AppBarViewControllerThreeButtonTest,
       TestAssistantButtonStateAccountWithAvatar) {
  UIButton* button = assistantButton();
  ASSERT_NE(button, nil);

  [view_controller_ setAssistantButtonState:AppBarAssistantButtonState::kAccount
                                highlighted:NO
                                    enabled:YES
                                     avatar:nil
                                   signedIn:NO];
  [button setNeedsUpdateConfiguration];
  [button layoutIfNeeded];
  CGSize symbol_size = button.configuration.image.size;

  UIGraphicsImageRenderer* renderer =
      [[UIGraphicsImageRenderer alloc] initWithSize:CGSizeMake(10, 10)];
  UIImage* mock_avatar =
      [renderer imageWithActions:^(UIGraphicsImageRendererContext* context){
          // Draw nothing, just want an empty image with size 10x10.
      }];

  [view_controller_ setAssistantButtonState:AppBarAssistantButtonState::kAccount
                                highlighted:NO
                                    enabled:YES
                                     avatar:mock_avatar
                                   signedIn:YES];
  [button setNeedsUpdateConfiguration];
  [button layoutIfNeeded];

  UIButtonConfiguration* config = button.configuration;
  EXPECT_NSEQ(config.title, l10n_util::GetNSString(IDS_IOS_APP_BAR_ACCOUNT));
  ASSERT_NE(config.image, nil);
  EXPECT_EQ(config.image.size.width, symbol_size.width);
  EXPECT_EQ(config.image.size.height, symbol_size.height);

  view_controller_.view.frame = CGRectMake(0, 0, 390, 80);
  [view_controller_.view setNeedsLayout];
  [view_controller_.view layoutIfNeeded];
  UIButton* new_tab_button = openNewTabButton();
  [button layoutIfNeeded];
  [new_tab_button layoutIfNeeded];
  CGRect assistant_title_frame =
      [button.titleLabel convertRect:button.titleLabel.bounds
                              toView:view_controller_.view];
  CGRect new_tab_title_frame =
      [new_tab_button.titleLabel convertRect:new_tab_button.titleLabel.bounds
                                      toView:view_controller_.view];
  EXPECT_NEAR(CGRectGetMinY(assistant_title_frame),
              CGRectGetMinY(new_tab_title_frame), 0.5);
  EXPECT_NEAR(CGRectGetMaxY(assistant_title_frame),
              CGRectGetMaxY(new_tab_title_frame), 0.5);
}

// Tests that the tab grid button has the correct accessibility label and
// selected traits based on tab grid visibility and tab group state.
TEST_F(AppBarViewControllerTest, TestTabGridButtonAccessibilityAndTraits) {
  UIButton* button = tabGridButton();
  ASSERT_NE(button, nil);

  // 1. By default, tab grid is not visible, and we are not in a tab group.
  [view_controller_ setTabGridVisible:NO];
  [view_controller_ setInTabGroup:NO];
  [button layoutIfNeeded];
  EXPECT_NSEQ(button.accessibilityLabel,
              l10n_util::GetNSString(IDS_IOS_APP_BAR_ALL_TABS));
  EXPECT_TRUE(button.accessibilityTraits & UIAccessibilityTraitButton);
  EXPECT_FALSE(button.accessibilityTraits & UIAccessibilityTraitSelected);

  // 2. Set tab grid visible.
  [view_controller_ setTabGridVisible:YES];
  [button layoutIfNeeded];
  EXPECT_NSEQ(button.accessibilityLabel,
              l10n_util::GetNSString(IDS_IOS_APP_BAR_ALL_TABS));
  EXPECT_TRUE(button.accessibilityTraits & UIAccessibilityTraitButton);
  EXPECT_TRUE(button.accessibilityTraits & UIAccessibilityTraitSelected);

  // 3. Set tab grid not visible, and enter tab group.
  [view_controller_ setTabGridVisible:NO];
  [view_controller_ setInTabGroup:YES];
  [button layoutIfNeeded];
  EXPECT_NSEQ(button.accessibilityLabel,
              l10n_util::GetNSString(IDS_IOS_TOOLBAR_SHOW_TAB_GROUP));
  EXPECT_TRUE(button.accessibilityTraits & UIAccessibilityTraitButton);
  EXPECT_FALSE(button.accessibilityTraits & UIAccessibilityTraitSelected);

  // 4. Set tab grid visible while in a tab group.
  [view_controller_ setTabGridVisible:YES];
  [button layoutIfNeeded];
  EXPECT_NSEQ(button.accessibilityLabel,
              l10n_util::GetNSString(IDS_IOS_TOOLBAR_SHOW_TAB_GROUP));
  EXPECT_TRUE(button.accessibilityTraits & UIAccessibilityTraitButton);
  EXPECT_TRUE(button.accessibilityTraits & UIAccessibilityTraitSelected);
}

// Tests that the tab grid button has the correct accessibility value.
TEST_F(AppBarViewControllerTest, TestTabGridButtonAccessibilityValue) {
  UIButton* button = tabGridButton();
  ASSERT_NE(button, nil);

  [view_controller_ updateTabCount:3];
  EXPECT_NSEQ(button.accessibilityValue, @"3");

  [view_controller_ updateTabCount:0];
  EXPECT_NSEQ(button.accessibilityValue, @"0");
}

// Tests that assistant button in kAIM state sets correct image, title, and
// accessibility label.
TEST_F(AppBarViewControllerThreeButtonTest, TestAssistantButtonStateAIM) {
  UIButton* button = assistantButton();
  ASSERT_NE(button, nil);

  // Test full title when width is default (or 0).
  [view_controller_ setAssistantButtonState:AppBarAssistantButtonState::kAIM
                                highlighted:NO
                                    enabled:YES
                                     avatar:nil
                                   signedIn:NO];
  [button setNeedsUpdateConfiguration];
  [button layoutIfNeeded];

  UIButtonConfiguration* config = button.configuration;
  EXPECT_NSEQ(config.title, l10n_util::GetNSString(IDS_IOS_APP_BAR_ASK_GOOGLE));
  EXPECT_NSEQ(button.accessibilityLabel,
              l10n_util::GetNSString(IDS_IOS_APP_BAR_ASK_GOOGLE));
  EXPECT_NE(config.image, nil);

  // Set the view width to a very small size to force truncation.
  view_controller_.view.frame = kNarrowAppBarFrame;
  [view_controller_ setAssistantButtonState:AppBarAssistantButtonState::kAIM
                                highlighted:NO
                                    enabled:YES
                                     avatar:nil
                                   signedIn:NO];
  [button setNeedsUpdateConfiguration];
  [button layoutIfNeeded];

  config = button.configuration;
  EXPECT_NSEQ(config.title, l10n_util::GetNSString(IDS_IOS_APP_BAR_ASK));
  EXPECT_NSEQ(button.accessibilityLabel,
              l10n_util::GetNSString(IDS_IOS_APP_BAR_ASK_GOOGLE));
}

// Tests that assistant button in kLens state sets correct image and title.
TEST_F(AppBarViewControllerThreeButtonTest, TestAssistantButtonStateLens) {
  UIButton* button = assistantButton();
  ASSERT_NE(button, nil);

  // Test full title when width is default (or 0).
  [view_controller_ setAssistantButtonState:AppBarAssistantButtonState::kLens
                                highlighted:NO
                                    enabled:YES
                                     avatar:nil
                                   signedIn:NO];
  [button setNeedsUpdateConfiguration];
  [button layoutIfNeeded];

  UIButtonConfiguration* config = button.configuration;
  EXPECT_NSEQ(config.title, l10n_util::GetNSString(IDS_IOS_LENS_PRODUCT_NAME));
  EXPECT_NE(config.image, nil);

  // Set the view width to a very small size to force truncation.
  view_controller_.view.frame = kNarrowAppBarFrame;
  [view_controller_ setAssistantButtonState:AppBarAssistantButtonState::kLens
                                highlighted:NO
                                    enabled:YES
                                     avatar:nil
                                   signedIn:NO];
  [button setNeedsUpdateConfiguration];
  [button layoutIfNeeded];

  config = button.configuration;
  EXPECT_NSEQ(config.title,
              l10n_util::GetNSString(IDS_IOS_LENS_PRODUCT_NAME_TRUNCATED));
}

// Tests that the assistant button updates its accessibility label (without
// `UIAccessibilityTraitSelected`) when Gemini is closed and open in both
// portrait and rotated modes.
TEST_F(AppBarViewControllerTest, TestAssistantButtonAccessibilityLabel) {
  UIButton* button = assistantButton();
  ASSERT_NE(button, nil);

  [view_controller_ setAssistantButtonState:AppBarAssistantButtonState::kAsk
                                highlighted:NO
                                    enabled:YES
                                     avatar:nil
                                   signedIn:NO];

  // Verify in portrait mode (angle 0) when Gemini is closed.
  [view_controller_ updateForAngle:0];
  EXPECT_NSEQ(button.accessibilityLabel,
              l10n_util::GetNSString(IDS_IOS_APP_BAR_ASK_GEMINI));
  EXPECT_FALSE(button.accessibilityTraits & UIAccessibilityTraitSelected);

  // Verify in rotated/landscape mode (angle M_PI_2) when Gemini is closed.
  // Title should be nil, but accessibilityLabel should still be set.
  [view_controller_ updateForAngle:M_PI_2];
  EXPECT_EQ(button.configuration.title, nil);
  EXPECT_NSEQ(button.accessibilityLabel,
              l10n_util::GetNSString(IDS_IOS_APP_BAR_ASK_GEMINI));
  EXPECT_FALSE(button.accessibilityTraits & UIAccessibilityTraitSelected);

  // Verify when Gemini is open (`highlighted` is YES) in landscape mode.
  [view_controller_ setAssistantButtonState:AppBarAssistantButtonState::kAsk
                                highlighted:YES
                                    enabled:YES
                                     avatar:nil
                                   signedIn:NO];
  [button setNeedsUpdateConfiguration];
  [button layoutIfNeeded];
  EXPECT_NSEQ(button.accessibilityLabel,
              l10n_util::GetNSString(IDS_IOS_APP_BAR_CLOSE_GEMINI));
  EXPECT_FALSE(button.accessibilityTraits & UIAccessibilityTraitSelected);

  // Verify when Gemini is open (`highlighted` is YES) in portrait mode.
  [view_controller_ updateForAngle:0];
  [button setNeedsUpdateConfiguration];
  [button layoutIfNeeded];
  EXPECT_NSEQ(button.accessibilityLabel,
              l10n_util::GetNSString(IDS_IOS_APP_BAR_CLOSE_GEMINI));
  EXPECT_FALSE(button.accessibilityTraits & UIAccessibilityTraitSelected);

  // Verify returning to closed state restores "Ask Gemini".
  [view_controller_ setAssistantButtonState:AppBarAssistantButtonState::kAsk
                                highlighted:NO
                                    enabled:YES
                                     avatar:nil
                                   signedIn:NO];
  [button setNeedsUpdateConfiguration];
  [button layoutIfNeeded];
  EXPECT_NSEQ(button.accessibilityLabel,
              l10n_util::GetNSString(IDS_IOS_APP_BAR_ASK_GEMINI));
  EXPECT_FALSE(button.accessibilityTraits & UIAccessibilityTraitSelected);
}

// Tests that the assistant button in `kAccount` state uses the Account title
// and accessibility label in incognito, regardless of sign-in status.
TEST_F(AppBarViewControllerThreeButtonTest,
       TestAssistantButtonAccountIncognitoAccessibilityLabel) {
  UIButton* button = assistantButton();
  ASSERT_NE(button, nil);

  // Assert "Sign In" title and accessibility label are used in non-incognito
  // when signed out.
  [view_controller_ setAssistantButtonState:AppBarAssistantButtonState::kAccount
                                highlighted:NO
                                    enabled:YES
                                     avatar:nil
                                   signedIn:NO];
  [view_controller_ setIncognito:NO];
  [button setNeedsUpdateConfiguration];
  [button layoutIfNeeded];
  EXPECT_NSEQ(button.configuration.title,
              l10n_util::GetNSString(IDS_IOS_APP_BAR_SIGN_IN));
  EXPECT_NSEQ(button.accessibilityLabel,
              l10n_util::GetNSString(IDS_IOS_APP_BAR_SIGN_IN));

  // Assert "Account" title and accessibility label are used in incognito for
  // any value of `signedIn`.
  [view_controller_ setIncognito:YES];
  [button setNeedsUpdateConfiguration];
  [button layoutIfNeeded];
  EXPECT_NSEQ(button.configuration.title,
              l10n_util::GetNSString(IDS_IOS_APP_BAR_ACCOUNT));
  EXPECT_NSEQ(button.accessibilityLabel,
              l10n_util::GetNSString(IDS_IOS_APP_BAR_ACCOUNT));

  [view_controller_ setAssistantButtonState:AppBarAssistantButtonState::kAccount
                                highlighted:NO
                                    enabled:YES
                                     avatar:nil
                                   signedIn:YES];
  EXPECT_NSEQ(button.configuration.title,
              l10n_util::GetNSString(IDS_IOS_APP_BAR_ACCOUNT));
  EXPECT_NSEQ(button.accessibilityLabel,
              l10n_util::GetNSString(IDS_IOS_APP_BAR_ACCOUNT));
}

// Tests that when labels are hidden (e.g. assistant container invoked),
// viewWillLayoutSubviews does not cause infinite re-entrancy or crashes due to
// title updaters repeatedly modifying button configurations.
TEST_F(AppBarViewControllerTest, TestIdempotentTitleUpdatesWithHiddenLabels) {
  [layout_state_ setAssistantContainerInvoked:YES
                                      passKey:LayoutStateTestPassKeyFactory::
                                                  CreateSceneKey()];

  [view_controller_ setAssistantButtonState:AppBarAssistantButtonState::kAsk
                                highlighted:NO
                                    enabled:YES
                                     avatar:nil
                                   signedIn:NO];
  // Trigger multiple layout passes to verify idempotency and absence of
  // infinite recursion.
  [view_controller_.view setNeedsLayout];
  [view_controller_.view layoutIfNeeded];

  UIButton* assistantButton = [view_controller_ valueForKey:@"assistantButton"];
  EXPECT_EQ(assistantButton.configuration.title, nil);

  [view_controller_.view setNeedsLayout];
  [view_controller_.view layoutIfNeeded];

  EXPECT_EQ(assistantButton.configuration.title, nil);
}

// Tests that invoking and dismissing the Gemini floaty hides and restores the
// button titles.
TEST_F(AppBarViewControllerThreeButtonTest,
       TestGeminiFloatyDismissalRestoresTitle) {
  UIButton* button = assistantButton();
  EXPECT_NE(button.configuration.title, nil);

  // Invoke Gemini floaty.
  [layout_state_
      setGeminiFloatyInvoked:YES
                     passKey:LayoutStateTestPassKeyFactory::CreateSceneKey()];
  EXPECT_EQ(button.configuration.title, nil);

  // Dismiss Gemini floaty.
  [layout_state_
      setGeminiFloatyInvoked:NO
                     passKey:LayoutStateTestPassKeyFactory::CreateSceneKey()];
  EXPECT_NE(button.configuration.title, nil);
}

using AppBarViewControllerTestManual = PlatformTest;

// Tests that setting incognito before the view is loaded correctly applies
// when the view is loaded.
TEST_F(AppBarViewControllerTestManual, TestIncognitoInitially) {
  AppBarViewController* vc = [[AppBarViewController alloc] init];
  [vc setIncognito:YES];

  // Trigger view load.
  UIView* view = vc.view;
  ASSERT_NE(view, nil);

  AppBarBackgroundView* backgroundView = [vc valueForKey:@"backgroundView"];
  EXPECT_TRUE(backgroundView.incognito);

  UIButton* assistantButton = [vc valueForKey:@"assistantButton"];
  EXPECT_TRUE(assistantButton.enabled);
  EXPECT_FALSE(assistantButton.accessibilityTraits &
               UIAccessibilityTraitNotEnabled);
}

// Tests that the open new tab button only logs shortcut user action metrics
// when the tab grid is not visible, and logs the NTP variant when the NTP is
// visible.
TEST_F(AppBarViewControllerTest, TestNewTabButtonMetrics) {
  base::UserActionTester user_action_tester;

  // Set tab grid not visible (browsing mode) and NTP visible.
  [view_controller_ setTabGridVisible:NO];
  [view_controller_ setNTPVisible:YES isStartSurface:NO];

  // Trigger tap.
  UIButton* button = openNewTabButton();
  [button sendActionsForControlEvents:UIControlEventTouchUpInside];

  EXPECT_EQ(user_action_tester.GetActionCount("MobileToolbarNewTabShortcut"),
            1);
  EXPECT_EQ(
      user_action_tester.GetActionCount("MobileToolbarNewIncognitoTabShortcut"),
      0);
  EXPECT_EQ(
      user_action_tester.GetActionCount("MobileToolbarNewTabShortcutOnNTP"), 1);
  EXPECT_EQ(user_action_tester.GetActionCount("MobileTabNewTab"), 1);

  // Set tab grid visible.
  [view_controller_ setTabGridVisible:YES];

  // Trigger tap again.
  [button sendActionsForControlEvents:UIControlEventTouchUpInside];

  // The metrics should NOT increment because tab grid is visible.
  EXPECT_EQ(user_action_tester.GetActionCount("MobileToolbarNewTabShortcut"),
            1);
  EXPECT_EQ(
      user_action_tester.GetActionCount("MobileToolbarNewIncognitoTabShortcut"),
      0);
  EXPECT_EQ(
      user_action_tester.GetActionCount("MobileToolbarNewTabShortcutOnNTP"), 1);
  EXPECT_EQ(user_action_tester.GetActionCount("MobileTabNewTab"), 1);
}

// Tests that the open new tab button logs incognito shortcut metrics in
// incognito mode.
TEST_F(AppBarViewControllerTest, TestNewTabButtonMetricsIncognito) {
  base::UserActionTester user_action_tester;

  // Set tab grid not visible (browsing mode) and incognito mode.
  [view_controller_ setTabGridVisible:NO];
  [view_controller_ setIncognito:YES];

  // Trigger tap.
  UIButton* button = openNewTabButton();
  [button sendActionsForControlEvents:UIControlEventTouchUpInside];

  EXPECT_EQ(user_action_tester.GetActionCount("MobileToolbarNewTabShortcut"),
            0);
  EXPECT_EQ(
      user_action_tester.GetActionCount("MobileToolbarNewIncognitoTabShortcut"),
      1);
  EXPECT_EQ(user_action_tester.GetActionCount("MobileTabNewTab"), 1);
}

// Tests that fullscreen action metrics are only recorded when the app bar is
// positioned at the bottom (and not in regular-width / non-bottom layouts).
TEST_F(AppBarViewControllerTest, TestFullscreenMetricsDependOnAppBarPosition) {
  base::UserActionTester user_action_tester;

  [view_controller_ setTabGridVisible:NO];
  [view_controller_ updateForFullscreenProgress:0.5];

  UIButton* button = openNewTabButton();
  [button sendActionsForControlEvents:UIControlEventTouchUpInside];
  EXPECT_EQ(user_action_tester.GetActionCount(
                "MobileToolbarNewTabShortcutFullscreen"),
            1);

  [layout_state_
      setAppBarPosition:AppBarPosition::kNone
                passKey:LayoutStateTestPassKeyFactory::CreateSceneKey()];
  [button sendActionsForControlEvents:UIControlEventTouchUpInside];
  EXPECT_EQ(user_action_tester.GetActionCount(
                "MobileToolbarNewTabShortcutFullscreen"),
            1);
}

// Tests that the assistant button reflects the enabled state passed to
// setAssistantButtonState.
TEST_F(AppBarViewControllerTest, TestAssistantButtonEnabledState) {
  UIButton* button = assistantButton();
  ASSERT_NE(button, nil);

  [view_controller_ setAssistantButtonState:AppBarAssistantButtonState::kAsk
                                highlighted:NO
                                    enabled:YES
                                     avatar:nil
                                   signedIn:NO];
  [button setNeedsUpdateConfiguration];
  [button layoutIfNeeded];

  EXPECT_TRUE(button.enabled);
  EXPECT_FALSE(button.accessibilityTraits & UIAccessibilityTraitNotEnabled);

  [view_controller_ setAssistantButtonState:AppBarAssistantButtonState::kAccount
                                highlighted:NO
                                    enabled:NO
                                     avatar:nil
                                   signedIn:NO];
  [button setNeedsUpdateConfiguration];
  [button layoutIfNeeded];

  EXPECT_FALSE(button.enabled);
  EXPECT_TRUE(button.accessibilityTraits & UIAccessibilityTraitNotEnabled);
}

// Tests that the assistant button menu isn't offered while the assistant
// button is disabled, e.g. on the tab grid, and is offered again once enabled.
TEST_F(AppBarViewControllerTest, TestAssistantButtonMenuDisabledButton) {
  UIButton* button = assistantButton();
  ASSERT_TRUE(button);
  UIMenu* menu = [UIMenu menuWithTitle:@"Test" children:@[]];
  [view_controller_ setMenu:menu forButtonType:AppBarButtonTypeAssistant];
  UIContextMenuInteraction* interaction =
      [[UIContextMenuInteraction alloc] initWithDelegate:view_controller_];
  [button addInteraction:interaction];

  [view_controller_ setAssistantButtonState:AppBarAssistantButtonState::kLens
                                highlighted:NO
                                    enabled:NO
                                     avatar:nil
                                   signedIn:NO];
  EXPECT_FALSE([view_controller_ contextMenuInteraction:interaction
                         configurationForMenuAtLocation:CGPointZero]);

  [view_controller_ setAssistantButtonState:AppBarAssistantButtonState::kLens
                                highlighted:NO
                                    enabled:YES
                                     avatar:nil
                                   signedIn:NO];
  EXPECT_TRUE([view_controller_ contextMenuInteraction:interaction
                        configurationForMenuAtLocation:CGPointZero]);
}

// Tests that the tab grid symbol is updated when the App Bar is hidden
// (`AppBarPosition::kNone`), with `kAppBarStaticSymbolWhenHidden` enabled and
// disabled.
TEST_F(AppBarViewControllerTest, TestTabGridSymbolUpdatedWhenHidden) {
  for (bool enabled : {true, false}) {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeatureState(kAppBarStaticSymbolWhenHidden,
                                             enabled);
    [layout_state_
        setAppBarPosition:AppBarPosition::kNone
                  passKey:LayoutStateTestPassKeyFactory::CreateSceneKey()];

    [view_controller_ setTabGridVisible:NO];
    UIImage* hidden_grid_image = tabGridSymbolView().image;
    ASSERT_TRUE(hidden_grid_image);

    [view_controller_ setTabGridVisible:YES];
    UIImage* visible_grid_image = tabGridSymbolView().image;
    ASSERT_TRUE(visible_grid_image);
    EXPECT_NSNE(hidden_grid_image, visible_grid_image);

    [view_controller_ setTabGridVisible:NO];
    EXPECT_NSEQ(hidden_grid_image, tabGridSymbolView().image);
  }
}

// Test that the user interface style is overridden to dark in the Tab Grid or
// Incognito when `kLightAppBar` is enabled.
TEST_F(AppBarViewControllerTest, TestLightAppBarInterfaceStyle) {
  base::test::ScopedFeatureList scoped_feature_list(kLightAppBar);

  EXPECT_EQ(view_controller_.overrideUserInterfaceStyle,
            UIUserInterfaceStyleUnspecified);

  [view_controller_ setTabGridVisible:YES];
  EXPECT_EQ(view_controller_.overrideUserInterfaceStyle,
            UIUserInterfaceStyleDark);

  [view_controller_ setTabGridVisible:NO];
  EXPECT_EQ(view_controller_.overrideUserInterfaceStyle,
            UIUserInterfaceStyleUnspecified);

  [view_controller_ setIncognito:YES];
  EXPECT_EQ(view_controller_.overrideUserInterfaceStyle,
            UIUserInterfaceStyleDark);

  [view_controller_ setIncognito:NO];
  EXPECT_EQ(view_controller_.overrideUserInterfaceStyle,
            UIUserInterfaceStyleUnspecified);
}

// Test that the user interface style is not overridden when `kLightAppBar` is
// disabled.
TEST_F(AppBarViewControllerTest, TestLightAppBarDisabledInterfaceStyle) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kLightAppBar);

  [view_controller_ setTabGridVisible:YES];
  EXPECT_EQ(view_controller_.overrideUserInterfaceStyle,
            UIUserInterfaceStyleUnspecified);

  [view_controller_ setIncognito:YES];
  EXPECT_EQ(view_controller_.overrideUserInterfaceStyle,
            UIUserInterfaceStyleUnspecified);
}

// Test that button shadow opacity updates for light and dark interface styles
// when `kLightAppBar` is enabled vs. disabled.
TEST_F(AppBarViewControllerTestManual, TestLightAppBarButtonShadowOpacity) {
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndDisableFeature(kLightAppBar);

    AppBarViewController* vc = [[AppBarViewController alloc] init];
    vc.overrideUserInterfaceStyle = UIUserInterfaceStyleLight;
    [vc loadViewIfNeeded];

    UIButton* assistantButton = [vc valueForKey:@"assistantButton"];
    ASSERT_NE(assistantButton, nil);
    EXPECT_GT(assistantButton.layer.shadowOpacity, 0.0f);
  }

  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeatures(
        {kChromeNextIa, kNextOldDesign, kFiveButtonAppBarLayout, kLightAppBar},
        {});

    AppBarViewController* vc = [[AppBarViewController alloc] init];
    vc.overrideUserInterfaceStyle = UIUserInterfaceStyleLight;
    [vc loadViewIfNeeded];

    UIButton* assistantButton = [vc valueForKey:@"assistantButton"];
    UIButton* openNewTabButton = [vc valueForKey:@"openNewTabButton"];
    UIButton* tabGridButton = [vc valueForKey:@"tabGridButton"];
    ASSERT_NE(assistantButton, nil);
    ASSERT_NE(openNewTabButton, nil);
    ASSERT_NE(tabGridButton, nil);
    EXPECT_EQ(assistantButton.layer.shadowOpacity, 0.0f);
    EXPECT_EQ(openNewTabButton.layer.shadowOpacity, 0.0f);
    EXPECT_EQ(tabGridButton.layer.shadowOpacity, 0.0f);

    [vc setIncognito:YES];
    [vc.view layoutIfNeeded];
    EXPECT_GT(assistantButton.layer.shadowOpacity, 0.0f);
    EXPECT_GT(openNewTabButton.layer.shadowOpacity, 0.0f);
    EXPECT_GT(tabGridButton.layer.shadowOpacity, 0.0f);
  }
}

// Returns whether `view` has a `UIContextMenuInteraction` attached whose
// delegate is `delegate`.
bool HasCustomContextMenuInteraction(
    UIView* view,
    id<UIContextMenuInteractionDelegate> delegate) {
  for (id<UIInteraction> interaction in view.interactions) {
    if ([interaction isKindOfClass:[UIContextMenuInteraction class]]) {
      UIContextMenuInteraction* context_menu_interaction =
          static_cast<UIContextMenuInteraction*>(interaction);
      if (context_menu_interaction.delegate == delegate) {
        return true;
      }
    }
  }
  return false;
}

// Tests that `kAppBarDisableLongPress` removes long-press context menu
// interactions and accessibility hints from the App Bar buttons while keeping
// the New Tab button primary-action menu on the Tab Groups page.
TEST_F(AppBarViewControllerTestManual, TestDisableLongPressFlag) {
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndDisableFeature(kAppBarDisableLongPress);

    AppBarViewController* vc = [[AppBarViewController alloc] init];
    [vc loadViewIfNeeded];

    UIButton* assistantButton = [vc valueForKey:@"assistantButton"];
    UIButton* openNewTabButton = [vc valueForKey:@"openNewTabButton"];
    UIButton* tabGridButton = [vc valueForKey:@"tabGridButton"];
    EXPECT_TRUE(HasCustomContextMenuInteraction(assistantButton, vc));
    EXPECT_TRUE(HasCustomContextMenuInteraction(openNewTabButton, vc));
    EXPECT_TRUE(HasCustomContextMenuInteraction(tabGridButton, vc));
    EXPECT_NE(openNewTabButton.accessibilityHint, nil);
    EXPECT_NE(tabGridButton.accessibilityHint, nil);
  }

  {
    base::test::ScopedFeatureList scoped_feature_list(kAppBarDisableLongPress);

    AppBarViewController* vc = [[AppBarViewController alloc] init];
    [vc loadViewIfNeeded];

    UIButton* assistantButton = [vc valueForKey:@"assistantButton"];
    UIButton* openNewTabButton = [vc valueForKey:@"openNewTabButton"];
    UIButton* tabGridButton = [vc valueForKey:@"tabGridButton"];
    EXPECT_FALSE(HasCustomContextMenuInteraction(assistantButton, vc));
    EXPECT_FALSE(HasCustomContextMenuInteraction(openNewTabButton, vc));
    EXPECT_FALSE(HasCustomContextMenuInteraction(tabGridButton, vc));
    EXPECT_EQ(openNewTabButton.accessibilityHint, nil);
    EXPECT_EQ(tabGridButton.accessibilityHint, nil);

    UIMenu* dummyMenu = [UIMenu menuWithTitle:@"Test" children:@[]];
    [vc setMenu:dummyMenu forButtonType:AppBarButtonTypeNewTab];
    UIContextMenuInteraction* interaction =
        [[UIContextMenuInteraction alloc] initWithDelegate:vc];
    [openNewTabButton addInteraction:interaction];
    EXPECT_EQ([vc contextMenuInteraction:interaction
                  configurationForMenuAtLocation:CGPointZero],
              nil);

    // Primary-action menu on the Tab Groups page should still work on tap.
    [vc setTabGroupsPageVisible:YES];
    EXPECT_TRUE(openNewTabButton.showsMenuAsPrimaryAction);
    EXPECT_NSEQ(openNewTabButton.menu, dummyMenu);
  }
}

// Tests that touching down on the Tab Grid button prepares the tab switcher
// only when the Tab Grid is not already visible.
TEST_F(AppBarViewControllerTest, TestTabGridButtonTouchDown) {
  id scene_handler = OCMStrictProtocolMock(@protocol(SceneCommands));
  view_controller_.sceneHandler = scene_handler;

  UIButton* button = tabGridButton();
  ASSERT_NE(button, nil);

  // When the Tab Grid is not visible, touch down prepares the tab switcher.
  [view_controller_ setTabGridVisible:NO];
  OCMExpect([scene_handler prepareTabSwitcher]);
  [button sendActionsForControlEvents:UIControlEventTouchDown];
  EXPECT_OCMOCK_VERIFY(scene_handler);

  // When the Tab Grid is already visible, touch down does not prepare the tab
  // switcher.
  [view_controller_ setTabGridVisible:YES];
  [button sendActionsForControlEvents:UIControlEventTouchDown];
  EXPECT_OCMOCK_VERIFY(scene_handler);
}

// Tests that in the five-button layout, disabled back and forward buttons keep
// a dimmed white `imageColorTransformer` in Light Mode when `kLightAppBar` is
// disabled rather than falling back to dark `tertiaryLabelColor`.
TEST_F(AppBarViewControllerTestManual,
       TestFiveButtonNavigationButtonsDisabledImageColor) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kChromeNextIa, kNextOldDesign, kFiveButtonAppBarLayout}, {kLightAppBar});

  AppBarViewController* vc = [[AppBarViewController alloc] init];
  vc.overrideUserInterfaceStyle = UIUserInterfaceStyleLight;
  [vc loadViewIfNeeded];

  UIButton* back_button = [vc valueForKey:@"backButton"];
  UIButton* forward_button = [vc valueForKey:@"forwardButton"];
  UIButton* assistant_button = [vc valueForKey:@"assistantButton"];
  ASSERT_NE(back_button, nil);
  ASSERT_NE(forward_button, nil);
  ASSERT_NE(assistant_button, nil);

  [vc setCanNavigateBack:NO forward:NO];
  [back_button setNeedsUpdateConfiguration];
  [back_button layoutIfNeeded];
  [forward_button setNeedsUpdateConfiguration];
  [forward_button layoutIfNeeded];

  EXPECT_FALSE(back_button.enabled);
  EXPECT_FALSE(forward_button.enabled);
  ASSERT_NE(back_button.configuration.imageColorTransformer, nil);
  ASSERT_NE(forward_button.configuration.imageColorTransformer, nil);
  EXPECT_EQ(assistant_button.configuration.imageColorTransformer, nil);
  UIColor* expected_disabled_color =
      [UIColor.whiteColor colorWithAlphaComponent:kDisabledAlpha];
  EXPECT_NSEQ(
      back_button.configuration.imageColorTransformer(UIColor.blackColor),
      expected_disabled_color);
  EXPECT_NSEQ(
      forward_button.configuration.imageColorTransformer(UIColor.blackColor),
      expected_disabled_color);

  [vc setCanNavigateBack:YES forward:YES];
  [back_button setNeedsUpdateConfiguration];
  [back_button layoutIfNeeded];
  [forward_button setNeedsUpdateConfiguration];
  [forward_button layoutIfNeeded];

  EXPECT_TRUE(back_button.enabled);
  EXPECT_TRUE(forward_button.enabled);
  UIColor* expected_enabled_color =
      [UIColor.whiteColor colorWithAlphaComponent:kEnabledAlpha];
  EXPECT_NSEQ(
      back_button.configuration.imageColorTransformer(UIColor.blackColor),
      expected_enabled_color);
  EXPECT_NSEQ(
      forward_button.configuration.imageColorTransformer(UIColor.blackColor),
      expected_enabled_color);

  // When `kLightAppBar` is enabled, the workaround is skipped.
  base::test::ScopedFeatureList light_app_bar_feature_list;
  light_app_bar_feature_list.InitWithFeatures(
      {kChromeNextIa, kNextOldDesign, kFiveButtonAppBarLayout, kLightAppBar},
      {});
  AppBarViewController* light_vc = [[AppBarViewController alloc] init];
  [light_vc loadViewIfNeeded];
  UIButton* light_back_button = [light_vc valueForKey:@"backButton"];
  ASSERT_NE(light_back_button, nil);
  [light_vc setCanNavigateBack:NO forward:NO];
  [light_back_button setNeedsUpdateConfiguration];
  [light_back_button layoutIfNeeded];
  EXPECT_EQ(light_back_button.configuration.imageColorTransformer, nil);
}

// Tests that `setActorControlled:` enables
// `DisabledButtonsTapGestureRecognizer`, updates and restores navigation button
// VoiceOver `accessibilityHint`s, and forwards disabled navigation taps to
// `actorOverlayHandler` only while actor-controlled.
TEST_F(AppBarViewControllerTestManual,
       TestActorControlledEnablesDisabledNavigationTapAndShowsSnackbar) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kChromeNextIa, kNextOldDesign, kFiveButtonAppBarLayout, kActorTools},
      {kAppBarDisableLongPress});

  AppBarViewController* vc = [[AppBarViewController alloc] init];
  id mock_actor_overlay_handler =
      OCMStrictProtocolMock(@protocol(ActorOverlayCommands));
  vc.actorOverlayHandler = mock_actor_overlay_handler;
  [vc loadViewIfNeeded];

  DisabledButtonsTapGestureRecognizer* recognizer =
      [vc valueForKey:@"_disabledNavigationTapRecognizer"];
  ASSERT_NE(recognizer, nil);
  EXPECT_FALSE(recognizer.enabled);

  UIButton* back_button = [vc valueForKey:@"backButton"];
  UIButton* forward_button = [vc valueForKey:@"forwardButton"];
  ASSERT_NE(back_button, nil);
  ASSERT_NE(forward_button, nil);
  NSString* default_back_hint =
      l10n_util::GetNSString(IDS_IOS_TOOLBAR_ACCESSIBILITY_HINT_BACK);
  NSString* default_forward_hint =
      l10n_util::GetNSString(IDS_IOS_TOOLBAR_ACCESSIBILITY_HINT_FORWARD);
  NSString* actor_hint = l10n_util::GetNSString(
      IDS_IOS_ACTOR_OVERLAY_INTERACTION_LIMITED_SNACKBAR);
  EXPECT_NSEQ(back_button.accessibilityHint, default_back_hint);
  EXPECT_NSEQ(forward_button.accessibilityHint, default_forward_hint);

  // Taps while not actor-controlled do not show the snackbar.
  [vc didTapDisabledNavigationButton];
  EXPECT_OCMOCK_VERIFY(mock_actor_overlay_handler);

  // Entering actor-controlled mode enables the recognizer, sets the VoiceOver
  // hint on navigation buttons, and shows the snackbar on tap.
  [vc setActorControlled:YES];
  EXPECT_TRUE(recognizer.enabled);
  EXPECT_NSEQ(back_button.accessibilityHint, actor_hint);
  EXPECT_NSEQ(forward_button.accessibilityHint, actor_hint);
  OCMExpect([mock_actor_overlay_handler showActorInteractionLimitedSnackbar]);
  [vc didTapDisabledNavigationButton];
  EXPECT_OCMOCK_VERIFY(mock_actor_overlay_handler);

  // Leaving actor-controlled mode disables the recognizer and restores the
  // default navigation button hints.
  [vc setActorControlled:NO];
  EXPECT_FALSE(recognizer.enabled);
  EXPECT_NSEQ(back_button.accessibilityHint, default_back_hint);
  EXPECT_NSEQ(forward_button.accessibilityHint, default_forward_hint);
  [vc didTapDisabledNavigationButton];
  EXPECT_OCMOCK_VERIFY(mock_actor_overlay_handler);
}

// Tests that setting `setActorControlled:YES` before `loadViewIfNeeded` applies
// the VoiceOver hint on navigation buttons on initial load, and clearing it
// respects `kAppBarDisableLongPress`.
TEST_F(AppBarViewControllerTestManual,
       TestActorControlledAccessibilityHintBeforeViewLoad) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kChromeNextIa, kNextOldDesign, kFiveButtonAppBarLayout, kActorTools,
       kAppBarDisableLongPress},
      {});

  AppBarViewController* vc = [[AppBarViewController alloc] init];
  [vc setActorControlled:YES];
  [vc loadViewIfNeeded];

  UIButton* back_button = [vc valueForKey:@"backButton"];
  UIButton* forward_button = [vc valueForKey:@"forwardButton"];
  ASSERT_NE(back_button, nil);
  ASSERT_NE(forward_button, nil);
  NSString* actor_hint = l10n_util::GetNSString(
      IDS_IOS_ACTOR_OVERLAY_INTERACTION_LIMITED_SNACKBAR);
  EXPECT_NSEQ(back_button.accessibilityHint, actor_hint);
  EXPECT_NSEQ(forward_button.accessibilityHint, actor_hint);

  [vc setActorControlled:NO];
  EXPECT_EQ(back_button.accessibilityHint, nil);
  EXPECT_EQ(forward_button.accessibilityHint, nil);
}

// Tests that `DisabledButtonsTapGestureRecognizer` is not installed on the
// stack view when `kActorTools` is disabled.
TEST_F(AppBarViewControllerTestManual,
       TestDisabledNavigationTapRecognizerNotInstalledWhenActorDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kChromeNextIa, kNextOldDesign, kFiveButtonAppBarLayout}, {kActorTools});

  AppBarViewController* vc = [[AppBarViewController alloc] init];
  [vc loadViewIfNeeded];

  EXPECT_EQ([vc valueForKey:@"_disabledNavigationTapRecognizer"], nil);
  UIStackView* stack_view = [vc valueForKey:@"_stackView"];
  ASSERT_NE(stack_view, nil);
  for (UIGestureRecognizer* recognizer in stack_view.gestureRecognizers) {
    EXPECT_FALSE(
        [recognizer isKindOfClass:[DisabledButtonsTapGestureRecognizer class]]);
  }
}

// Expected bottom inset in the five-button portrait layout.
constexpr CGFloat kExpectedFiveButtonBottomInset = 13.0;
// Portrait test App Bar width and icon vertical center tolerance (in points).
constexpr CGFloat kTestAppBarWidth = 390.0;
constexpr CGFloat kIconCenterTolerance = 1.0;

// Tests that the five-button layout reserves bottom clearance in portrait,
// keeps `kAppBarGuide` at full height, centers all five button icons, and
// clears the inset in landscape.
TEST_F(AppBarViewControllerTestManual, TestFiveButtonPortraitBottomInset) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kChromeNextIa, kNextOldDesign, kFiveButtonAppBarLayout}, {});

  LayoutGuideCenter* layout_guide_center = [[LayoutGuideCenter alloc] init];
  AppBarViewController* view_controller = [[AppBarViewController alloc] init];
  view_controller.layoutGuideCenter = layout_guide_center;

  UIView* app_bar_view = view_controller.view;
  app_bar_view.frame =
      CGRectMake(0, 0, kTestAppBarWidth, AppBarHeightPortrait());
  [view_controller updateForAngle:0];
  [app_bar_view layoutIfNeeded];

  NSLayoutConstraint* bottom_constraint =
      [view_controller valueForKey:@"stackViewBottomConstraint"];
  UIView* guide_view =
      [layout_guide_center referencedViewUnderName:kAppBarGuide];
  EXPECT_EQ(CGRectGetHeight(guide_view.bounds), AppBarHeightPortrait());
  EXPECT_EQ(bottom_constraint.constant, -kExpectedFiveButtonBottomInset);

  CGFloat expected_center_y =
      (AppBarHeightPortrait() - kExpectedFiveButtonBottomInset) / 2.0;
  NSArray<UIButton*>* buttons = @[
    [view_controller valueForKey:@"backButton"],
    [view_controller valueForKey:@"forwardButton"],
    [view_controller valueForKey:@"openNewTabButton"],
    [view_controller valueForKey:@"tabGridButton"],
    [view_controller valueForKey:@"assistantButton"],
  ];
  for (UIButton* button in buttons) {
    EXPECT_EQ(button.configuration.contentInsets.top, 0.0);
    EXPECT_EQ(button.configuration.contentInsets.bottom, 0.0);
    CGRect image_frame = [button.imageView convertRect:button.imageView.bounds
                                                toView:app_bar_view];
    EXPECT_NEAR(CGRectGetMidY(image_frame), expected_center_y,
                kIconCenterTolerance);
  }

  // Landscape clears the bottom inset and restores symmetric vertical padding.
  [view_controller updateForAngle:M_PI_2];
  [app_bar_view layoutIfNeeded];
  EXPECT_EQ(bottom_constraint.constant, 0.0);
  for (UIButton* button in buttons) {
    [button layoutIfNeeded];
    EXPECT_GT(button.configuration.contentInsets.top, 0.0);
    EXPECT_EQ(button.configuration.contentInsets.top,
              button.configuration.contentInsets.bottom);
  }
}

// Tests that the three-button portrait layout does not apply the five-button
// bottom inset.
TEST_F(AppBarViewControllerTestManual, TestThreeButtonPortraitBottomInset) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({kChromeNextIa, kNextOldDesign},
                                       {kFiveButtonAppBarLayout});

  SceneLayoutState* layout_state = [[SceneLayoutState alloc] init];
  [layout_state
      setAppBarPosition:AppBarPosition::kBottom
                passKey:LayoutStateTestPassKeyFactory::CreateSceneKey()];

  AppBarViewController* view_controller = [[AppBarViewController alloc] init];
  view_controller.layoutState = layout_state;
  [view_controller updateForAngle:0];
  [view_controller.view layoutIfNeeded];

  NSLayoutConstraint* bottom_constraint =
      [view_controller valueForKey:@"stackViewBottomConstraint"];
  UIButton* open_new_tab_button =
      [view_controller valueForKey:@"openNewTabButton"];
  EXPECT_EQ(bottom_constraint.constant, 0.0);
  EXPECT_GT(open_new_tab_button.configuration.contentInsets.top, 0.0);
  EXPECT_GT(open_new_tab_button.configuration.contentInsets.bottom,
            open_new_tab_button.configuration.contentInsets.top);
}

// Expected five-button New Tab background corner radii.
constexpr CGFloat kExpectedNewTabCircleCornerRadius = 18.0;
constexpr CGFloat kExpectedNewTabTabGroupsCornerRadius = 10.0;

// Verifies that `color` resolves to the translucent browsing circle fill in
// light and dark interface styles.
void ExpectBrowsingBackgroundColor(UIColor* color) {
  UITraitCollection* light_traits = [UITraitCollection
      traitCollectionWithUserInterfaceStyle:UIUserInterfaceStyleLight];
  UITraitCollection* dark_traits = [UITraitCollection
      traitCollectionWithUserInterfaceStyle:UIUserInterfaceStyleDark];
  EXPECT_NSEQ([color resolvedColorWithTraitCollection:light_traits],
              [UIColor.blackColor colorWithAlphaComponent:0.07]);
  EXPECT_NSEQ([color resolvedColorWithTraitCollection:dark_traits],
              [UIColor.blackColor colorWithAlphaComponent:0.25]);
}

// Tests that the three-button layout does not add a New Tab background view
// and keeps the drop shadow on the button layer.
TEST_F(AppBarViewControllerTestManual, TestThreeButtonNewTabButtonAppearance) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({kChromeNextIa, kNextOldDesign},
                                       {kFiveButtonAppBarLayout, kLightAppBar});

  AppBarViewController* view_controller = [[AppBarViewController alloc] init];
  [view_controller loadViewIfNeeded];
  UIButton* button = [view_controller valueForKey:@"openNewTabButton"];
  EXPECT_EQ([view_controller valueForKey:@"openNewTabButtonContainer"], nil);
  EXPECT_EQ([view_controller valueForKey:@"openNewTabBackgroundView"], nil);
  EXPECT_GT(button.layer.shadowOpacity, 0.0f);
}

// Tests the five-button New Tab button appearance across browsing and Tab Grid
// states.
TEST_F(AppBarViewControllerTestManual, TestFiveButtonNewTabButtonAppearance) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kChromeNextIa, kNextOldDesign, kFiveButtonAppBarLayout}, {kLightAppBar});

  AppBarViewController* view_controller = [[AppBarViewController alloc] init];
  [view_controller loadViewIfNeeded];
  UIView* container =
      [view_controller valueForKey:@"openNewTabButtonContainer"];
  UIButton* button = [view_controller valueForKey:@"openNewTabButton"];
  UIView* background =
      [view_controller valueForKey:@"openNewTabBackgroundView"];
  ASSERT_NE(container, nil);
  ASSERT_NE(background, nil);

  // Browsing: circle background behind `+`, white symbol, drop shadow enabled.
  EXPECT_EQ(container.subviews.firstObject, background);
  EXPECT_EQ(button.superview, container);
  ExpectBrowsingBackgroundColor(background.backgroundColor);
  EXPECT_EQ(background.layer.cornerRadius, kExpectedNewTabCircleCornerRadius);
  ASSERT_NE(button.configuration.imageColorTransformer, nil);
  EXPECT_NSEQ(button.configuration.imageColorTransformer(UIColor.blackColor),
              UIColor.whiteColor);
  EXPECT_GT(button.layer.shadowOpacity, 0.0f);

  // Regular Tab Grid: blue circle, black symbol, no shadow.
  [view_controller setTabGridVisible:YES];
  [button layoutIfNeeded];
  EXPECT_NSEQ(background.backgroundColor,
              [UIColor colorNamed:kStaticBlue400Color]);
  EXPECT_EQ(background.layer.cornerRadius, kExpectedNewTabCircleCornerRadius);
  ASSERT_NE(button.configuration.imageColorTransformer, nil);
  EXPECT_NSEQ(button.configuration.imageColorTransformer(UIColor.whiteColor),
              UIColor.blackColor);
  EXPECT_EQ(button.layer.shadowOpacity, 0.0f);

  // Incognito Tab Grid: white circle.
  [view_controller setIncognito:YES];
  [button layoutIfNeeded];
  EXPECT_NSEQ(background.backgroundColor, UIColor.whiteColor);
  EXPECT_EQ(background.layer.cornerRadius, kExpectedNewTabCircleCornerRadius);

  // Tab Groups page: blue rounded square; disabled dims the container uniformly
  // while keeping the `+` symbol black.
  [view_controller setTabGroupsPageVisible:YES];
  [view_controller setButtonsEnabled:NO];
  [button layoutIfNeeded];
  EXPECT_NSEQ(background.backgroundColor,
              [UIColor colorNamed:kStaticBlue400Color]);
  EXPECT_EQ(background.layer.cornerRadius,
            kExpectedNewTabTabGroupsCornerRadius);
  EXPECT_EQ(container.alpha, kDisabledAlpha);
  ASSERT_NE(button.configuration.imageColorTransformer, nil);
  EXPECT_NSEQ(button.configuration.imageColorTransformer(UIColor.whiteColor),
              UIColor.blackColor);

  // Exiting Tab Grid restores browsing appearance and drop shadow.
  [view_controller setButtonsEnabled:YES];
  [view_controller setTabGridVisible:NO];
  [view_controller setTabGroupsPageVisible:NO];
  [view_controller setIncognito:NO];
  [button layoutIfNeeded];
  EXPECT_EQ(container.alpha, kEnabledAlpha);
  ExpectBrowsingBackgroundColor(background.backgroundColor);
  EXPECT_EQ(background.layer.cornerRadius, kExpectedNewTabCircleCornerRadius);
  ASSERT_NE(button.configuration.imageColorTransformer, nil);
  EXPECT_NSEQ(button.configuration.imageColorTransformer(UIColor.blackColor),
              UIColor.whiteColor);
  EXPECT_GT(button.layer.shadowOpacity, 0.0f);
}

}  // namespace
