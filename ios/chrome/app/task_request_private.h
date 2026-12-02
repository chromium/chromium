// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_APP_TASK_REQUEST_PRIVATE_H_
#define IOS_CHROME_APP_TASK_REQUEST_PRIVATE_H_

#import "base/functional/callback_forward.h"
#import "ios/chrome/app/task_request.h"

@class SceneState;

// This header should only be used from TaskRequest sub-classes and from
// task_request.mm, do not use it from the rest of the codebase.
@interface TaskRequest ()

@property(nonatomic, strong, readwrite) NSString* gaiaID;

// Scene state on which the task should be executed.
@property(nonatomic, readonly) SceneState* sceneState;

- (instancetype)initWithSceneState:(SceneState*)sceneState
                       isColdStart:(BOOL)isColdStart;

// Executes the task. Subclasses override this method. The execution completes
// when this method returns, unless an asynchronous step deferred it with
// `-deferExecutionCompletion`.
- (void)execute;

// Defers the completion of the execution until the returned closure is run.
// Asynchronous steps of `-execute` keep the closure until they end.
- (base::OnceClosure)deferExecutionCompletion;

@end

#endif  // IOS_CHROME_APP_TASK_REQUEST_PRIVATE_H_
