// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/ui/actor_overlay_view_controller.h"

#import <UIKit/UIKit.h>

#import "ios/chrome/browser/app_bar/ui/app_bar_constants.h"
#import "ios/chrome/browser/intelligence/actor/ui/actor_overlay_glow_view.h"
#import "ios/chrome/browser/intelligence/actor/ui/actor_overlay_glow_view_data.h"
#import "ios/chrome/browser/intelligence/actor/ui/actor_overlay_scrim_view.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/layout_state_passkey.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/layout_state_test_passkey_factory.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/scene_layout_state.h"
#import "ios/chrome/browser/shared/ui/util/layout_constants.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/common/ui/util/ui_util.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "ui/base/device_form_factor.h"

namespace {

using layout_state::LayoutStateTestPassKeyFactory;

LayoutStateScenePassKey ScenePassKey() {
  return LayoutStateTestPassKeyFactory::CreateSceneKey();
}

class ActorOverlayViewControllerTest : public PlatformTest {
 public:
  ActorOverlayViewControllerTest() {
    layout_guide_center_ = [[LayoutGuideCenter alloc] init];
    layout_state_ = [[SceneLayoutState alloc] init];
  }

  ActorOverlayViewControllerTest(const ActorOverlayViewControllerTest&) =
      delete;
  ActorOverlayViewControllerTest& operator=(
      const ActorOverlayViewControllerTest&) = delete;

 protected:
  // PlatformTest:
  void TearDown() override {
    scoped_key_window_.Get().rootViewController = nil;
    view_controller_.layoutState = nil;
    view_controller_ = nil;
    PlatformTest::TearDown();
  }

  void ExpectCornerRadii(UIView* glow_view,
                         CGFloat top_left,
                         CGFloat top_right,
                         CGFloat bottom_left,
                         CGFloat bottom_right) const {
    ActorOverlayGlowView* actor_glow_view =
        static_cast<ActorOverlayGlowView*>(glow_view);
    CornerRadii expected_radii(top_left, top_right, bottom_left, bottom_right);
    EXPECT_EQ(actor_glow_view.cornerRadii, expected_radii);
  }

  // Key window helper.
  ScopedKeyWindow scoped_key_window_;
  // Center for browser layout guides.
  LayoutGuideCenter* layout_guide_center_ = nil;
  // Layout state used to observe app bar position changes.
  SceneLayoutState* layout_state_ = nil;
  // View controller under test.
  ActorOverlayViewController* view_controller_ = nil;
  // Task environment for mocking time and managing the run loop.
  web::WebTaskEnvironment task_environment_;
};

// Test that `ActorOverlayViewController` sets up the subviews correctly.
TEST_F(ActorOverlayViewControllerTest, SetupViewAndSubviews) {
  view_controller_ = [[ActorOverlayViewController alloc]
      initWithBrowserLayoutGuideCenter:layout_guide_center_
                            scrimColor:[UIColor blackColor]
                             glowColor:[UIColor whiteColor]];
  view_controller_.layoutState = layout_state_;

  // Force view load.
  EXPECT_NE(view_controller_.view, nil);

  // Use KVC to retrieve private subviews.
  UIView* scrim_view = [view_controller_ valueForKey:@"_scrimView"];
  UIView* glow_view = [view_controller_ valueForKey:@"_glowView"];

  ASSERT_NE(scrim_view, nil);
  ASSERT_NE(glow_view, nil);

  EXPECT_TRUE([scrim_view isKindOfClass:[ActorOverlayScrimView class]]);
  EXPECT_TRUE([glow_view isKindOfClass:[ActorOverlayGlowView class]]);

  // Both scrim and glow views should be visible by default.
  EXPECT_TRUE(view_controller_.scrimVisible);
  EXPECT_FALSE(scrim_view.hidden);
  EXPECT_FALSE(glow_view.hidden);
}

// Tests that setting `scrimVisible` to `NO` before the view loads hides the
// scrim while keeping the glow visible.
TEST_F(ActorOverlayViewControllerTest,
       SetScrimVisibleBeforeLoadViewHidesScrimAndKeepsGlowVisible) {
  view_controller_ = [[ActorOverlayViewController alloc]
      initWithBrowserLayoutGuideCenter:layout_guide_center_
                            scrimColor:[UIColor blackColor]
                             glowColor:[UIColor whiteColor]];
  view_controller_.scrimVisible = NO;
  view_controller_.layoutState = layout_state_;

  ASSERT_NE(view_controller_.view, nil);
  UIView* scrim_view = [view_controller_ valueForKey:@"_scrimView"];
  UIView* glow_view = [view_controller_ valueForKey:@"_glowView"];
  ASSERT_NE(scrim_view, nil);
  ASSERT_NE(glow_view, nil);

  EXPECT_TRUE(scrim_view.hidden);
  EXPECT_FALSE(glow_view.hidden);
}

// Tests that toggling `scrimVisible` updates `_scrimView.hidden`, keeps
// `_glowView` visible, and lets touches pass through when the scrim is hidden.
TEST_F(ActorOverlayViewControllerTest,
       ToggleScrimVisibleUpdatesVisibilityAndHitTesting) {
  view_controller_ = [[ActorOverlayViewController alloc]
      initWithBrowserLayoutGuideCenter:layout_guide_center_
                            scrimColor:[UIColor blackColor]
                             glowColor:[UIColor whiteColor]];
  view_controller_.layoutState = layout_state_;

  UIViewController* parent = [[UIViewController alloc] init];
  scoped_key_window_.Get().rootViewController = parent;
  [parent addChildViewController:view_controller_];
  UIView* overlay_view = view_controller_.view;
  [parent.view addSubview:overlay_view];
  [view_controller_ didMoveToParentViewController:parent];
  [parent.view layoutIfNeeded];

  UIView* scrim_view = [view_controller_ valueForKey:@"_scrimView"];
  UIView* glow_view = [view_controller_ valueForKey:@"_glowView"];
  ASSERT_NE(scrim_view, nil);
  ASSERT_NE(glow_view, nil);
  ASSERT_FALSE(CGRectIsEmpty(scrim_view.frame));

  const CGPoint test_point = CGPointMake(CGRectGetMidX(scrim_view.frame),
                                         CGRectGetMidY(scrim_view.frame));
  EXPECT_FALSE(scrim_view.hidden);
  EXPECT_FALSE(glow_view.hidden);
  EXPECT_EQ([overlay_view hitTest:test_point withEvent:nil], scrim_view);

  view_controller_.scrimVisible = NO;
  EXPECT_TRUE(scrim_view.hidden);
  EXPECT_FALSE(glow_view.hidden);
  EXPECT_EQ([overlay_view hitTest:test_point withEvent:nil], nil);

  view_controller_.scrimVisible = YES;
  EXPECT_FALSE(scrim_view.hidden);
  EXPECT_FALSE(glow_view.hidden);
  EXPECT_EQ([overlay_view hitTest:test_point withEvent:nil], scrim_view);
}

// Test that `LayoutState` `appBarPosition` default and bottom updates change
// constraints and corner radii accordingly.
TEST_F(ActorOverlayViewControllerTest,
       LayoutStateChangesConstraintsAndRadiiDefaultBottom) {
  view_controller_ = [[ActorOverlayViewController alloc]
      initWithBrowserLayoutGuideCenter:layout_guide_center_
                            scrimColor:[UIColor blackColor]
                             glowColor:[UIColor whiteColor]];
  view_controller_.layoutState = layout_state_;

  // Load view.
  UIView* view = view_controller_.view;
  ASSERT_NE(view, nil);

  NSLayoutConstraint* bottom_constraint =
      [view_controller_ valueForKey:@"_glowBottomConstraint"];
  NSLayoutConstraint* leading_constraint =
      [view_controller_ valueForKey:@"_glowLeadingConstraint"];
  NSLayoutConstraint* trailing_constraint =
      [view_controller_ valueForKey:@"_glowTrailingConstraint"];

  ASSERT_NE(bottom_constraint, nil);
  ASSERT_NE(leading_constraint, nil);
  ASSERT_NE(trailing_constraint, nil);

  UIView* glow_view = [view_controller_ valueForKey:@"_glowView"];
  ASSERT_NE(glow_view, nil);

  const CGFloat device_radius = DeviceCornerRadius();
  const BOOL is_tablet =
      ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_TABLET;
  const CGFloat expected_top_left = is_tablet ? 0.0 : device_radius;
  const CGFloat expected_top_right = is_tablet ? 0.0 : device_radius;

  // Default layout state is `kNone`.
  EXPECT_EQ(bottom_constraint.constant, 0.0);
  EXPECT_EQ(leading_constraint.constant, 0.0);
  EXPECT_EQ(trailing_constraint.constant, 0.0);
  ExpectCornerRadii(glow_view, expected_top_left, expected_top_right,
                    device_radius, device_radius);

  // Change to Bottom position.
  [layout_state_ setAppBarPosition:AppBarPosition::kBottom
                           passKey:ScenePassKey()];

  EXPECT_EQ(bottom_constraint.constant, -CurrentAppBarHeightPortrait(NO, NO));
  EXPECT_EQ(leading_constraint.constant, 0.0);
  EXPECT_EQ(trailing_constraint.constant, 0.0);
  ExpectCornerRadii(glow_view, expected_top_left, expected_top_right,
                    kAppBarCornerRadius, kAppBarCornerRadius);

  // Invoking the assistant container or Gemini floaty adjusts the bottom inset.
  [layout_state_ setAssistantContainerInvoked:YES
                                      passKey:LayoutStateTestPassKeyFactory::
                                                  CreateAssistantKey()];
  EXPECT_EQ(bottom_constraint.constant, -CurrentAppBarHeightPortrait(NO, YES));

  [layout_state_ setAssistantContainerInvoked:NO
                                      passKey:LayoutStateTestPassKeyFactory::
                                                  CreateAssistantKey()];
  [layout_state_ setGeminiFloatyInvoked:YES
                                passKey:LayoutStateTestPassKeyFactory::
                                            CreateAssistantKey()];
  EXPECT_EQ(bottom_constraint.constant, -CurrentAppBarHeightPortrait(YES, NO));
}

// Test that `LayoutState` `appBarPosition` left and right updates change
// constraints and corner radii accordingly.
TEST_F(ActorOverlayViewControllerTest,
       LayoutStateChangesConstraintsAndRadiiLeftRight) {
  view_controller_ = [[ActorOverlayViewController alloc]
      initWithBrowserLayoutGuideCenter:layout_guide_center_
                            scrimColor:[UIColor blackColor]
                             glowColor:[UIColor whiteColor]];
  view_controller_.layoutState = layout_state_;

  // Load view.
  UIView* view = view_controller_.view;
  ASSERT_NE(view, nil);

  NSLayoutConstraint* bottom_constraint =
      [view_controller_ valueForKey:@"_glowBottomConstraint"];
  NSLayoutConstraint* leading_constraint =
      [view_controller_ valueForKey:@"_glowLeadingConstraint"];
  NSLayoutConstraint* trailing_constraint =
      [view_controller_ valueForKey:@"_glowTrailingConstraint"];

  ASSERT_NE(bottom_constraint, nil);
  ASSERT_NE(leading_constraint, nil);
  ASSERT_NE(trailing_constraint, nil);

  UIView* glow_view = [view_controller_ valueForKey:@"_glowView"];
  ASSERT_NE(glow_view, nil);

  const CGFloat device_radius = DeviceCornerRadius();
  const BOOL is_tablet =
      ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_TABLET;
  const CGFloat expected_top_left = is_tablet ? 0.0 : device_radius;
  const CGFloat expected_top_right = is_tablet ? 0.0 : device_radius;

  // Change to Left position.
  [layout_state_ setAppBarPosition:AppBarPosition::kLeft
                           passKey:ScenePassKey()];

  EXPECT_EQ(bottom_constraint.constant, 0.0);
  EXPECT_EQ(leading_constraint.constant, AppBarHeightLandscape());
  EXPECT_EQ(trailing_constraint.constant, 0.0);
  ExpectCornerRadii(glow_view, kAppBarCornerRadius, expected_top_right,
                    kAppBarCornerRadius, device_radius);

  // Change to Right position.
  [layout_state_ setAppBarPosition:AppBarPosition::kRight
                           passKey:ScenePassKey()];

  EXPECT_EQ(bottom_constraint.constant, 0.0);
  EXPECT_EQ(leading_constraint.constant, 0.0);
  EXPECT_EQ(trailing_constraint.constant, -AppBarHeightLandscape());
  ExpectCornerRadii(glow_view, expected_top_left, kAppBarCornerRadius,
                    device_radius, kAppBarCornerRadius);
}

// Tests that fullscreen progress expands and restores the bottom glow inset and
// corner radii in `AppBarPosition::kBottom`, clamps out-of-range values, and
// does not affect landscape App Bar positions.
TEST_F(ActorOverlayViewControllerTest,
       FullscreenProgressUpdatesBottomGlowInsetAndRadii) {
  view_controller_ = [[ActorOverlayViewController alloc]
      initWithBrowserLayoutGuideCenter:layout_guide_center_
                            scrimColor:[UIColor blackColor]
                             glowColor:[UIColor whiteColor]];
  [layout_state_ setAppBarPosition:AppBarPosition::kBottom
                           passKey:ScenePassKey()];
  view_controller_.layoutState = layout_state_;
  // Pre-load progress must be applied on initial layout.
  view_controller_.fullscreenProgress = 0.0;
  ASSERT_NE(view_controller_.view, nil);

  NSLayoutConstraint* bottom_constraint =
      [view_controller_ valueForKey:@"_glowBottomConstraint"];
  NSLayoutConstraint* leading_constraint =
      [view_controller_ valueForKey:@"_glowLeadingConstraint"];
  UIView* glow_view = [view_controller_ valueForKey:@"_glowView"];
  ASSERT_NE(bottom_constraint, nil);
  ASSERT_NE(leading_constraint, nil);
  ASSERT_NE(glow_view, nil);

  const CGFloat device_radius = DeviceCornerRadius();
  const CGFloat expected_top_radius =
      ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_TABLET
          ? 0.0
          : device_radius;
  const CGFloat app_bar_height = CurrentAppBarHeightPortrait(NO, NO);

  // Fullscreen (progress = 0.0) extends to the bottom edge with device corners.
  EXPECT_EQ(view_controller_.fullscreenProgress, 0.0);
  EXPECT_EQ(bottom_constraint.constant, 0.0);
  ExpectCornerRadii(glow_view, expected_top_radius, expected_top_radius,
                    device_radius, device_radius);

  // Mid-scroll (progress = 0.5) tracks the partially collapsed App Bar.
  view_controller_.fullscreenProgress = 0.5;
  const CGFloat expected_mid_inset =
      app_bar_height - AlignValueToLowerPixel(0.5 * app_bar_height);
  const CGFloat expected_mid_radius =
      device_radius + (kAppBarCornerRadius - device_radius) * 0.5;
  EXPECT_EQ(view_controller_.fullscreenProgress, 0.5);
  EXPECT_EQ(bottom_constraint.constant, -expected_mid_inset);
  ExpectCornerRadii(glow_view, expected_top_radius, expected_top_radius,
                    expected_mid_radius, expected_mid_radius);

  // Out-of-range values clamp to [0.0, 1.0].
  view_controller_.fullscreenProgress = 1.5;
  EXPECT_EQ(view_controller_.fullscreenProgress, 1.0);
  EXPECT_EQ(bottom_constraint.constant, -app_bar_height);
  ExpectCornerRadii(glow_view, expected_top_radius, expected_top_radius,
                    kAppBarCornerRadius, kAppBarCornerRadius);

  view_controller_.fullscreenProgress = -0.5;
  EXPECT_EQ(view_controller_.fullscreenProgress, 0.0);
  EXPECT_EQ(bottom_constraint.constant, 0.0);
  ExpectCornerRadii(glow_view, expected_top_radius, expected_top_radius,
                    device_radius, device_radius);

  // Landscape stays fixed regardless of fullscreen updates, while retaining the
  // updated progress for when portrait resumes.
  [layout_state_ setAppBarPosition:AppBarPosition::kLeft
                           passKey:ScenePassKey()];
  view_controller_.fullscreenProgress = 1.0;
  EXPECT_EQ(view_controller_.fullscreenProgress, 1.0);
  EXPECT_EQ(bottom_constraint.constant, 0.0);
  EXPECT_EQ(leading_constraint.constant, AppBarHeightLandscape());

  [layout_state_ setAppBarPosition:AppBarPosition::kBottom
                           passKey:ScenePassKey()];
  EXPECT_EQ(bottom_constraint.constant, -app_bar_height);
  EXPECT_EQ(leading_constraint.constant, 0.0);
}

}  // namespace
