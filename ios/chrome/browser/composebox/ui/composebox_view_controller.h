// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_COMPOSEBOX_UI_COMPOSEBOX_VIEW_CONTROLLER_H_
#define IOS_CHROME_BROWSER_COMPOSEBOX_UI_COMPOSEBOX_VIEW_CONTROLLER_H_

#import <UIKit/UIKit.h>

#import "ios/chrome/browser/composebox/public/composebox_theme.h"
#import "ios/chrome/browser/omnibox/ui/popup/omnibox_popup_presenter.h"

@class ComposeboxInputPlateViewController;
@class ComposeboxViewController;

// Delegate for the container view controller.
@protocol ComposeboxViewControllerDelegate
- (void)composeboxViewControllerDidTapCloseButton:
    (ComposeboxViewController*)viewController;
// Indicates to the delegate to handle a change in horizontal size class.
- (void)composeboxHorizontalSizeClassDidChange;
// Indicates to the delegate that the close tab key command was triggered.
- (void)composeboxViewControllerDidCloseTab:
    (ComposeboxViewController*)viewController;
@end

// View Controller that contains the composebox, presenting it modally.
@interface ComposeboxViewController
    : UIViewController <OmniboxPopupPresenterDelegate,
                        UIAdaptivePresentationControllerDelegate>

// Creates an instance with the theme of the input plate.
- (instancetype)initWithTheme:(ComposeboxTheme*)theme;

// The delegate.
@property(nonatomic, weak) id<ComposeboxViewControllerDelegate> delegate;

// The delegate to proxy OmniboxPopupPresenterDelegate calls to.
@property(nonatomic, weak) id<OmniboxPopupPresenterDelegate>
    proxiedPresenterDelegate;

// The close button.
@property(nonatomic, readonly) UIButton* closeButton;

// The close button that is shown: the one over the system vertical bar column
// while it's active (iPhone Duo folded), `closeButton` otherwise.
@property(nonatomic, readonly) UIButton* visibleCloseButton;

// Container for the omnibox popup.
@property(nonatomic, readonly) UIView* omniboxPopupContainer;

// The optional fallback incognito view.
@property(nonatomic, readonly) UIView* incognitoView;

// Adds the input view controller to this ViewController.
- (void)addInputViewController:
    (ComposeboxInputPlateViewController*)inputViewController;

// Requests the input plate to expand beyond to full width when dismissing.
- (void)expandInputPlateForDismissalToFrame:(CGRect)targetFrame;

// Whether the system anticipates a clipboard suggestion causing the incognito
// view to remain hidden.
- (void)setExpectsClipboardSuggestion:(BOOL)expectsClipboardSuggestion;

// Updates the theme and re-applies layout and appearance constraints.
- (void)updateTheme:(ComposeboxTheme*)theme;

@end

#endif  // IOS_CHROME_BROWSER_COMPOSEBOX_UI_COMPOSEBOX_VIEW_CONTROLLER_H_
