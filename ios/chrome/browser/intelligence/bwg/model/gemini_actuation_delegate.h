// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_ACTUATION_DELEGATE_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_ACTUATION_DELEGATE_H_

#import <Foundation/Foundation.h>

@class GeminiActuationRequest;
@class GeminiActuationResponse;
@class GeminiCreateTaskRequest;
@class GeminiCreateTaskResponse;

// Protocol for the Gemini actor delegate. This protocol is implemented by a
// Gemini actuation handler passed downstream to enable it to communicate with
// the upstream ActorService.
@protocol GeminiActuationDelegate <NSObject>

// TODO(crbug.com/501043031): Remove @optional when API stabilizes.
@optional

// Creates a new task for `request.conversationID` and invokes
// `completionBlock`, if non-nil, with whether it succeeded. Fails if
// `request.conversationID` is nil, or if another task holds the prompted tab.
// A prior task for the same conversation is stopped first; a newer request for
// the same conversation cancels an earlier pending one.
- (void)dispatchCreateTaskRequest:(GeminiCreateTaskRequest*)request
                  completionBlock:(void (^)(GeminiCreateTaskResponse* response))
                                      completionBlock;

// Dispatches an actuation request, routing by `request.conversationID`.
//
// High-Level Flow:
// - Downstream callers dispatch a `GeminiActuationRequest` (such as executing
//   actions or yielding for user intervention).
// - A pending request is answered with `kTaskWentAway` when its task stops
//   (such as on external stop, user cancellation, or disconnect), unblocking
//   the model.
// - Responds with a `GeminiActuationResponse` containing execution results,
//   user feedback, or appropriate error status codes.
- (void)dispatchActuationRequest:(GeminiActuationRequest*)request
                 completionBlock:(void (^)(GeminiActuationResponse* response))
                                     completionBlock;
@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_ACTUATION_DELEGATE_H_
