// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/ui/elements/self_sizing_form_sheet_navigation_controller.h"

#import <algorithm>
#import <cmath>

#import "base/auto_reset.h"
#import "base/check.h"
#import "ios/chrome/common/ui/util/ui_util.h"

namespace {

// Identifier for the custom content-fitting sheet detent used in compact size
// classes.
NSString* const kSelfSizingFormSheetCustomDetentIdentifier =
    @"SelfSizingFormSheetCustomDetentIdentifier";

// Width for the centered form sheet in regular size classes (iPad).
constexpr CGFloat kRegularFormSheetWidth = 480.0;

// Maximum height ratio relative to the container height in regular size
// classes.
constexpr CGFloat kMaxRegularFormSheetHeightRatio = 0.75;

}  // namespace

@implementation SelfSizingFormSheetNavigationController {
  // Custom content-fitting sheet detent used in compact size classes.
  UISheetPresentationControllerDetent* _customDetent;
  // Last `preferredContentSize` assigned in regular size classes (excluding
  // navigation bar height, which UIKit adds on read). Reset to `CGSizeZero`
  // when switching to compact size classes.
  CGSize _lastRegularPreferredContentSize;
  // Last resolved compact detent height, used as a fallback if a child reports
  // a non-positive fitting height (returning
  // `UISheetPresentationControllerDetentInactive` when `_customDetent` is the
  // sole detent traps on iOS 26).
  CGFloat _lastCompactDetentHeight;
  // Guards against re-entrant sizing updates triggered when
  // `fittingHeightForWidth:` forces a child layout pass.
  BOOL _updatingPresentationSizing;
}

#pragma mark - Public

- (void)willShowViewControllerAnimated:(BOOL)animated {
  [self updatePresentationSizingAnimated:animated];
  __weak __typeof(self) weakSelf = self;
  [self.transitionCoordinator
      animateAlongsideTransition:nil
                      completion:^(
                          id<UIViewControllerTransitionCoordinatorContext>
                              context) {
                        [weakSelf
                            handleTransitionCompletionWithContext:context];
                      }];
}

#pragma mark - UIContentContainer

- (void)preferredContentSizeDidChangeForChildContentContainer:
    (id<UIContentContainer>)container {
  [super preferredContentSizeDidChangeForChildContentContainer:container];
  [self updatePresentationSizingAnimated:NO];
}

- (void)viewWillTransitionToSize:(CGSize)size
       withTransitionCoordinator:
           (id<UIViewControllerTransitionCoordinator>)coordinator {
  [super viewWillTransitionToSize:size withTransitionCoordinator:coordinator];
  __weak __typeof(self) weakSelf = self;
  [coordinator
      animateAlongsideTransition:nil
                      completion:^(
                          id<UIViewControllerTransitionCoordinatorContext>
                              context) {
                        [weakSelf updatePresentationSizingAnimated:NO];
                      }];
}

#pragma mark - UIViewController

- (instancetype)initWithNibName:(NSString*)nibNameOrNil
                         bundle:(NSBundle*)nibBundleOrNil {
  self = [super initWithNibName:nibNameOrNil bundle:nibBundleOrNil];
  if (self) {
    self.modalPresentationStyle = UIModalPresentationFormSheet;
  }
  return self;
}

- (void)viewDidLoad {
  [super viewDidLoad];
  [self configureSheetPresentationController];
  // Form sheets override their own `horizontalSizeClass` to compact on iPad,
  // so regular/compact window transitions are handled in
  // `viewWillTransitionToSize:withTransitionCoordinator:`.
  __weak __typeof(self) weakSelf = self;
  [self registerForTraitChanges:@[
    [UITraitVerticalSizeClass class],
    [UITraitPreferredContentSizeCategory class],
  ]
                    withHandler:^(id<UITraitEnvironment> traitEnvironment,
                                  UITraitCollection* previousCollection) {
                      [weakSelf updatePresentationSizingAnimated:NO];
                    }];
}

- (void)viewIsAppearing:(BOOL)animated {
  [super viewIsAppearing:animated];
  [self updatePresentationSizingAnimated:NO];
}

#pragma mark - UINavigationController

- (void)pushViewController:(UIViewController*)viewController
                  animated:(BOOL)animated {
  CHECK([viewController
      conformsToProtocol:@protocol(SelfSizingFormSheetChildViewController)]);
  [super pushViewController:viewController animated:animated];
}

#pragma mark - Private

// Restores sheet sizing if an interactive navigation transition was cancelled.
- (void)handleTransitionCompletionWithContext:
    (id<UIViewControllerTransitionCoordinatorContext>)context {
  if (context.cancelled) {
    [self updatePresentationSizingAnimated:YES];
  }
}

// Returns the window hosting this sheet or its presenting view controller.
- (UIWindow*)presentingWindow {
  return self.view.window ?: self.presentingViewController.view.window;
}

// Configures `sheetPresentationController` with a custom content-fitting
// detent for compact size classes.
- (void)configureSheetPresentationController {
  UISheetPresentationController* sheetPresentationController =
      self.sheetPresentationController;
  if (!sheetPresentationController) {
    return;
  }
  sheetPresentationController.prefersEdgeAttachedInCompactHeight = YES;
  __weak __typeof(self) weakSelf = self;
  auto resolver = ^CGFloat(
      id<UISheetPresentationControllerDetentResolutionContext> context) {
    __typeof(self) strongSelf = weakSelf;
    if (!strongSelf) {
      return context.maximumDetentValue;
    }
    return [strongSelf detentHeightForContext:context];
  };
  _customDetent = [UISheetPresentationControllerDetent
      customDetentWithIdentifier:kSelfSizingFormSheetCustomDetentIdentifier
                        resolver:resolver];
}

// Updates detents and `preferredContentSize` for the current size class and top
// view controller.
- (void)updatePresentationSizingAnimated:(BOOL)animated {
  if (_updatingPresentationSizing) {
    return;
  }
  // A form sheet's own `traitCollection` overrides `horizontalSizeClass` to
  // compact on iPad, so inspect the presenting window's trait collection
  // directly.
  if (IsRegularXRegularSizeClass([self presentingWindow].traitCollection)) {
    [self updateRegularFormSheetSizingAnimated:animated];
    return;
  }

  _lastRegularPreferredContentSize = CGSizeZero;
  self.preferredContentSize = CGSizeZero;
  UISheetPresentationController* sheetPresentationController =
      self.sheetPresentationController;
  if (!sheetPresentationController || !_customDetent) {
    return;
  }
  BOOL needsDetentSetup =
      ![sheetPresentationController.detents containsObject:_customDetent] ||
      ![sheetPresentationController.selectedDetentIdentifier
          isEqualToString:kSelfSizingFormSheetCustomDetentIdentifier];
  if (needsDetentSetup) {
    sheetPresentationController.detents = @[ _customDetent ];
    sheetPresentationController.selectedDetentIdentifier =
        kSelfSizingFormSheetCustomDetentIdentifier;
  } else if (animated) {
    [sheetPresentationController animateChanges:^{
      [sheetPresentationController invalidateDetents];
    }];
  } else {
    [sheetPresentationController invalidateDetents];
  }
}

// Updates `preferredContentSize` for regular size classes (full-screen iPad).
- (void)updateRegularFormSheetSizingAnimated:(BOOL)animated {
  UISheetPresentationController* sheetPresentationController =
      self.sheetPresentationController;
  if ([sheetPresentationController.detents containsObject:_customDetent]) {
    sheetPresentationController.selectedDetentIdentifier = nil;
    sheetPresentationController.detents =
        @[ [UISheetPresentationControllerDetent largeDetent] ];
  }
  // `navigationBarHeight` is intentionally excluded from
  // `preferredContentSize.height`: UIKit automatically adds the navigation
  // bar height for a `UINavigationController` form sheet, whereas
  // `detentHeightForContext:` must include it.
  CGFloat height = [self fittingHeightForWidth:kRegularFormSheetWidth];
  if (!std::isfinite(height) || height <= 0) {
    return;
  }
  CGFloat containerHeight = [self presentingWindow].bounds.size.height;
  if (containerHeight > 0) {
    height =
        std::min(height, containerHeight * kMaxRegularFormSheetHeightRatio);
  }
  CGSize targetSize = CGSizeMake(kRegularFormSheetWidth, height);
  if (CGSizeEqualToSize(_lastRegularPreferredContentSize, targetSize)) {
    return;
  }
  _lastRegularPreferredContentSize = targetSize;
  if (animated && sheetPresentationController) {
    [sheetPresentationController animateChanges:^{
      self.preferredContentSize = targetSize;
    }];
  } else {
    self.preferredContentSize = targetSize;
  }
}

// Returns the desired height for the current top view controller at `width`.
- (CGFloat)fittingHeightForWidth:(CGFloat)width {
  UIViewController* topViewController = self.topViewController;
  if (!topViewController || width <= 0) {
    return 0;
  }
  CHECK([topViewController
      conformsToProtocol:@protocol(SelfSizingFormSheetChildViewController)]);
  UIViewController<
      SelfSizingFormSheetChildViewController>* childViewController =
      static_cast<UIViewController<SelfSizingFormSheetChildViewController>*>(
          topViewController);

  // Force a layout to ensure the child height is up-to-date when content
  // changes. Guard against re-entrant invalidation from child
  // `-viewDidLayoutSubviews`.
  base::AutoReset<BOOL> updating(&_updatingPresentationSizing, YES);
  UIView* childView = childViewController.view;
  [childView setNeedsLayout];
  [childView layoutIfNeeded];

  return [childViewController layoutFittingHeightForWidth:width];
}

// Returns the desired detent height for the current top view controller,
// including the navigation bar height (required by
// `UISheetPresentationControllerDetent`).
- (CGFloat)detentHeightForContext:
    (id<UISheetPresentationControllerDetentResolutionContext>)context {
  CGFloat width = self.view.bounds.size.width;
  if (width <= 0) {
    width = self.presentingViewController.view.bounds.size.width;
  }
  CGFloat contentHeight = [self fittingHeightForWidth:width];
  if (!std::isfinite(contentHeight) || contentHeight <= 0) {
    return _lastCompactDetentHeight > 0
               ? std::min(_lastCompactDetentHeight, context.maximumDetentValue)
               : context.maximumDetentValue;
  }
  CGFloat navigationBarHeight = 0;
  if (!self.navigationBarHidden) {
    UINavigationBar* navigationBar = self.navigationBar;
    navigationBarHeight = navigationBar.frame.size.height;
    if (navigationBarHeight <= 0) {
      navigationBarHeight =
          [navigationBar sizeThatFits:CGSizeMake(width, CGFLOAT_MAX)].height;
    }
  }
  const CGFloat resolvedHeight =
      std::min(navigationBarHeight + contentHeight, context.maximumDetentValue);
  _lastCompactDetentHeight = resolvedHeight;
  return resolvedHeight;
}

@end
