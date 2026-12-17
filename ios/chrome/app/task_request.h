// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_APP_TASK_REQUEST_H_
#define IOS_CHROME_APP_TASK_REQUEST_H_

#import <Foundation/Foundation.h>

#import <optional>

#import "base/functional/callback_forward.h"
#import "ios/chrome/app/application_mode.h"

@class UIOpenURLContext;
@class NSUserActivity;
@class UIApplicationShortcutItem;
@class SceneState;
@class UIScene;

// Defines the point at which a task can be executed. These stages should be
// specific to a scene.
enum class TaskExecutionStage {
  TaskExecutionStageNone = 0,
  // Profile has been attached to a given scene.
  TaskExecutionProfileLoaded,
  // UI is ready for a scene.
  TaskExecutionUIReady,
};

// Define the signature for the shortcut completion handler.
using ShortcutCompletionHandler = void (^)(BOOL succeeded);

// Represents a task to be executed by the application, typically triggered by
// external entry points such as opening a URL, responding to a
// NSUserActivity, or selecting a home screen shortcut. TaskRequest
// encapsulates the necessary context for the task, including its source, the
// target scene, and the minimum application lifecycle stage required before
// it can be safely executed.
@interface TaskRequest : NSObject

// Gaia ID associated with the task, if any.
@property(nonatomic, readonly) NSString* gaiaID;

// URL associated with the task, if any.
@property(nonatomic, readonly) NSURL* URL;

// Whether the task is an X-Callback `/app-group-command` URL with a recent App
// Group command, which only Chrome extensions can write. Such requests are
// attributed to the share extension, the only extension requesting account
// switches. Computed when the task is created, because the App Group command
// is consumed at that time and is no longer available when the task is
// executed.
@property(nonatomic, readonly) BOOL isFromShareExtension;

// Minimum execution stage for a task.
@property(nonatomic, assign) TaskExecutionStage minimumStage;

// Scene on which the task should be executed.
@property(nonatomic, weak, readonly) UIScene* scene;

// True if the task was created during a cold start.
@property(nonatomic, readonly) BOOL isColdStart;

// Mode in which the initial UI of the scene must be created for the task, if
// the task requires one (e.g. a tab moved to a new window).
@property(nonatomic, readonly) std::optional<ApplicationMode> initialUIMode;

// Factory methods for the different task types.
+ (instancetype)taskForURLContext:(UIOpenURLContext*)URLContext
                       sceneState:(SceneState*)sceneState
                      isColdStart:(BOOL)isColdStart;

+ (instancetype)taskForUserActivity:(NSUserActivity*)userActivity
                         sceneState:(SceneState*)sceneState
                        isColdStart:(BOOL)isColdStart;

+ (instancetype)taskForShortcutItem:(UIApplicationShortcutItem*)shortcutItem
                         sceneState:(SceneState*)sceneState
                            handler:(ShortcutCompletionHandler)handler
                        isColdStart:(BOOL)isColdStart;

// Whether `-executeWithCompletion:` was called.
@property(nonatomic, readonly, getter=isExecuting) BOOL executing;

// Executes the task. `completion` is called once the execution completes,
// including its asynchronous steps, so the task no longer needs to be retained.
- (void)executeWithCompletion:(base::OnceClosure)completion;

@end

#endif  // IOS_CHROME_APP_TASK_REQUEST_H_
