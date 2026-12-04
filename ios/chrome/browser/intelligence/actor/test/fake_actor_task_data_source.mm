// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/test/fake_actor_task_data_source.h"

@implementation FakeActorTaskDataSource {
  NSHashTable<id<ActorTaskDataSourceObserver>>* _observers;
}

- (instancetype)init {
  self = [super init];
  if (self) {
    _observers = [NSHashTable weakObjectsHashTable];
    _selectedSuggestionIndex = NSNotFound;
  }
  return self;
}

- (NSUInteger)observerCount {
  return _observers.allObjects.count;
}

- (void)publishState:(ActuationWorklogState*)state {
  _state = state;
  for (id<ActorTaskDataSourceObserver> observer in _observers.allObjects) {
    [observer taskDataSource:self didUpdateState:state];
  }
}

#pragma mark - ActorTaskDataSource

- (void)addObserver:(id<ActorTaskDataSourceObserver>)observer {
  if ([_observers containsObject:observer]) {
    return;
  }
  [_observers addObject:observer];
  [observer taskDataSource:self didUpdateState:self.state];
}

- (void)removeObserver:(id<ActorTaskDataSourceObserver>)observer {
  [_observers removeObject:observer];
}

#pragma mark - ActorTaskActionHandler

- (void)resolveInterventionWithAction:(ActuationInterventionAction*)action {
  _resolvedAction = action;
}

- (void)resolveIntervention:(ActuationInterventionData*)intervention
                  withReply:(NSString*)reply {
  _answeredIntervention = intervention;
  _answer = [reply copy];
}

- (void)selectSuggestionAtIndex:(NSInteger)index {
  _selectedSuggestionIndex = index;
}

- (void)stopTask {
  _taskStopped = YES;
}

- (void)pauseTask {
  _taskPaused = YES;
}

@end
