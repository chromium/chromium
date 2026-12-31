// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_TASK_APPROVAL_HANDLER_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_TASK_APPROVAL_HANDLER_H_

#import <Foundation/Foundation.h>

#import <optional>
#import <vector>

#import "ios/chrome/browser/intelligence/actor/public/host_suffix.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_chat_message_handler.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_confirmation_card_delegate.h"
#import "ios/web/public/web_state_id.h"

@protocol GeminiCommands;
@class GeminiTaskApprovalHandler;
class PrefService;
class WebStateList;

namespace actor {
enum class ActorTaskStoppedReason;
}  // namespace actor

// What the user approved, for a task to start from.
struct GeminiTaskApproval {
  // Identifier of the WebState the user approved the task from, by sending a
  // message or tapping a card. Invalid if they have not in the current chat.
  web::WebStateID web_state_id;
  // Sensitive sites the user approved by starting the task from its card. Empty
  // if they sent a message instead.
  std::vector<actor::HostSuffix> sensitive_sites;
};

// Receives requests to stop tasks because of what happened in the conversation.
@protocol GeminiTaskApprovalHandlerDelegate <NSObject>

// Called when the task of `conversationID` must stop for `reason`, or every
// task if `conversationID` is nil or empty.
- (void)geminiTaskApprovalHandler:(GeminiTaskApprovalHandler*)handler
    didRequestStopForConversationID:(NSString*)conversationID
                             reason:(actor::ActorTaskStoppedReason)reason;

@end

// Follows the conversation until Gemini requests a task: prompts for Actor
// consent when not yet consented, and remembers what the user approved and from
// which tab.
//
// Prompts when the user starts a task from its card, or before their next
// message in a conversation with a shown plan. Any non-accepted completion
// cancels the plan (unless abandoned or no FRE handler is available), and the
// user is asked again for the next plan.
@interface GeminiTaskApprovalHandler
    : NSObject <GeminiChatMessageHandler, GeminiConfirmationCardDelegate>

// Handler for Gemini commands (e.g. presenting the Gemini Actor FRE).
@property(nonatomic, weak) id<GeminiCommands> geminiHandler;

// Delegate stopping tasks when the conversation calls for it.
@property(nonatomic, weak) id<GeminiTaskApprovalHandlerDelegate> delegate;

// Initializes the handler with `prefService` and `webStateList`. Crashes if
// `prefService` is null.
- (instancetype)initWithPrefService:(PrefService*)prefService
                       webStateList:(WebStateList*)webStateList
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

// Returns what the user approved for the task requested in `conversationID`, or
// `std::nullopt` if they have not consented to Gemini acting on their behalf,
// which is reported without crashing while connected. Approved sensitive sites
// are only returned once, even without consent.
- (std::optional<GeminiTaskApproval>)takeApprovalForConversationID:
    (NSString*)conversationID;

// Dismisses the Gemini Actor FRE and forgets what the user approved.
- (void)disconnect;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_TASK_APPROVAL_HANDLER_H_
