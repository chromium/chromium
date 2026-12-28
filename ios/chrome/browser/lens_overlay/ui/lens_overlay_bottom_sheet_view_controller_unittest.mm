// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/lens_overlay/ui/lens_overlay_bottom_sheet_view_controller.h"

#import "base/ios/block_types.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

@interface FakeLensOverlayBottomSheetPresenterDelegate
    : NSObject <LensOverlayBottomSheetPresenterDelegate>

@property(nonatomic, assign) BOOL willDismissCalled;
@property(nonatomic, assign) BOOL didDismissCalled;
@property(nonatomic, assign) BOOL animateAttachedUIDismissCalled;

@end

@implementation FakeLensOverlayBottomSheetPresenterDelegate

- (void)lensOverlayBottomSheetWillPresent:
    (id<LensOverlayBottomSheet>)bottomSheet {
}

- (void)lensOverlayBottomSheetWillDismiss:
            (id<LensOverlayBottomSheet>)bottomSheet
                            gestureDriven:(BOOL)gestureDriven {
  self.willDismissCalled = YES;
}

- (void)lensOverlayBottomSheetDidDismiss:(id<LensOverlayBottomSheet>)bottomSheet
                           gestureDriven:(BOOL)gestureDriven {
  self.didDismissCalled = YES;
}

- (NSArray<UIView*>*)lensOverlayBottomSheetAttachedViews:
    (id<LensOverlayBottomSheet>)bottomSheet {
  return @[];
}

- (void)lensOverlayBottomSheet:(id<LensOverlayBottomSheet>)bottomSheet
    animateAttachedUIDismissWithCompletion:(ProceduralBlock)completion {
  self.animateAttachedUIDismissCalled = YES;
  if (completion) {
    completion();
  }
}

@end

namespace {

using LensOverlayBottomSheetViewControllerTest = PlatformTest;

// Tests that `visibleAreaLayoutGuide` is attached to the controller's view when
// the view loads.
TEST_F(LensOverlayBottomSheetViewControllerTest,
       AttachesVisibleAreaLayoutGuideWhenViewLoads) {
  LensOverlayBottomSheetViewController* view_controller =
      [[LensOverlayBottomSheetViewController alloc] init];

  [view_controller loadViewIfNeeded];

  EXPECT_EQ(view_controller.visibleAreaLayoutGuide.owningView,
            view_controller.view);
}

// Tests that dismissing an unpresented bottom sheet invokes the completion
// without notifying the delegate or throwing.
TEST_F(LensOverlayBottomSheetViewControllerTest,
       DismissWithoutPresentationCompletesWithoutNotifyingDelegate) {
  LensOverlayBottomSheetViewController* view_controller =
      [[LensOverlayBottomSheetViewController alloc] init];
  FakeLensOverlayBottomSheetPresenterDelegate* delegate =
      [[FakeLensOverlayBottomSheetPresenterDelegate alloc] init];
  view_controller.sheetDelegate = delegate;
  __block BOOL completion_called = NO;

  [view_controller dismissAnimated:YES
                        completion:^{
                          completion_called = YES;
                        }];

  EXPECT_TRUE(completion_called);
  EXPECT_FALSE(delegate.willDismissCalled);
  EXPECT_FALSE(delegate.didDismissCalled);
  EXPECT_FALSE(delegate.animateAttachedUIDismissCalled);
}

// Tests that dismissing after setting content without calling
// `presentAnimated:completion:` completes cleanly with `visibleAreaLayoutGuide`
// attached.
TEST_F(LensOverlayBottomSheetViewControllerTest,
       DismissWithContentBeforePresentationCompletesCleanly) {
  LensOverlayBottomSheetViewController* view_controller =
      [[LensOverlayBottomSheetViewController alloc] init];
  UIViewController* content_view_controller = [[UIViewController alloc] init];
  [view_controller setContent:content_view_controller];
  __block BOOL completion_called = NO;

  [view_controller dismissAnimated:NO
                        completion:^{
                          completion_called = YES;
                        }];

  EXPECT_TRUE(completion_called);
  EXPECT_FALSE(view_controller.bottomSheetPresented);
  EXPECT_EQ(view_controller.visibleAreaLayoutGuide.owningView,
            view_controller.view);
}

}  // namespace
