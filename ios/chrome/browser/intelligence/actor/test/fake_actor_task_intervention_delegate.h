// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_TEST_FAKE_ACTOR_TASK_INTERVENTION_DELEGATE_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_TEST_FAKE_ACTOR_TASK_INTERVENTION_DELEGATE_H_

#import <Foundation/Foundation.h>

#import "base/ios/block_types.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_intervention_delegate.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"

@class ActorFormSuggestion;

// A fake implementation of `ActorTaskInterventionDelegate` for unit and UI
// tests. Supports automatic responses or recording requests for manual
// resolution in tests.
@interface FakeActorTaskInterventionDelegate
    : NSObject <ActorTaskInterventionDelegate>

// When set to YES, automatically confirms navigation confirmation requests
// immediately. Defaults to NO.
@property(nonatomic, assign) BOOL autoConfirmInterventions;

// When non-nil, automatically invokes the callback with this answer immediately
// upon receiving a confirmation request. Defaults to nil.
@property(nonatomic, copy) NSString* autoConfirmationAnswer;

// When non-nil, automatically invokes the callback with this answer immediately
// upon receiving a clarification request. Defaults to nil.
@property(nonatomic, copy) NSString* autoClarificationAnswer;

// When set to YES, automatically starts and completes takeover immediately upon
// receiving a takeover request. Defaults to NO.
@property(nonatomic, assign) BOOL autoCompleteTakeover;

// When set to YES, automatically invokes the callback with the first
// suggestion and `shouldStorePermission = NO`. Defaults to NO.
@property(nonatomic, assign) BOOL autoSelectFirstSuggestion;

// A callback invoked synchronously when the actor task requests user
// intervention.
@property(nonatomic, copy) ProceduralBlock onUserInterventionRequested;

// A callback invoked synchronously right after the user intervention callback
// is executed.
@property(nonatomic, copy) ProceduralBlock onUserInterventionCompleted;

// A callback invoked synchronously right after the clarification callback is
// executed.
@property(nonatomic, copy) ProceduralBlock onClarificationCompleted;

// A callback invoked synchronously right after the takeover start callback is
// executed.
@property(nonatomic, copy) ProceduralBlock onUserTakeoverStarted;

// A callback invoked synchronously right after the takeover callback is
// executed.
@property(nonatomic, copy) ProceduralBlock onUserTakeoverCompleted;

// Whether `requestConfirmationWithMessage:...` was called.
@property(nonatomic, readonly) BOOL requestConfirmationCalled;

// The message and optional suggested response received in the last
// `actorTask:requestConfirmationWithMessage:suggestedResponse:callback:` call,
// or nil if unset or never called.
@property(nonatomic, copy, readonly) NSString* confirmationMessage;
@property(nonatomic, copy, readonly) NSString* confirmationSuggestedResponse;

// Whether an unhandled user intervention callback is currently pending.
@property(nonatomic, readonly) BOOL hasPendingUserIntervention;

// Whether `selectFromSuggestions:...` was called.
@property(nonatomic, readonly) BOOL selectFromSuggestionsCalled;

// The suggestions array received in the last `selectFromSuggestions:...` call.
@property(nonatomic, readonly)
    NSArray<ActorFormSuggestion*>* promptedSuggestions;

// Whether an unhandled suggestion selection callback is currently pending.
@property(nonatomic, readonly) BOOL hasPendingSuggestionSelection;

// Whether `actorTaskDidCancelSuggestionSelection:` was called.
@property(nonatomic, readonly) BOOL cancelSuggestionSelectionCalled;

// Whether `requestNavigationConfirmationForDomain:...` was called.
@property(nonatomic, readonly) BOOL requestNavigationConfirmationCalled;

// The domain received in the last `requestNavigationConfirmationForDomain:...`
// call.
@property(nonatomic, readonly) NSString* promptedNavigationDomain;

// Whether an unhandled navigation confirmation callback is currently pending.
@property(nonatomic, readonly) BOOL hasPendingNavigationConfirmation;

// The message received in the last
// `actorTask:requestClarificationWithMessage:callback:` call, or nil if never
// called.
@property(nonatomic, readonly) NSString* clarificationMessage;

// Whether an unhandled clarification callback is currently pending.
@property(nonatomic, readonly) BOOL hasPendingClarification;

// Whether `actorTask:requestUserTakeoverWithPrompt:completionCallback:` was
// called.
@property(nonatomic, readonly) BOOL requestUserTakeoverCalled;

// The prompt message received in the last
// `actorTask:requestUserTakeoverWithPrompt:completionCallback:` call, or nil if
// it was never called or was called without a prompt.
@property(nonatomic, copy, readonly) NSString* userTakeoverMessage;

// Whether an unhandled user takeover start callback is currently pending.
@property(nonatomic, readonly) BOOL hasPendingUserTakeoverStart;

// Whether an unhandled user takeover callback is currently pending.
@property(nonatomic, readonly) BOOL hasPendingUserTakeover;

// Resets `requestConfirmationCalled` to NO.
- (void)resetRequestConfirmationCalled;

// Invokes the stored confirmation callback with `answer` and clears it.
- (void)runConfirmationCompletionWithAnswer:(NSString*)answer;

// Invokes the stored user intervention callback with `error` and clears it.
- (void)failUserInterventionWithError:(actor::InterventionDelegateError)error;

// Invokes the stored clarification callback with `answer` and clears it.
- (void)runClarificationCompletionWithAnswer:(NSString*)answer;

// Invokes the stored clarification callback with `error` and clears it.
- (void)failClarificationWithError:(actor::InterventionDelegateError)error;

// Invokes the stored suggestion callback with `selectedSuggestion` and
// `shouldStorePermission`. Clears the stored callback.
- (void)runCompletionWithSuggestion:(ActorFormSuggestion*)selectedSuggestion
              shouldStorePermission:(BOOL)shouldStorePermission;
// Convenience overload with `shouldStorePermission = NO`.
- (void)runCompletionWithSuggestion:(ActorFormSuggestion*)selectedSuggestion;

// Invokes the stored suggestion callback with `error` and clears it.
- (void)failSuggestionSelectionWithError:
    (actor::InterventionDelegateError)error;

// Invokes the stored navigation confirmation callback with `confirmed` and
// clears it.
- (void)runNavigationConfirmationCompletion:(BOOL)confirmed;

// Invokes the stored navigation confirmation callback with `error` and clears
// it.
- (void)failNavigationConfirmationWithError:
    (actor::InterventionDelegateError)error;

// Invokes the stored takeover start callback and clears it.
- (void)runUserTakeoverStarted;

// Invokes the stored takeover callback and clears it.
- (void)runUserTakeoverCompletion;

// Invokes the stored takeover callback with `error` and clears it.
- (void)failUserTakeoverWithError:(actor::InterventionDelegateError)error;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_TEST_FAKE_ACTOR_TASK_INTERVENTION_DELEGATE_H_
