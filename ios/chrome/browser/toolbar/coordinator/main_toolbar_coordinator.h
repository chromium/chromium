// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TOOLBAR_COORDINATOR_MAIN_TOOLBAR_COORDINATOR_H_
#define IOS_CHROME_BROWSER_TOOLBAR_COORDINATOR_MAIN_TOOLBAR_COORDINATOR_H_

#import "base/ios/block_types.h"
#import "ios/chrome/browser/composebox/public/composebox_animation_base.h"
#import "ios/chrome/browser/omnibox/model/omnibox_focus/omnibox_state_provider.h"
#import "ios/chrome/browser/popup_menu/public/popup_menu_ui_updating.h"
#import "ios/chrome/browser/shared/coordinator/chrome_coordinator/chrome_coordinator.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/public/fakebox_focuser.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/public/side_swipe_toolbar_snapshot_providing.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/public/toolbar_coordinating.h"
#import "ios/chrome/browser/toolbar/ui/toolbar_height_delegate.h"

@protocol OmniboxPopupPresenterDelegate;
@protocol OmniboxFocusDelegate;

/// Coordinator above primary and secondary toolbars. It does not have a
/// view controller. This object is also an interface between multiple toolbars
/// and the objects which want to interact with them without having to know to
/// which one specifically send the call.
@interface MainToolbarCoordinator
    : ChromeCoordinator <ComposeboxAnimationBase,
                         FakeboxFocuser,
                         OmniboxStateProvider,
                         PopupMenuUIUpdating,
                         SideSwipeToolbarSnapshotProviding,
                         ToolbarCoordinating>

// Redefined as readwrite to be able to set it after the BVC is created.
@property(weak, nonatomic, readwrite) UIViewController* baseViewController;

/// Delegate for focusing omnibox in `locationBarCoordinator`.
@property(nonatomic, weak) id<OmniboxFocusDelegate> omniboxFocusDelegate;
/// Delegate for presenting the popup in `locationBarCoordinator`.
@property(nonatomic, weak) id<OmniboxPopupPresenterDelegate>
    popupPresenterDelegate;
/// Delegate that handles the toolbars height.
@property(nonatomic, weak) id<ToolbarHeightDelegate> toolbarHeightDelegate;
/// Temporary storing the keyboard height here. Used when updating the bottom
/// omnibox size while editing.
@property(nonatomic, assign) CGFloat keyboardHeight;
/// The vertical sidebar showing the toolbars' control buttons in the system
/// vertical bar column (iPhone Duo folded), for the caller to host. Created
/// when the coordinator starts on iPhone Duo, where it's part of the app for
/// its whole lifetime, and nil elsewhere. Also nil in the Next IA for now
/// (crbug.com/585168435).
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

/// Returns the share button for the toolbars.
- (UIView*)shareButton;

/// Shows the toolbars' control buttons in `verticalSidebarViewController`
/// instead of the toolbars, or in the toolbars again. Only supported in the
/// Legacy IA for now (crbug.com/585168435).
- (void)setVerticalSidebarActive:(BOOL)active;

/// Sets the edge of the screen that `verticalSidebarViewController`'s column
/// is on, `UIRectEdgeLeft` or `UIRectEdgeRight`.
- (void)setVerticalSidebarOuterEdge:(UIRectEdge)outerEdge;

/// Updates the toolbar's appearance.
/// TODO(crbug.com/40842406): Remove this once toolbar coordinator owns focus
/// orchestrator.
- (void)updateToolbar;

/// Updates the omnibox position when the associated browser becomes active.
- (void)updateToolbarPositionForActiveBrowser;

/// YES when a prerendered webstate is being inserted into a webStateList.
- (BOOL)isLoadingPrerenderer;

#pragma mark Omnibox and LocationBar

/// Coordinates the location bar focusing/defocusing. For example, initiates
/// transition to the expanded location bar state of the view controller.
- (void)transitionToLocationBarFocusedState:(BOOL)focused
                                 completion:(ProceduralBlock)completion;
/// Whether the omnibox is currently the first responder.
- (BOOL)isOmniboxFirstResponder;
/// Whether the omnibox popup is currently presented.
- (BOOL)showingOmniboxPopup;
/// Sets the offset to be applied in the bottom of the popup when using the
/// bottom omnibox.
- (void)setBottomOmniboxOffsetForPopup:(CGFloat)bottomOffset;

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
