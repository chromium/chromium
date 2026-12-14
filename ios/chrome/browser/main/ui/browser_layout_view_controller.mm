// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/main/ui/browser_layout_view_controller.h"

#import <algorithm>
#import <ostream>

#import "base/apple/foundation_util.h"
#import "base/auto_reset.h"
#import "base/check_op.h"
#import "ios/chrome/browser/browser_view/ui_bundled/safe_area_provider.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/fullscreen_animator.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/fullscreen_controller.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/fullscreen_ui_element.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/fullscreen_ui_updater.h"
#import "ios/chrome/browser/main/ui/browser_layout_consumer.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/scene_layout_state.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/named_guide.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/shared/ui/util/vertical_bar_util.h"
#import "ios/chrome/browser/tab_switcher/tab_strip/ui/swift_constants_for_objective_c.h"
#import "ios/chrome/browser/tab_switcher/tab_strip/ui/tab_strip_utils.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/common/ui/util/ui_util.h"
#import "ui/base/device_form_factor.h"

namespace {
constexpr CGFloat kContainedLayoutTabStripTopMargin = 4.0;
// Minimum top margin between the TabStrip and the top of the screen when there
// is no safe area top inset (e.g. unfolded Duo on iOS 27.0).
constexpr CGFloat kNoSafeAreaTabStripTopMargin = 16.0;
}  // namespace

@interface BrowserLayoutViewController () <SceneLayoutStateObserver>
@end

@implementation BrowserLayoutViewController {
  // Observer for the fullscreen controller.
  std::unique_ptr<FullscreenUIUpdater> _fullscreenUIUpdater;
  // The range of the viewport insets.
  CGFloat _fullscreenViewportInsetRange;
  // The current fullscreen progress.
  CGFloat _fullscreenProgress;

  // View acting as the status bar background.
  UIView* _fadingStatusBarView;
  // View acting as the background for the status bar when the tab strip is
  // hidden or transparent.
  UIView* _staticStatusBarView;

  // iPhone Duo status band (unfolded), which the tab strip can share with the
  // status bar.
  // Whether the tab strip is in the status band, right above the toolbar.
  BOOL _tabStripInStatusBand;
  // Layout guide of this view following the top bar layout region, i.e. the
  // part of the status band left by the status bar.
  UILayoutGuide* _statusBandRegionGuide;
  // Insets of the top bar layout region when the status band was last updated,
  // to detect its changes on layout.
  UIEdgeInsets _statusBandRegionInsets;
  // Whether `-updateLayoutForContainedLayout:` is running. Updating the BVC
  // can lay out this view synchronously, possibly for the contained layout
  // state that is about to change.
  BOOL _updatingStatusBandLayout;
}

#pragma mark - UIViewController

- (void)viewDidLoad {
  [super viewDidLoad];

  if (IsFullscreenRefactoringEnabled()) {
    self.view.translatesAutoresizingMaskIntoConstraints = NO;
  }
  // Register for size class changes that affect tab strip visibility.
  [self
      registerForTraitChanges:
          @[ UITraitVerticalSizeClass.class, UITraitHorizontalSizeClass.class ]
                   withAction:@selector(sizeClassDidChange)];
  [self setUpStatusBandRegionTracking];
}

- (void)viewDidLayoutSubviews {
  [super viewDidLayoutSubviews];
  // Laid out when the status band's region changes (see
  // `-setUpStatusBandRegionTracking`), which only matters to a shown tab strip.
  if (!self.tabStripViewController || !CanShowTabStrip(self) ||
      UIEdgeInsetsEqualToEdgeInsets([self statusBandBarRegionInsets],
                                    _statusBandRegionInsets)) {
    return;
  }
  // Applies the change once the update is done, for the contained layout state
  // that it's for.
  if (_updatingStatusBandLayout) {
    [self.view setNeedsLayout];
    return;
  }
  [self updateLayout];
}

- (UIViewController*)childViewControllerForStatusBarHidden {
  return self.browserViewController;
}

- (UIViewController*)childViewControllerForStatusBarStyle {
  return self.browserViewController;
}

- (BOOL)shouldAutorotate {
  return self.browserViewController
             ? [self.browserViewController shouldAutorotate]
             : [super shouldAutorotate];
}

#pragma mark - Public

- (void)setBrowserViewController:
    (UIViewController<BrowserLayoutConsumer>*)browserViewController {
  DCHECK(browserViewController);
  if (_browserViewController == browserViewController) {
    return;
  }

  // Remove the current browserViewController, if any.
  if (_browserViewController) {
    [_browserViewController willMoveToParentViewController:nil];
    [_browserViewController.view removeFromSuperview];
    [_browserViewController removeFromParentViewController];
    _browserViewController = nil;
  }

  DCHECK_EQ(nil, _browserViewController);

  // Add the new active view controller.
  [self addChildViewController:browserViewController];
  if (IsFullscreenRefactoringEnabled()) {
    browserViewController.view.translatesAutoresizingMaskIntoConstraints = NO;
    [self.view insertSubview:browserViewController.view atIndex:0];
    AddSameConstraints(self.view, browserViewController.view);
  } else {
    // If the BVC's view has a transform, then its frame isn't accurate.
    // Instead, remove the transform, set the frame, then reapply the transform.
    CGAffineTransform oldTransform = browserViewController.view.transform;
    browserViewController.view.transform = CGAffineTransformIdentity;
    browserViewController.view.frame = self.view.bounds;
    browserViewController.view.transform = oldTransform;
    [self.view insertSubview:browserViewController.view atIndex:0];
  }
  [browserViewController didMoveToParentViewController:self];
  _browserViewController = browserViewController;

  // This will fail if there's another child view controller added before
  // `browserViewController`. If this happens during startup, it may be the BVC
  // adding launch screen as a child VC of this VC (BVC's parent).
  // TODO:(crbug.com/472278494): This fires frequently in stable.
  CHECK_EQ(_browserViewController, browserViewController);

  // Position a shown tab strip too: the status band may have settled since it
  // was installed, with no fullscreen update to follow under legacy fullscreen.
  if (!self.tabStripViewController || !CanShowTabStrip(self)) {
    [self updateCurrentBVCLayoutInsets];
    return;
  }
  [self updateLayout];
}

- (void)updateCurrentBVCLayoutInsets {
  BOOL containedLayout = self.layoutState.containedLayoutActive;
  // `safeAreaTop` is only used when the tab strip can be shown, so avoid
  // querying `SafeAreaProvider` when the value would be discarded.
  CGFloat safeAreaTop =
      CanShowTabStrip(self)
          ? [self safeAreaTopForContainedLayout:containedLayout]
          : 0;
  [self updateInsetsForContainedLayout:containedLayout safeAreaTop:safeAreaTop];
}

- (void)updateCurrentBVCLayoutInsetsWithTopInset:(CGFloat)topInset {
  CGFloat finalInset = 0;
  if (CanShowTabStrip(self)) {
    finalInset = topInset;

    if (self.tabStripViewController) {
      finalInset += TabStripCollectionViewConstants.height;
    }
  }
  self.browserViewController.topToolbarInset = finalInset;
}

- (void)setUpFullscreenObservation:(FullscreenController*)fullscreenController {
  if (fullscreenController) {
    _fullscreenUIUpdater =
        std::make_unique<FullscreenUIUpdater>(fullscreenController, self);
  } else {
    _fullscreenUIUpdater = nullptr;
  }
}

- (void)viewSafeAreaInsetsDidChange {
  [super viewSafeAreaInsetsDidChange];
  if (!_tabStripViewController || !CanShowTabStrip(self)) {
    [self updateCurrentBVCLayoutInsets];
    return;
  }
  [self updateLayout];
}

#pragma mark - FullscreenUIElement

- (void)updateForFullscreenMinViewportInsets:(UIEdgeInsets)minViewportInsets
                           maxViewportInsets:(UIEdgeInsets)maxViewportInsets {
  _fullscreenViewportInsetRange = maxViewportInsets.top - minViewportInsets.top;
}

- (void)updateForFullscreenProgress:(CGFloat)progress {
  [self updateForFullscreenProgress:progress withTopInset:[self topInset]];
}

- (void)updateForFullscreenProgress:(CGFloat)progress
                       withTopInset:(CGFloat)topInset {
  _fullscreenProgress = progress;
  // Calculate offset based on progress (0 = collapsed/hidden, 1 =
  // expanded/visible).
  CGFloat offset =
      AlignValueToLowerPixel((1.0 - progress) * _fullscreenViewportInsetRange);

  // Update frame directly for synchronous layout.
  // We don't rely on constraints here to avoid fighting with the layout system
  // during safe area transitions.
  CGRect frame = _tabStripViewController.view.frame;
  frame.origin.y = topInset - offset;
  _tabStripViewController.view.frame = frame;

  // When offset >= fadeDistance, the tab strip is fully hidden (or covered by
  // status bar area). When offset == 0, the tab strip is fully visible.
  // Interpolate alpha from 0 to 1 as offset goes from fadeDistance to 0.
  CGFloat fadeDistance =
      topInset > 0 ? topInset : TabStripCollectionViewConstants.height;
  // In the status band, cap at the fullscreen collapse range so the strip still
  // finishes fading out when the range is smaller than `topInset` (e.g. with a
  // smaller toolbar delta).
  if (_tabStripInStatusBand && _fullscreenViewportInsetRange > 0) {
    fadeDistance = std::min(fadeDistance, _fullscreenViewportInsetRange);
  }
  CGFloat clampedOffset = std::clamp(offset, 0.0, fadeDistance);
  CGFloat alpha = 1.0 - (clampedOffset / fadeDistance);
  _fadingStatusBarView.alpha = alpha;
  _tabStripViewController.view.alpha = alpha;
}

- (void)updateForFullscreenEnabled:(BOOL)enabled {
  if (!enabled) {
    [self updateForFullscreenProgress:1.0];
  }
}

- (void)animateFullscreenWithAnimator:(FullscreenAnimator*)animator {
  CGFloat finalProgress = animator.finalProgress;
  [animator addAnimations:^{
    [self updateForFullscreenProgress:finalProgress];
    [self.view layoutIfNeeded];
  }];
}

#pragma mark - FullscreenBrowserAgentObserving

- (void)fullscreenWillUpdateState:(FullscreenBrowserAgent*)agent {
  CHECK(IsFullscreenRefactoringEnabled());
  if (CanShowTabStrip(self)) {
    CGFloat progress = agent->top_progress();
    CGFloat height = [self tabStripObscuredHeight] * progress;
    agent->AddObscuredInset(UIRectEdgeTop, height);
    [self updateForFullscreenProgress:progress];
    if (agent->is_animating()) {
      [self.view layoutIfNeeded];
    }
  }
}

- (void)fullscreenWillUpdateObscuredInsetRange:(FullscreenBrowserAgent*)agent {
  CHECK(IsFullscreenRefactoringEnabled());
  if (CanShowTabStrip(self)) {
    agent->AddObscuredInsetRange(UIRectEdgeTop, 0,
                                 [self tabStripObscuredHeight]);
  }
}

- (void)fullscreenDidUpdateObscuredInsetRange:(FullscreenBrowserAgent*)agent {
  CHECK(IsFullscreenRefactoringEnabled());
  _fullscreenViewportInsetRange =
      agent->max_insets().top - agent->min_insets().top;
}

#pragma mark - Private

// Tracks the top bar layout region from which the status band derives (iPhone
// Duo, iOS 27.1+).
- (void)setUpStatusBandRegionTracking {
#if defined(__IPHONE_27_1) && __IPHONE_OS_VERSION_MAX_ALLOWED >= __IPHONE_27_1
  if (@available(iOS 27.1, *)) {
    if (!IsDuoVerticalBarSupported()) {
      return;
    }
    UIView* view = self.view;
    UIViewLayoutRegion* region = [UIViewLayoutRegion
        layoutRegionForBarOnEdge:UIRectEdgeTop
                          extent:TabStripCollectionViewConstants.height];
    _statusBandRegionGuide = [view layoutGuideForLayoutRegion:region];
    // UIKit has no callback for the region changing, e.g. when the status bar
    // settles or changes width. A view constrained to its guide makes UIKit
    // lay out this view then, which updates the status band.
    UIView* regionTracker = [[UIView alloc] init];
    regionTracker.translatesAutoresizingMaskIntoConstraints = NO;
    regionTracker.hidden = YES;
    regionTracker.userInteractionEnabled = NO;
    [view addSubview:regionTracker];
    AddSameConstraints(regionTracker, _statusBandRegionGuide);
  }
#endif
}

// Updates the UI when the size class changes.
- (void)sizeClassDidChange {
  [self updateStatusBarBackgroundViews];
  if (_tabStripViewController) {
    bool canShowTabStrip = CanShowTabStrip(self);
    _tabStripViewController.view.hidden = !canShowTabStrip;
    if (canShowTabStrip) {
      [self updateLayout];
      return;
    }
  }
  [self updateCurrentBVCLayoutInsets];
}

// Ensures the status bar background views are created and installed in the
// view hierarchy with proper constraints.
- (void)ensureStatusBarViewsInstalled {
  DCHECK(self.viewLoaded);
  if ([self.fadingStatusBarView isDescendantOfView:self.view]) {
    return;
  }

  // Only install status bar background when the tab strip exists.
  if (!_tabStripViewController) {
    return;
  }

  // Insert status bars below the tab strip.
  [self.view insertSubview:self.staticStatusBarView
              belowSubview:_tabStripViewController.view];
  [self.view insertSubview:self.fadingStatusBarView
              belowSubview:_tabStripViewController.view];

  [NSLayoutConstraint activateConstraints:@[
    [self.fadingStatusBarView.topAnchor
        constraintEqualToAnchor:self.view.topAnchor],
    [self.fadingStatusBarView.bottomAnchor
        constraintEqualToAnchor:_tabStripViewController.view.bottomAnchor],
    [self.fadingStatusBarView.leadingAnchor
        constraintEqualToAnchor:self.view.leadingAnchor],
    [self.fadingStatusBarView.trailingAnchor
        constraintEqualToAnchor:self.view.trailingAnchor],
  ]];
  AddSameConstraints(self.staticStatusBarView, self.fadingStatusBarView);
}

// Updates the status bar background views properties and visibility.
- (void)updateStatusBarBackgroundViews {
  DCHECK(self.viewLoaded);

  bool shouldShow = CanShowTabStrip(self) && _tabStripViewController;

  if (!shouldShow) {
    _fadingStatusBarView.hidden = YES;
    _staticStatusBarView.hidden = YES;
    return;
  }

  // Ensure views are created and added once.
  [self ensureStatusBarViewsInstalled];

  _fadingStatusBarView.hidden = NO;
  _staticStatusBarView.hidden = NO;

  // Ensure the tab strip is on top.
  [self.view bringSubviewToFront:_tabStripViewController.view];

  [self updateOverlayContainerOrder];
}

// Updates the ordering of the overlay containers so that they are layered
// directly on top of the tab strip UI. Banner overlays appear behind modal
// overlays.
- (void)updateOverlayContainerOrder {
  // Both infobar overlay container views should exist in front of the entire
  // browser UI, and the banner container should appear behind the modal
  // container.
  [self bringOverlayContainerToFront:
            self.infobarBannerOverlayContainerViewController];
  [self bringOverlayContainerToFront:
            self.infobarModalOverlayContainerViewController];
}

// Helper method to bring the given `containerViewController` to the front.
- (void)bringOverlayContainerToFront:
    (UIViewController*)containerViewController {
  if (!containerViewController) {
    return;
  }
  [self.view bringSubviewToFront:containerViewController.view];
  // If `containerViewController` is presenting a view over its current context,
  // its presentation container view is added as a sibling to
  // `containerViewController`'s view. This presented view should be brought in
  // front of the container view.
  UIView* presentedContainerView =
      containerViewController.presentedViewController.presentationController
          .containerView;
  if (presentedContainerView.superview == self.view) {
    [self.view bringSubviewToFront:presentedContainerView];
  }
}

// Removes the tab strip view controller from the hierarchy.
- (void)removeTabStripViewController {
  if (!_tabStripViewController) {
    return;
  }
  [_tabStripViewController willMoveToParentViewController:nil];
  [_tabStripViewController.view removeFromSuperview];
  [_tabStripViewController removeFromParentViewController];
}

// Adds the tab strip view controller to the hierarchy and sets constraints.
- (void)addTabStripViewController {
  if (!_tabStripViewController) {
    return;
  }
  UIView* tabStripView = _tabStripViewController.view;

  [self addChildViewController:_tabStripViewController];

  // Use manual frame layout for tab strip to avoid constraint fighting during
  // fullscreen.
  tabStripView.translatesAutoresizingMaskIntoConstraints = YES;
  tabStripView.autoresizingMask =
      UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleBottomMargin;

  [self.view addSubview:tabStripView];
  [_tabStripViewController didMoveToParentViewController:self];

  // Set default frame to ensure valid initial position.
  CGFloat topInset = CanShowTabStrip(self) ? [self topInset] : 0;
  CGRect frame = self.view.bounds;
  frame.origin.y = topInset;
  frame.size.height = TabStripCollectionViewConstants.height;
  tabStripView.frame = frame;
  tabStripView.hidden = !CanShowTabStrip(self);
}

// Returns the top inset based on the layout mode.
- (CGFloat)topInset {
  BOOL containedLayout = self.layoutState.containedLayoutActive;
  return [self topInsetForContainedLayout:containedLayout
                              safeAreaTop:[self safeAreaTopForContainedLayout:
                                                    containedLayout]];
}

// Returns the height of the expanded tab strip that obscures the content below
// the top safe area inset, which the refactored fullscreen engine adds to it.
// In the status band, the tab strip sits inside the top safe area inset.
- (CGFloat)tabStripObscuredHeight {
  return _tabStripInStatusBand ? 0 : TabStripCollectionViewConstants.height;
}

// Returns the top safe area inset that the layout uses for the specified
// contained layout state.
- (CGFloat)safeAreaTopForContainedLayout:(BOOL)containedLayout {
  return containedLayout ? self.view.safeAreaInsets.top
                         : self.safeAreaProvider.safeArea.top;
}

// Returns the top inset for the specified contained layout state and its top
// safe area inset `safeAreaTop`.
- (CGFloat)topInsetForContainedLayout:(BOOL)containedLayout
                          safeAreaTop:(CGFloat)safeAreaTop {
  if (containedLayout) {
    return CanShowTabStrip(self)
               ? safeAreaTop + kContainedLayoutTabStripTopMargin
               : safeAreaTop;
  }
  // In the status band, the tab strip sits right above the toolbar, which
  // starts at the top safe area inset.
  if (_tabStripInStatusBand) {
    return std::max<CGFloat>(
        0, safeAreaTop - TabStripCollectionViewConstants.height);
  }
  if (CanShowTabStrip(self) && safeAreaTop == 0) {
    return kNoSafeAreaTabStripTopMargin;
  }
  return safeAreaTop;
}

// Returns the insets of this view's top bar layout region, or zero insets when
// the region isn't available or hasn't settled yet.
- (UIEdgeInsets)statusBandBarRegionInsets {
  CGRect frame = _statusBandRegionGuide.layoutFrame;
  // Until the status bar is laid out, the region hugs the top edge. Without a
  // guide (other devices), the frame is empty.
  if (CGRectGetMinY(frame) <= 0) {
    return UIEdgeInsetsZero;
  }
  CGRect bounds = self.view.bounds;
  return UIEdgeInsetsMake(CGRectGetMinY(frame), CGRectGetMinX(frame),
                          CGRectGetHeight(bounds) - CGRectGetMaxY(frame),
                          CGRectGetWidth(bounds) - CGRectGetMaxX(frame));
}

// Returns the additional safe area insets of the tab strip for the status
// band's bar region insets `regionInsets`: the status bar is system UI covering
// part of the tab strip, like the safe area. Only the horizontal insets apply.
- (UIEdgeInsets)tabStripSafeAreaInsetsForStatusBandRegionInsets:
    (UIEdgeInsets)regionInsets {
  // The region stays inside this view's safe area, which the tab strip already
  // inherits.
  UIEdgeInsets inherited = self.view.safeAreaInsets;
  CGFloat left = std::max<CGFloat>(0, regionInsets.left - inherited.left);
  CGFloat right = std::max<CGFloat>(0, regionInsets.right - inherited.right);
  // The region also includes the bar's normal edge margin on both sides, which
  // the tab strip already adds itself, so only reserve what goes beyond it,
  // i.e. the status bar's width.
  CGFloat margin = std::min(left, right);
  return UIEdgeInsetsMake(0, left - margin, 0, right - margin);
}

// Updates whether the tab strip shares the status band for the specified
// contained layout state and its top safe area inset `safeAreaTop`, and the
// safe area that keeps the tab strip clear of the status bar. Returns whether
// the tab strip moved into or out of the band, for the caller to call
// `-notifyStatusBandChanged` once it has updated the BVC.
- (BOOL)updateStatusBandForContainedLayout:(BOOL)containedLayout
                               safeAreaTop:(CGFloat)safeAreaTop {
  // The status band only exists on iPhone Duo.
  if (!IsDuoVerticalBarSupported()) {
    return NO;
  }
  UIEdgeInsets regionInsets = [self statusBandBarRegionInsets];
  _statusBandRegionInsets = regionInsets;
  UIViewController* tabStrip = self.tabStripViewController;
  BOOL inStatusBand = NO;
  UIEdgeInsets tabStripSafeAreaInsets = UIEdgeInsetsZero;
  // The tab strip only fits in the band below the top of the region, e.g. not
  // under a status bar spanning the whole width.
  if (!containedLayout && tabStrip && CanShowTabStrip(self) &&
      regionInsets.top > 0 &&
      safeAreaTop - TabStripCollectionViewConstants.height >=
          regionInsets.top) {
    inStatusBand = YES;
    tabStripSafeAreaInsets =
        [self tabStripSafeAreaInsetsForStatusBandRegionInsets:regionInsets];
  }
  if (!UIEdgeInsetsEqualToEdgeInsets(tabStripSafeAreaInsets,
                                     tabStrip.additionalSafeAreaInsets)) {
    tabStrip.additionalSafeAreaInsets = tabStripSafeAreaInsets;
  }
  if (inStatusBand == _tabStripInStatusBand) {
    return NO;
  }
  _tabStripInStatusBand = inStatusBand;
  return YES;
}

// Notifies the delegate that the status band changed, which changes
// `-tabStripObscuredHeight`, possibly with no other change to trigger a
// fullscreen update, e.g. on first unfold, where the BVC's `topToolbarInset` is
// the same before the tab strip is installed and once it's in the band.
- (void)notifyStatusBandChanged {
  [self.delegate browserLayoutViewControllerDidChangeObscuredInsetRange:self];
}

// Updates the layout for the current contained layout state.
- (void)updateLayout {
  [self updateLayoutForContainedLayout:self.layoutState.containedLayoutActive];
}

// Updates the layout for the specified contained layout state.
- (void)updateLayoutForContainedLayout:(BOOL)containedLayout {
  base::AutoReset<BOOL> updatingStatusBandLayout(&_updatingStatusBandLayout,
                                                 YES);
  // Position the tab strip last: updating the BVC insets or the status band
  // can synchronously recompute fullscreen state, which positions the tab strip
  // for the current contained layout state, possibly about to change.
  CGFloat topInset =
      [self updateInsetsForContainedLayout:containedLayout
                               safeAreaTop:[self safeAreaTopForContainedLayout:
                                                     containedLayout]];
  [self updateForFullscreenProgress:_fullscreenProgress withTopInset:topInset];
}

// Updates the status band, then the BVC's insets, for the specified contained
// layout state and its top safe area inset `safeAreaTop`, and notifies the
// delegate if the status band changed. Returns the tab strip's top inset.
- (CGFloat)updateInsetsForContainedLayout:(BOOL)containedLayout
                              safeAreaTop:(CGFloat)safeAreaTop {
  BOOL statusBandChanged =
      [self updateStatusBandForContainedLayout:containedLayout
                                   safeAreaTop:safeAreaTop];
  CGFloat topInset = [self topInsetForContainedLayout:containedLayout
                                          safeAreaTop:safeAreaTop];
  [self updateCurrentBVCLayoutInsetsWithTopInset:topInset];
  if (statusBandChanged) {
    [self notifyStatusBandChanged];
  }
  return topInset;
}

#pragma mark - Properties

// Sets the incognito state and updates status bar styles.
- (void)setIncognito:(BOOL)incognito {
  if (_incognito == incognito) {
    return;
  }
  _incognito = incognito;

  UIUserInterfaceStyle style =
      _incognito ? UIUserInterfaceStyleDark : UIUserInterfaceStyleUnspecified;
  _fadingStatusBarView.overrideUserInterfaceStyle = style;
  _staticStatusBarView.overrideUserInterfaceStyle = style;
}

- (void)setLayoutState:(SceneLayoutState*)layoutState {
  if (_layoutState == layoutState) {
    return;
  }
  [_layoutState removeObserver:self];
  _layoutState = layoutState;
  [_layoutState addObserver:self];
}

// Sets the tab strip view controller and installs it in the view hierarchy.
- (void)setTabStripViewController:(UIViewController*)tabStripViewController {
  if (_tabStripViewController == tabStripViewController) {
    return;
  }

  // Remove status bar views because constraints depend on the tab strip view.
  [_fadingStatusBarView removeFromSuperview];
  [_staticStatusBarView removeFromSuperview];

  [self removeTabStripViewController];

  _tabStripViewController = tabStripViewController;

  [self addTabStripViewController];
  [self updateStatusBarBackgroundViews];

  // Notify the BVC about the layout inset changes.
  if (!_tabStripViewController || !CanShowTabStrip(self)) {
    [self updateCurrentBVCLayoutInsets];
    return;
  }

  [self updateLayout];
}

- (void)setInfobarBannerOverlayContainerViewController:
    (UIViewController*)infobarBannerOverlayContainerViewController {
  if (_infobarBannerOverlayContainerViewController ==
      infobarBannerOverlayContainerViewController) {
    return;
  }
  _infobarBannerOverlayContainerViewController =
      infobarBannerOverlayContainerViewController;
  [self updateOverlayContainerOrder];
}

- (void)setInfobarModalOverlayContainerViewController:
    (UIViewController*)infobarModalOverlayContainerViewController {
  if (_infobarModalOverlayContainerViewController ==
      infobarModalOverlayContainerViewController) {
    return;
  }
  _infobarModalOverlayContainerViewController =
      infobarModalOverlayContainerViewController;
  [self updateOverlayContainerOrder];
}

- (UIView*)fadingStatusBarView {
  if (!_fadingStatusBarView) {
    _fadingStatusBarView = [[UIView alloc] init];
    _fadingStatusBarView.translatesAutoresizingMaskIntoConstraints = NO;
    _fadingStatusBarView.backgroundColor = TabStripHelper.backgroundColor;
    _fadingStatusBarView.overrideUserInterfaceStyle =
        _incognito ? UIUserInterfaceStyleDark : UIUserInterfaceStyleUnspecified;
  }
  return _fadingStatusBarView;
}

- (UIView*)staticStatusBarView {
  if (!_staticStatusBarView) {
    _staticStatusBarView = [[UIView alloc] init];
    _staticStatusBarView.translatesAutoresizingMaskIntoConstraints = NO;
    _staticStatusBarView.backgroundColor =
        [UIColor colorNamed:kBackgroundColor];
    _staticStatusBarView.overrideUserInterfaceStyle =
        _incognito ? UIUserInterfaceStyleDark : UIUserInterfaceStyleUnspecified;
  }
  return _staticStatusBarView;
}

#pragma mark - TabGridTransitionContextProvider

- (NamedGuide*)contentAreaGuide {
  return [NamedGuide guideWithName:kContentAreaGuide
                              view:self.browserViewController.view];
}

#pragma mark - SceneLayoutStateObserver

- (void)layoutState:(SceneLayoutState*)layoutState
    willChangeContainedLayout:(BOOL)containedLayoutActive
    withTransitionCoordinator:(id<LayoutTransitionCoordinating>)coordinator {
  __weak __typeof(self) weakSelf = self;
  if (coordinator) {
    [coordinator
        animateAlongsideTransition:^{
          [weakSelf updateLayoutForContainedLayout:containedLayoutActive];
        }
                        completion:nil];
    return;
  }
  [self updateLayoutForContainedLayout:containedLayoutActive];
}

@end
