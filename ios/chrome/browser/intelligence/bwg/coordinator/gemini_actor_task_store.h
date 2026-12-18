// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_GEMINI_ACTOR_TASK_STORE_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_GEMINI_ACTOR_TASK_STORE_H_

#import <Foundation/Foundation.h>

#import "ios/chrome/browser/intelligence/actor/coordinator/actor_task_data_source.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_intervention_delegate.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_updates_observer.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"

namespace actor {
class ActorService;
}  // namespace actor

@class GeminiActorTaskStore;

// Delegate notified of the user's decisions on the task that the surface
// showing its worklog reacts to.
@protocol GeminiActorTaskStoreDelegate <NSObject>

// Called when the user takes over the task of `store`, to act on the page
// themselves until they give the task back.
- (void)actorTaskStoreDidStartUserTakeover:(GeminiActorTaskStore*)store;

@end

// Keeps the worklog of a Gemini actor task, built from `ActorService` updates
// plus Gemini-specific steps, and handles the task's interventions.
@interface GeminiActorTaskStore : NSObject <ActorTaskInterventionDelegate,
                                            ActorTaskUpdatesObserver,
                                            ActorTaskActionHandler,
                                            ActorTaskDataSource>

// ID of the observed task.
@property(nonatomic, readonly) actor::ActorTaskId taskID;

// Delegate notified of the user's decisions on the task.
@property(nonatomic, weak) id<GeminiActorTaskStoreDelegate> delegate;

// Designated initializer. Starts observing `taskID` updates on `actorService`
// and handling its interventions; the worklog stays empty if they can't be
// observed.
- (instancetype)initWithTaskID:(actor::ActorTaskId)taskID
                  actorService:(actor::ActorService*)actorService
    NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;

// Stops observing the task and handling its interventions.
- (void)disconnect;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_GEMINI_ACTOR_TASK_STORE_H_
