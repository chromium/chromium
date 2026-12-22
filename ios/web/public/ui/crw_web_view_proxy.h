// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_WEB_PUBLIC_UI_CRW_WEB_VIEW_PROXY_H_
#define IOS_WEB_PUBLIC_UI_CRW_WEB_VIEW_PROXY_H_

#import <UIKit/UIKit.h>

@class CRWWebViewScrollViewProxy;

// Provides an interface for embedders to access the WebState's web view in a
// limited and controlled manner.
@protocol CRWWebViewProxy <NSObject>

// The web view's bounding rectangle (relative to its parent).
@property(readonly, assign) CGRect bounds;

// The web view's frame rectangle.
@property(readonly, assign) CGRect frame;

// Whether to ignore the value of `obscuredInsets`. If set to `YES` then
// setting the `obscuredInsets` property will not have any effect.
@property(nonatomic, assign) BOOL ignoreObscuredInsets;

// Web view's obscured insets. Setting this property also updates
// `UIScrollView.contentInset` and `contentOffset` (on iOS 26+) or resizes the
// web view's frame (on earlier iOS versions) in addition to updating the
// underlying web view's `obscuredContentInsets`. The value persists across
// content view changes: it is also applied to content views set later, e.g.
// when the web view is created after this is set. If `ignoreObscuredInsets` is
// set to `YES` then setting this property will not have any effect.
@property(nonatomic, assign) UIEdgeInsets obscuredInsets;

// The insets that specify the portion of the web view that is obscured by UI
// elements. Unlike `obscuredInsets`, this property is forwarded directly to the
// underlying web view's `obscuredContentInsets` without modifying
// `UIScrollView.contentInset`, `contentOffset`, or the web view's frame.
@property(nonatomic) UIEdgeInsets obscuredContentInsets API_AVAILABLE(ios(26));

// Requests that the web view content fill the full bounds of its container,
// extending into the safe area instead of being inset by `safeAreaInsets`.
// Defaults to `NO`.
@property(nonatomic, assign) BOOL extendsContentIntoSafeArea;

// Sets the web view's min and max viewport insets. The values persist across
// content view changes: they are also applied to content views set later,
// e.g. when the web view is created after this is called.
- (void)setMinimumViewportInset:(UIEdgeInsets)minInset
           maximumViewportInset:(UIEdgeInsets)maxInset;

// Adds an offset to the scrollable content's frame.
@property(nonatomic, assign) CGPoint contentOffset;

// Adds an inset to the content view. Implementations of this protocol can
// implement this method using UIScrollView.contentInset (where applicable) or
// via resizing a subview's frame. Changing this property may impact performance
// if implementation resizes its subview. Can be used as a workaround for
// WKWebView bug, where UIScrollView.content inset does not work
// (rdar://23584409). TODO(crbug.com/41228596) remove this property once radar
// is fixed.
@property(nonatomic, assign) UIEdgeInsets contentInset;

// Gives the embedder access to the web view's UIScrollView in a limited and
// controlled manner.
@property(nonatomic, readonly) CRWWebViewScrollViewProxy* scrollViewProxy;

// A Boolean value indicating whether horizontal swipe gestures will trigger
// back-forward list navigations.
@property(nonatomic) BOOL allowsBackForwardNavigationGestures;

// Whether or not long pressing a link in the web view renders a link preview.
@property(nonatomic) BOOL allowsLinkPreview;

// Returns the webview's gesture recognizers.
@property(nonatomic, readonly) NSArray* gestureRecognizers;

// A Boolean value indicating whether or not the web page is in fullscreen mode.
@property(nonatomic, readonly) BOOL isWebPageInFullscreenMode;

// Whether or not the content view should use the content inset when setting
// `contentInset`. Implementations may or may not respect the setting of this
// property. The value set persists across content view changes: it is also
// applied to content views set later, e.g. when the web view is created after
// this is set. Reading it returns the current content view's value (`NO` if
// there is no web view).
@property(nonatomic, assign) BOOL shouldUseViewContentInset;

// YES if the keyboard is currently visible for use in the web view.
@property(nonatomic, readonly, getter=isKeyboardVisible) BOOL keyboardVisible;

// Whether input views (the software keyboard, input accessory views, and
// tablet shortcut bar) should be suppressed. Defaults to `NO`.
@property(nonatomic, assign) BOOL shouldSuppressInputViews;

// Register the given insets for the given caller.
- (void)registerInsets:(UIEdgeInsets)insets forCaller:(id)caller;

// Unregister the registered insets for the given caller.
- (void)unregisterInsetsForCaller:(id)caller;

// Wrapper around the addSubview method of the webview.
- (void)addSubview:(UIView*)view;

// Wrapper around the becomeFirstResponder method of the webview.
- (BOOL)becomeFirstResponder;

// Sets the zoom size (as a percentage, e.g. 150 for 150%) on the web
// view if supported. Returns whether the zoom was set. This could be false if
// setting zoom state is not supported by the current
// `web::provider::SetZoomForWebView()`.
- (BOOL)setZoomSize:(int)size;

@end

#endif  // IOS_WEB_PUBLIC_UI_CRW_WEB_VIEW_PROXY_H_
