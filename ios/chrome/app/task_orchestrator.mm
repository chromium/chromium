// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/app/task_orchestrator.h"

#import <UIKit/UIKit.h>

#import <map>
#import <optional>
#import <string>
#import <string_view>
#import <tuple>

#import "base/apple/foundation_util.h"
#import "base/check.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/location.h"
#import "base/metrics/histogram_functions.h"
#import "base/strings/sys_string_conversions.h"
#import "base/task/sequenced_task_runner.h"
#import "components/signin/public/identity_manager/account_info.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "google_apis/gaia/gaia_id.h"
#import "ios/chrome/app/application_delegate/app_init_stage.h"
#import "ios/chrome/app/application_delegate/app_state.h"
#import "ios/chrome/app/change_profile_commands.h"
#import "ios/chrome/app/change_profile_continuation.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/app/task_scheduling_outcome.h"
#import "ios/chrome/browser/authentication/ui_bundled/change_profile/change_profile_authentication_continuation.h"
#import "ios/chrome/browser/google_one/shared/google_one_deep_link_util.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_activation_level.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_delegate.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state+task_management.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/url_context.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/profile/profile_attributes_storage_ios.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/profile_manager_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/account_profile_mapper.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/common/app_group/app_group_constants.h"
#import "net/base/apple/url_conversions.h"
#import "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#import "url/gurl.h"

namespace {
struct SceneInfo {
  // The UIKit scene associated with this info.
  __weak UIScene* scene;
  // Current stage of a scene.
  TaskExecutionStage current_stage;
  // Whether a profile or account switch is currently in progress for this
  // scene.
  bool is_switching;
  // Last Gaia ID for which a switch was initiated in the current pending task
  // batch.
  NSString* switched_gaia_id;
};

// Returns an identifier for `scene` that will be stable for the current
// execution of the application and is valid even during the early stage of the
// application startup (i.e. before -sceneSessionID is assigned to the
// SceneState). This uses the -persistentIdentifier of the UISceneSession.
std::string GetSceneIdentifier(UIScene* scene) {
  return base::SysNSStringToUTF8(scene.session.persistentIdentifier);
}

// Returns the active `SceneState` for `scene`.
SceneState* GetSceneStateForScene(UIScene* scene) {
  SceneDelegate* scene_delegate =
      base::apple::ObjCCast<SceneDelegate>(scene.delegate);
  return scene_delegate.sceneState;
}

}  // namespace

@interface TaskOrchestrator () {
  // Execution state of each scene, keyed by its persistentIdentifier. The
  // pending tasks themselves are stored on the `SceneState`.
  // It's okay to use persistentIdentifier here because we don't care if the ID
  // changes when the app is closed.
  // TODO(crbug.com/462018636): Add implementation to handle the case where a
  // task can be executed on any scene.
  absl::flat_hash_map<std::string, SceneInfo> _sceneInfos;
}

@end

@implementation TaskOrchestrator

- (instancetype)init {
  if ((self = [super init])) {
    CHECK(IsEnableNewStartupFlowEnabled(), base::NotFatalUntil::M170);
  }
  return self;
}

- (void)addTaskRequest:(TaskRequest*)task {
  // Don't add the task if it requires an account/profile change and there is
  // already a task in a queue requiring a change to a different account.
  if ([self shouldDropTaskRequest:task]) {
    return;
  }

  const std::string sceneKey = GetSceneIdentifier(task.scene);
  CHECK(!sceneKey.empty(), base::NotFatalUntil::M170);

  SceneInfo& sceneInfo = _sceneInfos[sceneKey];
  sceneInfo.scene = task.scene;
  SceneState* sceneState = GetSceneStateForScene(task.scene);
  [sceneState addPendingTask:task];
  [self executeTasksForScene:sceneKey];
}

- (void)updateToStage:(TaskExecutionStage)stage
             forScene:(SceneState*)sceneState {
  const std::string sceneKey = GetSceneIdentifier(sceneState.scene);
  if (sceneKey.empty()) {
    return;
  }

  SceneInfo& sceneInfo = _sceneInfos[sceneKey];
  sceneInfo.scene = sceneState.scene;
  TaskExecutionStage previousStage = sceneInfo.current_stage;
  sceneInfo.current_stage = stage;
  if (previousStage < stage) {
    [self executeTasksForScene:sceneKey];
  }
}

- (NSString*)gaiaIDForScene:(SceneState*)sceneState {
  for (TaskRequest* pendingTask in sceneState.pendingTasks) {
    if (!pendingTask.executing && pendingTask.gaiaID) {
      return pendingTask.gaiaID;
    }
  }
  return nil;
}

- (void)clearTasksForScene:(SceneState*)sceneState {
  auto it = _sceneInfos.find(GetSceneIdentifier(sceneState.scene));
  if (it == _sceneInfos.end()) {
    return;
  }
  [sceneState removeAllPendingTasks];
  // The profile or account switch recreates the SceneState by disconnecting and
  // reconnecting the scene; keep its execution state for that switch.
  if (it->second.is_switching) {
    return;
  }
  _sceneInfos.erase(it);
}

#pragma mark - Private

// Returns whether the task should be dropped.
- (BOOL)shouldDropTaskRequest:(TaskRequest*)task {
  NSString* taskGaiaID = task.gaiaID;
  if (!taskGaiaID) {
    base::UmaHistogramEnumeration("IOS.TaskOrchestrator.TaskSchedulingOutcome",
                                  TaskSchedulingOutcome::kScheduled);
    return NO;
  }

  SceneState* sceneState = GetSceneStateForScene(task.scene);
  for (TaskRequest* pendingTask in sceneState.pendingTasks) {
    NSString* pendingGaiaID = pendingTask.gaiaID;
    if (!pendingTask.executing && pendingGaiaID &&
        ![pendingGaiaID isEqualToString:taskGaiaID]) {
      base::UmaHistogramEnumeration(
          "IOS.TaskOrchestrator.TaskSchedulingOutcome",
          TaskSchedulingOutcome::kDroppedGaiaMismatch);
      return YES;
    }
  }
  base::UmaHistogramEnumeration("IOS.TaskOrchestrator.TaskSchedulingOutcome",
                                TaskSchedulingOutcome::kScheduled);
  return NO;
}

// Internal logic to filter and execute tasks based on the current stage.
- (void)executeTasksForScene:(std::string_view)sceneKey {
  auto iter = _sceneInfos.find(sceneKey);
  if (iter == _sceneInfos.end()) {
    return;
  }
  SceneInfo& sceneInfo = iter->second;
  if (sceneInfo.is_switching) {
    return;
  }

  // Initiate any required profile or account switch once the scene is UI-ready
  // (in the foreground) and before executing UI-ready tasks.
  if (sceneInfo.current_stage >= TaskExecutionStage::TaskExecutionUIReady &&
      [self switchProfileOrAccountIfNeededForScene:sceneKey]) {
    return;
  }

  SceneState* sceneState = GetSceneStateForScene(sceneInfo.scene);
  // Executes the tasks one by one in order, until a task is still executing or
  // its stage isn't reached. The tasks requiring a profile or account switch
  // can be executed too, as the switch, if any, is done above.
  while (TaskRequest* task = sceneState.pendingTasks.firstObject) {
    if (task.executing || task.minimumStage > sceneInfo.current_stage) {
      break;
    }
    [self executeTask:task];
  }
  if (![self gaiaIDForScene:sceneState]) {
    sceneInfo.switched_gaia_id = nil;
  }
}

// Executes `task`, which stays pending until its execution completes.
- (void)executeTask:(TaskRequest*)task {
  __weak TaskOrchestrator* weakSelf = self;
  __weak TaskRequest* weakTask = task;
  [task executeWithCompletion:base::BindOnce(^{
          [weakSelf onTaskExecutionCompleted:weakTask];
        })];
}

// Removes `task` from its scene, then executes the next pending tasks of the
// scene.
- (void)onTaskExecutionCompleted:(TaskRequest*)task {
  // A profile switch may have moved the task to a new `SceneState`.
  [GetSceneStateForScene(task.scene) removePendingTask:task];
  // The completion may be called synchronously from `-executeTasksForScene:`,
  // so the next tasks are executed asynchronously to avoid re-entrant calls.
  const std::string sceneKey = GetSceneIdentifier(task.scene);
  __weak TaskOrchestrator* weakSelf = self;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(^{
        [weakSelf executeTasksForScene:sceneKey];
      }));
}

// Initiates a profile or account switch via `ChangeProfileCommands` if a
// pending task for `sceneKey` requires a different profile or identity.
// Returns YES if an asynchronous switch was started.
- (BOOL)switchProfileOrAccountIfNeededForScene:(std::string_view)sceneKey {
  SceneInfo& sceneInfo = _sceneInfos[sceneKey];
  SceneState* sceneState = GetSceneStateForScene(sceneInfo.scene);
  TaskRequest* gaiaTask = nil;
  for (TaskRequest* task in sceneState.pendingTasks) {
    if (!task.executing && task.gaiaID.length > 0) {
      gaiaTask = task;
      break;
    }
  }
  if (!gaiaTask ||
      [sceneInfo.switched_gaia_id isEqualToString:gaiaTask.gaiaID]) {
    return NO;
  }

  ProfileIOS* profile = sceneState.profileState.profile;
  if (!sceneState || !profile ||
      sceneState.profileState.appState.initStage < AppInitStage::kFinal) {
    return NO;
  }

  BOOL shouldSignOut = [gaiaTask.gaiaID isEqualToString:app_group::kNoAccount];
  std::optional<std::string> targetProfileName;
  if (shouldSignOut) {
    targetProfileName = GetApplicationContext()
                            ->GetProfileManager()
                            ->GetProfileAttributesStorage()
                            ->GetPersonalProfileName();
  } else {
    targetProfileName = GetApplicationContext()
                            ->GetAccountProfileMapper()
                            ->FindProfileNameForGaiaID(GaiaId(gaiaTask.gaiaID));
  }
  if (!targetProfileName.has_value()) {
    return NO;
  }

  signin::IdentityManager* identityManager =
      IdentityManagerFactory::GetForProfile(profile->GetOriginalProfile());
  CoreAccountInfo primaryAccount =
      identityManager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);

  const bool needsProfileSwitch =
      (*targetProfileName != profile->GetProfileName());
  const bool needsAccountSwitch =
      shouldSignOut ? !primaryAccount.gaia.empty()
                    : (primaryAccount.gaia != GaiaId(gaiaTask.gaiaID));
  if (!needsProfileSwitch && !needsAccountSwitch) {
    return NO;
  }

  id<ChangeProfileCommands> changeProfileHandler =
      HandlerForProtocol(sceneState.profileState.appState.appCommandDispatcher,
                         ChangeProfileCommands);
  if (!changeProfileHandler) {
    return NO;
  }

  ChangeProfileReason reason;
  if (IsGoogleOneDeepLinkURL(net::GURLWithNSURL(gaiaTask.URL), nullptr)) {
    reason = ChangeProfileReason::kForGoogleOneSettings;
  } else if (gaiaTask.isFromShareExtension) {
    reason = ChangeProfileReason::kSwitchAccountsFromShareExtension;
  } else {
    reason = ChangeProfileReason::kSwitchAccountsFromWidget;
  }

  AccountSwitchType switchType =
      shouldSignOut ? AccountSwitchType::kSignOut : AccountSwitchType::kSignIn;
  URLContext* urlContext =
      [[URLContext alloc] initWithContext:nil
                                   gaiaID:GaiaId(gaiaTask.gaiaID)
                                     type:switchType];

  __weak __typeof(self) weakSelf = self;
  base::ScopedClosureRunner cleanup(base::BindOnce(
      [](__weak TaskOrchestrator* orchestrator, std::string scene_key) {
        [orchestrator onProfileOrAccountSwitchDroppedForScene:scene_key];
      },
      weakSelf, std::string(sceneKey)));

  ChangeProfileContinuation completionContinuation = base::BindOnce(
      [](__weak TaskOrchestrator* orchestrator, std::string scene_key,
         base::ScopedClosureRunner cleanup, SceneState* scene_state,
         base::OnceClosure closure) {
        std::ignore = cleanup.Release();
        [orchestrator
            onProfileOrAccountSwitchCompletedForScene:scene_key
                                           completion:std::move(closure)];
      },
      weakSelf, std::string(sceneKey), std::move(cleanup));

  ChangeProfileContinuation continuation = ChainChangeProfileContinuations(
      CreateChangeProfileAuthenticationContinuation(urlContext,
                                                    /*contexts=*/nil),
      std::move(completionContinuation));

  sceneInfo.is_switching = true;
  sceneInfo.switched_gaia_id = [gaiaTask.gaiaID copy];

  [changeProfileHandler changeProfile:*targetProfileName
                             forScene:sceneState
                               reason:reason
                         continuation:std::move(continuation)];
  return YES;
}

// Called when a profile or account switch initiated by `ChangeProfileCommands`
// has completed its authentication continuation.
- (void)onProfileOrAccountSwitchCompletedForScene:(std::string_view)sceneKey
                                       completion:(base::OnceClosure)closure {
  SceneInfo& sceneInfo = _sceneInfos[sceneKey];
  sceneInfo.is_switching = false;
  [self executeTasksForScene:sceneKey];
  std::move(closure).Run();
}

// Called when a profile or account switch continuation is destroyed without
// being invoked (e.g. the scene disconnected, or another profile switch
// replaced its `SceneState`). Resets the switching state so the scene is not
// left permanently stuck with `is_switching` set.
- (void)onProfileOrAccountSwitchDroppedForScene:(std::string_view)sceneKey {
  auto it = _sceneInfos.find(sceneKey);
  if (it == _sceneInfos.end()) {
    return;
  }
  SceneInfo& sceneInfo = it->second;
  SceneState* sceneState = GetSceneStateForScene(sceneInfo.scene);
  // `SceneDelegate` detaches the `SceneState` of a disconnected scene before
  // releasing it, and with it the continuation, so a missing or disconnected
  // `SceneState` means the scene is gone. `clearTasksForScene:` kept its
  // execution state only because the switch was in progress, so finish that
  // cleanup now.
  if (!sceneState ||
      sceneState.activationLevel == SceneActivationLevelDisconnected) {
    _sceneInfos.erase(it);
    return;
  }

  sceneInfo.is_switching = false;
  sceneInfo.switched_gaia_id = nil;
  // Tasks with a Gaia ID required the abandoned switch, and running them now
  // could undo a profile explicitly chosen since. The other tasks run in the
  // scene's current profile, right away if the scene already reached their
  // stage, as the stage updates received during the switch were ignored.
  [sceneState removeTasksWithBlock:^BOOL(TaskRequest* task) {
    return !task.executing && task.gaiaID.length > 0;
  }];
  [self executeTasksForScene:sceneKey];
}

@end
