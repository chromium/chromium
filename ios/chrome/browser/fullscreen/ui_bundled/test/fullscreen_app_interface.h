// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_FULLSCREEN_UI_BUNDLED_TEST_FULLSCREEN_APP_INTERFACE_H_
#define IOS_CHROME_BROWSER_FULLSCREEN_UI_BUNDLED_TEST_FULLSCREEN_APP_INTERFACE_H_

#import <UIKit/UIKit.h>

@protocol GREYAction;
typedef NS_ENUM(NSInteger, GREYDirection);

// FullscreenAppInterface contains the app-side implementation for helpers.
// These helpers are compiled into the app binary and can be called from either
// app or test code.
@interface FullscreenAppInterface : NSObject

// Returns the current viewport insets for the visible web content view.
+ (UIEdgeInsets)currentViewportInsets;

// Returns the safe area insets of the key window.
+ (UIEdgeInsets)currentWindowSafeArea;

// Returns the height of the key window in its current interface orientation, or
// 0 if unavailable.
+ (CGFloat)currentWindowHeight;

// Returns the width of the key window in its current interface orientation, or
// 0 if unavailable.
+ (CGFloat)currentWindowWidth;

// Returns the visible width of the active web view (`webView.frame` inset by
// `scrollView.contentInset`), or 0 if unavailable.
+ (CGFloat)currentWebViewVisibleWidth;

// Returns whether the active web view is scrolled to the bottom.
+ (BOOL)isScrolledToBottom;

// Simulates a status bar tap by querying `-scrollViewShouldScrollToTop:` on the
// active web view's scroll view delegate and returns whether the scroll view
// should scroll to the top.
+ (BOOL)shouldScrollToTopOnStatusBarTap;

// Returns the y-origin of the secondary toolbar in window coordinates, or 0 if
// unavailable.
+ (CGFloat)secondaryToolbarTopInWindow;

// Returns whether the active web view's `contentSize.height` exceeds its scroll
// view's frame height (i.e. WebKit has committed a vertically scrollable layout
// for the document).
+ (BOOL)isWebViewVerticallyScrollable;

// Returns the current vertical `contentOffset.y` of the active web view's
// scroll view, or `NAN` if unavailable.
+ (CGFloat)webViewContentOffsetY;

// Returns an action that engages UIKit's native vertical scroll indicator and
// scrubs it downward when `down` is YES (toward 75% of the track) or upward
// when `down` is NO (toward 25% of the track).
+ (id<GREYAction>)scrubVerticalScrollbarDown:(BOOL)down;

// Returns an action that drags in `direction` for `amount` points and holds
// stationary before release to eliminate `UIScrollView` deceleration momentum.
+ (id<GREYAction>)dragWithoutDecelerationInDirection:(GREYDirection)direction
                                              amount:(CGFloat)amount;

@end

#endif  // IOS_CHROME_BROWSER_FULLSCREEN_UI_BUNDLED_TEST_FULLSCREEN_APP_INTERFACE_H_
