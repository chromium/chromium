// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/overlays/ui_bundled/overlay_presentation_context_view_controller.h"

#import <cmath>

#import "base/apple/foundation_util.h"
#import "base/feature_list.h"
#import "ios/chrome/browser/overlays/ui_bundled/overlay_presentation_controller.h"
#import "ios/web/common/features.h"

namespace {
// Returns YES if `rect1` and `rect2` differ by at most 0.5 in origin and size.
BOOL CGRectAlmostEqualToRect(CGRect rect1, CGRect rect2) {
  const CGFloat kMinimumFrameChange = 0.5;
  return std::fabs(rect1.origin.x - rect2.origin.x) <= kMinimumFrameChange &&
         std::fabs(rect1.origin.y - rect2.origin.y) <= kMinimumFrameChange &&
         std::fabs(rect1.size.width - rect2.size.width) <=
             kMinimumFrameChange &&
         std::fabs(rect1.size.height - rect2.size.height) <=
             kMinimumFrameChange;
}
}  // namespace

@interface OverlayPresentationContextViewController ()
// The view used to lay out the presentation context.  The presentation context
// view is resized to match `layoutView`'s frame.
@property(nonatomic, weak) UIView* layoutView;
// Whether the presented view controller is presented using an
// OverlayPresentationController whose `resizesPresentationContainer` property
// returns YES.
@property(nonatomic, readonly) BOOL presentedViewControllerResizesContainer;
@end

@implementation OverlayPresentationContextViewController {
  BOOL _isInViewDidLayoutSubviews;
}

#pragma mark - Accessors

- (BOOL)presentedViewControllerResizesContainer {
  // The non-strict cast returns nil if the presented UIViewController does not
  // use an OverlayPresentationController.  This results in this selector
  // returning NO for these UIViewControllers.
  return base::apple::ObjCCast<OverlayPresentationController>(
             self.presentedViewController.presentationController)
      .resizesPresentationContainer;
}

#pragma mark - UIViewController

- (void)viewDidLayoutSubviews {
  UIView* view = self.view;
  UIView* viewSuperview = view.superview;
  UIView* containerView = self.presentationController.containerView;
  UIView* newLayoutView = [self currentLayoutView];
  UIWindow* window = newLayoutView.window;

  CGRect newLayoutFrame = [window convertRect:newLayoutView.bounds
                                     fromView:newLayoutView];
  CGRect newContainerFrame = CGRectZero;
  CGRect currentViewTargetFrame = CGRectZero;
  if (newLayoutView) {
    newContainerFrame = [containerView.superview convertRect:newLayoutFrame
                                                    fromView:window];
    currentViewTargetFrame = [viewSuperview convertRect:newLayoutFrame
                                               fromView:window];
  }
  if (self.layoutView == newLayoutView &&
      CGRectAlmostEqualToRect(containerView.frame, newContainerFrame) &&
      CGRectAlmostEqualToRect(view.frame, currentViewTargetFrame)) {
    return;
  }

  // Avoid recursion that can happen when multiple animations are happening
  // (example: entering fullscreen and displaying an infobar).
  if (_isInViewDidLayoutSubviews) {
    return;
  }
  _isInViewDidLayoutSubviews = YES;

  self.layoutView = newLayoutView;

  // Lay out the presentation context and its container view to match
  // `layoutView`, if its frame has changed.
  if (self.layoutView) {
    containerView.frame = newContainerFrame;
    // Re-convert against `viewSuperview` instead of reusing
    // `currentViewTargetFrame`, because moving `containerView` shifts
    // `viewSuperview`'s coordinate space.
    view.frame = [viewSuperview convertRect:newLayoutFrame fromView:window];
  } else {
    containerView.frame = CGRectZero;
    view.frame = CGRectZero;
  }
  // If `layoutView` is not laid out using constraints, its frame may have been
  // updated by the container and presentation context layout above.  Reset the
  // frame by converting back from the window coordinates.
  if (self.presentedViewControllerResizesContainer &&
      self.layoutView.translatesAutoresizingMaskIntoConstraints) {
    self.layoutView.frame =
        [self.layoutView.superview convertRect:newLayoutFrame fromView:window];
  }
  _isInViewDidLayoutSubviews = NO;
}

- (void)presentViewController:(UIViewController*)viewController
                     animated:(BOOL)animated
                   completion:(void (^)(void))completion {
  UIView* view = self.view;
  // `view` stays at `CGRectZero` until presentation begins, so redirect popover
  // anchors targeting `view` onto the presenter's view centered.
  UIPopoverPresentationController* popover =
      viewController.popoverPresentationController;
  if (popover && popover.sourceView == view && CGRectIsEmpty(view.bounds)) {
    UIView* layoutView = self.presentingViewController.view;
    if (layoutView) {
      CGRect bounds = layoutView.bounds;
      popover.sourceView = layoutView;
      popover.sourceRect =
          CGRectMake(CGRectGetMidX(bounds), CGRectGetMidY(bounds), 0, 0);
    }
  }

  // Trigger a layout of the presentation context before presenting.  This
  // allows the presentation context to be resized appropriately during the
  // presentation animation.
  [view setNeedsLayout];

  [super presentViewController:viewController
                      animated:animated
                    completion:completion];
}

- (void)dismissViewControllerAnimated:(BOOL)animated
                           completion:(void (^)(void))completion {
  // Create an updated completion block that triggers layout after the dismissal
  // finishes.  This will resize the presentation context to CGRectZero so that
  // touches can be handled by the underlying browser UI once the presented
  // overlay is removed.
  [super dismissViewControllerAnimated:animated
                            completion:^{
                              if (completion) {
                                completion();
                              }
                              [self.view setNeedsLayout];
                            }];
}

#pragma mark - Private

// Returns the current layout view.
- (UIView*)currentLayoutView {
  // If there is no overlay UI displayed using presentation or containment, the
  // presentation context should be laid out with an empty frame to allow
  // touches to pass freely to the underlying browser UI.
  UIViewController* presentedViewController = self.presentedViewController;
  if (!presentedViewController) {
    return nil;
  }

  // If overlay UI is displayed using custom UIViewController presentation with
  // an OverlayPresentationController that resizes the container view, the
  // presentation context should match the presented view's container.
  if (self.presentedViewControllerResizesContainer) {
    return presentedViewController.presentationController.containerView;
  }

  // For all other UIViewController presentation, the context should be laid out
  // to match the presenter view.
  return self.presentingViewController.view;
}

@end
