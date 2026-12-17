// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_FIRST_RUN_COORDINATOR_GEMINI_FIRST_RUN_MEDIATOR_DELEGATE_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_FIRST_RUN_COORDINATOR_GEMINI_FIRST_RUN_MEDIATOR_DELEGATE_H_

#import <Foundation/Foundation.h>

@class GeminiFirstRunMediator;

// Delegate for GeminiFirstRunMediator.
@protocol GeminiFirstRunMediatorDelegate <NSObject>

// Dismisses the Gemini First Run UI. `consented` indicates whether the user
// accepted consent on the FRE screen; `completion` is called with the final
// outcome (which may be NO if a follow-up step such as microphone permission is
// denied).
- (void)geminiFirstRunMediator:(GeminiFirstRunMediator*)mediator
    dismissFirstRunUIWithConsent:(BOOL)consented
                      completion:(void (^)(BOOL success))completion;

// Dismisses the Gemini flow when the user taps a consent link.
- (void)dismissGeminiFlowForLinkClick;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_FIRST_RUN_COORDINATOR_GEMINI_FIRST_RUN_MEDIATOR_DELEGATE_H_
