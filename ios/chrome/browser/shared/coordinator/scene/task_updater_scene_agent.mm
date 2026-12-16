// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/coordinator/scene/task_updater_scene_agent.h"

#import "components/signin/public/base/consent_level.h"
#import "ios/chrome/app/application_delegate/app_state.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/app/profile/profile_state_observer.h"
#import "ios/chrome/app/task_orchestrator.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/scene_ui_blocker_state.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"

@interface TaskUpdaterSceneAgent () <ProfileStateObserver,
                                     SceneUIBlockerStateObserver>
@end

@implementation TaskUpdaterSceneAgent {
  BOOL _didUpdateToUIReady;
}

#pragma mark - ObservingSceneAgent

- (void)setSceneState:(SceneState*)sceneState {
  [super setSceneState:sceneState];
  [self.sceneState.profileState addObserver:self];
  [self.sceneState.uiBlockerState addObserver:self];

  [NSNotificationCenter.defaultCenter
      addObserver:self
         selector:@selector(maybeUpdateToUIReady)
             name:UIApplicationDidBecomeActiveNotification
           object:nil];

  // Make sure that the execution stage is updated also if a scene is connected
  // after the ProfileState has reached stage ProfileInitStage::kProfileLoaded
  // or higher.
  if (self.sceneState.profileState.initStage >=
      ProfileInitStage::kProfileLoaded) {
    [self updateToProfileLoaded];
  }
}

#pragma mark - ProfileStateObserver

- (void)profileState:(ProfileState*)profileState
    didTransitionToInitStage:(ProfileInitStage)nextInitStage
               fromInitStage:(ProfileInitStage)fromInitStage {
  if (nextInitStage == ProfileInitStage::kProfileLoaded) {
    [self updateToProfileLoaded];
  } else if (nextInitStage == ProfileInitStage::kFinal) {
    [self maybeUpdateToUIReady];
  }
}

#pragma mark - SceneStateObserver

- (void)sceneState:(SceneState*)sceneState
    transitionedToActivationLevel:(SceneActivationLevel)level {
  if (level == SceneActivationLevelDisconnected) {
    // Clears tasks if the scene disconnects before `UIEnabled` becomes `YES`
    // (when `-sceneStateDidDisableUI:` is not called).
    [self clearTasks];
    return;
  }
  [self maybeUpdateToUIReady];
}

- (void)sceneStateDidEnableUI:(SceneState*)sceneState {
  [self maybeUpdateToUIReady];
}

- (void)sceneStateDidDisableUI:(SceneState*)sceneState {
  [self updateToStageNone];
  // The UI is torn down when the scene is disconnected. Since this agent stops
  // observing the scene below, it won't be notified of the transition to
  // `SceneActivationLevelDisconnected`, so the tasks are cleared here.
  if (sceneState.activationLevel == SceneActivationLevelDisconnected) {
    [self clearTasks];
  }
  [self.sceneState.profileState removeObserver:self];
  [self.sceneState removeObserver:self];
  [self.sceneState.uiBlockerState removeObserver:self];
  [NSNotificationCenter.defaultCenter removeObserver:self];
}

// Downgrades the scene from `TaskExecutionUIReady` to
// `TaskExecutionProfileLoaded` when a sign-in flow forced by policy starts so
// UI-ready tasks are deferred until sign-in completes. Other sign-in flows
// don't defer the tasks, which interrupt them when opening a tab, as in the
// legacy startup flow.
- (void)signinDidStart:(SceneState*)sceneState {
  // `sceneState.signinInProgress` is only updated after the observers are
  // notified, so `-canUpdateToUIReady` can't be used here.
  if (_didUpdateToUIReady && [self isSigninForcedByPolicy]) {
    [self resetExecutionStage];
  }
}

- (void)signinDidEnd:(SceneState*)sceneState {
  // Handle intents after sign-in is done when the forced sign-in policy
  // is enabled.
  [self maybeUpdateToUIReady];
}

#pragma mark - SceneUIBlockerStateObserver

// Downgrades the scene from `TaskExecutionUIReady` to
// `TaskExecutionProfileLoaded` when a modal overlay is presented so UI-ready
// tasks are deferred while the scene is blocked.
- (void)willShowModalOverlay {
  if (_didUpdateToUIReady) {
    [self resetExecutionStage];
  }
}

- (void)didHideModalOverlay {
  [self maybeUpdateToUIReady];
}

#pragma mark - Private

// Resets the scene from TaskExecutionUIReady to TaskExecutionProfileLoaded
// if the profile is still loaded.
- (void)resetExecutionStage {
  _didUpdateToUIReady = NO;
  [self updateToProfileLoaded];
}

// Updates the scene to TaskExecutionStageNone.
- (void)updateToStageNone {
  [self.sceneState.profileState.appState.taskOrchestrator
      updateToStage:TaskExecutionStage::TaskExecutionStageNone
           forScene:self.sceneState];
}

// Clears the pending tasks of the scene, which is being disconnected.
- (void)clearTasks {
  [self.sceneState.profileState.appState.taskOrchestrator
      clearTasksForScene:self.sceneState];
}

// Updates the scene to TaskExecutionProfileLoaded.
- (void)updateToProfileLoaded {
  [self.sceneState.profileState.appState.taskOrchestrator
      updateToStage:TaskExecutionStage::TaskExecutionProfileLoaded
           forScene:self.sceneState];
}

// Updates the scene to TaskExecutionUIReady if conditions are met.
- (void)maybeUpdateToUIReady {
  if (![self canUpdateToUIReady]) {
    // Reset the execution stage if ui is not ready anymore.
    if (_didUpdateToUIReady) {
      [self resetExecutionStage];
    }
    return;
  }

  [self.sceneState.profileState.appState.taskOrchestrator
      updateToStage:TaskExecutionStage::TaskExecutionUIReady
           forScene:self.sceneState];
  _didUpdateToUIReady = YES;
}

// YES if UI is ready to handle tasks.
- (BOOL)canUpdateToUIReady {
  SceneState* sceneState = self.sceneState;
  if (!sceneState.UIEnabled) {
    return NO;
  }
  if (sceneState.activationLevel < SceneActivationLevelForegroundActive) {
    return NO;
  }
  if (sceneState.uiBlockerState.presentingModalOverlay) {
    return NO;
  }
  if (sceneState.profileState.initStage < ProfileInitStage::kFinal) {
    return NO;
  }
  if ([self signinStatusInSyncWithPolicy]) {
    return NO;
  }
  if ([[UIApplication sharedApplication] applicationState] !=
      UIApplicationStateActive) {
    return NO;
  }
  return YES;
}

// YES if sign-in is forced by policy.
- (BOOL)isSigninForcedByPolicy {
  AuthenticationService* authService =
      AuthenticationServiceFactory::GetForProfile(
          self.sceneState.profileState.profile);
  return authService->GetServiceStatus() ==
         AuthenticationService::ServiceStatus::SigninForcedByPolicy;
}

// YES if the UI should wait for an authentication flow forced by policy.
- (BOOL)signinStatusInSyncWithPolicy {
  if (![self isSigninForcedByPolicy]) {
    return NO;
  }
  // Wait for sign-in to complete before handling UI tasks.
  if (self.sceneState.signinInProgress) {
    return YES;
  }

  // UI tasks can be handled if there is already a primary account signed in.
  signin::IdentityManager* identityManager =
      IdentityManagerFactory::GetForProfile(
          self.sceneState.profileState.profile);
  return !identityManager->HasPrimaryAccount(signin::ConsentLevel::kSignin);
}

@end
