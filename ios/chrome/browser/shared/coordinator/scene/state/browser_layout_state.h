// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SHARED_COORDINATOR_SCENE_STATE_BROWSER_LAYOUT_STATE_H_
#define IOS_CHROME_BROWSER_SHARED_COORDINATOR_SCENE_STATE_BROWSER_LAYOUT_STATE_H_

#import <Foundation/Foundation.h>

#import "ios/chrome/browser/shared/coordinator/scene/state/layout_state_passkey.h"

@class BrowserLayoutState;

// The position of the main toolbar (omnibox).
enum class ToolbarPosition {
  kTop,
  kBottom,
};

// Protocol for observers of the browser layout state.
@protocol BrowserLayoutStateObserver <NSObject>

@optional

// Called before the toolbar position changes for this browser.
- (void)browserLayoutState:(BrowserLayoutState*)layoutState
    willChangeToolbarPosition:(ToolbarPosition)newPosition;

// Called when the toolbar position changes for this browser.
- (void)browserLayoutState:(BrowserLayoutState*)layoutState
    didChangeToolbarPosition:(ToolbarPosition)toolbarPosition;

// Called when the tab strip visibility changes for this browser.
- (void)browserLayoutState:(BrowserLayoutState*)layoutState
    didChangeTabStripVisibility:(BOOL)tabStripVisible;

@end

// Object containing layout state specific to a single Browser instance.
@interface BrowserLayoutState : NSObject

// Position of the toolbar.
@property(nonatomic, readonly) ToolbarPosition toolbarPosition;

// Whether the tab strip is visible.
@property(nonatomic, readonly) BOOL tabStripVisible;

// Whether the tab strip shares the status band with the status bar (iPhone Duo
// unfolded). The primary toolbar then starts at the bottom of the measured
// band, which the browser layout reports to fullscreen as the topmost header,
// so the browser view must not report the top safe area inset, which changes
// with the status bar, and the toolbar collapses to the top of the screen. The
// fullscreen obscured inset range is updated after this changes.
@property(nonatomic, readonly, getter=isStatusBandActive) BOOL statusBandActive;

// Sets the position of the toolbar. Secured by passkey.
- (void)setToolbarPosition:(ToolbarPosition)toolbarPosition
                   passKey:(LayoutStateToolbarPassKey)passKey;

// Sets whether the tab strip is visible. Secured by passkey.
- (void)setTabStripVisible:(BOOL)tabStripVisible
                   passKey:(LayoutStateBrowserPassKey)passKey;

// Sets whether the tab strip shares the status band. Secured by passkey.
- (void)setStatusBandActive:(BOOL)statusBandActive
                    passKey:(LayoutStateBrowserPassKey)passKey;

// Adds an observer to be notified of browser layout state changes.
- (void)addObserver:(id<BrowserLayoutStateObserver>)observer;

// Removes a previously added observer.
- (void)removeObserver:(id<BrowserLayoutStateObserver>)observer;

@end

#endif  // IOS_CHROME_BROWSER_SHARED_COORDINATOR_SCENE_STATE_BROWSER_LAYOUT_STATE_H_
