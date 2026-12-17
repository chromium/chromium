// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_APP_TASK_REQUEST_FOR_WINDOW_ACTIVITY_H_
#define IOS_CHROME_APP_TASK_REQUEST_FOR_WINDOW_ACTIVITY_H_

#import <Foundation/Foundation.h>

#import "ios/chrome/app/task_request.h"

@class SceneState;

// Task request handling the activity with which Chrome opens one of its own
// windows, to load a URL (e.g. "Open in New Window", "New Window") or to move a
// tab (e.g. a tab dragged to a new window). Note that these activities aren't
// coming from external intents.
@interface TaskRequestForWindowActivity : TaskRequest

// Returns whether `userActivity` is a window activity handled by this class.
+ (BOOL)isWindowActivity:(NSUserActivity*)userActivity;

// Initializes the task for `userActivity`, which must be a window activity.
- (instancetype)initWithUserActivity:(NSUserActivity*)userActivity
                          sceneState:(SceneState*)sceneState
                         isColdStart:(BOOL)isColdStart;

@end

#endif  // IOS_CHROME_APP_TASK_REQUEST_FOR_WINDOW_ACTIVITY_H_
