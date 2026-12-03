// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/browser_content/ui_bundled/browser_content_view_controller.h"

#import "base/check.h"
#import "base/feature_list.h"
#import "base/notreached.h"
#import "ios/chrome/browser/browser_content/ui_bundled/browser_content_view_controller_delegate.h"
#import "ios/chrome/browser/browser_content/ui_bundled/browser_edit_menu_handler.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/named_guide.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/web/common/features.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// Detaches `view_controller` and its view from its parent view controller if
// non-nil.
void RemoveChildContentViewController(UIViewController* view_controller) {
  [view_controller willMoveToParentViewController:nil];
  [view_controller.view removeFromSuperview];
  [view_controller removeFromParentViewController];
}

}  // namespace

@interface BrowserContentViewController ()
// Properties backing public setters.
@property(nonatomic, strong) UIView* contentView;
@property(nonatomic, strong) UIViewController* contentViewController;
// BrowserContentConsumer backing properties.
@property(nonatomic, assign, getter=isContentBlocked) BOOL contentBlocked;
// The view inserted into the hierarchy when self.contentBlocked is set to YES.
@property(nonatomic, strong) UIView* contentBlockingView;
@end

@implementation BrowserContentViewController

- (void)dealloc {
  DCHECK(![_contentView superview] || [_contentView superview] == self.view);
}

- (void)viewDidLoad {
  [super viewDidLoad];
  if (!IsFullscreenRefactoringEnabled()) {
    self.view.autoresizingMask =
        UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
  }
}

- (void)viewDidLayoutSubviews {
  [super viewDidLayoutSubviews];

  // OverlayContainerView should cover all subviews of BrowserContentView.
  [self.view
      bringSubviewToFront:self.webContentsOverlayContainerViewController.view];
}

- (void)dismissViewControllerAnimated:(BOOL)animated
                           completion:(void (^)())completion {
  if (!self.presentedViewController) {
    // TODO(crbug.com/41364311): On iOS10, UIDocumentMenuViewController and
    // WKFileUploadPanel somehow combine to call dismiss twice instead of once.
    // The second call would dismiss the BrowserContentViewController itself,
    // so look for that case and return early.
    //
    // TODO(crbug.com/40580587): A similar bug exists on all iOS versions with
    // WKFileUploadPanel and UIDocumentPickerViewController. See also
    // https://crbug.com/811671.
    //
    // Return early whenever this method is invoked but no VC appears to be
    // presented.  These cases will always end up dismissing the
    // BrowserContentViewController itself, which would put the app into an
    // unresponsive state.
    return;
  }
  [super dismissViewControllerAnimated:animated completion:completion];
}

- (void)buildMenuWithBuilder:(id<UIMenuBuilder>)builder {
  [super buildMenuWithBuilder:builder];

  if (base::FeatureList::IsEnabled(
          web::features::kRestoreWKWebViewEditMenuHandler)) {
    [self.delegate browserContentViewController:self
                  didTriggerEditMenuWithBuilder:builder];
  }
}

#pragma mark - Public

- (void)setContentViewController:(UIViewController*)contentViewController {
  if (_contentViewController == contentViewController) {
    return;
  }

  [self removeOldContentViewController];
  _contentViewController = contentViewController;

  if (contentViewController) {
    [contentViewController willMoveToParentViewController:self];
    [self addChildViewController:contentViewController];
    if (_contentView) {
      [self.view insertSubview:contentViewController.view
                  aboveSubview:self.contentView];
    } else {
      [self.view insertSubview:contentViewController.view atIndex:0];
    }
    [contentViewController didMoveToParentViewController:self];
  }
}

- (void)setContentView:(UIView*)contentView {
  [self removeOldContentViewController];

  if (_contentView == contentView) {
    return;
  }

  [self removeOldContentView];
  _contentView = contentView;

  _contentView.clipsToBounds = YES;

  if (contentView) {
    [self.view insertSubview:contentView atIndex:0];
    if (IsFullscreenRefactoringEnabled()) {
      contentView.translatesAutoresizingMaskIntoConstraints = NO;
      AddSameConstraints(self.view, contentView);
    }
  }
}

- (void)setReaderModeBlurOverlayViewController:
    (UIViewController*)readerModeBlurOverlayViewController {
  if (_readerModeBlurOverlayViewController ==
      readerModeBlurOverlayViewController) {
    return;
  }

  RemoveChildContentViewController(_readerModeBlurOverlayViewController);
  _readerModeBlurOverlayViewController = readerModeBlurOverlayViewController;

  if (_readerModeBlurOverlayViewController) {
    UIView* anchorView = [self webContentAnchorView];
    [self
        attachReaderModeChildViewController:readerModeBlurOverlayViewController
                               aboveSubview:anchorView
                               belowSubview:_readerModeViewController.view
                                layoutGuide:self.view];
  }
}

- (void)setReaderModeViewController:
    (UIViewController*)readerModeViewController {
  if (_readerModeViewController == readerModeViewController) {
    return;
  }
  RemoveChildContentViewController(_readerModeViewController);
  _readerModeViewController = readerModeViewController;
  if (readerModeViewController) {
    UIView* anchorView = _readerModeBlurOverlayViewController
                             ? _readerModeBlurOverlayViewController.view
                             : [self webContentAnchorView];
    UILayoutGuide* contentAreaGuide =
        [NamedGuide guideWithName:kContentAreaGuide view:self.view];
    id<EdgeLayoutGuideProvider> layoutGuide = self.view;
    if (contentAreaGuide) {
      layoutGuide = contentAreaGuide;
    }
    [self attachReaderModeChildViewController:readerModeViewController
                                 aboveSubview:anchorView
                                 belowSubview:nil
                                  layoutGuide:layoutGuide];
  }
}

- (void)setContentBlocked:(BOOL)contentBlocked {
  if (_contentBlocked == contentBlocked) {
    return;
  }
  if (_contentBlocked) {
    // If the content was previously blocked, remove the blocking view before
    // resetting to `contentBlocked`.
    [self.contentBlockingView removeFromSuperview];
    self.contentBlockingView = nil;
  }
  _contentBlocked = contentBlocked;
  if (_contentBlocked) {
    // Install the blocking view.
    self.contentBlockingView = [[UIView alloc] initWithFrame:CGRectZero];
    self.contentBlockingView.backgroundColor =
        [UIColor secondarySystemBackgroundColor];
    UIView* overlayContainerView =
        self.webContentsOverlayContainerViewController.view;
    if (overlayContainerView) {
      [self.view insertSubview:self.contentBlockingView
                  belowSubview:overlayContainerView];
    } else {
      [self.view addSubview:self.contentBlockingView];
    }
    self.contentBlockingView.translatesAutoresizingMaskIntoConstraints = NO;
    AddSameConstraints(self.contentBlockingView, self.view);
  }
}

#pragma mark - Private

// Unloads and nils any any previous content viewControllers if they exist.
- (void)removeOldContentViewController {
  RemoveChildContentViewController(_contentViewController);
  _contentViewController = nil;
}

// Unloads and nils any any previous content views if they exist.
- (void)removeOldContentView {
  if (_contentView) {
    DCHECK(![_contentView superview] || [_contentView superview] == self.view);
    [_contentView removeFromSuperview];
    _contentView = nil;
  }
}

// Attaches `viewController` as a child view controller and constrains its view
// to `layoutGuide`. Inserts `viewController.view` below `belowSubview` if
// `belowSubview.superview == self.view`, else above `aboveSubview` if
// `aboveSubview.superview == self.view`, falling back to index 0 when neither
// is a subview of `self.view` (including when both are nil).
- (void)attachReaderModeChildViewController:(UIViewController*)viewController
                               aboveSubview:(UIView*)aboveSubview
                               belowSubview:(UIView*)belowSubview
                                layoutGuide:
                                    (id<EdgeLayoutGuideProvider>)layoutGuide {
  [self addChildViewController:viewController];
  UIView* childView = viewController.view;
  childView.translatesAutoresizingMaskIntoConstraints = NO;
  if (belowSubview.superview == self.view) {
    [self.view insertSubview:childView belowSubview:belowSubview];
  } else if (aboveSubview.superview == self.view) {
    [self.view insertSubview:childView aboveSubview:aboveSubview];
  } else {
    [self.view insertSubview:childView atIndex:0];
  }
  AddSameConstraints(layoutGuide, childView);
  [viewController didMoveToParentViewController:self];
}

// Returns the web-content anchor view.
- (UIView*)webContentAnchorView {
  return self.contentViewController ? self.contentViewController.view
                                    : self.contentView;
}

@end
