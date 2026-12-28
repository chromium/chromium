// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/lens_overlay/ui/lens_overlay_results_page_presenter.h"

#import "base/ios/block_types.h"
#import "base/test/scoped_feature_list.h"
#import "ios/chrome/browser/lens_overlay/model/lens_overlay_sheet_detent_state.h"
#import "ios/chrome/browser/lens_overlay/ui/lens_overlay_container_view_controller.h"
#import "ios/chrome/browser/lens_overlay/ui/lens_overlay_results_page_presenter_delegate.h"
#import "ios/chrome/browser/lens_overlay/ui/lens_overlay_results_page_presenting.h"
#import "ios/chrome/browser/lens_overlay/ui/lens_result_page_view_controller.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

@interface FakeLensOverlayResultsPagePresenterDelegate
    : NSObject <LensOverlayResultsPagePresenterDelegate>

@property(nonatomic, assign) BOOL animateAttachedUIDismissCalled;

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
}

- (void)lensOverlayResultsPagePresenter:
            (id<LensOverlayResultsPagePresenting>)presenter
          updateVerticalOcclusionOffset:(CGFloat)offsetNeeded {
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

using LensOverlayResultsPagePresenterTest = PlatformTest;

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

}  // namespace
