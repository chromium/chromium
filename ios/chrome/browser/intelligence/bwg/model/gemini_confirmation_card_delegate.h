// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_CONFIRMATION_CARD_DELEGATE_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_CONFIRMATION_CARD_DELEGATE_H_

#import <Foundation/Foundation.h>

@class GeminiConfirmationCardViewProvider;

// Receives confirmation card lifecycle events and decides whether a task may
// start.
@protocol GeminiConfirmationCardDelegate <NSObject>

// Called when a startable task plan is shown in `conversationID`. If the user
// has not consented, they are asked before their next message in that
// conversation is sent.
- (void)geminiConfirmationCardViewProvider:
            (GeminiConfirmationCardViewProvider*)provider
          didShowTaskPlanForConversationID:(NSString*)conversationID;

// Called when the user taps the card's start-task button in `conversationID`.
// `sensitiveSites` holds the normalized host suffixes displayed under the
// card's warning, or is empty if no warning was shown.
//
// Requests Actor consent if not yet granted, presenting the FRE and calling
// `completion` with whether the task may start (so the caller sends the card's
// message). Any non-accepted completion cancels the plan, except when no FRE
// handler is available or the request is abandoned (new chat, retry, error,
// disconnect, or newer request). `completion` must be non-nil, may run
// synchronously, and is dropped if the delegate is deallocated first.
- (void)geminiConfirmationCardViewProvider:
            (GeminiConfirmationCardViewProvider*)provider
            didTapApproveForConversationID:(NSString*)conversationID
                            sensitiveSites:(NSArray<NSString*>*)sensitiveSites
                                completion:(void (^)(BOOL approved))completion;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_CONFIRMATION_CARD_DELEGATE_H_
