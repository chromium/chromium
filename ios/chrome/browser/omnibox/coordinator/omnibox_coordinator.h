// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_OMNIBOX_COORDINATOR_OMNIBOX_COORDINATOR_H_
#define IOS_CHROME_BROWSER_OMNIBOX_COORDINATOR_OMNIBOX_COORDINATOR_H_

#import <memory>

#import "ios/chrome/browser/omnibox/public/omnibox_presentation_context.h"
#import "ios/chrome/browser/shared/coordinator/chrome_coordinator/chrome_coordinator.h"

class OmniboxClientIOS;
@protocol OmniboxPopupPresenterDelegate;
@protocol TextFieldViewContaining;
@protocol OmniboxFocusDelegate;

/// The coordinator for the omnibox.
@interface OmniboxCoordinator : ChromeCoordinator

- (instancetype)
    initWithBaseViewController:(UIViewController*)viewController
                       browser:(Browser*)browser
                 omniboxClient:(std::unique_ptr<OmniboxClientIOS>)client
           presentationContext:(OmniboxPresentationContext)presentationContext
    NS_DESIGNATED_INITIALIZER;

- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser NS_UNAVAILABLE;

/// Positioner for the popup. Has to be configured before calling `start`.
@property(nonatomic, weak) id<OmniboxPopupPresenterDelegate> presenterDelegate;

/// Delegate for responding to focusing events.
@property(nonatomic, weak) id<OmniboxFocusDelegate> focusDelegate;

/// The edit view, which contains a text field.
@property(nonatomic, readonly) UIView<TextFieldViewContaining>* editView;

/// Controls the UI configuration of the omnibox to reflect search-only mode.
/// Actual navigation limitations are managed by the `OmniboxClientIOS`. Has to
/// be configured before calling `start`. Defaults to `NO`.
@property(nonatomic, assign) BOOL searchOnlyUI;

/// The view controller managed by this coordinator. The parent of this
/// coordinator is expected to add it to the responder chain.
- (UIViewController*)managedViewController;

/// Starts this coordinator. When it starts, it expects to have `textField` and
/// `locationBar`.
- (void)start;
/// Stops this coordinator.
- (void)stop;

/// Indicates if the omnibox is the first responder.
- (BOOL)isOmniboxFirstResponder;
/// Inserts text to the omnibox without triggering autocomplete.
/// Use this method to insert target URL or search terms for alternative input
/// methods, such as QR code scanner.
- (void)insertTextToOmnibox:(NSString*)string;
/// Refines the omnibox query with the given text. Equivalent to calling
/// `-refineWithText:becomeFirstResponder:YES`.
- (void)refineWithText:(NSString*)text;
/// Replaces omnibox content with sanitized `text` in both the model and text
/// input. When `becomeFirstResponder` is `YES`, starts autocomplete, makes the
/// text input first responder, and moves the caret to the end. When `NO`,
/// updates the text without starting autocomplete or taking first responder.
- (void)refineWithText:(NSString*)text
    becomeFirstResponder:(BOOL)becomeFirstResponder;
/// Updates the contents and the styling of the omnibox.
- (void)updateOmniboxState;
/// Makes the omnibox first responder.
- (void)focusOmnibox;

/// Resigns `textField` as the first responder.
- (void)endEditing;

/// Accepts the current input.
- (void)acceptInput;

/// Sets the thumbnail image used for image search. Set to`nil` to hide the
/// thumbnail.
- (void)setThumbnailImage:(UIImage*)image;

/// Fades or unfades the clear button in the omnibox.
- (void)setClearButtonFaded:(BOOL)faded;

// Clears the omnibox suggestions and optionally restarts autocomplete.
- (void)clearSuggestionsWithRestartAutocomplete:(BOOL)restartAutocomplete;

/// Toggle visibility of the omnibox debugger view.
- (void)toggleOmniboxDebuggerView;

@end

#endif  // IOS_CHROME_BROWSER_OMNIBOX_COORDINATOR_OMNIBOX_COORDINATOR_H_
