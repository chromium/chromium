// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_CHAT_MESSAGE_HANDLER_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_CHAT_MESSAGE_HANDLER_H_

#import <Foundation/Foundation.h>

@class GeminiChatMessageRequest;
@class GeminiChatMessageResponse;

namespace gemini {
enum class InputType;
}  // namespace gemini

// Handles chat messages submitted by the user before they are sent to Gemini,
// e.g. to route them to an ongoing task as the answer to a clarification
// request.
@protocol GeminiChatMessageHandler <NSObject>

// Decides whether `request` is consumed. Calls `completion` exactly once, on
// the main thread, and currently synchronously as the Gemini SDK does not yet
// support asynchronous interception.
- (void)handleChatMessageRequest:(GeminiChatMessageRequest*)request
                      completion:(void (^)(GeminiChatMessageResponse* response))
                                     completion;

// Called when a chat message is sent to Gemini with `inputType`.
- (void)didSendChatMessageWithInputType:(gemini::InputType)inputType;

// TODO(crbug.com/598570874): Split the non-chat-message methods below into a
// separate protocol or rename `GeminiChatMessageHandler`.

// Called when the user starts a new chat. Implementers must drop any state
// tied to the previous conversation, so that it cannot carry over into the new
// one.
- (void)didStartNewChat;

// Called when the current turn ends or the session/conversation changes (e.g.
// response completed, response cancelled, new session created, or conversation
// loaded). Implementers must drop any pending per-turn state without stopping
// active tasks.
- (void)didInvalidatePendingTurn;

// Called when the user asks for another response to their last message, which
// replaces the previous one. Implementers must drop any pending per-turn state,
// as well as any task plan shown in the replaced response. The message is then
// sent again without `handleChatMessageRequest:completion:`, but with
// `didSendChatMessageWithInputType:`.
- (void)didRetryLastRequest;

// Called when the Gemini SDK terminates a turn with an error. `conversationID`
// may be nil or empty (e.g. first-turn failures or client response timeouts).
- (void)didReceiveErrorForConversationID:(NSString*)conversationID;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_CHAT_MESSAGE_HANDLER_H_
