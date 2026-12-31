// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_CONFIRMATION_CARD_DELEGATE_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_CONFIRMATION_CARD_DELEGATE_H_

#import <Foundation/Foundation.h>

@class GeminiConfirmationCardViewProvider;

// Receives confirmation card lifecycle events and requests Actor consent when
// needed.
@protocol GeminiConfirmationCardDelegate <NSObject>

// Called when a startable task plan is shown in `conversationID`. If the user
// has not consented, they are asked before their next message in that
// conversation is sent.
- (void)geminiConfirmationCardViewProvider:
            (GeminiConfirmationCardViewProvider*)provider
          didShowTaskPlanForConversationID:(NSString*)conversationID;

// TODO(crbug.com/565826307): Merge with `didConfirmTaskCardForConversationID:`
// into one approval method in a follow-up CL.
// Requests Actor consent if not yet granted, presenting the FRE and calling
// `completion` with the result. Any non-accepted completion cancels the plan,
// except when no FRE handler is available or the request is abandoned (new
// chat, error, disconnect, or newer request). `completion` must be non-nil, may
// run synchronously, and is dropped if the delegate is deallocated first.
- (void)geminiConfirmationCardViewProvider:
            (GeminiConfirmationCardViewProvider*)provider
      didRequestActorConsentWithCompletion:(void (^)(BOOL granted))completion;

// TODO(crbug.com/565826307): Merge with `didRequestActorConsentWithCompletion:`
// in a follow-up CL.
// Called when the user explicitly taps the Start Task button on a confirmation
// card for `conversationID` and has consented. `sensitiveSites` holds the
// normalized host suffixes displayed under the card's warning, or is empty if
// no warning was shown.
- (void)didConfirmTaskCardForConversationID:(NSString*)conversationID
                             sensitiveSites:(NSArray<NSString*>*)sensitiveSites;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_CONFIRMATION_CARD_DELEGATE_H_
