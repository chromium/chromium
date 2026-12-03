// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_ACTUATION_DELEGATE_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_ACTUATION_DELEGATE_H_

#import <Foundation/Foundation.h>

#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"

@protocol ActorTaskUpdatesObserver;
@protocol ActorTaskInterventionDelegate;
@class GeminiActuationRequest;
@class GeminiActuationResponse;
@class GeminiCreateTaskRequest;
@class GeminiCreateTaskResponse;

// Callback invoked with the origin critic decision (`allowed` = YES if the
// navigation is permitted).
typedef void (^GeminiNavigationConfirmationDecisionBlock)(BOOL allowed);

// Block invoked to confirm whether an uncached cross-origin navigation to
// `navigationOrigin` is aligned with the task of `conversationID` and invoke
// `completion` with the decision.
typedef void (^GeminiNavigationConfirmationBlock)(
    NSString* conversationID,
    NSString* navigationOrigin,
    GeminiNavigationConfirmationDecisionBlock completion);

// Protocol for the Gemini actor delegate. This protocol is implemented by a
// Gemini actuation handler passed downstream to enable it to communicate with
// the upstream ActorService.
@protocol GeminiActuationDelegate <NSObject>

// TODO(crbug.com/501043031): Remove @optional when API stabilizes.
@optional

// Creates a new task for `request.conversationID` and invokes
// `completionBlock`, if non-nil, with whether it succeeded. Fails if
// `request.conversationID` is nil. A prior task for the same conversation is
// stopped first, and the new task is created once it is torn down.
// `completionBlock` may run synchronously.
// TODO(crbug.com/593071081): Always invoke `completionBlock` asynchronously.
- (void)dispatchCreateTaskRequest:(GeminiCreateTaskRequest*)request
                  completionBlock:(void (^)(GeminiCreateTaskResponse* response))
                                      completionBlock;

// Deprecated: Use `-dispatchCreateTaskRequest:completionBlock:` instead.
// TODO(crbug.com/567036810): Remove.
// Creates a new task with the given title.
- (actor::ActorTaskId)createTaskWithTitle:(NSString*)title;

// Dispatches an actuation request, routing by `request.conversationID`.
//
// High-Level Flow:
// - Downstream callers dispatch a `GeminiActuationRequest` (such as executing
//   actions or yielding for user intervention).
// - For long-lived or asynchronous operations, the `completionBlock` is held in
//   memory per-task so that lifecycle events (such as external task stops, user
//   cancellation, or session disconnect) can immediately respond to and unblock
//   the model.
// - Responds with a `GeminiActuationResponse` containing execution results,
//   user feedback, or appropriate error status codes.
- (void)dispatchActuationRequest:(GeminiActuationRequest*)request
                 completionBlock:(void (^)(GeminiActuationResponse* response))
                                     completionBlock;

// Deprecated: Use `-dispatchActuationRequest:completionBlock:` instead.
// TODO(crbug.com/567036810): Remove.
// Dispatches an actuation request for `taskID`.
- (void)dispatchActuationRequest:(GeminiActuationRequest*)request
                       forTaskID:(actor::ActorTaskId)taskID
                 completionBlock:(void (^)(GeminiActuationResponse* response))
                                     completionBlock;

// Asynchronously register an updates observer (1-to-N).
- (void)addTaskUpdatesObserver:(id<ActorTaskUpdatesObserver>)observer
                     forTaskID:(actor::ActorTaskId)taskID;

// Asynchronously register an intervention delegate (1-to-1).
- (void)setTaskInterventionDelegate:(id<ActorTaskInterventionDelegate>)delegate
                          forTaskID:(actor::ActorTaskId)taskID;

// Registers `handler` to confirm the uncached cross-origin navigations of every
// task created for a conversation, including tasks created later. Passing nil
// clears it. Such navigations are blocked while no handler is registered.
- (void)setNavigationConfirmationHandler:
    (GeminiNavigationConfirmationBlock)handler;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_ACTUATION_DELEGATE_H_
