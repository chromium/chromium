// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/app_bar/coordinator/app_bar_gemini_task_indicator_tracker.h"

#import "base/check.h"
#import "base/memory/raw_ptr.h"
#import "base/notreached.h"
#import "components/actor/core/task_source_info.h"
#import "ios/chrome/browser/app_bar/ui/app_bar_constants.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_service.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_lifecycle_observer.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_updates_observer.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"

@interface AppBarGeminiTaskIndicatorTracker () <ActorTaskLifecycleObserver,
                                                ActorTaskUpdatesObserver>
@end

@implementation AppBarGeminiTaskIndicatorTracker {
  // Null once disconnected.
  raw_ptr<actor::ActorService> _actorService;
  // ID of the latest Gemini task, null once it stops.
  actor::ActorTaskId _activeTaskID;
  // The indicator state to show when Gemini is hidden.
  AppBarGeminiTaskIndicatorState _stateWhenHidden;
}

- (instancetype)initWithActorService:(actor::ActorService*)actorService {
  self = [super init];
  if (self) {
    CHECK(actorService);
    _actorService = actorService;
    _actorService->AddTaskLifecycleObserver(self);
  }
  return self;
}

- (void)dealloc {
  CHECK(!_actorService) << "-disconnect must be called before destruction.";
}

#pragma mark - Public

- (void)resetForAccountChange {
  CHECK(_actorService);
  // Re-register to skip lifecycle events posted before the account changed.
  [self stopObserving];
  _actorService->AddTaskLifecycleObserver(self);
  [self updateStateWhenHidden:AppBarGeminiTaskIndicatorState::kNone];
}

- (void)disconnect {
  if (!_actorService) {
    return;
  }
  [self stopObserving];
  _actorService = nullptr;
}

#pragma mark - Properties

- (void)setGeminiVisible:(BOOL)geminiVisible {
  if (_geminiVisible == geminiVisible) {
    return;
  }
  _geminiVisible = geminiVisible;
  [self updateStateWhenHidden:_stateWhenHidden];
}

#pragma mark - ActorTaskLifecycleObserver

- (void)actorServiceDidStartTaskWithID:(actor::ActorTaskId)taskID
                            sourceInfo:
                                (const actor::TaskSourceInfo&)sourceInfo {
  // Only Gemini tasks are indicated.
  if (sourceInfo.type != actor::TaskSourceInfo::Client::kGlic) {
    return;
  }
  [self stopObservingActiveTask];
  _activeTaskID = taskID;
  if (_actorService->AddTaskUpdatesObserver(taskID, self)) {
    [self updateStateWhenHidden:AppBarGeminiTaskIndicatorState::kRunning];
  } else {
    // Clear the previous task's indicator until the stop event arrives.
    [self updateStateWhenHidden:AppBarGeminiTaskIndicatorState::kNone];
  }
}

- (void)actorServiceDidStopTaskWithID:(actor::ActorTaskId)taskID
                           sourceInfo:(const actor::TaskSourceInfo&)sourceInfo
                           finalState:(actor::ActorTaskState)finalState {
  if (taskID != _activeTaskID) {
    return;
  }
  [self stopObservingActiveTask];
  AppBarGeminiTaskIndicatorState result;
  switch (finalState) {
    case actor::ActorTaskState::kFinished:
      result = AppBarGeminiTaskIndicatorState::kDone;
      break;
    case actor::ActorTaskState::kFailed:
      result = AppBarGeminiTaskIndicatorState::kInputNeeded;
      break;
    case actor::ActorTaskState::kCancelled:
      result = AppBarGeminiTaskIndicatorState::kNone;
      break;
    case actor::ActorTaskState::kInit:
    case actor::ActorTaskState::kActing:
    case actor::ActorTaskState::kReflecting:
    case actor::ActorTaskState::kPausedByActor:
    case actor::ActorTaskState::kPausedByUser:
    case actor::ActorTaskState::kWaitingOnUser:
      NOTREACHED();
  }
  [self updateStateWhenHidden:result];
}

#pragma mark - ActorTaskUpdatesObserver

- (void)
    didRegisterAsObserverForTaskID:(actor::ActorTaskId)taskID
                         taskTitle:(NSString*)taskTitle
                        taskUpdate:(NSString*)taskUpdate
                      currentState:(actor::ActorTaskState)state
                         webStates:
                             (const std::vector<base::WeakPtr<web::WebState>>&)
                                 webStates {
  [self recordState:state forTaskID:taskID];
}

- (void)actorTaskWithID:(actor::ActorTaskId)taskID
         didChangeState:(actor::ActorTaskState)newState
              fromState:(actor::ActorTaskState)oldState {
  [self recordState:newState forTaskID:taskID];
}

#pragma mark - Private

// Stops observing task lifecycle events and per-task state updates.
- (void)stopObserving {
  [self stopObservingActiveTask];
  _actorService->RemoveTaskLifecycleObserver(self);
}

// Stops observing the active task without stopping the task itself.
- (void)stopObservingActiveTask {
  if (!_activeTaskID.is_null()) {
    _actorService->RemoveTaskUpdatesObserver(_activeTaskID, self);
  }
  _activeTaskID = actor::ActorTaskId();
}

// Records `state` for `taskID` if the task is still active.
- (void)recordState:(actor::ActorTaskState)state
          forTaskID:(actor::ActorTaskId)taskID {
  if (taskID != _activeTaskID) {
    return;
  }
  AppBarGeminiTaskIndicatorState indicatorState;
  switch (state) {
    case actor::ActorTaskState::kWaitingOnUser:
    case actor::ActorTaskState::kPausedByActor:
      indicatorState = AppBarGeminiTaskIndicatorState::kInputNeeded;
      break;
    case actor::ActorTaskState::kInit:
    case actor::ActorTaskState::kActing:
    case actor::ActorTaskState::kReflecting:
      indicatorState = AppBarGeminiTaskIndicatorState::kRunning;
      break;
    case actor::ActorTaskState::kPausedByUser:
      indicatorState = AppBarGeminiTaskIndicatorState::kNone;
      break;
    case actor::ActorTaskState::kCancelled:
    case actor::ActorTaskState::kFinished:
    case actor::ActorTaskState::kFailed:
      // Waits for the stop notification to avoid an intermediate state.
      return;
  }
  [self updateStateWhenHidden:indicatorState];
}

// Updates `state` and notifies the delegate if it changed.
- (void)updateStateWhenHidden:(AppBarGeminiTaskIndicatorState)stateWhenHidden {
  AppBarGeminiTaskIndicatorState state;
  if (self.geminiVisible) {
    // Showing Gemini clears unseen results but preserves active tasks.
    _stateWhenHidden = _activeTaskID.is_null()
                           ? AppBarGeminiTaskIndicatorState::kNone
                           : stateWhenHidden;
    state = AppBarGeminiTaskIndicatorState::kNone;
  } else {
    _stateWhenHidden = stateWhenHidden;
    state = stateWhenHidden;
  }

  if (_state == state) {
    return;
  }
  _state = state;
  [self.delegate appBarGeminiTaskIndicatorTrackerDidChangeState:self];
}

@end
