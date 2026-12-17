// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_CONFIRMATION_CARD_DELEGATE_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_CONFIRMATION_CARD_DELEGATE_H_

#import <Foundation/Foundation.h>

// Receives confirmation card lifecycle events.
@protocol GeminiConfirmationCardDelegate <NSObject>

// Called when the user explicitly taps the Start Task button on a confirmation
// card for `conversationID`. `sensitiveSites` holds the normalized host
// suffixes displayed under the card's warning, or is empty if no warning was
// shown.
- (void)didConfirmTaskCardForConversationID:(NSString*)conversationID
                             sensitiveSites:(NSArray<NSString*>*)sensitiveSites;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_CONFIRMATION_CARD_DELEGATE_H_
