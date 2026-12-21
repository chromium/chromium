// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_TOOLS_TEST_ACTOR_APP_INTERFACE_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_TOOLS_TEST_ACTOR_APP_INTERFACE_H_

#import <Foundation/Foundation.h>

namespace actor {
enum class ActorControlState;
}  // namespace actor

// Error domain for ActorAppInterface.
extern NSString* const kActorAppInterfaceErrorDomain;

// Error codes for ActorAppInterface.
typedef NS_ENUM(NSInteger, ActorAppInterfaceErrorCode) {
  ActorToolExecutionResultNoProfile = 1,
  ActorToolExecutionResultNoService = 2,
  ActorToolExecutionResultInvalidProto = 3,
  ActorToolExecutionResultNoActuationResults = 4,
  ActorToolExecutionResultNoWebState = 5,
  ActorToolExecutionResultNoMainFrame = 6,
  ActorTabObservationFailed = 7,
};

// Called with the decoded screenshot bytes of a tab observation, or with nil
// and an `error` describing the failure.
typedef void (^TabScreenshotCompletion)(NSData* screenshot, NSError* error);

// App interface to interact with the ActorService from integration tests.
@interface ActorAppInterface : NSObject

// Stops any tasks previously created via `ActorAppInterface`, then executes an
// Action defined by the serialized `actionProto` on a new task. The
// `completion` block runs when the action finishes or fails, and the task stays
// active until the next call or `+stopAllTasks`.
+ (void)executeActionWithProto:(NSData*)actionProto
                    completion:(void (^)(NSError* error))completion;

// Stops any tasks previously created via `ActorAppInterface`, then executes a
// list of Actions defined by the serialized `actionsProto` on a new task. The
// `completion` block runs when all actions finish or any action fails, and the
// task stays active until the next call or `+stopAllTasks`.
+ (void)executeActionsWithProto:(NSData*)actionsProto
                     completion:(void (^)(NSError* error))completion;

// Fetches the latest Annotated Page Content (APC) and a tab screenshot via the
// PageContextWrapper, then calls `completion` with the serialized
// optimization_guide::proto::PageContext, or nil on failure.
+ (void)fetchLatestAPCWithCompletion:(void (^)(NSData* apcData))completion;

// Observes the current tab like an actor task does and calls `completion` with
// the decoded screenshot bytes of the observation, or nil and an error. Only
// one observation may be in flight at a time; `+stopAllTasks` cancels an
// in-flight observation without invoking `completion`.
+ (void)observeCurrentTabScreenshotWithCompletion:
    (TabScreenshotCompletion)completion;

// Waits for page stability in the current main frame and invokes `completion`.
+ (void)waitForPageStabilityWithCompletion:(void (^)(NSError* error))completion;

// Sets `controlState` on the ActorTabHelper of the WebState at `index`.
+ (void)setControlState:(actor::ActorControlState)controlState
     forWebStateAtIndex:(int)index;

// Simulates in-flight Autofill server predictions for the active `WebState`'s
// `AutofillManager` to hold `FormPredictionsTracker` in a waiting state.
+ (void)simulateInFlightAutofillPredictions;

// Resolves in-flight Autofill server predictions for the active `WebState`'s
// `AutofillManager` to unblock `FormPredictionsTracker`.
+ (void)resolveInFlightAutofillPredictions;

// Enqueues a stop of all tasks created via `ActorAppInterface`. The tasks stop
// on a later turn of the main run loop.
+ (void)stopAllTasks;

// Returns the current window ID.
+ (int32_t)currentWindowID;
@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_TOOLS_TEST_ACTOR_APP_INTERFACE_H_
