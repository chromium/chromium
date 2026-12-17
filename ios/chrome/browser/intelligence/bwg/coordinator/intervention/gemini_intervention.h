// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_INTERVENTION_GEMINI_INTERVENTION_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_INTERVENTION_GEMINI_INTERVENTION_H_

#import <Foundation/Foundation.h>

#import <optional>

#import "base/ios/block_types.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_intervention_delegate.h"

@class ActorFormSuggestion;
@class ActuationInterventionAction;
@class ActuationInterventionData;
@class ActuationWorklogEntry;
@class ActuationWorklogItem;
@class GeminiIntervention;

// Receives the user's non-empty text reply to an answer intervention.
using GeminiInterventionAnswerCallback =
    void (^)(actor::InterventionDelegateResult<NSString*>);

// Receives worklog mutation requests and pending-state change notifications
// from a `GeminiIntervention`. The delegate solely owns the worklog entries
// list and `ActuationWorklogEntry` instances (all intervention entries have no
// tool chip). The owner must treat `intervention` as the active pending
// intervention before calling `startWithDelegate:` and keep it active until
// `stop` returns.
@protocol GeminiInterventionDelegate <NSObject>

// Appends an entry for `item` unless deduplicated or `intervention` is not the
// active pending intervention. Must only deduplicate consecutive `kSimple`
// items (by `title`) and consecutive `kLabeledFreeform` items (by `subtitle`);
// in particular, `kCard` and `kLabeled` items are never deduplicated while
// active. Returns the newly appended entry, or `nil` if deduplicated or
// ignored.
- (ActuationWorklogEntry*)intervention:(GeminiIntervention*)intervention
                   appendEntryWithItem:(ActuationWorklogItem*)item;

// Removes `entry` (a handle previously returned by this delegate for
// `intervention`) from the worklog by pointer identity. No-op if `intervention`
// is not the active pending intervention or `entry` is not present.
- (void)intervention:(GeminiIntervention*)intervention
         removeEntry:(ActuationWorklogEntry*)entry;

// Replaces `entry` (a handle previously returned by this delegate for
// `intervention`) with a new entry for `item` when `entry` is the last entry
// in the worklog. Returns the newly created entry, or `nil` if `intervention`
// is not the active pending intervention or `entry` is not the last entry.
- (ActuationWorklogEntry*)intervention:(GeminiIntervention*)intervention
                          replaceEntry:(ActuationWorklogEntry*)entry
                              withItem:(ActuationWorklogItem*)item;

// Notifies that `intervention` changed while remaining pending. Must not be
// called when returning a non-nil completion from a handler. No-op if
// `intervention` is not the active pending intervention.
- (void)interventionDidChange:(GeminiIntervention*)intervention;

@end

// Pending intervention of a Gemini actor task: what the worklog shows for it
// and how it handles the user's answers. Created with the class constructors
// below, which hide the implementing subclasses; subclasses request their
// initial entries when started, and override the handlers of the answers they
// accept.
//
// Handlers return the completion to run once the intervention is resolved: the
// owner then drops the intervention, publishes the worklog, and runs the
// completion last, as it may synchronously resume the task. They return `nil`
// if the intervention stays pending, after notifying the delegate via
// `interventionDidChange:` if it changed.
@interface GeminiIntervention : NSObject

// Card of the task titled `taskTitle` paused by the user, with a button calling
// `resumeHandler`, also offered by the minimized header.
+ (GeminiIntervention*)taskPausedCardWithTaskTitle:(NSString*)taskTitle
                                     resumeHandler:
                                         (ProceduralBlock)resumeHandler;

// Prompt asking to confirm navigating to `domain`, sending the user's decision
// to `callback`.
+ (GeminiIntervention*)
    navigationConfirmationForDomain:(NSString*)domain
                           callback:
                               (ActorNavigationConfirmationCallback)callback;

// Prompt asking `message` (must be non-empty) and answered with a text reply
// sent to `callback`. `placeholder`, if non-empty, replaces the default input
// placeholder. The prompt stays in the worklog when stopped.
+ (GeminiIntervention*)answerWithMessage:(NSString*)message
                             placeholder:(NSString*)placeholder
                                callback:
                                    (GeminiInterventionAnswerCallback)callback;

// Selection among the non-empty `suggestions`, sending the user's choice to
// `callback`. Returns `nil` if the first suggestion is unsupported.
+ (GeminiIntervention*)
    suggestionSelectionWithSuggestions:
        (NSArray<ActorFormSuggestion*>*)suggestions
                              callback:
                                  (ActorSuggestionSelectionCallback)callback;

// Takeover of the task by the user. When `prompt` is set, shows its non-empty
// message (kept in the worklog when stopped) with a confirmation action
// running `prompt->start_callback()` before switching to the "Give back"
// action; when unset, starts directly in active takeover. Calls
// `completionCallback` when the user gives control back.
+ (GeminiIntervention*)
    takeoverWithPrompt:(std::optional<actor::TakeoverPrompt>)prompt
    completionCallback:(ActorTakeoverCallback)completionCallback;

// Intervention displayed to the user. Must be overridden.
@property(nonatomic, readonly) ActuationInterventionData* data;

// Suggestions selectable for `suggestionsEntry`, if any. Defaults to `nil`.
@property(nonatomic, readonly) NSArray<ActorFormSuggestion*>* suggestions;

// Index of the selected suggestion in `suggestions`, or `NSNotFound` if there
// are no suggestions. Defaults to `NSNotFound`.
@property(nonatomic, readonly) NSInteger selectedSuggestionIndex;

// Entry for which `suggestions` are selectable. Defaults to `nil`.
@property(nonatomic, readonly) ActuationWorklogEntry* suggestionsEntry;

// Action of `data` offered directly by the minimized header, which hides the
// intervention. Defaults to `nil`.
@property(nonatomic, readonly) ActuationInterventionAction* headerAction;

// Called once by the owner when the intervention becomes pending, with
// `delegate` (held weakly) handling its worklog mutations until stopped. The
// owner must mark this intervention active before calling `startWithDelegate:`.
// Do not override; subclasses override `didStart` in
// `gemini_intervention+subclassing.h`.
- (void)startWithDelegate:(id<GeminiInterventionDelegate>)delegate;

// Handles the user tapping `action`, one of the actions of `data`. Returns
// `nil` by default.
- (ProceduralBlock)handleAction:(ActuationInterventionAction*)action;

// Handles the user's non-empty `reply` while `data` is an input. Returns `nil`
// by default.
- (ProceduralBlock)handleReply:(NSString*)reply;

// Handles the user selecting the suggestion at `index`. Returns `nil` by
// default.
- (ProceduralBlock)handleSelectionAtIndex:(NSInteger)index;

// Called by the owner when dropping the intervention, resolved or not. The
// owner must keep this intervention active until `stop` returns, then clear it.
// Clears the delegate so late changes (e.g. from asynchronous loads) are
// ignored. Safe to call repeatedly or before `startWithDelegate:`. Do not
// override; subclasses override `willStop` in
// `gemini_intervention+subclassing.h`.
- (void)stop;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_INTERVENTION_GEMINI_INTERVENTION_H_
