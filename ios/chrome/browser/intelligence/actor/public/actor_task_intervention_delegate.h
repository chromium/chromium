// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_PUBLIC_ACTOR_TASK_INTERVENTION_DELEGATE_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_PUBLIC_ACTOR_TASK_INTERVENTION_DELEGATE_H_

#import <Foundation/Foundation.h>

#import <optional>

#import "base/ios/block_types.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"

@class ActorFormSuggestion;

namespace actor {

// The user's choice in a suggestion selection prompt.
struct SuggestionSelection {
  // The selected suggestion, or `nil` if the user chose manual entry (triggers
  // direct user takeover).
  ActorFormSuggestion* suggestion = nil;
  // Whether the suggestion can be used in future calls to the tool.
  bool should_store_permission = false;
};

// Confirmation prompt shown before entering user takeover.
class TakeoverPrompt {
 public:
  // `message` must be non-empty; `start_callback` must be non-nil.
  TakeoverPrompt(NSString* message, ProceduralBlock start_callback);
  TakeoverPrompt(const TakeoverPrompt&);
  TakeoverPrompt& operator=(const TakeoverPrompt&);
  TakeoverPrompt(TakeoverPrompt&&) noexcept;
  TakeoverPrompt& operator=(TakeoverPrompt&&) noexcept;
  ~TakeoverPrompt();

  // Non-empty prompt message displayed to the user.
  NSString* message() const { return message_; }
  // Non-nil; runs at most once when the user accepts takeover (unlocking
  // controlled tabs, optional if completing directly or failing).
  ProceduralBlock start_callback() const { return start_callback_; }

 private:
  NSString* message_;
  ProceduralBlock start_callback_;
};

}  // namespace actor

// Receives the user's non-empty response to a confirmation prompt.
using ActorConfirmationCallback =
    void (^)(actor::InterventionDelegateResult<NSString*>);

// Receives the user's non-empty answer to a clarification question.
using ActorClarificationCallback =
    void (^)(actor::InterventionDelegateResult<NSString*>);

// Receives the user's choice in a suggestion selection prompt.
using ActorSuggestionSelectionCallback =
    void (^)(actor::InterventionDelegateResult<actor::SuggestionSelection>);

// Receives the user's decision on a navigation confirmation prompt (`true` if
// the user confirmed).
using ActorNavigationConfirmationCallback =
    void (^)(actor::InterventionDelegateResult<bool>);

// Receives the result of a user takeover.
using ActorTakeoverCallback = void (^)(actor::InterventionDelegateResult<void>);

// The ActorTask intervention delegate protocol (1-to-1). Used for blocking
// interventions (likely user facing prompts, but can be programmatic in
// headless Actor mode). A delegate that cannot handle a request runs its
// callback with `kUnsupported`. Except for `selectFromSuggestions:` (cancelled
// via `actorTaskDidCancelSuggestionSelection:`), prompts receive no cancel call
// when the task pauses or stops; the delegate should dismiss them on task state
// changes, and later answers are dropped.
@protocol ActorTaskInterventionDelegate <NSObject>

// Dismisses the prompt shown by `selectFromSuggestions:` for `taskID` without
// running its callback. Called when the tool that requested a selection ends
// before the user answers.
- (void)actorTaskDidCancelSuggestionSelection:(actor::ActorTaskId)taskID;

// Prompts the user to select a suggestion from the list. `callback` must be
// non-nil and runs at most once, with the selection, or with an error if the
// prompt cannot be shown.
- (void)actorTask:(actor::ActorTaskId)taskID
    selectFromSuggestions:(NSArray<ActorFormSuggestion*>*)suggestions
                 callback:(ActorSuggestionSelectionCallback)callback;

// Prompts the user to confirm with `message` and waits for a typed response.
// `suggestedResponse`, if non-empty, suggests a response to the user.
// `callback` must be non-nil and runs at most once: with the user's non-empty
// response, or with an error if the prompt cannot be shown. To abort, the user
// should stop the execution.
- (void)actorTask:(actor::ActorTaskId)taskID
    requestConfirmationWithMessage:(NSString*)message
                 suggestedResponse:(NSString*)suggestedResponse
                          callback:(ActorConfirmationCallback)callback;

// Prompts the user to confirm or decline navigating to `domain`. `callback`
// must be non-nil and runs at most once: with `true` if the user taps
// "Continue", `false` if the user taps "Don't use this site.", or with an
// error if the prompt cannot be shown.
- (void)actorTask:(actor::ActorTaskId)taskID
    requestNavigationConfirmationForDomain:(NSString*)domain
                                  callback:(ActorNavigationConfirmationCallback)
                                               callback;

// Asks the user `message` and waits for a typed answer. `callback` must be
// non-nil and runs at most once: with the user's non-empty answer, or with an
// error if the question cannot be asked. To abort, the user should stop the
// execution.
- (void)actorTask:(actor::ActorTaskId)taskID
    requestClarificationWithMessage:(NSString*)message
                           callback:(ActorClarificationCallback)callback;

// Hands control to the user (corresponds to the Actor Pause flow from Desktop).
// When `prompt` is set, prompts the user first and runs
// `prompt->start_callback()` when the user accepts takeover; when unset, skips
// the prompt and starts takeover immediately. `completionCallback` must be
// non-nil and runs at most once: when the user hands control back to resume the
// task or with an error if the takeover cannot be presented. To abort, the user
// should stop the execution.
- (void)actorTask:(actor::ActorTaskId)taskID
    requestUserTakeoverWithPrompt:(std::optional<actor::TakeoverPrompt>)prompt
               completionCallback:(ActorTakeoverCallback)completionCallback;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_PUBLIC_ACTOR_TASK_INTERVENTION_DELEGATE_H_
