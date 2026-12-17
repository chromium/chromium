// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTOFILL_MANUAL_FILL_PUBLIC_MANUAL_FILL_CONTENT_INJECTOR_H_
#define IOS_CHROME_BROWSER_AUTOFILL_MANUAL_FILL_PUBLIC_MANUAL_FILL_CONTENT_INJECTOR_H_

#import <Foundation/Foundation.h>

#import <string>

#import "url/origin.h"
@class FormSuggestion;
@class ManualFillCredential;

// Protocol to send Manual Fill user selections to be filled in the active web
// state.
@protocol ManualFillContentInjector <NSObject>

// Must be called before `userDidPickContent` to validate if a value type can be
// injected, if either flag is true. If not, an alert is given to the user and
// NO is returned.
// @param passwordField YES if the user selected content that requires a
// password field to be injected.
// @param requiresHTTPS YES if the user selected a field, that requires an HTTPS
// context to be injected.
- (BOOL)canUserInjectInPasswordField:(BOOL)passwordField
                       requiresHTTPS:(BOOL)requiresHTTPS;

// Called after the user selects an element to be used as the input for the
// current form field.
//
// @param content The selected string.
// @param passwordField YES if the user selected content that requires a
// password field to be injected.
// @param requiresHTTPS YES if the user selected a field that requires an HTTPS
// context to be injected.
// @param jumpToNextField YES if focus should move to the next form field after
// filling.
// @param requiresSameFrame YES to skip the fill if focus moved to another
// frame since manual fill opened.
- (void)userDidPickContent:(NSString*)content
             passwordField:(BOOL)passwordField
             requiresHTTPS:(BOOL)requiresHTTPS
           jumpToNextField:(BOOL)jumpToNextField
         requiresSameFrame:(BOOL)requiresSameFrame;

// Called when the user wants to entirely fill the current password form with a
// credential. No-op if the current form is not a password form.
//
// @param credential The credential to fill out the form with.
// @param shouldReauth Whether the user should be asked to re-authenticate
// before filling the form.
// @param requiresSameFrame YES to skip the fill if focus moved to another
// frame since manual fill opened.
- (void)autofillFormWithCredential:(ManualFillCredential*)credential
                      shouldReauth:(BOOL)shouldReauth
                 requiresSameFrame:(BOOL)requiresSameFrame;

// Called when the user wants to entirely fill the current form with an
// autofill suggestion. Should only be used for address and payment method
// suggestions. To fill a password suggestion, `autofillFormWithCredential` must
// be used.
//
// @param formSuggestion The suggestion to fill out the form with.
// @param index The position of the suggestion among the available suggestions.
- (void)autofillFormWithSuggestion:(FormSuggestion*)formSuggestion
                           atIndex:(NSInteger)index;

// Indicates whether the current form is password-related.
- (BOOL)isActiveFormAPasswordForm;

// Returns the security origin of the currently focused web frame, or an opaque
// origin when no frame is focused.
- (url::Origin)activeWebFrameOrigin;

// Returns the frame ID of the currently focused web frame, or an empty string
// when no frame is focused.
- (std::string)activeWebFrameID;

@end

#endif  // IOS_CHROME_BROWSER_AUTOFILL_MANUAL_FILL_PUBLIC_MANUAL_FILL_CONTENT_INJECTOR_H_
