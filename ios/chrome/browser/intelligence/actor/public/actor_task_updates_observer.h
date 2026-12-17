// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_PUBLIC_ACTOR_TASK_UPDATES_OBSERVER_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_PUBLIC_ACTOR_TASK_UPDATES_OBSERVER_H_

#import <Foundation/Foundation.h>

#import <vector>

#import "base/memory/weak_ptr.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"

namespace web {
class WebState;
}  // namespace web

// The ActorTask updates observer protocol (1-to-N). Used for passive
// state broadcasts. All methods are posted to the current sequence, never
// called synchronously, and carry a snapshot of the task at posting time. An
// observer receives a notification if and only if it was posted after the
// observer registers and is delivered before it unregisters. The first one is
// `didRegisterAsObserverForTaskID:`, if implemented. `WebState` weak pointers
// (and the registration vector) are passed by const reference and are only
// valid during the call; observers that store or defer them must copy them.
@protocol ActorTaskUpdatesObserver <NSObject>

// TODO(crbug.com/501043031): Remove @optional when API stabilizes.
@optional

// Posted after the UI registers as an observer. Provides the initial status so
// the UI knows what to draw right away. Entries in `webStates` may be
// invalidated if a WebState was destroyed before the posted notification was
// delivered.
- (void)
    didRegisterAsObserverForTaskID:(actor::ActorTaskId)taskID
                         taskTitle:(NSString*)taskTitle
                        taskUpdate:(NSString*)taskUpdate
                      currentState:(actor::ActorTaskState)state
                         webStates:
                             (const std::vector<base::WeakPtr<web::WebState>>&)
                                 webStates;

// Called when a WebState is added to an active task. `webState` may be
// invalidated if it was destroyed before the posted notification was delivered.
- (void)actorTaskWithID:(actor::ActorTaskId)taskID
         didAddWebState:(const base::WeakPtr<web::WebState>&)webState;

// Called when an existing task's state changes.
- (void)actorTaskWithID:(actor::ActorTaskId)taskID
         didChangeState:(actor::ActorTaskState)newState
              fromState:(actor::ActorTaskState)oldState;

// Called just before a tool is about to be executed. `webState` is null for
// tools that do not target a controlled WebState, and may be invalidated if it
// was destroyed before the posted notification was delivered.
- (void)actorTaskWithID:(actor::ActorTaskId)taskID
        willExecuteTool:(actor::ToolType)toolType
             taskUpdate:(NSString*)taskUpdate
             onWebState:(const base::WeakPtr<web::WebState>&)webState;

// Called when a controlled WebState finishes a committed navigation, including
// same-document navigations, in any non-terminal task state (including paused
// and waiting on the user). Observers must null-check `webState` before use; no
// new callbacks are posted for a WebState after it is destroyed (any
// already-posted callbacks for it also arrive null).
- (void)actorTaskWithID:(actor::ActorTaskId)taskID
    didNavigateWebState:(const base::WeakPtr<web::WebState>&)webState;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_PUBLIC_ACTOR_TASK_UPDATES_OBSERVER_H_
