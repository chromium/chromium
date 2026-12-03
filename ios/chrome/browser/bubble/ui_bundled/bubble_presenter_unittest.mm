// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/bubble/ui_bundled/bubble_presenter.h"

#import <UIKit/UIKit.h>

#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "base/test/scoped_feature_list.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "components/omnibox/browser/omnibox_pref_names.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/bubble/ui_bundled/bubble_presenter_delegate.h"
#import "ios/chrome/browser/bubble/ui_bundled/bubble_view_controller_presenter.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"

@interface FakeBubblePresenterDelegate : NSObject <BubblePresenterDelegate>
@property(nonatomic, assign) BOOL rootViewVisible;
@end

@implementation FakeBubblePresenterDelegate
- (BOOL)rootViewVisibleForBubblePresenter:(BubblePresenter*)bubblePresenter {
  return _rootViewVisible;
}
- (BOOL)isNTPActiveForBubblePresenter:(BubblePresenter*)bubblePresenter {
  return NO;
}
- (void)scrollNTPToTopForBubblePresenter:(BubblePresenter*)bubblePresenter {
}
- (BOOL)isOverscrollActionsSupportedForBubblePresenter:
    (BubblePresenter*)bubblePresenter {
  return YES;
}
- (void)bubblePresenterDidPerformPullToRefreshGesture:
    (BubblePresenter*)bubblePresenter {
}
- (void)bubblePresenter:(BubblePresenter*)bubblePresenter
    didPerformSwipeToNavigateInDirection:
        (UISwipeGestureRecognizerDirection)direction {
}
@end

@interface BubblePresenter (Testing)
- (BubbleViewControllerPresenter*)bubblePresenterForFeatureForTesting:
    (const base::Feature&)feature;
- (BOOL)isGuideAtBottom:(GuideName*)guideName;
- (BOOL)isGuideAtLeading:(GuideName*)guideName;
- (BOOL)isVerticalBarColumnActive;
- (BubbleArrowDirection)toolsMenuArrowDirection;
- (BubbleAlignment)toolsMenuAlignment;
- (BubbleArrowDirection)sidebarAssistantButtonArrowDirection;
- (BubbleAlignment)sidebarAssistantButtonAlignment;
@end

namespace {

class BubblePresenterTest : public PlatformTest {
 protected:
  BubblePresenterTest() {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        feature_engagement::TrackerFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<
                testing::NiceMock<feature_engagement::test::MockTracker>>));
    profile_ = std::move(builder).Build();
    mock_tracker_ = static_cast<feature_engagement::test::MockTracker*>(
        feature_engagement::TrackerFactory::GetForProfile(profile_.get()));
    browser_ = std::make_unique<TestBrowser>(profile_.get());
    web_state_list_ = browser_->GetWebStateList();
    layout_guide_center_ = [[LayoutGuideCenter alloc] init];

    bubble_presenter_ =
        [[BubblePresenter alloc] initWithLayoutGuideCenter:layout_guide_center_
                                         engagementTracker:mock_tracker_
                                              webStateList:web_state_list_
                                      fullscreenController:nullptr
                                               layoutState:nil
                             overlayPresenterForWebContent:nullptr
                                             infobarBanner:nullptr
                                              infobarModal:nullptr];

    delegate_ = [[FakeBubblePresenterDelegate alloc] init];
    bubble_presenter_.delegate = delegate_;
  }

  void TearDown() override {
    [bubble_presenter_ disconnect];
    PlatformTest::TearDown();
  }

  // Shows `bubble_presenter_` in `root_view_controller_`, with the vertical bar
  // column `vertical_bar_active` and the tools menu guide `at_bottom` and
  // `at_leading`. Returns the partial mock, which stubs `bubble_presenter_` in
  // place, for `-stopMocking`.
  OCMockObject* StubToolsMenuPosition(bool vertical_bar_active,
                                      bool at_bottom,
                                      bool at_leading) {
    [root_view_controller_.view layoutIfNeeded];
    bubble_presenter_.rootViewController = root_view_controller_;
    id mock = OCMPartialMock(bubble_presenter_);
    OCMStub([mock isVerticalBarColumnActive])
        .andReturn(vertical_bar_active ? YES : NO);
    OCMStub([mock isGuideAtBottom:kToolsMenuGuide])
        .andReturn(at_bottom ? YES : NO);
    OCMStub([mock isGuideAtLeading:kToolsMenuGuide])
        .andReturn(at_leading ? YES : NO);
    return mock;
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  raw_ptr<feature_engagement::test::MockTracker> mock_tracker_ = nullptr;
  std::unique_ptr<TestBrowser> browser_;
  LayoutGuideCenter* layout_guide_center_;
  raw_ptr<WebStateList> web_state_list_ = nullptr;
  BubblePresenter* bubble_presenter_ = nil;
  FakeBubblePresenterDelegate* delegate_ = nil;
  // Held here, as `bubble_presenter_` only keeps it weakly.
  UIViewController* root_view_controller_ = [[UIViewController alloc] init];
};

// Test presentSendTabToSelfOmniboxBubble when preconditions are not met.
TEST_F(BubblePresenterTest, PresentSendTabToSelfOmniboxBubblePreconditions) {
  delegate_.rootViewVisible = NO;
  [bubble_presenter_ presentSendTabToSelfOmniboxBubble];
  EXPECT_EQ(nil, [bubble_presenter_
                     bubblePresenterForFeatureForTesting:
                         feature_engagement::kIPHSendTabToSelfOmnibox]);
}

// Test presentSendTabToSelfOmniboxBubble execution logic when preconditions
// pass.
TEST_F(BubblePresenterTest, PresentSendTabToSelfOmniboxBubble) {
  UIViewController* root_view_controller = [[UIViewController alloc] init];
  bubble_presenter_.rootViewController = root_view_controller;
  delegate_.rootViewVisible = YES;
  auto web_state = std::make_unique<web::FakeWebState>();
  web_state_list_->InsertWebState(
      std::move(web_state),
      WebStateList::InsertionParams::AtIndex(0).Activate());

  [bubble_presenter_ presentSendTabToSelfOmniboxBubble];
  EXPECT_NE(nil, [bubble_presenter_
                     bubblePresenterForFeatureForTesting:
                         feature_engagement::kIPHSendTabToSelfOmnibox]);
}

// Test presentReaderModeOptionsBubble when preconditions are not met.
TEST_F(BubblePresenterTest, PresentReaderModeOptionsBubblePreconditions) {
  // When the entry point guide is not referenced, the bubble should not be
  // presented.
  [bubble_presenter_ presentReaderModeOptionsBubble];
  EXPECT_EQ(nil, [bubble_presenter_
                     bubblePresenterForFeatureForTesting:
                         feature_engagement::kIPHiOSReaderModeOptionsFeature]);
}

// Test presentReaderModeOptionsBubble execution logic when preconditions pass.
TEST_F(BubblePresenterTest, PresentReaderModeOptionsBubble) {
  UIViewController* root_view_controller = [[UIViewController alloc] init];
  bubble_presenter_.rootViewController = root_view_controller;
  delegate_.rootViewVisible = YES;

  UIView* anchor_view =
      [[UIView alloc] initWithFrame:CGRectMake(100.0, 100.0, 44.0, 44.0)];
  [root_view_controller.view addSubview:anchor_view];
  [layout_guide_center_ referenceView:anchor_view
                            underName:kReaderModeOptionsEntrypointGuide];

  auto web_state = std::make_unique<web::FakeWebState>();
  web_state_list_->InsertWebState(
      std::move(web_state),
      WebStateList::InsertionParams::AtIndex(0).Activate());

  [bubble_presenter_ presentReaderModeOptionsBubble];
  EXPECT_NE(nil, [bubble_presenter_
                     bubblePresenterForFeatureForTesting:
                         feature_engagement::kIPHiOSReaderModeOptionsFeature]);
}

// Test that presentToolbarSwipeGestureInProductHelp is gated on
// !CanShowTabStrip(rootViewController).
TEST_F(BubblePresenterTest, PresentToolbarSwipeGestureInProductHelpSizeClass) {
  UIViewController* root_view_controller = [[UIViewController alloc] init];
  bubble_presenter_.rootViewController = root_view_controller;
  delegate_.rootViewVisible = YES;
  auto web_state = std::make_unique<web::FakeWebState>();
  web_state_list_->InsertWebState(
      std::move(web_state),
      WebStateList::InsertionParams::AtIndex(0).Activate());

  // When both horizontal and vertical size classes are Regular, the tab strip
  // can be shown and the toolbar swipe IPH should not be evaluated.
  root_view_controller.traitOverrides.horizontalSizeClass =
      UIUserInterfaceSizeClassRegular;
  root_view_controller.traitOverrides.verticalSizeClass =
      UIUserInterfaceSizeClassRegular;
  [root_view_controller.view layoutIfNeeded];

  EXPECT_CALL(*mock_tracker_,
              WouldTriggerHelpUI(testing::Ref(
                  feature_engagement::kIPHiOSSwipeToolbarToChangeTabFeature)))
      .Times(0);
  [bubble_presenter_ presentToolbarSwipeGestureInProductHelp];
  testing::Mock::VerifyAndClearExpectations(mock_tracker_);

  // When horizontal size class is Compact, the tab strip is hidden and the
  // toolbar swipe IPH should evaluate the feature engagement tracker.
  root_view_controller.traitOverrides.horizontalSizeClass =
      UIUserInterfaceSizeClassCompact;
  [root_view_controller.view layoutIfNeeded];

  EXPECT_CALL(*mock_tracker_,
              WouldTriggerHelpUI(testing::Ref(
                  feature_engagement::kIPHiOSSwipeToolbarToChangeTabFeature)))
      .Times(1);
  [bubble_presenter_ presentToolbarSwipeGestureInProductHelp];
}

// Tests that `presentBottomOmniboxBubble` does not present when preconditions
// are not met (e.g. omnibox is already at the bottom or page is the NTP).
TEST_F(BubblePresenterTest, PresentBottomOmniboxBubblePreconditions) {
  if (!IsBottomOmniboxAvailable()) {
    return;
  }
  base::test::ScopedFeatureList feature_list(kChromeNextIa);
  UIViewController* root_view_controller = [[UIViewController alloc] init];
  bubble_presenter_.rootViewController = root_view_controller;
  delegate_.rootViewVisible = YES;

  auto web_state = std::make_unique<web::FakeWebState>();
  web::FakeWebState* raw_web_state = web_state.get();
  raw_web_state->SetVisibleURL(GURL(kChromeUINewTabURL));
  web_state_list_->InsertWebState(
      std::move(web_state),
      WebStateList::InsertionParams::AtIndex(0).Activate());

  // Should not present on the NTP.
  [bubble_presenter_ presentBottomOmniboxBubble];
  EXPECT_EQ(nil, [bubble_presenter_
                     bubblePresenterForFeatureForTesting:
                         feature_engagement::kIPHiOSBottomOmniboxFeature]);

  // Should not present when omnibox is already in the bottom position.
  raw_web_state->SetVisibleURL(GURL("https://www.example.com"));
  GetApplicationContext()->GetLocalState()->SetBoolean(
      omnibox::kIsOmniboxInBottomPosition, true);
  [bubble_presenter_ presentBottomOmniboxBubble];
  EXPECT_EQ(nil, [bubble_presenter_
                     bubblePresenterForFeatureForTesting:
                         feature_engagement::kIPHiOSBottomOmniboxFeature]);
}

// Tests that `presentBottomOmniboxBubble` creates the bubble presenter when
// preconditions pass.
TEST_F(BubblePresenterTest, PresentBottomOmniboxBubble) {
  if (!IsBottomOmniboxAvailable()) {
    return;
  }
  base::test::ScopedFeatureList feature_list(kChromeNextIa);
  GetApplicationContext()->GetLocalState()->SetBoolean(
      omnibox::kIsOmniboxInBottomPosition, false);

  UIViewController* root_view_controller = [[UIViewController alloc] init];
  bubble_presenter_.rootViewController = root_view_controller;
  delegate_.rootViewVisible = YES;

  auto web_state = std::make_unique<web::FakeWebState>();
  web_state->SetVisibleURL(GURL("https://www.example.com"));
  web_state_list_->InsertWebState(
      std::move(web_state),
      WebStateList::InsertionParams::AtIndex(0).Activate());

  [bubble_presenter_ presentBottomOmniboxBubble];
  EXPECT_NE(nil, [bubble_presenter_
                     bubblePresenterForFeatureForTesting:
                         feature_engagement::kIPHiOSBottomOmniboxFeature]);
}

// Tests that, while the vertical bar column is active (iPhone Duo folded),
// bubbles pointing at the tools menu button follow the vertical sidebar's
// button, which can be at either edge, rather than the Legacy toolbars.
TEST_F(BubblePresenterTest, ToolsMenuBubbleFollowsVerticalSidebar) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kChromeNextIa);
  // Not split, so the toolbars' tools menu button would be at the top.
  root_view_controller_.traitOverrides.verticalSizeClass =
      UIUserInterfaceSizeClassCompact;

  OCMockObject* mock = StubToolsMenuPosition(/*vertical_bar_active=*/true,
                                             /*at_bottom=*/true,
                                             /*at_leading=*/false);
  EXPECT_EQ(BubbleArrowDirectionDown,
            [bubble_presenter_ toolsMenuArrowDirection]);
  EXPECT_EQ(BubbleAlignmentBottomOrTrailing,
            [bubble_presenter_ toolsMenuAlignment]);
  [mock stopMocking];

  mock = StubToolsMenuPosition(/*vertical_bar_active=*/true, /*at_bottom=*/true,
                               /*at_leading=*/true);
  EXPECT_EQ(BubbleAlignmentTopOrLeading,
            [bubble_presenter_ toolsMenuAlignment]);
  [mock stopMocking];
}

// Tests that, without the vertical bar column, bubbles pointing at the Legacy
// IA's tools menu button follow the toolbars: down at the bottom toolbar when
// split, and trailing aligned.
TEST_F(BubblePresenterTest, LegacyToolsMenuBubbleFollowsToolbars) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kChromeNextIa);
  root_view_controller_.traitOverrides.horizontalSizeClass =
      UIUserInterfaceSizeClassCompact;
  root_view_controller_.traitOverrides.verticalSizeClass =
      UIUserInterfaceSizeClassRegular;

  OCMockObject* mock = StubToolsMenuPosition(/*vertical_bar_active=*/false,
                                             /*at_bottom=*/false,
                                             /*at_leading=*/true);
  EXPECT_EQ(BubbleArrowDirectionDown,
            [bubble_presenter_ toolsMenuArrowDirection]);
  EXPECT_EQ(BubbleAlignmentBottomOrTrailing,
            [bubble_presenter_ toolsMenuAlignment]);
  [mock stopMocking];
}

// Tests that in the Next IA, bubbles pointing at the tools menu button always
// follow where the button is.
TEST_F(BubblePresenterTest, NextIaToolsMenuBubbleFollowsButton) {
  base::test::ScopedFeatureList feature_list(kChromeNextIa);
  OCMockObject* mock = StubToolsMenuPosition(/*vertical_bar_active=*/false,
                                             /*at_bottom=*/true,
                                             /*at_leading=*/true);
  EXPECT_EQ(BubbleArrowDirectionDown,
            [bubble_presenter_ toolsMenuArrowDirection]);
  EXPECT_EQ(BubbleAlignmentTopOrLeading,
            [bubble_presenter_ toolsMenuAlignment]);
  [mock stopMocking];
}

// Tests that bubbles pointing at the vertical sidebar's Assistant button point
// sideways at the sidebar's edge, and extend away from its closer end.
TEST_F(BubblePresenterTest, AssistantBubbleFollowsVerticalSidebar) {
  [root_view_controller_.view layoutIfNeeded];
  bubble_presenter_.rootViewController = root_view_controller_;
  for (bool at_leading : {true, false}) {
    for (bool at_bottom : {true, false}) {
      id mock = OCMPartialMock(bubble_presenter_);
      OCMStub([mock isGuideAtLeading:kAppBarAssistantButtonGuide])
          .andReturn(at_leading ? YES : NO);
      OCMStub([mock isGuideAtBottom:kAppBarAssistantButtonGuide])
          .andReturn(at_bottom ? YES : NO);
      EXPECT_EQ(at_leading ? BubbleArrowDirectionLeading
                           : BubbleArrowDirectionTrailing,
                [bubble_presenter_ sidebarAssistantButtonArrowDirection]);
      EXPECT_EQ(at_bottom ? BubbleAlignmentBottomOrTrailing
                          : BubbleAlignmentTopOrLeading,
                [bubble_presenter_ sidebarAssistantButtonAlignment]);
      [mock stopMocking];
    }
  }
}

}  // namespace
