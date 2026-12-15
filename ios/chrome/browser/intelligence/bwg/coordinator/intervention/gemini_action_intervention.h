// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_INTERVENTION_GEMINI_ACTION_INTERVENTION_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_INTERVENTION_GEMINI_ACTION_INTERVENTION_H_

#import "ios/chrome/browser/intelligence/actor/public/actor_task_intervention_delegate.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/intervention/gemini_intervention.h"

@class ActuationInterventionData;
@class ActuationWorklogItem;

enum class InterventionActionIdentifier : NSInteger;

// Receives the identifier of the action resolving an intervention.
using GeminiInterventionActionHandler = void (^)(InterventionActionIdentifier);

// Intervention resolved by any of its actions, without changes while pending.
@interface GeminiActionIntervention : GeminiIntervention

// Designated initializer. `handler` is called with the identifier of the action
// resolving the intervention. `pendingItem`, if any, is appended to the entries
// when the intervention starts, and removed if it stops unanswered.
- (instancetype)initWithData:(ActuationInterventionData*)data
                 pendingItem:(ActuationWorklogItem*)pendingItem
                     handler:(GeminiInterventionActionHandler)handler
    NS_DESIGNATED_INITIALIZER;

// Card showing `title` and `subtitle`, with a button labeled `buttonText` that
// calls `completion`.
- (instancetype)initCardWithTitle:(NSString*)title
                         subtitle:(NSString*)subtitle
                       buttonText:(NSString*)buttonText
                       completion:(ProceduralBlock)completion;

// Card of the task titled `taskTitle` paused by the user, with a button calling
// `resumeHandler`. The worklog shows that the task is paused, then that it
// continues once resumed from the card.
- (instancetype)initTaskPausedCardWithTaskTitle:(NSString*)taskTitle
                                  resumeHandler:(ProceduralBlock)resumeHandler;

// Prompt asking to confirm navigating to `domain`, sending the user's decision
// to `callback`.
- (instancetype)
    initNavigationConfirmationWithDomain:(NSString*)domain
                                callback:(ActorNavigationConfirmationCallback)
                                             callback;

- (instancetype)init NS_UNAVAILABLE;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_INTERVENTION_GEMINI_ACTION_INTERVENTION_H_
