// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TOOLBAR_UI_TOOLBAR_VIEW_CONTROLLER_H_
#define IOS_CHROME_BROWSER_TOOLBAR_UI_TOOLBAR_VIEW_CONTROLLER_H_

#import <UIKit/UIKit.h>

#import "ios/chrome/browser/fullscreen/ui_bundled/fullscreen_ui_element.h"
#import "ios/chrome/browser/location_bar/ui_bundled/location_bar_content_size_delegate.h"
#import "ios/chrome/browser/popup_menu/public/popup_menu_ui_updating.h"
#import "ios/chrome/browser/toolbar/ui/toolbar_consumer.h"

@protocol BannerPromoViewDelegate;
@protocol BrowserCoordinatorCommands;
@class LayoutGuideCenter;
@class SceneLayoutState;
@class TabGroupIndicatorView;
@class ToolbarButtonActions;
@class ToolbarButtonFactory;
@protocol ToolbarHeightDelegate;
@protocol ToolbarMutator;

// View controller for the toolbar.
@interface ToolbarViewController
    : UIViewController <FullscreenUIElement,
                        LocationBarContentSizeDelegate,
                        PopupMenuUIUpdating,
                        ToolbarConsumer>

// Handler for the browser coordinator commands.
@property(nonatomic, weak) id<BrowserCoordinatorCommands>
    browserCoordinatorHandler;

// Mutator to handle toolbar actions.
@property(nonatomic, weak) id<ToolbarMutator> mutator;

// Factory used to create the buttons.
@property(nonatomic, strong) ToolbarButtonFactory* buttonFactory;

// Actions of the buttons, shared with the other surfaces showing them. Must be
// set before the view loads. Weak, so that the buttons stop acting once their
// owner releases them, even if the toolbar is still on screen.
@property(nonatomic, weak) ToolbarButtonActions* buttonActions;

// The height delegate.
@property(nonatomic, weak) id<ToolbarHeightDelegate> toolbarHeightDelegate;

// Layout Guide Center.
@property(nonatomic, strong) LayoutGuideCenter* layoutGuideCenter;

// The layout state.
@property(nonatomic, weak) SceneLayoutState* layoutState;

// Whether this toolbar contains the omnibox.
@property(nonatomic, readonly) BOOL hasOmnibox;

// Whether this toolbar is currently showing a promo banner.
@property(nonatomic, readonly) BOOL bannerPromoVisible;

// Height of the promo banner, excluding the top safe area inset and the spacing
// below the banner, which grows with Dynamic Type so that the banner's text
// fits. Only valid when initialized with `topPosition` set to YES. Returns at
// least `kToolbarPromoBannerHeight` even while `bannerPromoVisible` is NO;
// callers should check `bannerPromoVisible` first.
@property(nonatomic, readonly) CGFloat bannerPromoHeight;

// Delegate for banner promo interactions.
@property(nonatomic, weak) id<BannerPromoViewDelegate> bannerPromoDelegate;

// Initializer for the toolbar, in `incognito` and `topPosition` or not.
- (instancetype)initInIncognito:(BOOL)incognito
                    topPosition:(BOOL)topPosition NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;
- (instancetype)initWithCoder:(NSCoder*)coder NS_UNAVAILABLE;
- (instancetype)initWithNibName:(NSString*)nibNameOrNil
                         bundle:(NSBundle*)nibBundleOrNil NS_UNAVAILABLE;

// Triggers the animation for the slide in of the toolbar.
- (void)triggerToolbarSlideInAnimation;

// Shows/Hides the location bar.
- (void)setLocationBarHidden:(BOOL)hidden;

// Sets the alpha of the toolbar or location bar on the NTP based on `progress`.
- (void)setNTPScrollProgress:(CGFloat)progress;

// Returns a copy of the location bar container, with its frame in the same
// coordinates as the real in window coordinates.
- (UIView*)locationBarContainerCopy;

// Sets the tab group indicator view.
- (void)setTabGroupIndicatorView:(TabGroupIndicatorView*)view;

// Sets the location bar in this toolbar and the layout guide on its steady
// view.
- (void)setLocationBarViewController:
            (UIViewController*)locationBarViewController
            andSteadyViewLayoutGuide:(UILayoutGuide*)steadyViewLayoutGuide;

// Sets the text-only location bar in this toolbar (used for fullscreen
// animation).
- (void)setTextOnlyLocationBarViewController:
    (UIViewController*)textOnlyLocationBarViewController;

// Hides the control buttons that the vertical sidebar (iPhone Duo folded)
// shows (back, forward and tab grid), or lets them follow their usual
// visibility rules again. Also hides the reload/stop buttons. The tools menu
// stays. Hidden buttons release their named layout
// guides and don't take them back, so that the sidebar's buttons can own them.
- (void)setControlButtonsHiddenForVerticalSidebar:(BOOL)hidden;

@end

#endif  // IOS_CHROME_BROWSER_TOOLBAR_UI_TOOLBAR_VIEW_CONTROLLER_H_
