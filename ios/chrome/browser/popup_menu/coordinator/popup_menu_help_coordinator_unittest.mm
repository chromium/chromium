// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/popup_menu/coordinator/popup_menu_help_coordinator.h"

#import "base/i18n/test/scoped_rtl_for_testing.h"
#import "base/test/scoped_feature_list.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "components/prefs/testing_pref_service.h"
#import "components/sync_preferences/testing_pref_service_syncable.h"
#import "ios/chrome/browser/bubble/ui_bundled/bubble_constants.h"
#import "ios/chrome/browser/bubble/ui_bundled/bubble_util.h"
#import "ios/chrome/browser/bubble/ui_bundled/bubble_view_controller_presenter+Testing.h"
#import "ios/chrome/browser/bubble/ui_bundled/bubble_view_controller_presenter.h"
#import "ios/chrome/browser/default_browser/model/utils_test_support.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_scene_agent.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_util.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/prefs/browser_prefs.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/browser/toolbar/coordinator/main_toolbar_coordinator.h"
#import "ios/chrome/test/testing_application_context.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

// Exposes the private methods that decide where tools menu bubbles point.
@interface PopupMenuHelpCoordinator (Testing)
- (CGRect)toolsMenuFrameInBaseView;
- (BOOL)isVerticalBarColumnActive;
- (BOOL)isToolsMenuAtBottom;
- (BOOL)isToolsMenuAtLeading;
- (BubbleViewControllerPresenter*)
    newOverflowMenuBubblePresenterWithAnchorXInParent:(CGFloat)anchorXInParent
                                      parentViewWidth:(CGFloat)parentViewWidth
                                                 text:(NSString*)text
                                           bubbleType:(BubbleViewType)bubbleType
                                      pageControlPage:
                                          (BubblePageControlPage)pageControlPage
                                totalPageControlPages:
                                    (NSInteger)totalPageControlPages
                                    dismissalCallback:
                                        (CallbackWithIPHDismissalReasonType)
                                            dismissalCallback;
- (CGPoint)bubbleAnchorPointForToolsMenuFrame:(CGRect)toolsMenuFrame
                               arrowDirection:
                                   (BubbleArrowDirection)arrowDirection;
@end

namespace {

// Size of the base view in the vertical sidebar tests: a folded iPhone Duo in
// portrait.
constexpr CGSize kFoldedPortraitSize = {437, 678};

// Frames of the vertical sidebar's tools menu button over a column on the
// right and on the left edge, and of a top toolbar button.
constexpr CGRect kRightSidebarToolsMenuFrame = {{399, 611}, {38, 38}};
constexpr CGRect kLeftSidebarToolsMenuFrame = {{0, 611}, {38, 38}};
constexpr CGRect kTopToolbarToolsMenuFrame = {{399, 50}, {38, 38}};

class PopupMenuHelpCoordinatorTest : public PlatformTest {
 public:
  void SetUp() override {
    PlatformTest::SetUp();
    ClearDefaultBrowserPromoData();

    local_state_ = std::make_unique<TestingPrefServiceSimple>();
    RegisterLocalStatePrefs(local_state_->registry());
    TestingApplicationContext::GetGlobal()->SetLocalState(local_state_.get());

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        feature_engagement::TrackerFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<feature_engagement::test::MockTracker>));

    profile_ = std::move(builder).Build();

    scene_state_ = [[SceneState alloc] init];
    LayoutGuideSceneAgent* layout_guide_scene_agent =
        [[LayoutGuideSceneAgent alloc] init];
    [scene_state_ addAgent:layout_guide_scene_agent];
    browser_ = std::make_unique<TestBrowser>(profile_.get(), scene_state_);
    root_view_controller_ = [[UIViewController alloc] init];
    popup_menu_help_coordinator_ = [[PopupMenuHelpCoordinator alloc]
        initWithBaseViewController:root_view_controller_
                           browser:browser_.get()];
    popupMenuUIUpdating_ = OCMProtocolMock(@protocol(PopupMenuUIUpdating));
    popup_menu_help_coordinator_.UIUpdater = popupMenuUIUpdating_;
    [popup_menu_help_coordinator_ start];

    tracker_ = static_cast<feature_engagement::test::MockTracker*>(
        feature_engagement::TrackerFactory::GetForProfile(profile_.get()));
    ON_CALL(*tracker_, IsInitialized()).WillByDefault(testing::Return(true));
  }

  void TearDown() override {
    ClearDefaultBrowserPromoData();
    [popup_menu_help_coordinator_ stop];
    popup_menu_help_coordinator_ = nil;
    root_view_controller_ = nil;
    browser_.reset();
    tracker_ = nullptr;
    profile_.reset();
    TestingApplicationContext::GetGlobal()->SetLocalState(nullptr);
    local_state_.reset();
    PlatformTest::TearDown();
  }

 protected:
  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestingPrefServiceSimple> local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  SceneState* scene_state_;
  std::unique_ptr<TestBrowser> browser_;
  // Owned here, as the coordinator only keeps a weak reference to it.
  UIViewController* root_view_controller_;
  PopupMenuHelpCoordinator* popup_menu_help_coordinator_;
  id<PopupMenuUIUpdating> popupMenuUIUpdating_;
  raw_ptr<feature_engagement::test::MockTracker> tracker_;
};

// Test that blue dot is set on foreground.
TEST_F(PopupMenuHelpCoordinatorTest, ShowBlueDotSetOnForeground) {
  ON_CALL(
      *tracker_,
      ShouldTriggerHelpUI(testing::Ref(
          feature_engagement::kIPHiOSDefaultBrowserOverflowMenuBadgeFeature)))
      .WillByDefault(testing::Return(true));
  OCMExpect([popupMenuUIUpdating_ setOverflowMenuBlueDot:YES]);

  // Move to foreground and check the expectations.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  EXPECT_TRUE([popup_menu_help_coordinator_ hasBlueDotForOverflowMenu]);
  EXPECT_OCMOCK_VERIFY((id)popupMenuUIUpdating_);
}
//

// Test that blue dot is not set on foreground when FET feature is not eligible.
TEST_F(PopupMenuHelpCoordinatorTest, DontShowBlueDotSetOnForeground) {
  ON_CALL(
      *tracker_,
      ShouldTriggerHelpUI(testing::Ref(
          feature_engagement::kIPHiOSDefaultBrowserOverflowMenuBadgeFeature)))
      .WillByDefault(testing::Return(false));
  OCMExpect([popupMenuUIUpdating_ setOverflowMenuBlueDot:NO]);

  // Move to foreground and check the expectations.
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;

  EXPECT_FALSE([popup_menu_help_coordinator_ hasBlueDotForOverflowMenu]);
  EXPECT_OCMOCK_VERIFY((id)popupMenuUIUpdating_);
}

// Verifies that the Level Up walkthrough target item (Tools menu layout guide)
// can be created in the LayoutGuideCenter.
TEST_F(PopupMenuHelpCoordinatorTest, HasToolsMenuLayoutGuideLevelUpTarget) {
  LayoutGuideCenter* layoutGuideCenter =
      LayoutGuideCenterForBrowser(browser_.get());
  EXPECT_NE([layoutGuideCenter makeLayoutGuideNamed:kToolsMenuGuide], nil);
}

// Returns whether `coordinator` considers the tools menu button at `frame`, in
// the base view's coordinates, at the leading edge. The button's frame is
// stubbed, as `LayoutGuideCenter` only tracks views in a window.
bool IsToolsMenuAtLeading(PopupMenuHelpCoordinator* coordinator, CGRect frame) {
  id mock = OCMPartialMock(coordinator);
  OCMStub([mock toolsMenuFrameInBaseView]).andReturn(frame);
  bool at_leading = [mock isToolsMenuAtLeading];
  [mock stopMocking];
  return at_leading;
}

// Tests that, in the Next IA, the tools menu button is at the leading edge in
// the left half of the base view in LTR, and in its right half in RTL, as
// bubble alignments are expressed in leading and trailing terms.
TEST_F(PopupMenuHelpCoordinatorTest,
       NextIaToolsMenuAtLeadingFollowsLayoutDirection) {
  base::test::ScopedFeatureList feature_list(kChromeNextIa);
  root_view_controller_.view.frame = CGRectMake(0, 0, 400, 800);
  const CGRect left_frame = CGRectMake(0, 50, 38, 38);
  const CGRect right_frame = CGRectMake(362, 50, 38, 38);
  EXPECT_TRUE(IsToolsMenuAtLeading(popup_menu_help_coordinator_, left_frame));
  EXPECT_FALSE(IsToolsMenuAtLeading(popup_menu_help_coordinator_, right_frame));

  base::i18n::ScopedRTLForTesting scoped_rtl(/*rtl=*/true);
  EXPECT_FALSE(IsToolsMenuAtLeading(popup_menu_help_coordinator_, left_frame));
  EXPECT_TRUE(IsToolsMenuAtLeading(popup_menu_help_coordinator_, right_frame));
}

// Tests that overflow menu IPHs, e.g. the Level Up walkthrough's, are leading
// aligned when anchored in the leading half of the menu: its left half in LTR,
// and its right half in RTL.
TEST_F(PopupMenuHelpCoordinatorTest,
       OverflowMenuIPHAlignmentFollowsLayoutDirection) {
  constexpr CGFloat kMenuWidth = 400;
  constexpr CGFloat kLeftAnchorX = 50;
  constexpr CGFloat kRightAnchorX = 350;
  PopupMenuHelpCoordinator* coordinator = popup_menu_help_coordinator_;
  auto alignment = [coordinator](CGFloat anchor_x) {
    return [coordinator
               newOverflowMenuBubblePresenterWithAnchorXInParent:anchor_x
                                                 parentViewWidth:kMenuWidth
                                                            text:@"text"
                                                      bubbleType:
                                                          BubbleViewTypeDefault
                                                 pageControlPage:
                                                     BubblePageControlPageNone
                                           totalPageControlPages:0
                                               dismissalCallback:nil]
        .alignment;
  };

  EXPECT_EQ(BubbleAlignmentTopOrLeading, alignment(kLeftAnchorX));
  EXPECT_EQ(BubbleAlignmentBottomOrTrailing, alignment(kRightAnchorX));

  base::i18n::ScopedRTLForTesting scoped_rtl(/*rtl=*/true);
  EXPECT_EQ(BubbleAlignmentBottomOrTrailing, alignment(kLeftAnchorX));
  EXPECT_EQ(BubbleAlignmentTopOrLeading, alignment(kRightAnchorX));
}

// Places the tools menu button at `frame` in a base view the size of a folded
// iPhone Duo, with the vertical bar column active. The button's frame is
// stubbed, as `LayoutGuideCenter` only tracks views in a window. Returns the
// partial mock, which stubs `coordinator` in place, for `-stopMocking`.
OCMockObject* SetUpVerticalSidebarToolsMenu(
    PopupMenuHelpCoordinator* coordinator,
    CGRect frame) {
  coordinator.baseViewController.view.frame = {CGPointZero,
                                               kFoldedPortraitSize};
  id mock = OCMPartialMock(coordinator);
  OCMStub([mock toolsMenuFrameInBaseView]).andReturn(frame);
  OCMStub([mock isVerticalBarColumnActive]).andReturn(YES);
  return mock;
}

// Expects that tools menu bubbles point down at the vertical sidebar's tools
// menu button at the bottom of the column on the right, whatever the omnibox
// position.
void ExpectToolsMenuAtBottomOfRightSidebar(
    PopupMenuHelpCoordinator* coordinator) {
  OCMockObject* mock =
      SetUpVerticalSidebarToolsMenu(coordinator, kRightSidebarToolsMenuFrame);
  EXPECT_TRUE([coordinator isToolsMenuAtBottom]);
  EXPECT_FALSE([coordinator isToolsMenuAtLeading]);
  // The bubble points at the button's top edge, kept far enough from the right
  // edge for the bubble to fit.
  CGPoint anchor_point = [coordinator
      bubbleAnchorPointForToolsMenuFrame:kRightSidebarToolsMenuFrame
                          arrowDirection:BubbleArrowDirectionDown];
  EXPECT_EQ(CGRectGetMinY(kRightSidebarToolsMenuFrame), anchor_point.y);
  EXPECT_EQ(bubble_util::AnchorXKeepingBubbleOnScreen(
                CGRectGetMidX(kRightSidebarToolsMenuFrame),
                kFoldedPortraitSize.width),
            anchor_point.x);
  EXPECT_LT(anchor_point.x, CGRectGetMidX(kRightSidebarToolsMenuFrame));
  [mock stopMocking];
}

// Tests that, while the vertical bar column is active, tools menu bubbles
// point down at the sidebar's tools menu button in the Legacy IA.
TEST_F(PopupMenuHelpCoordinatorTest, VerticalSidebarToolsMenuAtBottom) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kChromeNextIa);
  ExpectToolsMenuAtBottomOfRightSidebar(popup_menu_help_coordinator_);
}

// Tests that, while the vertical bar column is active, tools menu bubbles
// point down at the sidebar's tools menu button in the Next IA.
TEST_F(PopupMenuHelpCoordinatorTest, VerticalSidebarToolsMenuAtBottomNextIa) {
  base::test::ScopedFeatureList feature_list(kChromeNextIa);
  ExpectToolsMenuAtBottomOfRightSidebar(popup_menu_help_coordinator_);
}

// Tests that, while the vertical bar column is active on the left edge, tools
// menu bubbles are leading aligned and stay on screen.
TEST_F(PopupMenuHelpCoordinatorTest, VerticalSidebarToolsMenuAtLeftEdge) {
  PopupMenuHelpCoordinator* coordinator = popup_menu_help_coordinator_;
  OCMockObject* mock =
      SetUpVerticalSidebarToolsMenu(coordinator, kLeftSidebarToolsMenuFrame);

  EXPECT_TRUE([coordinator isToolsMenuAtBottom]);
  EXPECT_TRUE([coordinator isToolsMenuAtLeading]);
  CGFloat anchor_x =
      [coordinator bubbleAnchorPointForToolsMenuFrame:kLeftSidebarToolsMenuFrame
                                       arrowDirection:BubbleArrowDirectionDown]
          .x;
  EXPECT_EQ(
      bubble_util::AnchorXKeepingBubbleOnScreen(
          CGRectGetMidX(kLeftSidebarToolsMenuFrame), kFoldedPortraitSize.width),
      anchor_x);
  EXPECT_GT(anchor_x, CGRectGetMidX(kLeftSidebarToolsMenuFrame));
  [mock stopMocking];
}

// Tests that, while the vertical bar column is active, tools menu bubbles
// point up at a tools menu button at the top of the screen.
TEST_F(PopupMenuHelpCoordinatorTest, VerticalBarColumnToolsMenuAtTop) {
  PopupMenuHelpCoordinator* coordinator = popup_menu_help_coordinator_;
  OCMockObject* mock =
      SetUpVerticalSidebarToolsMenu(coordinator, kTopToolbarToolsMenuFrame);

  EXPECT_FALSE([coordinator isToolsMenuAtBottom]);
  EXPECT_EQ(
      CGRectGetMaxY(kTopToolbarToolsMenuFrame),
      [coordinator bubbleAnchorPointForToolsMenuFrame:kTopToolbarToolsMenuFrame
                                       arrowDirection:BubbleArrowDirectionUp]
          .y);
  [mock stopMocking];
}

// Tests that, while the vertical bar column is active, tools menu bubbles are
// leading aligned at the right edge in RTL, as bubble alignments are
// expressed in leading and trailing terms.
TEST_F(PopupMenuHelpCoordinatorTest, VerticalSidebarToolsMenuAtLeadingInRTL) {
  base::i18n::ScopedRTLForTesting scoped_rtl(/*rtl=*/true);
  PopupMenuHelpCoordinator* coordinator = popup_menu_help_coordinator_;
  OCMockObject* mock =
      SetUpVerticalSidebarToolsMenu(coordinator, kRightSidebarToolsMenuFrame);
  EXPECT_TRUE([coordinator isToolsMenuAtLeading]);
  [mock stopMocking];

  mock = SetUpVerticalSidebarToolsMenu(coordinator, kLeftSidebarToolsMenuFrame);
  EXPECT_FALSE([coordinator isToolsMenuAtLeading]);
  [mock stopMocking];
}

}  // namespace
