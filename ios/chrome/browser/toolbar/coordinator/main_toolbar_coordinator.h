// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TOOLBAR_COORDINATOR_MAIN_TOOLBAR_COORDINATOR_H_
#define IOS_CHROME_BROWSER_TOOLBAR_COORDINATOR_MAIN_TOOLBAR_COORDINATOR_H_

#import "ios/chrome/browser/composebox/public/composebox_animation_base.h"
#import "ios/chrome/browser/popup_menu/public/popup_menu_ui_updating.h"
#import "ios/chrome/browser/shared/coordinator/chrome_coordinator/chrome_coordinator.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/public/side_swipe_toolbar_snapshot_providing.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/public/toolbar_coordinating.h"
#import "ios/chrome/browser/toolbar/ui/toolbar_height_delegate.h"

/// Coordinator above primary and secondary toolbars. It does not have a
/// view controller. This object is also an interface between multiple toolbars
/// and the objects which want to interact with them without having to know to
/// which one specifically send the call.
@interface MainToolbarCoordinator
    : ChromeCoordinator <ComposeboxAnimationBase,
                         PopupMenuUIUpdating,
                         SideSwipeToolbarSnapshotProviding,
                         ToolbarCoordinating>

// Redefined as readwrite to be able to set it after the BVC is created.
@property(weak, nonatomic, readwrite) UIViewController* baseViewController;

/// Delegate that handles the toolbars height.
@property(nonatomic, weak) id<ToolbarHeightDelegate> toolbarHeightDelegate;
/// The vertical sidebar showing the toolbars' control buttons in the system
/// vertical bar column (iPhone Duo folded), for the caller to host. Created
/// when the coordinator starts on iPhone Duo, where it's part of the app for
/// its whole lifetime, and nil elsewhere.
@property(nonatomic, readonly) UIViewController* verticalSidebarViewController;

/// Initializes this coordinator with its `browser` and a nil base view
/// controller.
- (instancetype)initWithBrowser:(Browser*)browser NS_DESIGNATED_INITIALIZER;
/// Initializes this coordinator with its `browser` and a nil base view
/// controller.
- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser NS_UNAVAILABLE;

/// Returns `primaryToolbarViewController`.
- (UIViewController*)primaryToolbarViewController;
/// Returns `secondaryToolbarViewController`.
- (UIViewController*)secondaryToolbarViewController;

/// Shows the toolbars' back, forward and tab grid buttons in
/// `verticalSidebarViewController` instead of the toolbars, or in the toolbars
/// again. The tools menu stays in the toolbars. While shown with
/// `kDuoVerticalSidebarPageColor`, the sidebar's style follows the content's
/// background color.
- (void)setVerticalSidebarActive:(BOOL)active;

/// Sets the edge of the screen that `verticalSidebarViewController`'s column
/// is on, `UIRectEdgeLeft` or `UIRectEdgeRight`.
- (void)setVerticalSidebarOuterEdge:(UIRectEdge)outerEdge;

/// Updates the toolbar's appearance.
/// TODO(crbug.com/40842406): Remove this once toolbar coordinator owns focus
/// orchestrator.
- (void)updateToolbar;

#pragma mark ToolbarHeightProviding

/// The minimum height of the primary toolbar.
- (CGFloat)collapsedPrimaryToolbarHeight;
/// The maximum height of the primary toolbar.
- (CGFloat)expandedPrimaryToolbarHeight;
/// The minimum height of the secondary toolbar.
- (CGFloat)collapsedSecondaryToolbarHeight;
/// The maximum height of the secondary toolbar.
- (CGFloat)expandedSecondaryToolbarHeight;

@end

#endif  // IOS_CHROME_BROWSER_TOOLBAR_COORDINATOR_MAIN_TOOLBAR_COORDINATOR_H_
