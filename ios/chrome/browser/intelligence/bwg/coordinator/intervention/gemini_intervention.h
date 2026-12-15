// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_INTERVENTION_GEMINI_INTERVENTION_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_INTERVENTION_GEMINI_INTERVENTION_H_

#import <Foundation/Foundation.h>

#import "base/ios/block_types.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_intervention_delegate.h"

@class ActorFormSuggestion;
@class ActuationInterventionAction;
@class ActuationInterventionData;
@class ActuationWorklogEntry;
@class ActuationWorklogItem;

// Receives the user's non-empty text reply to an answer intervention.
using GeminiInterventionAnswerCallback =
    void (^)(actor::InterventionDelegateResult<NSString*>);

// Pending intervention of a Gemini actor task: what the worklog shows for it
// and how it handles the user's answers. Created with the class constructors
// below, which hide the implementing subclasses; subclasses add their initial
// entries when started, and override the handlers of the answers they accept.
//
// Handlers return the completion to run once the intervention is resolved: the
// owner then drops the intervention, publishes the worklog, and runs the
// completion last, as it may synchronously resume the task. They return `nil`
// if the intervention stays pending, after calling `changeHandler` if it
// changed.
@interface GeminiIntervention : NSObject

// Card of the task titled `taskTitle` paused by the user, with a button calling
// `resumeHandler`.
+ (GeminiIntervention*)taskPausedCardWithTaskTitle:(NSString*)taskTitle
                                     resumeHandler:
                                         (ProceduralBlock)resumeHandler;

// Prompt asking to confirm navigating to `domain`, sending the user's decision
// to `callback`.
+ (GeminiIntervention*)
    navigationConfirmationForDomain:(NSString*)domain
                           callback:
                               (ActorNavigationConfirmationCallback)callback;

// Prompt answered with a text reply sent to `callback`. `placeholder`, if
// non-empty, replaces the default input placeholder.
+ (GeminiIntervention*)answerWithPlaceholder:(NSString*)placeholder
                                    callback:(GeminiInterventionAnswerCallback)
                                                 callback;

// Selection among the non-empty `suggestions`, sending the user's choice to
// `callback`. Returns `nil` if the first suggestion is unsupported.
+ (GeminiIntervention*)
    suggestionSelectionWithSuggestions:
        (NSArray<ActorFormSuggestion*>*)suggestions
                              callback:
                                  (ActorSuggestionSelectionCallback)callback;

// Takeover of the task by the user, calling `startCallback` when the user takes
// over and `completionCallback` when the user gives control back.
+ (GeminiIntervention*)takeoverWithStartCallback:(ProceduralBlock)startCallback
                              completionCallback:
                                  (ActorTakeoverCallback)completionCallback;

// Worklog entries the intervention may change, `nil` until started.
@property(nonatomic, readonly) NSMutableArray<ActuationWorklogEntry*>* entries;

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

// Called when the intervention changes while staying pending. Set by the owner.
@property(nonatomic, copy) ProceduralBlock changeHandler;

// Called once by the owner when the intervention becomes pending, with the
// worklog `entries` it may change until stopped. Subclasses adding initial
// entries, e.g. a prompt, call super first.
- (void)startWithEntries:(NSMutableArray<ActuationWorklogEntry*>*)entries
    NS_REQUIRES_SUPER;

// Handles the user tapping `action`, one of the actions of `data`. Returns
// `nil` by default.
- (ProceduralBlock)handleAction:(ActuationInterventionAction*)action;

// Handles the user's non-empty `reply` while `data` is an input. Returns `nil`
// by default.
- (ProceduralBlock)handleReply:(NSString*)reply;

// Handles the user selecting the suggestion at `index`. Returns `nil` by
// default.
- (ProceduralBlock)handleSelectionAtIndex:(NSInteger)index;

// Appends an entry showing `item` to `entries`, e.g. the user's answer. Like
// the other intervention entries, it has no tool chip. Only called by
// subclasses.
- (void)appendEntryWithItem:(ActuationWorklogItem*)item;

// Called once by the owner when it drops the intervention, resolved or not.
// Removes the entries that only make sense while the intervention is pending,
// unless it was resolved, then clears `entries` and `changeHandler`, so that
// late changes, e.g. from asynchronous loads, no longer affect the worklog.
// Subclasses removing entries call super last.
- (void)stop NS_REQUIRES_SUPER;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_INTERVENTION_GEMINI_INTERVENTION_H_
