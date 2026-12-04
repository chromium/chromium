// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_TEST_FAKE_ACTOR_TASK_DATA_SOURCE_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_TEST_FAKE_ACTOR_TASK_DATA_SOURCE_H_

#import <Foundation/Foundation.h>

#import "ios/chrome/browser/intelligence/actor/coordinator/actor_task_data_source.h"

// Fake data source publishing the states set by the tests to its observers,
// and recording the user actions.
@interface FakeActorTaskDataSource
    : NSObject <ActorTaskActionHandler, ActorTaskDataSource>

// Latest published state, `nil` until the first `publishState:`.
@property(nonatomic, strong, readonly) ActuationWorklogState* state;

// Number of current observers.
@property(nonatomic, readonly) NSUInteger observerCount;

// Latest action resolving an intervention, if any.
@property(nonatomic, strong, readonly)
    ActuationInterventionAction* resolvedAction;

// Latest reply to an input intervention, if any.
@property(nonatomic, copy, readonly) NSString* answer;

// Intervention `answer` was typed for, if any.
@property(nonatomic, strong, readonly)
    ActuationInterventionData* answeredIntervention;

// Latest selected suggestion index, `NSNotFound` if none.
@property(nonatomic, readonly) NSInteger selectedSuggestionIndex;

// Whether the user stopped or paused the task.
@property(nonatomic, readonly, getter=isTaskStopped) BOOL taskStopped;
@property(nonatomic, readonly, getter=isTaskPaused) BOOL taskPaused;

// Sets `state` and sends it to the observers.
- (void)publishState:(ActuationWorklogState*)state;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_TEST_FAKE_ACTOR_TASK_DATA_SOURCE_H_
