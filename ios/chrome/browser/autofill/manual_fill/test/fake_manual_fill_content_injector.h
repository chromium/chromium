// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTOFILL_MANUAL_FILL_TEST_FAKE_MANUAL_FILL_CONTENT_INJECTOR_H_
#define IOS_CHROME_BROWSER_AUTOFILL_MANUAL_FILL_TEST_FAKE_MANUAL_FILL_CONTENT_INJECTOR_H_

#import <Foundation/Foundation.h>

#import <string>

#import "ios/chrome/browser/autofill/manual_fill/public/manual_fill_content_injector.h"
#import "url/origin.h"

@class ManualFillCredential;

// Fake `ManualFillContentInjector` for unit tests.
@interface FakeManualFillContentInjector : NSObject <ManualFillContentInjector>

// Security origin returned by `-activeWebFrameOrigin`.
@property(nonatomic, assign) url::Origin activeOrigin;

// Frame ID returned by `-activeWebFrameID`.
@property(nonatomic, assign) std::string activeFrameID;

// Return value for `-canUserInjectInPasswordField:requiresHTTPS:`. Defaults to
// YES.
@property(nonatomic, assign) BOOL canInjectResult;

// Return value for `-isActiveFormAPasswordForm`. Defaults to YES.
@property(nonatomic, assign) BOOL activeFormIsPasswordForm;

// Number of calls to `-canUserInjectInPasswordField:requiresHTTPS:`.
@property(nonatomic, assign) int canInjectCheckCount;

// Last `passwordField` argument passed to `-canUserInjectInPasswordField:`.
@property(nonatomic, assign) BOOL lastCanInjectPasswordField;

// Last `requiresHTTPS` argument passed to `-canUserInjectInPasswordField:`.
@property(nonatomic, assign) BOOL lastCanInjectRequiresHTTPS;

// Number of calls to `-userDidPickContent:...`.
@property(nonatomic, assign) int didPickContentCount;

// Last `content` passed to `-userDidPickContent:...`.
@property(nonatomic, copy) NSString* lastPickedContent;

// Last `passwordField` passed to `-userDidPickContent:...`.
@property(nonatomic, assign) BOOL lastPickedPasswordField;

// Last `requiresHTTPS` passed to `-userDidPickContent:...`.
@property(nonatomic, assign) BOOL lastPickedRequiresHTTPS;

// Last `jumpToNextField` passed to `-userDidPickContent:...`.
@property(nonatomic, assign) BOOL lastPickedJumpToNextField;

// Last `requiresSameFrame` passed to `-userDidPickContent:...`.
@property(nonatomic, assign) BOOL lastPickedRequiresSameFrame;

// Number of calls to
// `-autofillFormWithCredential:shouldReauth:requiresSameFrame:`.
@property(nonatomic, assign) int autofillFormCount;

// Last `shouldReauth` passed to
// `-autofillFormWithCredential:shouldReauth:requiresSameFrame:`.
@property(nonatomic, assign) BOOL lastShouldReauth;

// Last `requiresSameFrame` passed to
// `-autofillFormWithCredential:shouldReauth:requiresSameFrame:`.
@property(nonatomic, assign) BOOL lastAutofillRequiresSameFrame;

// Last `credential` passed to
// `-autofillFormWithCredential:shouldReauth:requiresSameFrame:`.
@property(nonatomic, strong) ManualFillCredential* lastAutofillCredential;

@end

#endif  // IOS_CHROME_BROWSER_AUTOFILL_MANUAL_FILL_TEST_FAKE_MANUAL_FILL_CONTENT_INJECTOR_H_
