// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/app/task_request.h"

#import <UIKit/UIKit.h>

#import <utility>

#import "base/apple/foundation_util.h"
#import "base/check.h"
#import "base/check_op.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/ios/block_types.h"
#import "base/notreached.h"
#import "ios/chrome/app/task_request+testing.h"
#import "ios/chrome/app/task_request_for_window_activity.h"
#import "ios/chrome/app/task_request_private.h"
#import "ios/chrome/app/task_request_shortcut_item.h"
#import "ios/chrome/app/task_request_url_context.h"
#import "ios/chrome/app/task_request_user_activity.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_delegate.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "mojo/public/cpp/bindings/callback_helpers.h"

@interface TaskRequestForTesting : TaskRequest
@end

@implementation TaskRequestForTesting {
  ProceduralBlock _executeBlock;
}

- (instancetype)initWithScene:(UIScene*)scene
                 executeBlock:(ProceduralBlock)executeBlock {
  if ((self = [super initWithScene:scene])) {
    CHECK(executeBlock, base::NotFatalUntil::M170);
    _executeBlock = [executeBlock copy];
  }
  return self;
}

- (void)execute {
  _executeBlock();
}

@end

@interface TaskRequest ()
@property(nonatomic, strong, readwrite) NSURL* URL;
@end

@implementation TaskRequest {
  __weak UIScene* _scene;
  BOOL _isColdStart;
  __weak SceneState* _sceneState;
  // Called once the execution and its deferred steps complete.
  base::OnceClosure _executionCompletion;
  // Number of closures returned by `-deferExecutionCompletion` not yet run or
  // destroyed.
  int _deferredCompletionCount;
}

@synthesize minimumStage = _minimumStage;
@synthesize gaiaID = _gaiaID;
@synthesize URL = _URL;
@synthesize executing = _executing;

- (UIScene*)scene {
  return _scene;
}

- (BOOL)isFromShareExtension {
  return NO;
}

- (std::optional<ApplicationMode>)initialUIMode {
  return std::nullopt;
}

+ (instancetype)taskForURLContext:(UIOpenURLContext*)URLContext
                       sceneState:(SceneState*)sceneState
                      isColdStart:(BOOL)isColdStart {
  return [TaskRequestForURLContext taskRequestWithURLContext:URLContext
                                                  sceneState:sceneState
                                                 isColdStart:isColdStart];
}

+ (instancetype)taskForUserActivity:(NSUserActivity*)userActivity
                         sceneState:(SceneState*)sceneState
                        isColdStart:(BOOL)isColdStart {
  if ([TaskRequestForWindowActivity isWindowActivity:userActivity]) {
    return
        [[TaskRequestForWindowActivity alloc] initWithUserActivity:userActivity
                                                        sceneState:sceneState
                                                       isColdStart:isColdStart];
  }
  return [TaskRequestForUserActivity taskRequestWithUserActivity:userActivity
                                                      sceneState:sceneState
                                                     isColdStart:isColdStart];
}

+ (instancetype)taskForShortcutItem:(UIApplicationShortcutItem*)shortcutItem
                         sceneState:(SceneState*)sceneState
                            handler:(ShortcutCompletionHandler)handler
                        isColdStart:(BOOL)isColdStart {
  return [[TaskRequestForShortcutItem alloc] initWithShortcutItem:shortcutItem
                                                       sceneState:sceneState
                                                          handler:handler
                                                      isColdStart:isColdStart];
}

// Factory used for tests.
+ (instancetype)taskForTestingWithScene:(UIScene*)scene
                           executeBlock:(ProceduralBlock)block {
  return [[TaskRequestForTesting alloc] initWithScene:scene executeBlock:block];
}

// Factory used for tests.
+ (instancetype)taskForTestingWithScene:(UIScene*)scene
                                 gaiaID:(NSString*)gaiaID
                                    URL:(NSURL*)URL {
  TaskRequest* task = [self taskForTestingWithScene:scene
                                       executeBlock:^{
                                       }];
  task.gaiaID = gaiaID;
  task.URL = URL;
  return task;
}

- (instancetype)initWithSceneState:(SceneState*)sceneState
                       isColdStart:(BOOL)isColdStart {
  self = [super init];
  if (self) {
    CHECK(IsEnableNewStartupFlowEnabled(), base::NotFatalUntil::M170);
    _sceneState = sceneState;
    _scene = sceneState.scene;
    _isColdStart = isColdStart;
    // TODO(crbug.com/462018636): Minimum stage can be different in some cases,
    // handle all scenarios based on the received options (check bookmarks
    // feature).
    _minimumStage = TaskExecutionStage::TaskExecutionUIReady;
  }
  return self;
}

// Initializer used for tests.
- (instancetype)initWithScene:(UIScene*)scene {
  if ((self = [super init])) {
    _scene = scene;
  }
  return self;
}

- (void)executeWithCompletion:(base::OnceClosure)completion {
  CHECK(!_executing, base::NotFatalUntil::M170);
  _executing = YES;
  _executionCompletion = std::move(completion);
  // Defers the completion until `-execute` returns, so asynchronous steps
  // ending synchronously don't complete the execution early.
  base::ScopedClosureRunner executionCompletion(
      [self deferExecutionCompletion]);
  [self execute];
}

- (void)execute {
  NOTREACHED();
}

#pragma mark - Protected

- (SceneState*)sceneState {
  SceneDelegate* sceneDelegate =
      base::apple::ObjCCast<SceneDelegate>(_scene.delegate);
  if (sceneDelegate.sceneState) {
    _sceneState = sceneDelegate.sceneState;
  }
  CHECK(_sceneState, base::NotFatalUntil::M170);
  return _sceneState;
}

- (base::OnceClosure)deferExecutionCompletion {
  ++_deferredCompletionCount;
  __weak __typeof(self) weakSelf = self;
  return mojo::WrapCallbackWithDefaultInvokeIfNotRun(base::BindOnce(^{
    [weakSelf deferredExecutionStepDidEnd];
  }));
}

#pragma mark - Private

// Completes the execution once no step defers it anymore.
- (void)deferredExecutionStepDidEnd {
  CHECK_GT(_deferredCompletionCount, 0, base::NotFatalUntil::M170);
  --_deferredCompletionCount;
  if (_deferredCompletionCount == 0 && _executionCompletion) {
    std::move(_executionCompletion).Run();
  }
}

@end
