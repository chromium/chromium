// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/lens_overlay/ui/lens_overlay_results_page_presenter.h"

#import <UIKit/UIKit.h>

#import "base/apple/foundation_util.h"
#import "base/ios/block_types.h"
#import "base/test/ios/wait_util.h"
#import "base/test/scoped_feature_list.h"
#import "ios/chrome/browser/lens_overlay/model/lens_overlay_bottom_sheet.h"
#import "ios/chrome/browser/lens_overlay/model/lens_overlay_sheet_detent_state.h"
#import "ios/chrome/browser/lens_overlay/ui/lens_overlay_container_view_controller.h"
#import "ios/chrome/browser/lens_overlay/ui/lens_overlay_panel.h"
#import "ios/chrome/browser/lens_overlay/ui/lens_overlay_results_page_presenter_delegate.h"
#import "ios/chrome/browser/lens_overlay/ui/lens_overlay_results_page_presenting.h"
#import "ios/chrome/browser/lens_overlay/ui/lens_result_page_view_controller.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "ios/chrome/test/providers/lens/test_lens_overlay_controller.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "ui/base/l10n/l10n_util.h"

using base::test::ios::kWaitForUIElementTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;

// `TestLensOverlayController` subclass that records zoom-to-center insets.
@interface RecordingLensOverlayController : TestLensOverlayController

@property(nonatomic, assign, readonly) UIEdgeInsets lastZoomInsets;

@end

@implementation RecordingLensOverlayController

- (void)zoomImageToCenter:(UIEdgeInsets)insets {
  _lastZoomInsets = insets;
}

@end

// Fake `LensOverlayResultsPagePresenterDelegate` that records occlusion calls.
@interface FakeLensOverlayResultsPagePresenterDelegate
    : NSObject <LensOverlayResultsPagePresenterDelegate>
@property(nonatomic, assign) BOOL animateAttachedUIDismissCalled;
@property(nonatomic, assign, readonly) NSUInteger horizontalOcclusionCallCount;
@property(nonatomic, assign, readonly) CGFloat lastHorizontalOcclusionOffset;
@property(nonatomic, assign, readonly) NSUInteger verticalOcclusionCallCount;

@end

@implementation FakeLensOverlayResultsPagePresenterDelegate

- (void)lensOverlayResultsPagePresenterWillInitiateGestureDrivenDismiss:
    (id<LensOverlayResultsPagePresenting>)presenter {
}

- (void)lensOverlayResultsPagePresenter:
            (id<LensOverlayResultsPagePresenting>)presenter
                didUpdateDimensionState:(SheetDimensionState)state {
}

- (void)lensOverlayResultsPagePresenter:
            (id<LensOverlayResultsPagePresenting>)presenter
        updateHorizontalOcclusionOffset:(CGFloat)horizontalOffset {
  _horizontalOcclusionCallCount++;
  _lastHorizontalOcclusionOffset = horizontalOffset;
}

- (void)lensOverlayResultsPagePresenter:
            (id<LensOverlayResultsPagePresenting>)presenter
          updateVerticalOcclusionOffset:(CGFloat)offsetNeeded {
  _verticalOcclusionCallCount++;
}

- (void)lensOverlayResultsPagePresenter:
            (id<LensOverlayResultsPagePresenting>)presenter
        didAdjustVisibleAreaLayoutGuide:(UILayoutGuide*)visibleAreaLayoutGuide {
}

- (void)lensOverlayResultsPagePresenter:
            (id<LensOverlayResultsPagePresenting>)presenter
                shouldZoomImageToCenter:(UIEdgeInsets)edgeInsets {
}

- (void)lensOverlayResultsPagePresenter:
            (id<LensOverlayResultsPagePresenting>)presenter
    animateAttachedUIDismissWithCompletion:(ProceduralBlock)completion {
  self.animateAttachedUIDismissCalled = YES;
  if (completion) {
    completion();
  }
}

@end

namespace {

void ExpectRectNear(CGRect actual,
                    CGFloat expected_x,
                    CGFloat expected_y,
                    CGFloat expected_width,
                    CGFloat expected_height) {
  constexpr CGFloat kTolerance = 0.5;
  EXPECT_NEAR(actual.origin.x, expected_x, kTolerance);
  EXPECT_NEAR(actual.origin.y, expected_y, kTolerance);
  EXPECT_NEAR(actual.size.width, expected_width, kTolerance);
  EXPECT_NEAR(actual.size.height, expected_height, kTolerance);
}

class LensOverlayResultsPagePresenterTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    scoped_feature_list_.InitAndEnableFeature(kEnableLensOnIPad);

    root_view_controller_ = [[UIViewController alloc] init];
    root_view_controller_.definesPresentationContext = YES;
    scoped_window_.Get().rootViewController = root_view_controller_;

    base_view_controller_ = [[UIViewController alloc] init];
    base_view_controller_.modalPresentationStyle =
        UIModalPresentationOverCurrentContext;
    __block BOOL presented = NO;
    [root_view_controller_ presentViewController:base_view_controller_
                                        animated:NO
                                      completion:^{
                                        presented = YES;
                                      }];
    ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, ^bool {
      return presented;
    }));
  }

  void TearDown() override {
    if (presenter_.isResultPageVisible) {
      [presenter_ dismissResultsPageAnimated:NO
                                  completion:^{
                                  }];
    }
    presenter_.delegate = nil;
    presenter_ = nil;
    if (container_view_controller_) {
      [container_view_controller_ willMoveToParentViewController:nil];
      [container_view_controller_.view removeFromSuperview];
      [container_view_controller_ removeFromParentViewController];
      container_view_controller_ = nil;
    }
    if (root_view_controller_.presentedViewController) {
      __block BOOL dismissed = NO;
      [root_view_controller_ dismissViewControllerAnimated:NO
                                                completion:^{
                                                  dismissed = YES;
                                                }];
      EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, ^bool {
        return dismissed;
      }));
    }
    scoped_window_.Get().rootViewController = nil;
    PlatformTest::TearDown();
  }

  // Attaches a Regular x Regular `LensOverlayContainerViewController` of `size`
  // to the window hierarchy and initializes `presenter_`.
  void AttachRegularXRegularPresenter(CGSize size) {
    selection_view_controller_ = [[RecordingLensOverlayController alloc] init];
    container_view_controller_ = [[LensOverlayContainerViewController alloc]
        initWithLensOverlayCommandsHandler:nil];
    container_view_controller_.selectionViewController =
        selection_view_controller_;
    container_view_controller_.traitOverrides.horizontalSizeClass =
        UIUserInterfaceSizeClassRegular;
    container_view_controller_.traitOverrides.verticalSizeClass =
        UIUserInterfaceSizeClassRegular;
    container_view_controller_.view.autoresizingMask = UIViewAutoresizingNone;
    container_view_controller_.view.frame =
        CGRectMake(0, 0, size.width, size.height);

    [base_view_controller_ addChildViewController:container_view_controller_];
    [base_view_controller_.view addSubview:container_view_controller_.view];
    [container_view_controller_
        didMoveToParentViewController:base_view_controller_];
    [container_view_controller_ updateTraitsIfNeeded];
    [container_view_controller_.view layoutIfNeeded];

    result_view_controller_ = [[LensResultPageViewController alloc] init];
    delegate_ = [[FakeLensOverlayResultsPagePresenterDelegate alloc] init];
    presenter_ = [[LensOverlayResultsPagePresenter alloc]
        initWithBaseViewController:container_view_controller_
          resultPageViewController:result_view_controller_];
    presenter_.delegate = delegate_;
  }

  // Presents the results page without animation and waits for completion.
  void PresentResultsPage() {
    __block BOOL completion_called = NO;
    [presenter_ presentResultsPageAnimated:NO
                             maximizeSheet:NO
                          startInTranslate:NO
                                completion:^{
                                  completion_called = YES;
                                }];
    ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, ^bool {
      return completion_called;
    }));
  }

  // Returns the child `LensOverlayPanel` hosted by
  // `container_view_controller_`, or `nil` if none is attached.
  LensOverlayPanel* FindSidePanel() {
    for (UIViewController* child in container_view_controller_
             .childViewControllers) {
      if (LensOverlayPanel* panel =
              base::apple::ObjCCast<LensOverlayPanel>(child)) {
        return panel;
      }
    }
    return nil;
  }

  web::WebTaskEnvironment task_environment_;
  base::test::ScopedFeatureList scoped_feature_list_;
  ScopedKeyWindow scoped_window_;
  UIViewController* root_view_controller_ = nil;
  UIViewController* base_view_controller_ = nil;
  RecordingLensOverlayController* selection_view_controller_ = nil;
  LensOverlayContainerViewController* container_view_controller_ = nil;
  LensResultPageViewController* result_view_controller_ = nil;
  FakeLensOverlayResultsPagePresenterDelegate* delegate_ = nil;
  LensOverlayResultsPagePresenter* presenter_ = nil;
};

// Tests that `hideBottomSheetWithCompletion:` completes without dismissing the
// custom bottom sheet when it was never presented (e.g. side-panel layout).
TEST_F(LensOverlayResultsPagePresenterTest,
       HideBottomSheetWhenNotPresentedCompletesWithoutDismissing) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kLensOverlayCustomBottomSheet);
  LensOverlayContainerViewController* container_view_controller =
      [[LensOverlayContainerViewController alloc]
          initWithLensOverlayCommandsHandler:nil];
  LensResultPageViewController* result_view_controller =
      [[LensResultPageViewController alloc] init];
  LensOverlayResultsPagePresenter* presenter =
      [[LensOverlayResultsPagePresenter alloc]
          initWithBaseViewController:container_view_controller
            resultPageViewController:result_view_controller];
  FakeLensOverlayResultsPagePresenterDelegate* delegate =
      [[FakeLensOverlayResultsPagePresenterDelegate alloc] init];
  presenter.delegate = delegate;
  __block BOOL completion_called = NO;

  [presenter hideBottomSheetWithCompletion:^{
    completion_called = YES;
  }];

  EXPECT_TRUE(completion_called);
  EXPECT_FALSE(delegate.animateAttachedUIDismissCalled);
}

// Tests that presenting results in a full-screen Regular x Regular container
// displays the results in a 375pt trailing side panel while keeping the image
// selection visible on the leading side.
TEST_F(LensOverlayResultsPagePresenterTest,
       PresentsResultsInRightSidePanelAndKeepsSelectionOnLeft) {
  AttachRegularXRegularPresenter(CGSizeMake(1024, 768));

  ASSERT_NO_FATAL_FAILURE(PresentResultsPage());

  EXPECT_TRUE(container_view_controller_.sidePanelPresented);
  EXPECT_TRUE(presenter_.isResultPageVisible);
  EXPECT_FALSE(container_view_controller_.bottomSheet.bottomSheetPresented);
  LensOverlayPanel* side_panel = FindSidePanel();
  ASSERT_NE(nil, side_panel);
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, ^bool {
    [container_view_controller_.view layoutIfNeeded];
    return result_view_controller_.viewIfLoaded &&
           [result_view_controller_.view isDescendantOfView:side_panel.view];
  }));
  EXPECT_FALSE(selection_view_controller_.view.hidden);
  EXPECT_FALSE(side_panel.view.hidden);
  ExpectRectNear(selection_view_controller_.view.frame, 0, 0, 649, 768);
  ExpectRectNear(side_panel.view.frame, 649, 0, 375, 768);
  EXPECT_TRUE(
      UIEdgeInsetsEqualToEdgeInsets(UIEdgeInsetsMake(0, 24, 0, 24),
                                    selection_view_controller_.lastZoomInsets));
}

// Tests that presenting results in the side panel hides the bottom sheet
// grabber.
TEST_F(LensOverlayResultsPagePresenterTest,
       HidesBottomSheetGrabberInSidePanel) {
  AttachRegularXRegularPresenter(CGSizeMake(1024, 768));
  [result_view_controller_ setBottomSheetGrabberVisible:YES];

  ASSERT_NO_FATAL_FAILURE(PresentResultsPage());

  LensOverlayPanel* side_panel = FindSidePanel();
  ASSERT_NE(nil, side_panel);
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, ^bool {
    [container_view_controller_.view layoutIfNeeded];
    return result_view_controller_.viewIfLoaded &&
           [result_view_controller_.view isDescendantOfView:side_panel.view];
  }));
  NSString* grabber_label = l10n_util::GetNSString(
      IDS_IOS_LENS_OVERLAY_SHEET_GRABBER_ACCESSIBILITY_LABEL);
  UIButton* grabber = chrome_test_util::FindViewWithPredicate<UIButton>(
      result_view_controller_.view, ^BOOL(UIView* view) {
        return [view.accessibilityLabel isEqualToString:grabber_label];
      });
  ASSERT_NE(nil, grabber);
  EXPECT_TRUE(grabber.hidden);
}

// Tests that presenting results in the side panel reports a 24pt horizontal
// occlusion offset instead of a vertical bottom-sheet offset.
TEST_F(LensOverlayResultsPagePresenterTest,
       ReportsHorizontalOcclusionOffsetWhenPresentingSidePanel) {
  AttachRegularXRegularPresenter(CGSizeMake(1024, 768));

  ASSERT_NO_FATAL_FAILURE(PresentResultsPage());

  EXPECT_EQ(1u, delegate_.horizontalOcclusionCallCount);
  EXPECT_FLOAT_EQ(24.0f, delegate_.lastHorizontalOcclusionOffset);
  EXPECT_EQ(0u, delegate_.verticalOcclusionCallCount);
}

// Tests that adjusting the selection result while the side panel is open keeps
// both panes visible in their side-by-side layout and re-applies horizontal
// occlusion padding.
TEST_F(LensOverlayResultsPagePresenterTest,
       AdjustForSelectionResultKeepsSidePanelLayoutAndUpdatesOcclusion) {
  AttachRegularXRegularPresenter(CGSizeMake(1024, 768));
  ASSERT_NO_FATAL_FAILURE(PresentResultsPage());
  ASSERT_EQ(1u, delegate_.horizontalOcclusionCallCount);

  [presenter_ adjustForSelectionResult];

  EXPECT_TRUE(container_view_controller_.sidePanelPresented);
  EXPECT_TRUE(presenter_.isResultPageVisible);
  LensOverlayPanel* side_panel = FindSidePanel();
  ASSERT_NE(nil, side_panel);
  ExpectRectNear(selection_view_controller_.view.frame, 0, 0, 649, 768);
  ExpectRectNear(side_panel.view.frame, 649, 0, 375, 768);
  EXPECT_EQ(2u, delegate_.horizontalOcclusionCallCount);
  EXPECT_FLOAT_EQ(24.0f, delegate_.lastHorizontalOcclusionOffset);
  EXPECT_EQ(0u, delegate_.verticalOcclusionCallCount);
}

// Tests that a wide 2/3 Split View width (780pt, Regular x Regular) keeps the
// 375pt side panel on the right and sizes the selection view to the remaining
// 405pt on the left.
TEST_F(LensOverlayResultsPagePresenterTest,
       WideTwoThirdsSplitViewPlacesSidePanelOnRightOfSelection) {
  AttachRegularXRegularPresenter(CGSizeMake(780, 768));

  ASSERT_NO_FATAL_FAILURE(PresentResultsPage());

  LensOverlayPanel* side_panel = FindSidePanel();
  ASSERT_NE(nil, side_panel);
  [container_view_controller_.view layoutIfNeeded];
  ExpectRectNear(selection_view_controller_.view.frame, 0, 0, 405, 768);
  ExpectRectNear(side_panel.view.frame, 405, 0, 375, 768);
}

// Tests that dismissing the side panel removes it and restores the selection
// view to the full container width.
TEST_F(LensOverlayResultsPagePresenterTest,
       DismissSidePanelRestoresFullSelectionWidth) {
  AttachRegularXRegularPresenter(CGSizeMake(1024, 768));
  ASSERT_NO_FATAL_FAILURE(PresentResultsPage());
  __block BOOL dismissed = NO;

  [presenter_ dismissResultsPageAnimated:NO
                              completion:^{
                                dismissed = YES;
                              }];

  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, ^bool {
    return dismissed;
  }));
  [container_view_controller_.view layoutIfNeeded];
  EXPECT_FALSE(container_view_controller_.sidePanelPresented);
  EXPECT_FALSE(presenter_.isResultPageVisible);
  ExpectRectNear(selection_view_controller_.view.frame, 0, 0, 1024, 768);
}

}  // namespace
