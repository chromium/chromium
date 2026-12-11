// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/first_run/guided_tour/coordinator/guided_tour_bubble_coordinator.h"

#import <UIKit/UIKit.h>

#import <memory>

#import "base/i18n/test/scoped_rtl_for_testing.h"
#import "base/test/scoped_feature_list.h"
#import "ios/chrome/browser/bubble/ui_bundled/bubble_constants.h"
#import "ios/chrome/browser/bubble/ui_bundled/bubble_util.h"
#import "ios/chrome/browser/bubble/ui_bundled/guided_tour/guided_tour_bubble_view_controller_presenter.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_scene_agent.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_util.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"

// Exposes the private anchor and layout helpers of
// `GuidedTourBubbleCoordinator` for testing.
@interface GuidedTourBubbleCoordinator (Testing)
- (UIView*)anchorView;
- (CGPoint)anchorPointForAnchorView:(UIView*)anchorView;
- (BOOL)shouldPointArrowDown;
- (BubbleAlignment)bubbleAlignment;
- (BOOL)isVerticalBarColumnActive;
@end

namespace {

// Size of a folded iPhone Duo's screen in portrait.
constexpr CGSize kFoldedPortraitSize = {437, 678};

// Frames of the vertical sidebar's tab grid button in the bottom half of a
// column on the right and on the left edge, and in the top half.
constexpr CGRect kRightSidebarTabGridFrame = {{399, 520}, {38, 38}};
constexpr CGRect kLeftSidebarTabGridFrame = {{0, 520}, {38, 38}};
constexpr CGRect kTopRightSidebarTabGridFrame = {{399, 100}, {38, 38}};
// Frame of the tab grid page control floating at the bottom of the content
// column, next to a column on the right.
constexpr CGRect kFloatingPageControlFrame = {{86, 600}, {180, 36}};

// Tests `GuidedTourBubbleCoordinator` while the vertical bar column is active
// (iPhone Duo folded), where the NTP step points at the vertical sidebar's tab
// grid button, and the tab grid steps at the floating page control.
class GuidedTourBubbleCoordinatorTest : public PlatformTest {
 protected:
  GuidedTourBubbleCoordinatorTest()
      : profile_(TestProfileIOS::Builder().Build()),
        scene_state_([[SceneState alloc] init]),
        browser_(profile_.get(), scene_state_) {
    [scene_state_ addAgent:[[LayoutGuideSceneAgent alloc] init]];
    base_view_controller_ = [[UIViewController alloc] init];
    base_view_controller_.view.frame = {CGPointZero, kFoldedPortraitSize};
    coordinator_ =
        [[GuidedTourBubbleCoordinator alloc] initWithStep:GuidedTourStep::kNTP
                                       baseViewController:base_view_controller_
                                                  browser:&browser_
                                          completionBlock:nil];
  }

  // Places the sidebar's tab grid button at `frame` in the base view, with the
  // vertical bar column active. Returns the partial mock, which stubs
  // `coordinator_` in place, for `-stopMocking`.
  OCMockObject* SetUpSidebarTabGridButton(CGRect frame) {
    tab_grid_button_ = [[UIView alloc] initWithFrame:frame];
    [base_view_controller_.view addSubview:tab_grid_button_];
    id mock = OCMPartialMock(coordinator_);
    OCMStub([mock anchorView]).andReturn(tab_grid_button_);
    OCMStub([mock isVerticalBarColumnActive]).andReturn(YES);
    return mock;
  }

  // Returns the anchor x that keeps the bubble on screen for a button at
  // `frame`, given the margin the presenter keeps on the right.
  CGFloat ClampedAnchorX(CGRect frame) {
    return bubble_util::AnchorXKeepingBubbleOnScreen(
        CGRectGetMidX(frame),
        kFoldedPortraitSize.width - kGuidedTourBubbleTrailingMargin);
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  SceneState* scene_state_;
  TestBrowser browser_;
  UIViewController* base_view_controller_;
  UIView* tab_grid_button_;
  GuidedTourBubbleCoordinator* coordinator_;
};

// Tests that, in the Legacy IA, the bubble anchors to the view under the tab
// switcher guide when it isn't a Legacy toolbar button, e.g. the sidebar's tab
// grid button, which has no spotlight view.
TEST_F(GuidedTourBubbleCoordinatorTest, NTPStepAnchorsToSidebarTabGridButton) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kChromeNextIa);
  UIView* tab_grid_button =
      [[UIView alloc] initWithFrame:kRightSidebarTabGridFrame];
  [base_view_controller_.view addSubview:tab_grid_button];
  [LayoutGuideCenterForBrowser(&browser_) referenceView:tab_grid_button
                                              underName:kTabSwitcherGuide];
  EXPECT_EQ(tab_grid_button, [coordinator_ anchorView]);
}

// Tests that the bubble points down at a button in the bottom half of a column
// on the right, trailing aligned, with its anchor moved away from the right
// edge for the bubble to fit.
TEST_F(GuidedTourBubbleCoordinatorTest, NTPStepAtBottomOfRightSidebar) {
  OCMockObject* mock = SetUpSidebarTabGridButton(kRightSidebarTabGridFrame);

  EXPECT_TRUE([coordinator_ shouldPointArrowDown]);
  EXPECT_EQ(BubbleAlignmentBottomOrTrailing, [coordinator_ bubbleAlignment]);
  CGPoint anchor_point =
      [coordinator_ anchorPointForAnchorView:tab_grid_button_];
  EXPECT_EQ(CGRectGetMinY(kRightSidebarTabGridFrame), anchor_point.y);
  EXPECT_EQ(ClampedAnchorX(kRightSidebarTabGridFrame), anchor_point.x);
  EXPECT_LT(anchor_point.x, CGRectGetMidX(kRightSidebarTabGridFrame));
  [mock stopMocking];
}

// Tests that the bubble is leading aligned at a column on the left edge, with
// its anchor moved away from that edge.
TEST_F(GuidedTourBubbleCoordinatorTest, NTPStepAtLeftSidebar) {
  OCMockObject* mock = SetUpSidebarTabGridButton(kLeftSidebarTabGridFrame);

  EXPECT_EQ(BubbleAlignmentTopOrLeading, [coordinator_ bubbleAlignment]);
  CGFloat anchor_x = [coordinator_ anchorPointForAnchorView:tab_grid_button_].x;
  EXPECT_EQ(ClampedAnchorX(kLeftSidebarTabGridFrame), anchor_x);
  EXPECT_GT(anchor_x, CGRectGetMidX(kLeftSidebarTabGridFrame));
  [mock stopMocking];
}

// Tests that the bubble points up at a button in the top half of the column.
TEST_F(GuidedTourBubbleCoordinatorTest, NTPStepAtTopOfSidebar) {
  OCMockObject* mock = SetUpSidebarTabGridButton(kTopRightSidebarTabGridFrame);

  EXPECT_FALSE([coordinator_ shouldPointArrowDown]);
  EXPECT_EQ(CGRectGetMaxY(kTopRightSidebarTabGridFrame),
            [coordinator_ anchorPointForAnchorView:tab_grid_button_].y);
  [mock stopMocking];
}

// Tests that the bubble is leading aligned at a column on the right in RTL, as
// bubble alignments are expressed in leading and trailing terms.
TEST_F(GuidedTourBubbleCoordinatorTest, NTPStepAlignmentInRTL) {
  base::i18n::ScopedRTLForTesting scoped_rtl(/*rtl=*/true);
  OCMockObject* mock = SetUpSidebarTabGridButton(kRightSidebarTabGridFrame);
  EXPECT_EQ(BubbleAlignmentTopOrLeading, [coordinator_ bubbleAlignment]);
  [mock stopMocking];
}

// Tests that the tab grid page control steps point down at the page control
// floating at the bottom while the vertical bar column is active, and keep
// pointing up otherwise.
TEST_F(GuidedTourBubbleCoordinatorTest, PageControlStepsAtFloatingPageControl) {
  UIView* page_control =
      [[UIView alloc] initWithFrame:kFloatingPageControlFrame];
  [base_view_controller_.view addSubview:page_control];
  for (GuidedTourStep step :
       {GuidedTourStep::kTabGridIncognito, GuidedTourStep::kTabGridTabGroup}) {
    for (bool column_active : {true, false}) {
      GuidedTourBubbleCoordinator* coordinator =
          [[GuidedTourBubbleCoordinator alloc]
                    initWithStep:step
              baseViewController:base_view_controller_
                         browser:&browser_
                 completionBlock:nil];
      id mock = OCMPartialMock(coordinator);
      OCMStub([mock anchorView]).andReturn(page_control);
      OCMStub([mock isVerticalBarColumnActive])
          .andReturn(static_cast<BOOL>(column_active));

      EXPECT_EQ(column_active, [coordinator shouldPointArrowDown]);
      EXPECT_EQ(column_active ? CGRectGetMinY(kFloatingPageControlFrame)
                              : CGRectGetMaxY(kFloatingPageControlFrame),
                [coordinator anchorPointForAnchorView:page_control].y);
      [mock stopMocking];
    }
  }
}

}  // namespace
