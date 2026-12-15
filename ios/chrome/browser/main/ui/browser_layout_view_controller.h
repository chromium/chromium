// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_MAIN_UI_BROWSER_LAYOUT_VIEW_CONTROLLER_H_
#define IOS_CHROME_BROWSER_MAIN_UI_BROWSER_LAYOUT_VIEW_CONTROLLER_H_

#import <UIKit/UIKit.h>

#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent_observer_bridge.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/fullscreen_ui_element.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/transitions/tab_grid_transition_context_provider.h"

@protocol BrowserLayoutConsumer;
@class BrowserLayoutViewController;
@class SafeAreaProvider;
@class SceneLayoutState;

// Delegate protocol for `BrowserLayoutViewController`.
@protocol BrowserLayoutViewControllerDelegate <NSObject>

// Called when the top inset range that `viewController` adds to the refactored
// fullscreen engine's obscured insets changes, e.g. when the tab strip moves
// into or out of the status band (iPhone Duo unfolded), which also changes
// `statusBandActive`.
- (void)browserLayoutViewControllerDidChangeObscuredInsetRange:
    (BrowserLayoutViewController*)viewController;

@end

// A container view controller that manages the layout of the browser.
// It is designed to contain an instance of BrowserViewController ("BVC") as a
// child. Since the BVC itself often implements a great deal of custom logic
// around handling view controller presentation and other features, this
// containing view controller handles forwarding calls to the BVC instance where
// needed.
@interface BrowserLayoutViewController
    : UIViewController <FullscreenBrowserAgentObserving,
                        FullscreenUIElement,
                        TabGridTransitionContextProvider>

// Notified when the obscured inset range that this view controller adds to
// fullscreen changes.
@property(nonatomic, weak) id<BrowserLayoutViewControllerDelegate> delegate;

// The safe area provider.
@property(nonatomic, weak) SafeAreaProvider* safeAreaProvider;

// The browserViewController instance being contained. If this is set, the
// current BVC (if any) will be removed as a child view controller, and the new
// `browserViewController` will be added as a child and have its view resized to
// this object's view's bounds.
@property(nonatomic, weak)
    UIViewController<BrowserLayoutConsumer>* browserViewController;

// YES if the currentBVC is in incognito mode. Is used to set proper background
// color.
@property(nonatomic, assign) BOOL incognito;

// The container used for infobar banner overlays.
@property(nonatomic, weak)
    UIViewController* infobarBannerOverlayContainerViewController;

// The container used for infobar modal overlays.
@property(nonatomic, weak)
    UIViewController* infobarModalOverlayContainerViewController;

// The TabStripViewController instance, managed by the container's coordinator.
@property(nonatomic, weak) UIViewController* tabStripViewController;

// The layout state.
@property(nonatomic, weak) SceneLayoutState* layoutState;

// Whether the tab strip shares the status band with the status bar (iPhone Duo
// unfolded). The toolbar then starts at the bottom of the measured band, which
// this view controller reports to fullscreen as the topmost header. Changes are
// notified to the delegate.
@property(nonatomic, readonly, getter=isStatusBandActive) BOOL statusBandActive;

@end

#endif  // IOS_CHROME_BROWSER_MAIN_UI_BROWSER_LAYOUT_VIEW_CONTROLLER_H_
